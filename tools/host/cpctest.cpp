/**
 * File: cpctest.cpp
 * Description: Runs the CPC 664 or 6128 (cpcmachine + the Caprice32 core) on the PC,
 * without hardware: prints the speed, the raster's timing (interrupts and
 * frames, in CPC microseconds), the Z80's state and the text screen, and
 * writes the last frame as a PPM picture (and cpctest the YM2149 registers
 * cpcsound.c publishes): cpctest the ST screen that
 * cpcscreen.c leaves in the cartridge window, decoded (640x248, a low
 * resolution pixel twice), cpctest_ref Caprice32's own rendering (320x200,
 * half the CPC's horizontal resolution).
 * License: GPL v3
 *
 *   cpctest <cpc664.rom|cpc6128.rom> [frames] [out.ppm] [amsdos.rom|-] [text|-] [disc]
 *
 * text is typed from frame 100 on, one key every 9 frames (SHIFT first), as a German ST
 * keyboard sends it, through the firmware's key mapping; '|' is Return.
 * disc (a DSK or EDSK image, tools/host/mkdsk.py makes one) goes into
 * drive A; with text "-" the disc is started as the file menu starts it
 * (cpcdisk_autorun, typed by cpcautotype). CPCTEST_AUTORUN=1 starts it so
 * with text too, CPCTEST_TYPE_FRAME=n types text from frame n.
 *
 * CPCTEST_SWAP=n:disc puts another disc into drive A before frame n, as
 * SPACE in the file menu does; more than one, separated by commas.
 *
 * CPCTEST_WRITE=1 lets the CPC write to the disc images, which changes the
 * files: use copies. Without it they are write-protected.
 *
 * CPCTEST_STATE=n saves the state after frame n (or the first one after it
 * where that can be done), runs on to the end, loads it and runs the same
 * frames again: RAM, registers, picture and sound must come out the same.
 * CPCTEST_STATE_FILE=name keeps the state there; with CPCTEST_STATE_LOAD=1
 * the program loads that file after frame n instead and runs on.
 *
 * CPCTEST_ROMS=a.rom,b.rom plugs expansion ROMs in and types their command,
 * as the file menu does.
 *
 * Built twice (build.sh): cpctest with the firmware's line-based CRTC,
 * cpctest_ref (CPCTEST_REF) with Caprice32's own, for comparison.
 */

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "cap32.h"
#include "cpcautotype.h"
#include "cpcdisk.h"
#include "cpcmachine.h"
#include "cpckeymap.h"
#include "cpcplug.h"
#include "z80.h"

#ifdef CPCTEST_REF
void refglue_init(void (*hook)(int, const uint8_t *));
#else
#include "cpccrtc.h"
#include "cpcscreen.h"
#include "cpcsound.h"
#include "cpcwindow.h"
uint8_t cpctest_window[0x10000];
#endif

extern t_z80regs z80;
extern t_VDU VDU;
extern t_CRTC CRTC;

// The CPC's 27 colours by hardware colour number (0-31, with duplicates).
static const uint32_t kRgb[32] = {
    0x808080, 0x808080, 0x00FF80, 0xFFFF80, 0x000080, 0xFF0080, 0x008080,
    0xFF8080, 0xFF0080, 0xFFFF80, 0xFFFF00, 0xFFFFFF, 0xFF0000, 0xFF00FF,
    0xFF8000, 0xFF80FF, 0x000080, 0x00FF80, 0x00FF00, 0x00FFFF, 0x000000,
    0x0000FF, 0x008000, 0x0080FF, 0x800080, 0x80FF80, 0x80FF00, 0x80FFFF,
    0x800000, 0x8000FF, 0x808000, 0x8080FF};

static uint8_t frame[200][320];

// ---------------------------------------------------------------------------
// The raster's timing: every call of crtc_cycle passes through here
// (--wrap in build.sh), with the microseconds that went by.
// ---------------------------------------------------------------------------

static uint64_t nowUs = 0;
static uint64_t lastIntUs = 0, lastFrameUs = 0;
static bool intWas = false;
static int framesSeen = 0;
static const int kSettleFrames = 50;  // the boot reprograms the CRTC
static std::map<uint64_t, int> intGaps, frameLengths;
// Interrupts since the start of the frame, and those of the last complete
// frame.
static std::vector<uint64_t> frameInts, lastFrameInts;

