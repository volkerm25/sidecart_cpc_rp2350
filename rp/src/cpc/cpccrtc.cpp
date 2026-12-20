/**
 * File: cpccrtc.cpp
 * Description: A line-based CRTC and Gate Array raster (see cpccrtc.h).
 * License: GPL v3
 *
 * The register writes stay in Caprice32's cap32.cpp (z80_OUT_handler): they
 * fill CRTC.registers and, for R7, may start VSYNC at once. This file
 * keeps its counters in the same t_CRTC fields (line_count, raster_count,
 * addr, flag_invsync, vsw_count, char_count), so both agree, and defines
 * the rest of what crtc.cpp gives the core, mostly as no-ops.
 */

#include "cpccrtc.h"

#include <cstddef>
#include <cstring>

#include "cap32.h"
#include "crtc.h"
#include "z80.h"

#if defined(PICO_BUILD)
#define CPCCRTC_HOT __attribute__((section(".time_critical.cpccrtc")))
#else
#define CPCCRTC_HOT
#endif
#define CPCCRTC_SLOW CPCCRTC_HOT __attribute__((noinline))

extern t_CRTC CRTC;
extern t_GateArray GateArray;
extern t_VDU VDU;
extern t_z80regs z80;

// The monitor: a VSYNC counts once the frame is longer than this many
// lines, and a frame without one ends after MAX_FRAME_LINES (Caprice32's
// MinVSync and MaxVSync at its default vertical hold).
#define MIN_VSYNC_LINE 295
#define MAX_FRAME_LINES 351

// ---------------------------------------------------------------------------
// What the rest of the core takes from crtc.cpp
// ---------------------------------------------------------------------------

int crtc_type = 0;
t_flags1 flags1;
t_new_dt new_dt;
int crtc_fb_y_start = 0;
byte palette_byte[34];
// asic.cpp (CPC Plus) only.
uint32_t *active_halfwidth_lut = nullptr;
int crtc_active_display_offset = 0;
int crtc_sl0_scrln = 0;

// cap32.cpp sets these as markers on an R9 write; nothing runs them here.
void CharMR1() {}
void CharMR2() {}

// R1 and R8 are read where they are needed.
void update_skew() {}

void crtc_init() {}

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

static CpcVideoFrame video;

static uint32_t linePos;    // microseconds (characters) into the line
static uint32_t nextEvent;  // linePos of the next HSYNC end or line end
static bool hsyncDone;      // the Gate Array has seen this line's HSYNC
// Whether this line is the last of its character row and of the CRTC's frame.
// The CRTC decides that in the line's first characters: an R4 written later in
// the line is for the next frame (games that split the screen do that).
#define LAST_LINE_POS 2
static bool lastLinePending;  // not decided yet
static bool lastOfRow;
static bool lastOfFrame;
static bool inAdjust;      // in the vertical total adjust (R5)
static uint32_t adjustLines;
static uint32_t monitorLine;  // lines since the frame began (the monitor)
static bool paletteChanged;
static uint8_t paletteCount;  // palettes recorded this frame

// The window: its first line, and how far recordLine is in it.
static uint32_t windowFirst = CPCVIDEO_FIRST_LINE;
static uint32_t windowIndex;  // the next line to record
// The first and last line displayed in this frame and in the last one
// (first > last: none), and the frames these have stayed the same.
static uint32_t shownFirst = MAX_FRAME_LINES, shownLast;
static uint32_t lastShownFirst, lastShownLast;
static uint32_t shownFrames;
#define WINDOW_SETTLE_FRAMES 10

static CpcVideoLineHook lineHook;
static CpcVideoFrameHook frameHook;

// cap32.cpp calls this on every write to an ink. The palette is taken at
// the start of the next line.
void crtc_update_palette_cache() { paletteChanged = true; }

// Where the next event of the line is. cap32.cpp calls this after a write
// to R0, R1 or R2, and crtc_update_r3 after one to R3; a position already
// passed is caught on the next crtc_cycle.
void crtc_recompute_next_event() {
  uint32_t total = CRTC.registers[0];
  uint32_t event = total + 1;
  if (!hsyncDone && CRTC.registers[2] <= total) {
    event = CRTC.registers[2] + CRTC.hsw;
    if (event > total) event = total;
  }
  if (lastLinePending && event > LAST_LINE_POS) event = LAST_LINE_POS;
  nextEvent = event;
}

void crtc_update_r3() {
  CRTC.hsw = CRTC.registers[3] & 0x0f;
  CRTC.vsw = (CRTC.registers[3] >> 4) & 0x0f;
  if (CRTC.vsw == 0) CRTC.vsw = 16;
  crtc_recompute_next_event();
}

