/**
 * File: cpcdisk.h
 * Description: The CPC's disc drive A with a DSK or EDSK image from the SD
 * card, read one track at a time. Drive B stays empty.
 * License: GPL v3
 *
 * Caprice32's drive (t_drive) holds every track of a disc, about 168 KB.
 * Here only its fields before the track array exist, and the FDC (fdc.cpp,
 * compiled from a copy that patch_fdc.cmake makes) asks cpcdisk_track for
 * a track at the start of each command. The track it returns stays valid
 * until the next call. A track not in the cache is read by core 0: core 1
 * posts the request and waits, core 0 serves it in cpcdisk_poll, from its
 * main loop.
 *
 * The disc is write-protected: the FDC refuses writes and formats with
 * "not writable", as on a real drive with the tab open.
 *
 * Builds for the RP2040 and for the PC (tools/host, CPC_HOST_TEST), where
 * the file is read with stdio and core 1's request is served at once.
 */

#ifndef CPCDISK_H
#define CPCDISK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
#include "disk.h"

// Core 1 (the FDC): track track, side side (0 or 1) of drive's disc, or a
// track without sectors (unformatted) where there is none.
t_track *cpcdisk_track(t_drive *drive, unsigned track, unsigned side);

extern "C" {
#endif

// Core 0, while core 1 is paused or not running: put the image at path into
// drive A (the drive's head stays where it is). NULL if it went in, else
// why not (at most 38 characters).
const char *cpcdisk_insert(const char *path);

// Core 0, while core 1 is paused or not running: take the disc out.
void cpcdisk_eject(void);

// The name of the disc in drive A (without the folder), or NULL.
const char *cpcdisk_name(void);

// Core 0, while core 1 is paused or not running: the line that starts the
// disc in drive A, ending in '\r': RUN"name for a program in its
// directory (DISC or DISK first, then .BAS, BASIC without an extension,
// .BIN, no extension), |CPM for a CP/M system disc without one. False when
// there is neither.
bool cpcdisk_autorun(char *line, size_t size);

// Core 0: serve core 1's request for a track, if there is one. Call from
// every loop that may run while core 1 does.
void cpcdisk_poll(void);

// Counts the FDC's commands that read the disc in drive A, whether the track
// was in the cache or not.
uint32_t cpcdisk_accesses(void);

#ifdef __cplusplus
}
#endif

#endif  // CPCDISK_H
