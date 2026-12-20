/**
 * File: cpchost.h
 * Description: Runs the CPC (cpcmachine) on core 1 of the RP2040 and
 * reports how fast it runs.
 * License: GPL v3
 */

#ifndef CPCHOST_H
#define CPCHOST_H

#include <stdbool.h>
#include <stdint.h>

#include "cpcmachine.h"

#ifdef __cplusplus
extern "C" {
#endif

// Speed figures, measured on core 1 over windows of CPCHOST_WINDOW_FRAMES
// emulated frames. The core is paced to the CPC's frame rate; "busy" is
// the time it spends emulating, the rest it waits for the next frame.
#define CPCHOST_WINDOW_FRAMES 100
// A PAL CPC frame: 312 lines of 64 us.
#define CPCHOST_FRAME_US 19968

typedef struct {
  bool running;           // core 1 has been started
  bool osInRam;           // lower ROM copied to RAM (CPC_ROMS_IN_RAM)
  uint32_t frames;        // frames emulated since the start
  uint32_t lastWindowUs;  // duration of the last complete window
  uint32_t busyWindowUs;  // time spent emulating in the last window
  uint32_t worstFrameUs;  // longest a single frame took to emulate so far
  uint32_t crtcWindowUs;  // of busyWindowUs, the time in the CRTC
  CpcMachineRegs regs;    // the Z80 now (read while core 1 runs)
  uint8_t mode;           // screen mode
} CpcHostStats;

// Bring the ROMs from the SD card (cpcroms), cold-start the CPC and start
// emulating it on core 1. Call once. False, with nothing started, when
// there are no usable ROMs (cpcroms_status says why). prefer6128 chooses the
// machine when the ROMs of both are there.
bool cpchost_start(bool prefer6128);

// Core 0, while the CPC is paused: change between 6128 and 664. The CPC is
// reset when it goes on. False if the other one's ROM is not there.
bool cpchost_switchModel(void);

// Hold core 1 in reset. Call before anything that writes the flash or
// leaves this app: core 1 executes from flash (XIP), which a flash write
// takes away, and a jump to Booster does not reset core 1.
void cpchost_stop(void);

// Core 0: stop the CPC between two frames (true) or let it go on (false).
// Returns once core 1 has stopped; meanwhile it serves the disc drive.
void cpchost_setPaused(bool paused);

// Core 0: run the CPC at twice its speed (music and games too), or not. The
// ST then gets every second frame.
void cpchost_setTurbo(bool on);
bool cpchost_isTurbo(void);

// Core 0: reset the CPC before its next frame, then type type on its
// keyboard ("" or NULL: nothing; see cpcautotype.h).
void cpchost_reset(const char *type);

// Core 0, while the CPC is paused: plug the expansion ROM in the file name in
// CPC_FOLDER in (its whole set, see cpcroms_plug), or with NULL take out the
// ROMs that are in, if any. The CPC is then reset when it goes on, and starts
// the ROM's program. Returns NULL or why not (at most 40 characters); the CPC
// may be reset then too, since its RAM is used for reading.
const char *cpchost_plugRoms(const char *name);

// Core 0: save the running CPC to the file at path with discName, the name
// of the disc image in drive A ("" for none), or load it from there. A file
// that was there is replaced only once the new one is complete. NULL if it
// worked, else why not (at most 40 characters). The CPC stands still
// meanwhile.
#define CPCHOST_NAME_SIZE 128
const char *cpchost_saveState(const char *path, const char *discName);
const char *cpchost_loadState(const char *path);

// The disc name in the saved state at path, into name. NULL or why not.
const char *cpchost_readStateDisc(const char *path,
                                  char name[CPCHOST_NAME_SIZE]);

// The CPC's character set (2 KB, 8 bytes per character), or NULL before
// the ROMs are there.
const uint8_t *cpchost_font(void);

// A copy of the current speed figures.
void cpchost_getStats(CpcHostStats *stats);

#ifdef __cplusplus
}
#endif

#endif  // CPCHOST_H