void crtc_reset() {
  std::memset(&CRTC, 0, sizeof(CRTC));
  CRTC.registers[0] = 0x3f;
  CRTC.registers[2] = 0x2e;
  CRTC.registers[3] = 0x8e;
  crtc_update_r3();
  linePos = 0;
  hsyncDone = false;
  lastLinePending = true;
  inAdjust = false;
  new_dt.NewDISPTIMG = 0xff;
  adjustLines = 0;
  monitorLine = 0;
  paletteChanged = true;
  paletteCount = 0;
  crtc_recompute_next_event();
}

const CpcVideoFrame *cpcvideo_frame(void) { return &video; }

// t_CRTC holds two function pointers, which a saved state must not: the
// fields before them and those after them go separately.
bool cpcvideo_state(bool (*io)(void *data, unsigned size)) {
  byte *crtc = reinterpret_cast<byte *>(&CRTC);
  return io(crtc, offsetof(t_CRTC, CharInstMR)) &&
         io(crtc + offsetof(t_CRTC, charInstMR_state),
            sizeof(CRTC) - offsetof(t_CRTC, charInstMR_state)) &&
         io(&flags1, sizeof(flags1)) && io(&new_dt, sizeof(new_dt)) &&
         io(&linePos, sizeof(linePos)) && io(&hsyncDone, sizeof(hsyncDone)) &&
         io(&inAdjust, sizeof(inAdjust)) &&
         io(&adjustLines, sizeof(adjustLines)) &&
         io(&monitorLine, sizeof(monitorLine));
}

void cpcvideo_stateLoaded(void) {
  lastLinePending = true;
  paletteChanged = true;
  paletteCount = 0;
  crtc_recompute_next_event();
}

void cpcvideo_setHooks(CpcVideoLineHook newLineHook,
                       CpcVideoFrameHook newFrameHook) {
  lineHook = newLineHook;
  frameHook = newFrameHook;
}

// ---------------------------------------------------------------------------
// The raster
// ---------------------------------------------------------------------------

// The Gate Array at the end of HSYNC: count lines for the interrupt (every
// 52, and reset two HSYNCs into VSYNC) and take a requested mode.
static inline void gateArrayHsync() {
  if (++GateArray.sl_count == 52) {
    z80.int_pending = 1;
    GateArray.sl_count = 0;
  }
  if (GateArray.hs_count != 0 && --GateArray.hs_count == 0) {
    if (GateArray.sl_count >= 32) z80.int_pending = 1;
    GateArray.sl_count = 0;
  }
  GateArray.scr_mode = GateArray.requested_scr_mode;
}

static inline void startFrame() {
  CRTC.line_count = 0;
  CRTC.raster_count = 0;
  CRTC.addr = CRTC.requested_addr;
  inAdjust = false;
  new_dt.NewDISPTIMG = 0xff;
}

// A new character row: the display ends at row R6 and VSYNC starts on the
// first line of row R7. The CRTC only compares for equality and keeps the
// display off until the next frame, so an R6 set below the current row
// leaves it on (games that split the screen with R4 and R6 do that).
// cap32.cpp turns it off too, when R6 is set to the current row.
static inline void startRow() {
  uint32_t displayed = CRTC.registers[6] != 0 ? CRTC.registers[6] : 1;
  if (CRTC.line_count == displayed) new_dt.NewDISPTIMG = 0;
  if (!CRTC.flag_invsync && CRTC.line_count == CRTC.registers[7]) {
    CRTC.flag_invsync = 1;
    CRTC.vsw_count = 0;
    GateArray.hs_count = 2;  // the Gate Array's VSYNC comes two HSYNCs later
  }
}

// Once the displayed lines have stayed the same for some frames, move the
// window to them: where it usually is if they do not start above that. Of
// lines that do not fit a quarter goes at the top, in whole character rows:
// the edges are mostly empty, and the bottom one is in the ST's border.
static void fitWindow() {
  uint32_t first = shownFirst;
  uint32_t last = shownLast;
  shownFirst = MAX_FRAME_LINES;
  shownLast = 0;
  if (first != lastShownFirst || last != lastShownLast) {
    lastShownFirst = first;
    lastShownLast = last;
    shownFrames = 0;
    return;
  }
  if (first > last || ++shownFrames != WINDOW_SETTLE_FRAMES) return;
  if (first < CPCVIDEO_TOP_LINE) first = CPCVIDEO_TOP_LINE;
  if (last > CPCVIDEO_BOTTOM_LINE) last = CPCVIDEO_BOTTOM_LINE;
  windowFirst = CPCVIDEO_FIRST_LINE;
  if (first < windowFirst) windowFirst = first;
  if (last >= windowFirst + CPCVIDEO_LINES) {
    windowFirst += ((last + 1 - windowFirst - CPCVIDEO_LINES) / 4) & ~7u;
  }
}

