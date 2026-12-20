/**
 * File: cpcmachine.cpp
 * Description: The CPC around the Caprice32 core (see cpcmachine.h).
 * License: GPL v3
 *
 * frank-cpc's core keeps a shadow of the lower 64 KB of CPC RAM in SRAM
 * (ram_shadow, z80.cpp) and writes every byte both there and to the RAM
 * proper, which frank-cpc has in PSRAM. Here the RAM proper is the shadow
 * itself: pbRAM points at ram_shadow, so both writes land in one place. The
 * build makes ram_shadow 128 KB (patch_z80.cmake), so a 6128's second 64 KB
 * lie right behind the first, where the core's banking expects them.
 *
 * The disc drives are cpcdisk.cpp's (one track in RAM). Not wired up:
 * tape, cartridges, the Multiface II and the Dandanator. Their hooks are
 * stubs that report "nothing there".
 */

#include "cpcmachine.h"

#include <cstring>

#include "cap32.h"
#include "cpccrtc.h"
#include "disk.h"
#include "z80.h"

// ---------------------------------------------------------------------------
// The core's globals, which frank-cpc defines in cpc_adapter.cpp
// ---------------------------------------------------------------------------

extern t_z80regs z80;
extern byte ram_shadow[];  // z80.cpp: 128 KB, the CPC's RAM here

t_CPC CPC;
t_CRTC CRTC;
t_FDC FDC;
t_GateArray GateArray;
t_PPI PPI;
t_PSG PSG;
t_VDU VDU;

byte *membank_read[4];
byte *membank_write[4];

byte *pbRAM = nullptr;
byte *pbROM = nullptr;
byte *pbROMlo = nullptr;
byte *pbROMhi = nullptr;
byte *pbExpansionROM = nullptr;
byte *memmap_ROM[256];

byte keyboard_matrix[16];

int fb_y_start = 21;  // asic.cpp (CPC Plus sprites) refers to it

// The PSG's sample buffer. Synthesis is off (CPC.snd_enabled = 0): the AY's
// registers go to the ST's YM2149 instead. The pointers must still be valid.
static byte sndBuffer[16] __attribute__((aligned(4)));
byte *pbSndBuffer = sndBuffer;
byte *pbSndBufferEnd = sndBuffer + sizeof(sndBuffer);

// asic.cpp (CPC Plus only) refers to these.
byte *scanline_render_target = nullptr;
int scanline_render_stride = 320;

// ---------------------------------------------------------------------------
// Hooks the core calls
// ---------------------------------------------------------------------------

extern "C" {

// CPC Plus palette: not emulated (the 664 has none).
void graphics_set_palette(uint8_t index, uint32_t rgb888) {
  (void)index;
  (void)rgb888;
}

// No cartridge (CPC Plus).
unsigned char *cpc_cartridge_get_page(int page) {
  (void)page;
  return nullptr;
}

// No Multiface II.
void cpc_mf2_page_in(void) {}
void cpc_mf2_page_out(void) {}
int cpc_mf2_read(uint16_t addr, uint8_t *val) {
  (void)addr;
  (void)val;
  return 0;
}
int cpc_mf2_write(uint16_t addr, uint8_t val) {
  (void)addr;
  (void)val;
  return 0;
}

// No Dandanator.
int dandanator_trap_write(uint16_t pc, uint8_t opcode, uint8_t val) {
  (void)pc;
  (void)opcode;
  (void)val;
  return 0;
}
void dandanator_trap_ret(void) {}
uint8_t *dandanator_get_mapped_bank(void) { return nullptr; }
void dandanator_reset(void) {}

// No tape (the 664 has a disc drive).
int tape_try_fastload(void) { return 0; }

}  // extern "C"

// ---------------------------------------------------------------------------
// The machine
// ---------------------------------------------------------------------------

uint8_t *cpcmachine_ram(void) { return ram_shadow; }

bool cpcmachine_is6128(void) { return CPC.model == 2; }

void cpcmachine_setRoms(const CpcMachineRoms *roms) {
  CPC.model = roms->is6128 ? 2 : 1;
  // The core never writes through ROM pointers (writes go to the RAM
  // underneath), so the const ROMs in flash can stand behind them.
  pbROM = const_cast<byte *>(roms->os);
  pbROMlo = pbROM;
  pbROMhi = const_cast<byte *>(roms->basic);
  pbExpansionROM = pbROMhi;
  memmap_ROM[0] = pbROMhi;
  memmap_ROM[7] = const_cast<byte *>(roms->amsdos);  // or none
}