extern "C" void __real__Z10crtc_cyclei(int repeat);
extern "C" void __wrap__Z10crtc_cyclei(int repeat) {
  __real__Z10crtc_cyclei(repeat);
  nowUs += (uint64_t)repeat;
  bool settled = framesSeen >= kSettleFrames;
  if (z80.int_pending && !intWas) {
    if (settled) intGaps[nowUs - lastIntUs]++;
    lastIntUs = nowUs;
    frameInts.push_back(nowUs - lastFrameUs);
  }
  intWas = z80.int_pending != 0;
  if (VDU.frame_completed) {
    if (settled) frameLengths[nowUs - lastFrameUs]++;
    lastFrameUs = nowUs;
    framesSeen++;
    lastFrameInts.swap(frameInts);
    frameInts.clear();
  }
}

static void printHistogram(const char *what, const std::map<uint64_t, int> &h) {
  std::printf("%s:", what);
  for (const auto &kv : h) {
    std::printf(" %llu us x%d", (unsigned long long)kv.first, kv.second);
  }
  std::printf("\n");
}

// ---------------------------------------------------------------------------
// The picture
// ---------------------------------------------------------------------------

#ifdef CPCTEST_REF
static void takeLine(int line, const uint8_t *pixels) {
  std::memcpy(frame[line], pixels, 320);
}
#else
static uint16_t windowWord(unsigned offset) {
  return *(const uint16_t *)(cpctest_window + offset);
}

// The ST screen in the window, as the ST would show it.
static void writeStScreen(FILE *f) {
  unsigned rezWord = windowWord(CPCWINDOW_REZ_OFFSET);
  int split = (int)(rezWord >> 8);
  uint32_t rgb[16];
  for (int i = 0; i < 16; i++) {
    uint16_t w = windowWord(CPCWINDOW_PALETTE_OFFSET + 2 * i);
    rgb[i] = (((w >> 8) & 7u) * 255 / 7) << 16 | (((w >> 4) & 7u) * 255 / 7) << 8 |
             ((w & 7u) * 255 / 7);
  }
  std::fprintf(f, "P6\n640 %d\n255\n", CPCWINDOW_LINES);
  for (int y = 0; y < CPCWINDOW_LINES; y++) {
    unsigned line = CPCWINDOW_SCREEN_OFFSET + y * CPCWINDOW_LINE_BYTES;
    unsigned rez = (split != 0 && y >= split) ? 1 : rezWord & 0xFF;
    for (int x = 0; x < 640; x++) {
      unsigned index;
      if (rez == 0) {
        int px = x / 2;
        unsigned group = line + (px / 16) * 8;
        index = 0;
        for (int p = 0; p < 4; p++) {
          index |= ((windowWord(group + 2 * p) >> (15 - px % 16)) & 1u) << p;
        }
      } else {
        unsigned group = line + (x / 16) * 4;
        index = ((windowWord(group) >> (15 - x % 16)) & 1u) |
                (((windowWord(group + 2) >> (15 - x % 16)) & 1u) << 1);
      }
      uint32_t c = rgb[index];
      uint8_t px[3] = {(uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c};
      std::fwrite(px, 1, 3, f);
    }
  }
}
#endif

// ---------------------------------------------------------------------------
// Typing: characters as a German ST keyboard sends them (scancode, SHIFT),
// through the firmware's mapping onto the CPC's matrix (cpckeymap.c).
// ---------------------------------------------------------------------------

static bool stKey(char c, int *scancode, bool *shift) {
  static const char *kRows[] = {
      // scancode $02.., without and with SHIFT
      "1234567890", "!\"#$%&/()=?",
      // $10..
      "qwertzuiop", "QWERTZUIOP",
      // $1E..
      "asdfghjkl", "ASDFGHJKL",
      // $2C..
      "yxcvbnm,.-", "YXCVBNM;:_"};
  static const int kFirst[] = {0x02, 0x10, 0x1E, 0x2C};
  *shift = false;
  switch (c) {
    case ' ': *scancode = 0x39; return true;
    case '|': *scancode = 0x1C; return true;  // Return
    case '+': *scancode = 0x1B; return true;
    case '*': *scancode = 0x1B; *shift = true; return true;
    case '#': *scancode = 0x29; return true;
    case '\'': *scancode = 0x29; *shift = true; return true;
    case '<': *scancode = 0x60; return true;
    case '>': *scancode = 0x60; *shift = true; return true;
    case '@': *scancode = 0x1A; return true;   // U umlaut
    case '[': *scancode = 0x27; return true;   // O umlaut
    case ']': *scancode = 0x28; return true;   // A umlaut
    case '{': *scancode = 0x27; *shift = true; return true;
    case '}': *scancode = 0x28; *shift = true; return true;
    case '^': *scancode = 0x2B; return true;
    case '\\': *scancode = 0x1A; *shift = true; return true;
  }
  for (int row = 0; row < 4; row++) {
    for (int k = 0; k < 2; k++) {
      const char *keys = kRows[2 * row + k];
      const char *at = std::strchr(keys, c);
      if (at != nullptr && c != '\0') {
        *scancode = kFirst[row] + (int)(at - keys);
        *shift = k == 1;
        return true;
      }
    }
  }
  return false;
}

// Called before each frame, 9 frames per character as a person types: SHIFT
// alone (when the character needs it), then SHIFT and the key, then
// nothing, 3 frames each.
static void typeText(const char *text, int frame) {
  uint8_t st[16] = {0};
  static const char *startEnv = std::getenv("CPCTEST_TYPE_FRAME");
  static int start = startEnv ? std::atoi(startEnv) : 100;
  if (text != nullptr && frame >= start) {
    size_t i = (size_t)(frame - start) / 9;
    int phase = (frame - start) % 9 / 3;
    int scancode;
    bool shift;
    if (phase < 2 && i < std::strlen(text) &&
        stKey(text[i], &scancode, &shift)) {
      if (phase == 1) st[scancode / 8] |= (uint8_t)(1u << (scancode % 8));
      if (shift) st[0x2A / 8] |= (uint8_t)(1u << (0x2A % 8));
    }
  }
  // A matrix with a key held back stays for CPCKEYMAP_HOLD_MS, as
  // cpcinput.c keeps it on the RP.
  static int holdFrames = 0;
  if (holdFrames > 0) {
    holdFrames--;
    return;
  }
  uint8_t matrix[CPCKEYMAP_LINES];
  if (cpckeymap_apply(st, matrix)) {
    const char *env = std::getenv("CPCTEST_HOLD_FRAMES");
    holdFrames = env ? std::atoi(env) : CPCKEYMAP_HOLD_MS / 20 - 1;
  }
  cpcmachine_setKeys(matrix);
}

static std::vector<uint8_t> readFile(const char *path) {
  std::vector<uint8_t> data;
  FILE *f = std::fopen(path, "rb");
  if (f == nullptr) return data;
  uint8_t buf[4096];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
    data.insert(data.end(), buf, buf + n);
  }
  std::fclose(f);
  return data;
}

