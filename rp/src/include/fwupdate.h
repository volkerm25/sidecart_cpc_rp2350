/**
 * File: fwupdate.h
 * Description: A new firmware over Wi-Fi, from tools/upload.py on a PC
 * (there is no Booster on the Pico 2 W).
 * License: GPL v3
 *
 * The PC connects to FWUPDATE_PORT and sends a 28-byte header: the magic
 * "CPCU", a command byte with three zero bytes, the image's size (32 bits,
 * little endian) and its MD5 (16 bytes). Every answer is a line of text.
 *
 *   'I'  the version and the build ID of the running firmware
 *   'U'  "READY", then the PC sends the image, then "OK"; or "ERR reason"
 *
 * The image goes to the upper half of the flash. Once its MD5 and its type
 * are right, it is copied over the running firmware. The first sector, which
 * makes the flash bootable, is erased first and written last: if the power
 * fails in between, the RP2350 starts in BOOTSEL mode and takes a UF2 over
 * USB. Nobody is asked who they are, so uploads are only taken while the
 * setup menu is shown.
 */

#ifndef FWUPDATE_H
#define FWUPDATE_H

#include <stdbool.h>

#define FWUPDATE_PORT 6128

typedef enum {
  FWUPDATE_NONE = 0,
  FWUPDATE_STARTED,  // an upload begins: core 1 must stop before the next poll
  FWUPDATE_FAILED,   // see fwupdate_error()
  FWUPDATE_READY     // the image is complete: call fwupdate_install()
} FwUpdateEvent;

// Listen for uploads, once the network is up. Later calls do nothing.
void fwupdate_listen(void);

// From the main loop, after the network's poll. Writes flash.
FwUpdateEvent fwupdate_poll(bool allowed);

const char *fwupdate_error(void);

// Copy the received image over the running firmware and restart.
void __attribute__((noreturn)) fwupdate_install(void);

// Restart the RP, and have the next start reset the ST (fwupdate_install does
// it too).
void __attribute__((noreturn)) fwupdate_restart(void);

// True once after such a restart.
bool fwupdate_consumeRestarted(void);

#endif  // FWUPDATE_H