void cpcmachine_init(const CpcMachineRoms *roms) {
  std::memset(&z80, 0, sizeof(z80));
  std::memset(&CPC, 0, sizeof(CPC));
  std::memset(&CRTC, 0, sizeof(CRTC));
  std::memset(&FDC, 0, sizeof(FDC));
  std::memset(&GateArray, 0, sizeof(GateArray));
  std::memset(&PPI, 0, sizeof(PPI));
  std::memset(&PSG, 0, sizeof(PSG));
  std::memset(&VDU, 0, sizeof(VDU));
  std::memset(memmap_ROM, 0, sizeof(memmap_ROM));
  std::memset(keyboard_matrix, 0xff, sizeof(keyboard_matrix));

  // A 664 has the second 64 KB too, as with a memory expansion.
  CPC.ram_size = CPCMACHINE_RAM_SIZE / 1024;
  CPC.speed = DEF_SPEED_SETTING;
  CPC.jumpers = 0x1e;  // Amstrad, 50 Hz
  CPC.scr_bpp = 8;
  CPC.snd_enabled = 0;
  CPC.snd_playback_rate = 2;
  CPC.snd_bits = 1;
  CPC.snd_stereo = 0;
  CPC.snd_volume = 100;
  CPC.snd_buffersize = sizeof(sndBuffer);
  CPC.snd_bufferptr = pbSndBuffer;
  CPC.max_tracksize = 6144;
  CPC.limit_speed = 1;

  pbRAM = ram_shadow;
  cpcmachine_setRoms(roms);
  emulator_init();
  cpcmachine_reset();
}

void cpcmachine_reset(void) { emulator_reset(); }

void ga_memory_manager();               // cap32.cpp
extern t_drive *active_drive;           // fdc.cpp
extern dword read_status_delay;         // fdc.cpp

bool cpcmachine_canSaveState(void) {
  if (FDC.phase == EXEC_PHASE) return false;
  return FDC.phase != CMD_PHASE || FDC.byte_count == 0;
}

// The second 64 KB in a saved state: a page of 16 KB is there if its bit in
// pagesStored is set, else it is all zero. pageMapped is the page at &4000,
// or PAGE_NONE: states saved by the RP2040's version have the RAM
// configuration only there.
#define PAGE_BYTES CPCMACHINE_PAGE_BYTES
#define PAGE_COUNT 4
#define PAGE_NONE -1
static int8_t pageMapped;
static byte pagesStored;

static byte *extraPage(int page) {
  return ram_shadow + 65536 + page * PAGE_BYTES;
}

static bool isZero(const byte *data, unsigned size) {
  return data[0] == 0 && std::memcmp(data, data + 1, size - 1) == 0;
}

// One list for both directions, without pointers: those are set again from
// the rest, or (the disc controller's) only matter during a command.
// unit is the disc controller's drive, 0 or 1.
static bool transferState(CpcStateIo io, byte &unit) {
  auto field = [io](auto &value) { return io(&value, sizeof(value)); };
  auto drive = [&field](t_drive &d) {
    return field(d.current_track) && field(d.current_side) &&
           field(d.current_sector);
  };
  return io(ram_shadow, 65536) && field(pageMapped) &&
         field(pagesStored) && field(z80) && field(GateArray) && field(PPI) &&
         field(PSG.control) && field(PSG.reg_select) &&
         field(PSG.RegisterAY) && field(CPC.keyboard_line) &&
         field(CPC.tape_motor) && field(CPC.printer_port) &&
         field(CPC.cycle_count) && field(VDU) && cpcvideo_state(io) &&
         field(FDC.timeout) && field(FDC.motor) && field(FDC.led) &&
         field(FDC.flags) && field(FDC.phase) && field(FDC.byte_count) &&
         field(FDC.buffer_count) && field(FDC.cmd_length) &&
         field(FDC.res_length) && field(FDC.cmd_direction) &&
         field(FDC.command) && field(FDC.result) &&
         field(read_status_delay) && field(unit) && drive(driveA) &&
         drive(driveB);
}

static unsigned stateBytes;
static bool countState(void *data, unsigned size) {
  (void)data;
  stateBytes += size;
  return true;
}

unsigned cpcmachine_stateSize(void) {
  byte unit = 0;
  stateBytes = 0;
  (void)transferState(countState, unit);
  return stateBytes;
}

// The pages in use follow the fields.
bool cpcmachine_saveState(CpcStateIo io) {
  byte config = GateArray.RAM_config;
  pageMapped = (config & 4) != 0 ? (int8_t)(config & 3) : PAGE_NONE;
  pagesStored = 0;
  for (int page = 0; page < PAGE_COUNT; page++) {
    if (!isZero(extraPage(page), PAGE_BYTES)) pagesStored |= (byte)(1 << page);
  }
  byte unit = active_drive == driveB_p ? 1 : 0;
  bool ok = transferState(io, unit);
  for (int page = 0; page < PAGE_COUNT && ok; page++) {
    if ((pagesStored & (1 << page)) != 0) ok = io(extraPage(page), PAGE_BYTES);
  }
  return ok;
}

