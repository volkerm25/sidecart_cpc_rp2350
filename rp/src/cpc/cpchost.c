/**
 * File: cpchost.c
 * Description: Runs the CPC on core 1 (see cpchost.h): paces the core to
 * the CPC's frame rate, measures how long frames take, and hands the
 * picture's lines to core 0 (cpcscreen), pauses and resets the CPC for
 * the file menu, types what the menu asks for after a reset, and hands
 * the AY's registers to the ST (cpcsound).
 * License: GPL v3
 */

#include "cpchost.h"

#include <stdio.h>
#include <string.h>

#include "cpcautotype.h"
#include "cpccrtc.h"
#include "cpcdisk.h"
#include "cpcmachine.h"
#include "cpcplug.h"
#include "cpcroms.h"
#include "cpcscreen.h"
#include "cpcsound.h"
#include "ff.h"
#include "hardware/clocks.h"
#include "hardware/structs/systick.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"

static CpcMachineRoms roms;

// Written by core 1 only, read by core 0.
static volatile bool hostRunning = false;
static volatile uint32_t frameCount = 0;
static volatile uint32_t lastWindowUs = 0;
static volatile uint32_t busyWindowUs = 0;
static volatile uint32_t worstFrameUs = 0;
static volatile uint32_t crtcWindowUs = 0;

// Core 0 -> core 1, taken between two frames.
static volatile bool pauseRequested = false;
static volatile bool pausedNow = false;  // core 1's answer
static volatile bool resetRequested = false;
static volatile bool turbo = false;
static char resetType[CPCAUTOTYPE_MAX + 1];  // typed after the reset

// Core 1's SysTick counts down from 2^24 - 1 at the system clock; the
// CRTC's share is summed in clock cycles over a window.
static uint32_t crtcCycles = 0;

// z80.cpp calls crtc_cycle(int) after every instruction; the link sends
// those calls here (--wrap in CMakeLists.txt) to time them.
void __real__Z10crtc_cyclei(int repeat);
void __not_in_flash_func(__wrap__Z10crtc_cyclei)(int repeat) {
  uint32_t start = systick_hw->cvr;
  __real__Z10crtc_cyclei(repeat);
  crtcCycles += (start - systick_hw->cvr) & 0xFFFFFFu;
}

// In RAM: while it waits here, core 0 may write the flash (cpchost_plugRoms).
static void __no_inline_not_in_flash_func(waitWhilePaused)(void) {
  pausedNow = true;
  while (pauseRequested) tight_loop_contents();
  pausedNow = false;
}

// Measure the frame just emulated, then wait until its 19,968 us are up (in
// turbo half of them).
// A core that falls more than a frame behind starts afresh instead of
// racing to catch up.
static void endFrame(uint32_t frameStartUs, uint32_t *nextFrameUs,
                     uint32_t *windowStartUs, uint32_t *busyUs) {
  uint32_t now = time_us_32();
  uint32_t busy = now - frameStartUs;
  *busyUs += busy;
  uint32_t frames = frameCount + 1;
  frameCount = frames;
  // The first window includes the boot of the firmware; skip it.
  if (frames > CPCHOST_WINDOW_FRAMES && busy > worstFrameUs) {
    worstFrameUs = busy;
  }
  if ((frames % CPCHOST_WINDOW_FRAMES) == 0) {
    lastWindowUs = now - *windowStartUs;
    *windowStartUs = now;
    busyWindowUs = *busyUs;
    *busyUs = 0;
    crtcWindowUs = crtcCycles / (clock_get_hz(clk_sys) / 1000000u);
    crtcCycles = 0;
  }
  *nextFrameUs += turbo ? CPCHOST_FRAME_US / 2 : CPCHOST_FRAME_US;
  if ((int32_t)(*nextFrameUs - now) < -(int32_t)CPCHOST_FRAME_US) {
    *nextFrameUs = now;
  }
  while ((int32_t)(*nextFrameUs - time_us_32()) > 0) {
    tight_loop_contents();
  }
}

static void core1Main(void) {
  systick_hw->rvr = 0xFFFFFFu;
  systick_hw->cvr = 0;
  systick_hw->csr = 0x5u;  // enabled, processor clock, no interrupt
  cpcmachine_init(&roms);
  uint32_t windowStartUs = time_us_32();
  uint32_t nextFrameUs = windowStartUs;
  uint32_t busyUs = 0;
  hostRunning = true;
  while (true) {
    if (pauseRequested) {
      uint32_t pausedUs = time_us_32();
      waitWhilePaused();
      nextFrameUs = time_us_32();
      windowStartUs += nextFrameUs - pausedUs;  // the pause is not emulating
    }
    if (resetRequested) {
      __dmb();
      cpcmachine_reset();
      cpcautotype_start(resetType);
      resetRequested = false;
    }
    uint8_t matrix[CPCKEYMAP_LINES];
    if (cpcautotype_frame(matrix)) cpcmachine_setKeys(matrix);
    // In turbo every second frame is not shown: the ST has 50 a second, and
    // core 0 converts no more than usual.
    if (turbo && (frameCount & 1u)) {
      cpcvideo_setHooks(NULL, NULL);
    } else {
      cpcvideo_setHooks(cpcscreen_postLine, cpcscreen_postFrameEnd);
    }
    uint32_t frameStartUs = time_us_32();
    cpcmachine_frame();
    cpcsound_frame();
    endFrame(frameStartUs, &nextFrameUs, &windowStartUs, &busyUs);
  }
}

