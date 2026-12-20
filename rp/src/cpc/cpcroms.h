/**
 * File: cpcroms.h
 * Description: The CPC's ROMs, copied from the SD card into a reserved
 * flash area (CPCROMS_FLASH in memmap_rp.ld). Amstrad's ROMs are not part
 * of this firmware.
 * License: GPL v3
 *
 * The files go into CPCROMS_FOLDER:
 *   cpc6128.rom (32 KB: the OS, then BASIC 1.1)  one of these two, or both
 *   cpc664.rom (the same for the 664)
 *   amsdos.rom (16 KB, the disc ROM)             optional
 * At every start they are compared with the copy in flash and written only
 * if they differ. Once in flash the CPC runs without them on the card.
 */

#ifndef CPCROMS_H
#define CPCROMS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cpcmachine.h"

#define CPC_FOLDER "/cpc"
#define CPCROMS_FOLDER CPC_FOLDER "/roms"

#ifdef __cplusplus
extern "C" {
#endif

// Core 0, before the core starts: bring the ROMs from the SD card to flash
// if they differ. scratch (at least 80 KB) is RAM nobody else uses
// meanwhile. True if usable ROMs are in flash afterwards.
bool cpcroms_load(uint8_t *scratch, size_t scratchSize);

// After cpcroms_load: what to map for a 6128 or a 664. False if its ROM is
// not there.
bool cpcroms_get(bool is6128, CpcMachineRoms *roms);

// Core 0, core 1 stopped in RAM: bring an expansion ROM from the file name in
// CPC_FOLDER to flash if it is not there yet; of a set, whose files end in
// _1.rom, _2.rom and so on, all. scratch (64 KB, CPCMACHINE_PLUG_ROMS ROMs)
// is overwritten unless *scratchUsed stays false. Where they are goes to
// roms and how many to count. NULL or why not (at most 40 characters).
const char *cpcroms_plug(const char *name, uint8_t *scratch, bool *scratchUsed,
                         const uint8_t *roms[CPCMACHINE_PLUG_ROMS], int *count);

// What cpcroms_load found, for the setup menu: "6128, 664, AMSDOS", or why there
// are no ROMs (at most 28 characters).
const char *cpcroms_status(void);

#ifdef __cplusplus
}
#endif

#endif  // CPCROMS_H
