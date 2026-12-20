/**
 * File: cpcwindow.h
 * Description: The emulator's part of the cartridge window, which the ST
 * reads at $FA0000 + offset. Mirrored in target/atarist/src/userfw.s.
 * License: GPL v3
 *
 *   SCREEN   39680 B  the CPC picture (248 lines) as an ST screen
 *   FRAME        2 B  number of the last finished frame (counts up, wraps)
 *   REZ          2 B  that frame's ST resolution: low byte 0 low, 1 medium;
 *                     high byte: medium from this line on, 0: no change.
 *                     CPCWINDOW_REZ_CHANGING: lines are changing it
 *   PALETTE     32 B  the 16 ST palette words for that frame
 *   STAMPS     496 B  per line: number of the frame that last changed it
 *   YM          16 B  YM2149 registers 0..13 and a count (cpcsound.h)
 *   QUIT         2 B  counts the requests to leave the viewer
 *   BOOT_ID      2 B  a number the RP picks at each boot, never 0
 *
 * The ST never writes back. See cpcscreen.h for the screen protocol. The
 * viewer notes QUIT and BOOT_ID at its start: when QUIT changes it returns
 * to the desktop, when BOOT_ID changes (the RP restarted, SELECT) it resets
 * the ST into the setup menu.
 */

#ifndef CPCWINDOW_H
#define CPCWINDOW_H

#include <stdint.h>

#ifdef CPC_HOST_TEST
// The PC test (tools/host) keeps the window in an array of its own.
#define CHANDLER_APP_FREE_OFFSET 0x2300
#define CHANDLER_FRAMEBUFFER_OFFSET 0xE0C0
extern uint8_t cpctest_window[];
#define CPCWINDOW_BASE cpctest_window
#else
#include "chandler.h"
#include "constants.h"
#define CPCWINDOW_BASE ((uint8_t *)&__rom_in_ram_start__)
#endif

#define CPCWINDOW_LINES 248
#define CPCWINDOW_LINE_BYTES 160
#define CPCWINDOW_SCREEN_SIZE (CPCWINDOW_LINES * CPCWINDOW_LINE_BYTES)

#define CPCWINDOW_SCREEN_OFFSET CHANDLER_APP_FREE_OFFSET
#define CPCWINDOW_FRAME_OFFSET (CPCWINDOW_SCREEN_OFFSET + CPCWINDOW_SCREEN_SIZE)
#define CPCWINDOW_REZ_OFFSET (CPCWINDOW_FRAME_OFFSET + 2)
#define CPCWINDOW_REZ_CHANGING 0xFFFF
#define CPCWINDOW_PALETTE_OFFSET (CPCWINDOW_REZ_OFFSET + 2)
#define CPCWINDOW_STAMPS_OFFSET (CPCWINDOW_PALETTE_OFFSET + 32)
#define CPCWINDOW_YM_OFFSET (CPCWINDOW_STAMPS_OFFSET + 2 * CPCWINDOW_LINES)
#define CPCWINDOW_QUIT_OFFSET (CPCWINDOW_YM_OFFSET + 16)
#define CPCWINDOW_BOOT_ID_OFFSET (CPCWINDOW_QUIT_OFFSET + 2)
#define CPCWINDOW_END_OFFSET (CPCWINDOW_BOOT_ID_OFFSET + 2)

// The ROM4 engine serves each 16-bit halfword of ROM_IN_RAM as one m68k
// word, so a native uint16_t store is the word the ST reads.
#define CPCWINDOW_WORDS(offset) \
  ((volatile uint16_t *)(CPCWINDOW_BASE + (offset)))

#endif  // CPCWINDOW_H