static std::vector<uint8_t> stateData;
static size_t stateAt;
static bool stateWrite(void *data, unsigned size) {
  const uint8_t *p = (const uint8_t *)data;
  stateData.insert(stateData.end(), p, p + size);
  return true;
}
static bool stateRead(void *data, unsigned size) {
  if (stateAt + size > stateData.size()) return false;
  std::memcpy(data, &stateData[stateAt], size);
  stateAt += size;
  return true;
}

// FNV-1a over what the CPC and the ST see.
static uint64_t machineHash(void) {
  uint64_t h = 14695981039346656037ull;
  auto add = [&h](const void *data, size_t size) {
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < size; i++) h = (h ^ p[i]) * 1099511628211ull;
  };
  add(cpcmachine_ram(), CPCMACHINE_RAM_SIZE);
  CpcMachineRegs r;
  std::memset(&r, 0, sizeof(r));
  cpcmachine_getRegs(&r);
  add(&r, sizeof(r));
#ifndef CPCTEST_REF
  add(cpctest_window + CPCWINDOW_SCREEN_OFFSET, CPCWINDOW_SCREEN_SIZE);
  add(cpctest_window + CPCWINDOW_YM_OFFSET, 14);
#endif
  return h;
}

int main(int argc, char **argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <cpc664.rom|cpc6128.rom> [frames] [out.ppm] [amsdos.rom]\n",
                 argv[0]);
    return 2;
  }
  std::vector<uint8_t> rom = readFile(argv[1]);
  if (rom.size() != 32768) {
    std::fprintf(stderr, "%s: want 32768 bytes (OS + BASIC)\n", argv[1]);
    return 1;
  }
  int frames = argc > 2 ? std::atoi(argv[2]) : 150;
  std::vector<uint8_t> amsdos;
  if (argc > 4 && std::strcmp(argv[4], "-") != 0) {
    amsdos = readFile(argv[4]);
    if (amsdos.size() != 16384) {
      std::fprintf(stderr, "%s: want 16384 bytes\n", argv[4]);
      return 1;
    }
  }

  // A 6128's OS has &91 at &0006, a 664's &7B.
  CpcMachineRoms roms = {rom[6] == 0x91, rom.data(), rom.data() + 16384,
                         amsdos.empty() ? nullptr : amsdos.data()};
  cpcmachine_init(&roms);