bool cpchost_start(bool prefer6128) {
  // Core 1 is not running yet: the CPC's RAM is free to read the ROMs
  // through.
  if (!cpcroms_load(cpcmachine_ram(), CPCMACHINE_RAM_SIZE)) return false;
  if (!cpcroms_get(prefer6128, &roms)) (void)cpcroms_get(!prefer6128, &roms);
  cpcscreen_init();
  multicore_launch_core1(core1Main);
  cpcscreen_startConverter();
  return true;
}

void cpchost_stop(void) {
  cpcscreen_stopConverter();
  multicore_reset_core1();
  cpcdisk_flush();
  hostRunning = false;
  pauseRequested = false;
  pausedNow = false;
  resetRequested = false;
}

void cpchost_setPaused(bool paused) {
  pauseRequested = paused;
  if (!paused || !hostRunning) return;
  // Core 1 stops between two frames. It may be waiting for a track
  // or a page of memory meanwhile, which this serves.
  absolute_time_t until = make_timeout_time_ms(1000);
  while (!pausedNow && absolute_time_diff_us(get_absolute_time(), until) > 0) {
    cpcdisk_poll();
  }
  // Let the converter take the lines core 1 posted before it stopped.
  while (multicore_fifo_rvalid()) tight_loop_contents();
  if (pausedNow) cpcsound_silence();
  cpcdisk_flush();
}

void cpchost_setTurbo(bool on) { turbo = on; }

bool cpchost_isTurbo(void) { return turbo; }

static bool setModel(bool is6128) {
  if (is6128 == cpcmachine_is6128()) return true;
  if (!cpcroms_get(is6128, &roms)) return false;
  cpcmachine_setRoms(&roms);
  return true;
}

bool cpchost_switchModel(void) {
  if (!pausedNow || !setModel(!cpcmachine_is6128())) return false;
  cpchost_reset(NULL);
  return true;
}

void cpchost_reset(const char *type) {
  snprintf(resetType, sizeof(resetType), "%s", type != NULL ? type : "");
  __dmb();
  resetRequested = true;
}

const char *cpchost_plugRoms(const char *name) {
  static int plugged;
  if (name == NULL && plugged == 0) return NULL;
  if (!pausedNow) return "The CPC does not stop.";
  const uint8_t *plugRoms[CPCMACHINE_PLUG_ROMS];
  int count = 0;
  bool reset = true;
  const char *error = NULL;
  if (name != NULL) {
    error = cpcroms_plug(name, cpcmachine_ram(), &reset, plugRoms, &count);
  }
  if (reset) {
    char line[CPCAUTOTYPE_MAX + 1];
    if (!cpcplug_command(plugRoms, count, line, sizeof(line))) line[0] = '\0';
    cpcmachine_plugRoms(plugRoms, count);
    plugged = count;
    cpchost_reset(line);
  }
  return error;
}

// ---------------------------------------------------------------------------
// Saved states: a header, then the state as cpcmachine writes it.
// ---------------------------------------------------------------------------

#define STATE_MAGIC "CPCSTAT1"       // of a 664
#define STATE_MAGIC_6128 "CPCST612"  // of a 6128
#define STATE_TEMPORARY CPC_FOLDER "/states/state.tmp"

typedef struct {
  char magic[8];
  uint32_t size;  // bytes after the header
  char disc[CPCHOST_NAME_SIZE];
} StateHeader;

static FIL *stateFile;
static uint32_t stateBytes;  // written so far

static bool stateWrite(void *data, unsigned size) {
  UINT done = 0;
  stateBytes += size;
  return f_write(stateFile, data, size, &done) == FR_OK && done == size;
}

static bool stateRead(void *data, unsigned size) {
  UINT done = 0;
  return f_read(stateFile, data, size, &done) == FR_OK && done == size;
}

// Stop the CPC where its state can be saved: not while the disc controller
// is busy, which it is for some milliseconds a sector. False if no such
// moment came in half a second; the CPC then runs on.
static bool pauseForSaving(void) {
  for (int i = 0; i < 25; i++) {
    cpchost_setPaused(true);
    if (pausedNow && cpcmachine_canSaveState()) return true;
    cpchost_setPaused(false);
    uint32_t frames = frameCount;
    absolute_time_t until = make_timeout_time_ms(100);
    while (frameCount == frames &&
           absolute_time_diff_us(get_absolute_time(), until) > 0) {
      cpcdisk_poll();
    }
  }
  return false;
}