bool cpcmachine_loadState(CpcStateIo io) {
  byte unit = 0;
  if (!transferState(io, unit)) return false;
  for (int page = 0; page < PAGE_COUNT; page++) {
    if ((pagesStored & (1 << page)) == 0) {
      std::memset(extraPage(page), 0, PAGE_BYTES);
    } else if (!io(extraPage(page), PAGE_BYTES)) {
      return false;
    }
  }
  if (pageMapped != PAGE_NONE) {
    GateArray.RAM_config = (byte)(0xC4 | (pageMapped & 3));
  }
  active_drive = unit != 0 ? driveB_p : driveA_p;
  ga_memory_manager();
  cpcvideo_stateLoaded();
  PSG.FirstPeriod = true;  // the YM2149 gets the envelope's shape again
  return true;
}

void cpcmachine_plugRoms(const uint8_t *const roms[], int count) {
  for (int i = 0; i < CPCMACHINE_PLUG_ROMS; i++) {
    memmap_ROM[1 + i] = i < count ? const_cast<byte *>(roms[i]) : nullptr;
  }
}

void cpcmachine_frame(void) {
  while (z80_execute() != EC_FRAME_COMPLETE) {
  }
}

void cpcmachine_setKeys(const uint8_t matrix[10]) {
  volatile byte *lines = keyboard_matrix;
  for (int i = 0; i < 10; i++) lines[i] = matrix[i];
}

// psg.cpp sets FirstPeriod when register 13 is written. Its synthesiser,
// the only other code that touches the flag, does not run here
// (CPC.snd_enabled = 0), so the flag says whether it was written.
bool cpcmachine_getAy(uint8_t regs[14]) {
  std::memcpy(regs, PSG.RegisterAY.Index, 14);
  bool written = PSG.FirstPeriod;
  PSG.FirstPeriod = false;
  return written;
}

uint8_t cpcmachine_peek(uint16_t addr) { return z80_read_mem(addr); }

void cpcmachine_getRegs(CpcMachineRegs *regs) {
  regs->pc = z80.PC.w.l;
  regs->sp = z80.SP.w.l;
  regs->af = z80.AF.w.l;
  regs->bc = z80.BC.w.l;
  regs->de = z80.DE.w.l;
  regs->hl = z80.HL.w.l;
  regs->ix = z80.IX.w.l;
  regs->iy = z80.IY.w.l;
  regs->iff1 = z80.IFF1;
  regs->im = z80.IM;
  regs->halt = z80.HALT;
}

uint8_t cpcmachine_screenMode(void) { return (uint8_t)GateArray.scr_mode; }

uint16_t cpcmachine_screenStart(void) {
  uint8_t r12 = CRTC.registers[12];
  uint8_t r13 = CRTC.registers[13];
  return (uint16_t)(((r12 & 0x30) << 10) | ((r12 & 0x03) << 9) | (r13 << 1));
}

// The 8 pixels of one character line of a MODE 1 cell (two bytes) as a bit
// pattern, set where the pen is not 0 (the paper). MODE 1 packs pixel i
// (0..3, left to right) into bits 7-i and 3-i.
static uint8_t mode1Pattern(uint8_t left, uint8_t right) {
  uint8_t pattern = 0;
  for (int i = 0; i < 4; i++) {
    if (((left >> (7 - i)) | (left >> (3 - i))) & 1) pattern |= 0x80 >> i;
    if (((right >> (7 - i)) | (right >> (3 - i))) & 1) pattern |= 0x08 >> i;
  }
  return pattern;
}

void cpcmachine_getTextRow(int row, char *out) {
  uint16_t start = cpcmachine_screenStart();
  uint16_t page = start & 0xC000;
  // The character set is at &3800 in the lower ROM.
  const uint8_t *font = pbROMlo + 0x3800;
  for (int col = 0; col < 40; col++) {
    uint8_t cell[8];
    bool empty = true;
    for (int l = 0; l < 8; l++) {
      // Character rows are 80 bytes apart, character lines 2 KB apart;
      // the CRTC wraps the address within 2 KB.
      uint16_t offset = (uint16_t)((start + row * 80 + col * 2) & 0x07FF);
      uint16_t addr = (uint16_t)(page | (l << 11) | offset);
      cell[l] = mode1Pattern(ram_shadow[addr], ram_shadow[(addr & 0xF800) |
                                                          ((addr + 1) & 0x07FF)]);
      if (cell[l] != 0) empty = false;
    }
    char c = empty ? ' ' : '#';
    if (!empty) {
      for (int ch = 32; ch < 127; ch++) {
        if (std::memcmp(cell, font + ch * 8, 8) == 0) {
          c = (char)ch;
          break;
        }
        bool inverse = true;
        for (int l = 0; l < 8 && inverse; l++) {
          inverse = cell[l] == (uint8_t)~font[ch * 8 + l];
        }
        if (inverse) {
          c = '_';
          break;
        }
      }
    }
    out[col] = c;
  }
  out[40] = '\0';
}
