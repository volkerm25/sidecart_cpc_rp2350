/**
 * File: cpcmachine.h
 * Description: The Amstrad CPC 664 or 6128 around the Caprice32 core (frank-cpc,
 * third_party/frank-cpc/src/cap32): RAM, ROMs, the frame loop, and what
 * the host reads back. Replaces frank-cpc's cpc_adapter.cpp, which keeps
 * everything in PSRAM and drives frank-sdk's video and sound.
 * License: GPL v3
 *
 * Builds for the RP2350 and, unchanged, for the PC (tools/host).
 */

#ifndef CPCMACHINE_H
#define CPCMACHINE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The ROMs the machine maps. os and basic are 16 KB each, amsdos 16 KB or
// NULL (no disc ROM: the CPC then starts without AMSDOS).
typedef struct {
  bool is6128;            // which machine os and basic are for
  const uint8_t *os;      // lower ROM, &0000-&3FFF
  const uint8_t *basic;   // upper ROM 0, &C000-&FFFF
  const uint8_t *amsdos;  // upper ROM 7, or NULL
} CpcMachineRoms;

// The CPC's RAM: the 64 KB that the Z80 and the screen normally use, then a
// 6128's second 64 KB, pages 4 to 7 of its RAM configurations. Before cpcmachine_init it is free for other use
// (the ROM loader reads files through it).
#define CPCMACHINE_RAM_SIZE 131072
#define CPCMACHINE_PAGE_BYTES 16384
uint8_t *cpcmachine_ram(void);

// Cold-start the CPC.
void cpcmachine_init(const CpcMachineRoms *roms);

// Make it the machine these ROMs are for. The CPC must be stopped, and reset
// (or a state loaded) before it goes on. Expansion ROMs stay plugged in.
void cpcmachine_setRoms(const CpcMachineRoms *roms);

// Which of the two it is.
bool cpcmachine_is6128(void);

// Plug count ROMs of 16 KB into the expansion ROM numbers from 1 on (0: take
// all out). They must stay where they are. The CPC must be stopped and then
// reset: its firmware looks for ROMs only then.
#define CPCMACHINE_PLUG_ROMS 4
void cpcmachine_plugRoms(const uint8_t *const roms[], int count);

// Reset the CPC, as its power switch would (the RAM is cleared).
// Core 1, between frames.
void cpcmachine_reset(void);

// The machine's state: Z80, RAM, Gate Array, CRTC, PPI, AY, disc controller
// and the drives' heads, as it is in this build's memory. Moves size bytes
// at data to where the state is kept, or from there; false if that failed.
typedef bool (*CpcStateIo)(void *data, unsigned size);

// False while the disc controller transfers a sector or receives a command,
// which a saved state cannot hold.
bool cpcmachine_canSaveState(void);

// The bytes of a saved state, without the pages of a 6128's second 64 KB
// that the program has used: 16 KB each, at its end.
unsigned cpcmachine_stateSize(void);

// Core 0, core 1 stopped between two frames: write the state through io, or read
// one that was written so. False if io failed; after a failed load the
// machine holds part of the state and needs a reset. The disc itself is not
// part of it: insert it before loading.
bool cpcmachine_saveState(CpcStateIo io);
bool cpcmachine_loadState(CpcStateIo io);

// Emulate one frame (until the core reports a complete frame).
void cpcmachine_frame(void);

// The keyboard matrix the CPC reads: lines 0..9, a bit cleared for a key
// that is down. Any core; each line is one byte.
void cpcmachine_setKeys(const uint8_t matrix[10]);

// The AY's registers 0..13 as the CPC last wrote them. True when it has
// written register 13 (the envelope shape, which restarts the envelope)
// since the last call. Core 1, between frames.
bool cpcmachine_getAy(uint8_t regs[14]);

// A byte of the address space as the Z80 reads it now.
uint8_t cpcmachine_peek(uint16_t addr);

// The Z80's registers, for diagnosis.
typedef struct {
  uint16_t pc, sp, af, bc, de, hl, ix, iy;
  uint8_t iff1, im, halt;
} CpcMachineRegs;
void cpcmachine_getRegs(CpcMachineRegs *regs);

// The screen mode (0..2) and the start of the screen (CRTC R12/R13) as an
// address.
uint8_t cpcmachine_screenMode(void);
uint16_t cpcmachine_screenStart(void);

// Row row (0..24) of a MODE 1 text screen as ASCII, 40 characters plus
// terminator, recognised with the character set in the lower ROM. Cells
// that match no character come out as '#' (or ' ' when empty), inverse
// characters as '_'.
void cpcmachine_getTextRow(int row, char *out);

#ifdef __cplusplus
}
#endif

#endif  // CPCMACHINE_H