#ifdef CPCTEST_REF
  refglue_init(takeLine);
#else
  cpcscreen_init();
  cpcvideo_setHooks(cpcscreen_convertLine, cpcscreen_frameEnd);
#endif

  std::vector<std::vector<uint8_t>> plugs;
  const uint8_t *plugRoms[CPCMACHINE_PLUG_ROMS];
  int plugCount = 0;
  if (const char *env = std::getenv("CPCTEST_ROMS")) {
    for (std::string list = env; !list.empty();) {
      size_t comma = list.find(',');
      plugs.push_back(readFile(list.substr(0, comma).c_str()));
      list = comma == std::string::npos ? "" : list.substr(comma + 1);
    }
    for (auto &plug : plugs) {
      uint8_t *rom = plug.data() + plug.size() - CPCPLUG_ROM_SIZE;
      if ((plug.size() != CPCPLUG_ROM_SIZE &&
           plug.size() != CPCPLUG_HEADER_SIZE + CPCPLUG_ROM_SIZE) ||
          plugCount == CPCMACHINE_PLUG_ROMS || !cpcplug_prepare(rom)) {
        std::fprintf(stderr, "CPCTEST_ROMS: want up to 4 ROMs of 16 KB\n");
        return 1;
      }
      plugRoms[plugCount++] = rom;
    }
    cpcmachine_plugRoms(plugRoms, plugCount);
    cpcmachine_reset();
    char line[CPCAUTOTYPE_MAX + 1];
    if (cpcplug_command(plugRoms, plugCount, line, sizeof(line))) {
      std::printf("ROM command: %.*s\n", (int)std::strlen(line) - 1, line);
      cpcautotype_start(line);
    }
  }

  auto t0 = std::chrono::steady_clock::now();
  const char *text = argc > 5 ? argv[5] : nullptr;
  if (text != nullptr && std::strcmp(text, "-") == 0) text = nullptr;
  if (argc > 6) {
    const char *error = cpcdisk_insert(argv[6]);
    if (error != nullptr) {
      std::fprintf(stderr, "%s: %s\n", argv[6], error);
      return 1;
    }
    char line[CPCAUTOTYPE_MAX + 1];
    if (text == nullptr || std::getenv("CPCTEST_AUTORUN") != nullptr) {
      if (!cpcdisk_autorun(line, sizeof(line))) {
        std::fprintf(stderr, "%s: nothing to start\n", argv[6]);
        return 1;
      }
      std::printf("autorun: %.*s\n", (int)std::strlen(line) - 1, line);
      cpcautotype_start(line);
    }
  }
  std::map<int, std::string> swaps;
  if (const char *env = std::getenv("CPCTEST_SWAP")) {
    for (std::string list = env; !list.empty();) {
      // A name may hold commas: the next one starts at ",<digits>:".
      size_t colon = list.find(':');
      size_t end = colon;
      do {
        end = list.find(',', end + 1);
      } while (end != std::string::npos &&
               (end + 1 == list.find_first_not_of("0123456789", end + 1) ||
                list[list.find_first_not_of("0123456789", end + 1)] != ':'));
      swaps[std::atoi(list.c_str())] = list.substr(colon + 1, end - colon - 1);
      list = end == std::string::npos ? "" : list.substr(end + 1);
    }
  }
  const char *stateEnv = std::getenv("CPCTEST_STATE");
  const char *stateFile = std::getenv("CPCTEST_STATE_FILE");
  bool stateLoad = std::getenv("CPCTEST_STATE_LOAD") != nullptr;
  int stateFrame = stateEnv ? std::atoi(stateEnv) : -1;
  uint64_t firstHash = 0;
  bool secondRun = false;
  for (int i = 0; i < frames; i++) {
    auto swap = swaps.find(i);
    if (swap != swaps.end()) {
      const char *error = cpcdisk_insert(swap->second.c_str());
      std::printf("frame %d: %s: %s\n", i, swap->second.c_str(),
                  error ? error : "inserted");
    }
    uint8_t matrix[CPCKEYMAP_LINES];
    if (cpcautotype_frame(matrix)) {
      cpcmachine_setKeys(matrix);
    } else {
      typeText(text, i);
    }
    cpcmachine_frame();
#ifndef CPCTEST_REF
    cpcsound_frame();
#endif
    if (stateFrame >= 0 && i >= stateFrame && stateLoad) {
      stateData = readFile(stateFile);
      bool ok = cpcmachine_loadState(stateRead) && stateAt == stateData.size();
      cpcautotype_start("");
      std::printf("state loaded after frame %d: %s\n", i, ok ? "ok" : "FAILED");
      stateFrame = -1;
    } else if (stateFrame >= 0 && i >= stateFrame && stateData.empty()) {
      if (!cpcmachine_canSaveState()) {
        stateFrame++;  // the disc controller is busy
      } else {
        cpcmachine_saveState(stateWrite);
        std::printf("state saved after frame %d: %zu bytes\n", i,
                    stateData.size());
        if (stateFile != nullptr) {
          FILE *f = std::fopen(stateFile, "wb");
          std::fwrite(stateData.data(), 1, stateData.size(), f);
          std::fclose(f);
        }
      }
    }
    if (i == frames - 1 && !stateData.empty() && !stateLoad) {
      uint64_t hash = machineHash();
      if (!secondRun) {
        firstHash = hash;
        secondRun = true;
        bool ok =
            cpcmachine_loadState(stateRead) && stateAt == stateData.size();
        std::printf("state loaded: %s\n", ok ? "ok" : "FAILED");
        i = stateFrame;
      } else {
        std::printf("frames after loading: %s\n",
                    hash == firstHash ? "the same" : "DIFFERENT");
      }
    }
  }
  cpcdisk_flush();  // CPCTEST_WRITE=1: what the CPC wrote
  auto t1 = std::chrono::steady_clock::now();
  double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
  std::printf("%d frames, %.1f us/frame on this PC\n", frames, us / frames);
  std::printf("after frame %d:\n", kSettleFrames);
  printHistogram("  frame lengths", frameLengths);
  printHistogram("  interrupt gaps", intGaps);
  std::printf("  last frame's interrupts at");
  for (uint64_t t : lastFrameInts) std::printf(" %llu", (unsigned long long)t);
  std::printf(" us\n");

  CpcMachineRegs r;
  cpcmachine_getRegs(&r);
  std::printf("PC %04X SP %04X AF %04X BC %04X DE %04X HL %04X IM%u IFF%u\n",
              r.pc, r.sp, r.af, r.bc, r.de, r.hl, r.im, r.iff1);
  std::printf("MODE %u, screen at %04X\n", cpcmachine_screenMode(),
              cpcmachine_screenStart());
  std::printf("CRTC");
  for (int i = 0; i < 14; i++) std::printf(" %u", CRTC.registers[i]);
  std::printf("\n");