static void recordWindowLine(bool display) {
  uint32_t index = windowIndex++;
  if (paletteChanged) {
    paletteChanged = false;
    if (paletteCount < CPCVIDEO_PALETTES) paletteCount++;
    uint8_t *pal = video.palettes[paletteCount - 1];
    for (int i = 0; i < 17; i++) pal[i] = (uint8_t)GateArray.palette[i];
  }
  CpcVideoLine *line = &video.lines[index];
  line->addr = (uint16_t)(CRTC.addr & 0x3FFF);
  line->ra = (uint8_t)CRTC.raster_count;
  line->mode = (uint8_t)GateArray.scr_mode;
  line->width = display ? CRTC.registers[1] : 0;
  line->pal = (uint8_t)(paletteCount - 1);
  line->hsync = CRTC.registers[2];
  if (lineHook != nullptr) lineHook((int)index);
}

static inline void recordLine() {
  bool display = !inAdjust && new_dt.NewDISPTIMG != 0;
  if (display && CRTC.registers[1] != 0) {
    if (monitorLine < shownFirst) shownFirst = monitorLine;
    shownLast = monitorLine;
  }
  if (monitorLine >= windowFirst && windowIndex < CPCVIDEO_LINES) {
    recordWindowLine(display);
  }
}

static inline void decideLastLine() {
  lastLinePending = false;
  lastOfRow = CRTC.raster_count == CRTC.registers[9];
  lastOfFrame = lastOfRow && CRTC.line_count == CRTC.registers[4];
}

// The end of a scanline: the CRTC's vertical counters, then the monitor.
static void endLine() {
  if (lastLinePending) decideLastLine();
  if (CRTC.flag_invsync && ++CRTC.vsw_count >= CRTC.vsw) {
    CRTC.flag_invsync = 0;
    CRTC.vsw_count = 0;
  }
  if (inAdjust) {
    if (++adjustLines >= CRTC.registers[5]) {
      startFrame();
      startRow();
    }
  } else if (CRTC.raster_count == CRTC.registers[9]) {
    CRTC.raster_count = 0;
    CRTC.addr += CRTC.registers[1];
    // An R9 written within the line can still make it the row's last.
    if (lastOfRow ? lastOfFrame : CRTC.line_count == CRTC.registers[4]) {
      if (CRTC.registers[5] == 0) {
        startFrame();
      } else {
        inAdjust = true;
        adjustLines = 0;
        CRTC.line_count = (CRTC.line_count + 1) & 127;
      }
    } else {
      CRTC.line_count = (CRTC.line_count + 1) & 127;
    }
    startRow();
  } else {
    CRTC.raster_count = (CRTC.raster_count + 1) & 31;
  }
  lastLinePending = true;

  monitorLine++;
  if ((CRTC.flag_invsync && monitorLine > MIN_VSYNC_LINE) ||
      monitorLine >= MAX_FRAME_LINES) {
    // A frame that ends within the window: border for the rest.
    while (windowIndex < CPCVIDEO_LINES) recordWindowLine(false);
    monitorLine = 0;
    paletteChanged = true;
    paletteCount = 0;
    video.frames++;
    fitWindow();
    windowIndex = 0;
    VDU.frame_completed = 1;
    if (frameHook != nullptr) frameHook();
  }
  recordLine();
}

// An event is due: the line's first characters, HSYNC's end, the line's end,
// or several of them, maybe several lines' worth.
static void CPCCRTC_SLOW passEvents(uint32_t pos) {
  for (;;) {
    uint32_t total = CRTC.registers[0];
    if (lastLinePending && pos >= LAST_LINE_POS) decideLastLine();
    if (!hsyncDone) {
      uint32_t hsync = CRTC.registers[2];
      if (hsync > total) {
        hsyncDone = true;  // no HSYNC on this line
      } else {
        uint32_t hsyncEnd = hsync + CRTC.hsw;
        if (hsyncEnd > total) hsyncEnd = total;
        if (pos >= hsyncEnd) {
          gateArrayHsync();
          hsyncDone = true;
        }
      }
    }
    if (pos <= total) break;
    pos -= total + 1;
    hsyncDone = false;
    endLine();
  }
  linePos = pos;
  CRTC.char_count = pos;
  crtc_recompute_next_event();
}

// z80.cpp calls this after every instruction and before every IN and OUT,
// with the microseconds that went by. Most calls only add them up.
void CPCCRTC_HOT crtc_cycle(int repeat_count) {
  uint32_t pos = linePos + (uint32_t)repeat_count;
  if (pos < nextEvent) {
    linePos = pos;
    CRTC.char_count = pos;
    return;
  }
  passEvents(pos);
}