const char *cpchost_saveState(const char *path, const char *discName) {
  StateHeader header;
  memset(&header, 0, sizeof(header));
  memcpy(header.magic, cpcmachine_is6128() ? STATE_MAGIC_6128 : STATE_MAGIC,
         sizeof(header.magic));
  snprintf(header.disc, sizeof(header.disc), "%s", discName);
  FIL file;
  if (f_open(&file, STATE_TEMPORARY, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
    return "Cannot create the state file";
  }
  if (!pauseForSaving()) {
    f_close(&file);
    f_unlink(STATE_TEMPORARY);
    return "Not saved: the disc is busy, try again";
  }
  stateFile = &file;
  bool ok = stateWrite(&header, sizeof(header));
  stateBytes = 0;
  ok = ok && cpcmachine_saveState(stateWrite);
  // The header again, now that the size is known.
  header.size = stateBytes;
  ok = ok && f_lseek(&file, 0) == FR_OK &&
       stateWrite(&header, sizeof(header));
  cpchost_setPaused(false);
  ok = (f_close(&file) == FR_OK) && ok;
  if (!ok) {
    f_unlink(STATE_TEMPORARY);
    return "Cannot write the state file (card full?)";
  }
  f_unlink(path);  // none there yet: FR_NO_FILE
  if (f_rename(STATE_TEMPORARY, path) != FR_OK) {
    return "Cannot rename the state file";
  }
  return NULL;
}

static bool isFor6128(const StateHeader *header) {
  return memcmp(header->magic, STATE_MAGIC_6128, sizeof(header->magic)) == 0;
}

// Open path and read its header; on success the file stays open.
static const char *openState(const char *path, FIL *file,
                             StateHeader *header) {
  FRESULT result = f_open(file, path, FA_READ);
  if (result == FR_NO_FILE || result == FR_NO_PATH) {
    return "No saved state for this game";
  }
  if (result != FR_OK) return "Cannot open the state file";
  stateFile = file;
  if (!stateRead(header, sizeof(*header)) ||
      (memcmp(header->magic, STATE_MAGIC, sizeof(header->magic)) != 0 &&
       !isFor6128(header)) ||
      f_size(file) != sizeof(*header) + header->size) {
    f_close(file);
    return "Not a saved state";
  }
  header->disc[CPCHOST_NAME_SIZE - 1] = '\0';
  // The size this build reads, and up to four pages.
  unsigned size = cpcmachine_stateSize();
  if (header->size < size || (header->size - size) % CPCMACHINE_PAGE_BYTES != 0) {
    f_close(file);
    return "State from another version";
  }
  return NULL;
}

const char *cpchost_readStateDisc(const char *path,
                                  char name[CPCHOST_NAME_SIZE]) {
  FIL file;
  StateHeader header;
  const char *error = openState(path, &file, &header);
  if (error != NULL) return error;
  f_close(&file);
  memcpy(name, header.disc, CPCHOST_NAME_SIZE);
  return NULL;
}

const char *cpchost_loadState(const char *path) {
  FIL file;
  StateHeader header;
  const char *error = openState(path, &file, &header);
  if (error != NULL) return error;
  cpchost_setPaused(true);
  if (!pausedNow) {
    cpchost_setPaused(false);
    f_close(&file);
    return "The CPC does not stop";
  }
  // The state's machine, whichever is running.
  if (!setModel(isFor6128(&header))) {
    cpchost_setPaused(false);
    f_close(&file);
    return isFor6128(&header) ? "This state needs cpc6128.rom"
                              : "This state needs cpc664.rom";
  }
  bool ok = cpcmachine_loadState(stateRead);
  cpcautotype_start("");
  if (!ok) cpchost_reset(NULL);  // half a state will not run
  cpchost_setPaused(false);
  f_close(&file);
  return ok ? NULL : "State file broken, CPC reset";
}

const uint8_t *cpchost_font(void) {
  return roms.os != NULL ? roms.os + 0x3800 : NULL;
}

void cpchost_getStats(CpcHostStats *stats) {
  stats->running = hostRunning;
#if defined(CPC_ROMS_IN_RAM) && (CPC_ROMS_IN_RAM != 0)
  stats->osInRam = true;
#else
  stats->osInRam = false;
#endif
  stats->frames = frameCount;
  stats->lastWindowUs = lastWindowUs;
  stats->busyWindowUs = busyWindowUs;
  stats->worstFrameUs = worstFrameUs;
  stats->crtcWindowUs = crtcWindowUs;
  cpcmachine_getRegs(&stats->regs);
  stats->mode = cpcmachine_screenMode();
}