#ifndef CPCTEST_REF
  std::printf("ST resolution %u, medium from line %u (0: no split)\n",
              windowWord(CPCWINDOW_REZ_OFFSET) & 0xFF,
              windowWord(CPCWINDOW_REZ_OFFSET) >> 8);
  std::printf("YM (window):");
  for (int i = 0; i < 16; i++) {
    std::printf(" %02X", cpctest_window[CPCWINDOW_YM_OFFSET + (i ^ 1)]);
  }
  std::printf("\n");
#endif
  for (int row = 0; row < 25; row++) {
    char text[41];
    cpcmachine_getTextRow(row, text);
    std::printf("|%s|\n", text);
  }

  if (argc > 3) {
    FILE *f = std::fopen(argv[3], "wb");
    if (f == nullptr) return 1;
#ifndef CPCTEST_REF
    writeStScreen(f);
    std::fclose(f);
    return 0;
#endif
    std::fprintf(f, "P6\n320 200\n255\n");
    for (int y = 0; y < 200; y++) {
      for (int x = 0; x < 320; x++) {
        uint32_t c = kRgb[frame[y][x] & 31];
        uint8_t px[3] = {(uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c};
        std::fwrite(px, 1, 3, f);
      }
    }
    std::fclose(f);
  }
  return 0;
}
