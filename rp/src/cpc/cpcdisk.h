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
 * The FDC writes into the cached track. Core 0 takes the track back to the
 * image a moment after the last write, or at once when another track, a
 * pause, a change of disc or a restart needs it, so the CPC does not wait for
 * the card. A track is formatted within the space it has in the image. An
 * image with the read-only attribute is a disc with its tab open: the FDC
 * refuses writes and formats with "not writable".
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

// Core 1 (the FDC): a sector of the track cpcdisk_track returned last has new
// data or flags.
void cpcdisk_written(void);

// Core 1 (the FDC): format that track with count sectors of 128 << n bytes,
// filled with filler; ids has their C, H, R and N. False if they do not fit
// into the track's space in the image.
bool cpcdisk_format(const uint8_t *ids, unsigned count, unsigned n,
                    uint8_t gap3, uint8_t filler);

extern "C" {
#endif

// Core 0, while core 1 is paused or not running: put the image at path into
// drive A (the drive's head stays where it is). NULL if it went in, else
// why not (at most 38 characters).
const char *cpcdisk_insert(const char *path);

// Core 0, while core 1 is paused or not running: take the disc out, and write
// a new image at path, which must not exist: an empty disc in AMSDOS's data
// format (178 KB). NULL or why not (at most 38 characters).
const char *cpcdisk_create(const char *path);

// Whether the disc in drive A can be written.
bool cpcdisk_isWritable(void);

// Core 0: write what the CPC has changed to the card now.
void cpcdisk_flush(void);

// Core 0: true once after the card did not take a change. The disc is
// write-protected from then on.
bool cpcdisk_consumeSaveError(void);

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

// Core 0: serve core 1's request for a track, if there is one, and save a
// track the CPC has written. Call from
// every loop that may run while core 1 does.
void cpcdisk_poll(void);

// Counts the FDC's commands that read or write the disc in drive A, whether the track
// was in the cache or not.
uint32_t cpcdisk_accesses(void);

#ifdef __cplusplus
}
#endif

#endif  // CPCDISK_H
