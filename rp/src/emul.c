/**
 * File: emul.c
 * Author: Diego Parrilla Santamaría
 * Date: February 2025, February 2026
 * Copyright: 2025-2026 - GOODDATA LABS
 * Description: Template code for the core emulation
 */

#include "emul.h"

#include <stdint.h>
#include <stdio.h>

// inclusw in the C file to avoid multiple definitions
#include "aconfig.h"
#include "blink.h"
#include "chandler.h"
#include "commemul.h"
#include "cpcdisk.h"
#include "cpchost.h"
#include "cpcinput.h"
#include "cpcmenu.h"
#include "cpcmachine.h"
#include "cpcroms.h"
#include "constants.h"
#include "debug.h"
#include "devdownload.h"  // Debug-only test download, driven over SWD
#include "devhooks.h"     // Debug-only SWD mailbox; include in this file only
#include "display.h"
#include "ff.h"
#include "fwupdate.h"
#include "gconfig.h"
#include "hardware/clocks.h"
#include "memfunc.h"
#include "network.h"
#include "pico/stdlib.h"
#include "reset.h"
#include "romemul.h"
#include "sdcard.h"
#include "select.h"
#include "target_firmware.h"  // Include the target firmware binary
#include "term.h"
#include "wififile.h"

#define SLEEP_LOOP_MS 100

// How long a sentinel command the ST must act on before this side moves on
// is held. The ST reads the sentinel once per pass of its menu loop (measured
// on an ST: within 42 ms); the hold is well over that.
#define SENTINEL_HOLD_MS 500

enum {
  APP_MODE_SETUP = 255  // Setup
};

// Command handlers
static void cmdMenu(const char *arg);
static void cmdClear(const char *arg);
static void cmdExit(const char *arg);
static void cmdFirmware(const char *arg);
static void cmdHelp(const char *arg);
static void cmdSettings(const char *arg);
static void cmdPrint(const char *arg);
static void cmdSave(const char *arg);
static void cmdErase(const char *arg);
static void cmdGet(const char *arg);
static void cmdPutInt(const char *arg);
static void cmdPutBool(const char *arg);
static void cmdPutString(const char *arg);
static void cmdCpc(const char *arg);
static void emul_factoryReset(void);
static void emul_restart(void);

// Command table
static const Command commands[] = {
    {"m", cmdMenu},
    {"h", cmdHelp},
    {"e", cmdExit},
    {"f", cmdFirmware},
    {"c", cmdCpc},
    {"?", cmdHelp},
    {"s", cmdSettings},
    {"settings", cmdSettings},
    {"print", cmdPrint},
    {"save", cmdSave},
    {"erase", cmdErase},
    {"get", cmdGet},
    {"put_int", cmdPutInt},
    {"put_bool", cmdPutBool},
    {"put_str", cmdPutString},
};

// Number of commands in the table
static const size_t numCommands = sizeof(commands) / sizeof(commands[0]);

// Keep active loop or exit
static bool keepActive = true;
static bool menuScreenActive = false;
static absolute_time_t menuRefreshTime;

// Wi-Fi, for firmware updates only: on while the setup menu is in use, off
// from [F]irmware on, so that it never competes with the CPC.
#define WIFI_POLL_MS 10
#define WIFI_STATUS_S 2
#define WIFI_RETRY_MS 30000
static bool wifiOn = false;
static absolute_time_t wifiRetryAt;
static const char *wifiFileError = NULL;

#if defined(_DEBUG) && (_DEBUG != 0)
// Heap held on request by `swd.py app heap_hold`, to test running out of it.
typedef struct DevhooksHeldBlock {
  struct DevhooksHeldBlock *next;
} DevhooksHeldBlock;
static DevhooksHeldBlock *devhooksHeldHeap = NULL;

// App commands sent over SWD by tools/dev/swd.py (see emul.h).
static uint32_t emul_devhooksApp(uint16_t commandId, const uint16_t *payload,
                                 uint16_t payloadSize) {
  switch (commandId) {
    case DEVHOOKS_APP_HEAP_HOLD: {
      uint32_t kb = (payloadSize >= 2u) ? payload[0] : 0u;
      if (kb == 0u) {
        while (devhooksHeldHeap != NULL) {
          DevhooksHeldBlock *next = devhooksHeldHeap->next;
          free(devhooksHeldHeap);
          devhooksHeldHeap = next;
        }
        DPRINTF("devhooks: heap hold released\n");
        return 1;
      }
      DevhooksHeldBlock *block = malloc(sizeof(DevhooksHeldBlock) + kb * 1024u);
      if (block != NULL) {
        block->next = devhooksHeldHeap;
        devhooksHeldHeap = block;
      }
      DPRINTF("devhooks: holding %lu KB more heap: %s\n", (unsigned long)kb,
              (block != NULL) ? "ok" : "refused");
      return (block != NULL) ? 1u : 0u;
    }
    case DEVHOOKS_APP_DOWNLOAD:
      return devdownload_start();
    default:
      return 0;
  }
}
#endif

// Keep answering the ST for ms milliseconds, so a command in flight is not
// left without its answer while a sentinel command waits to be seen.
static void emul_serviceFor(uint32_t ms) {
  absolute_time_t until = make_timeout_time_ms(ms);
  while (absolute_time_diff_us(get_absolute_time(), until) > 0) {
    chandler_loop();
    cpcdisk_poll();
  }
}

#define DISK_LED_ACTIVE_MS 100  // flicker this long after an access
#define DISK_LED_TOGGLE_MS 50

// The LED is on while the app runs and flickers while the CPC uses its disc.
static void emul_diskLedPoll(void) {
  static uint32_t seen;
  static absolute_time_t activeUntil;
  static absolute_time_t toggleAt;
  static bool dark;
  uint32_t accesses = cpcdisk_accesses();
  absolute_time_t now = get_absolute_time();
  if (accesses != seen) {
    seen = accesses;
    activeUntil = delayed_by_ms(now, DISK_LED_ACTIVE_MS);
  }
  bool active = absolute_time_diff_us(now, activeUntil) > 0;
  if (!active && !dark) return;
  if (active && absolute_time_diff_us(now, toggleAt) > 0) return;
  dark = active && !dark;
  if (dark) {
    blink_off();
  } else {
    blink_on();
  }
  toggleAt = delayed_by_ms(now, DISK_LED_TOGGLE_MS);
}

static void emul_networkStart(void) {
  SettingsConfigEntry *ssid =
      settings_find_entry(gconfig_getContext(), PARAM_WIFI_SSID);
  if (ssid == NULL || ssid->value[0] == '\0') return;
  if (network_wifiInit(WIFI_MODE_STA) != 0) return;
  (void)network_wifiStaConnectStart();
  wifiRetryAt = make_timeout_time_ms(WIFI_RETRY_MS);
  wifiOn = true;
}

#define MENU_REFRESH_TIME_MS 1000

static void showTitle() {
  // The running clock and voltage, so it is obvious which build is on the
  // device.
  char title[TERM_SCREEN_SIZE_X + 8];
  snprintf(title, sizeof(title), "\x1B" "E" "Amstrad CPC - %s - %lu MHz %s\n",
           RELEASE_VERSION, (unsigned long)(clock_get_hz(clk_sys) / 1000000),
           VOLTAGE_VALUES[RP2040_VOLTAGE]);
  term_printString(title);
}

// What the ST told this RP at its boot: its hello, then its machine (the _MCH
// cookie, shared variable 0) and its TOS (shared variable 1).
static void atariLine(char *line, size_t size) {
  if (!chandler_stPresent()) {
    snprintf(line, size, "Atari     : no hello yet (reset the ST)");
    return;
  }
  uint32_t machine = 0;
  uint32_t versions = 0;
  GET_SHARED_VAR(CHANDLER_HARDWARE_TYPE, &machine,
                 (uint32_t)&__rom_in_ram_start__,
                 CHANDLER_SHARED_VARIABLES_OFFSET);
  GET_SHARED_VAR(CHANDLER_SVERSION, &versions, (uint32_t)&__rom_in_ram_start__,
                 CHANDLER_SHARED_VARIABLES_OFFSET);
  const char *name = NULL;
  switch (machine) {
    case 0x00000000:
      name = "ST";
      break;
    case 0x00010000:
      name = "STE";
      break;
    case 0x00010001:
      name = "ST Book";
      break;
    case 0x00010010:
      name = "Mega STE";
      break;
    case 0x00020000:
      name = "TT";
      break;
    case 0x00030000:
      name = "Falcon";
      break;
    default:
      break;
  }
  uint32_t tos = versions >> 16;
  if (name != NULL) {
    snprintf(line, size, "Atari     : %s, TOS %lx.%02lx", name,
             (unsigned long)(tos >> 8), (unsigned long)(tos & 0xFF));
  } else {
    snprintf(line, size, "Atari     : _MCH %08lx, TOS %lx.%02lx",
             (unsigned long)machine, (unsigned long)(tos >> 8),
             (unsigned long)(tos & 0xFF));
  }
}
static char atariLineShown[TERM_SCREEN_SIZE_X] = {0};

static void menu(void) {
  menuScreenActive = true;
  showTitle();
  // As many rows as the template's menu: the page has 24, and a menu that
  // scrolls moves the SSID, SELECT and SD card lines away from the rows
  // term_refreshMenuLiveInfo rewrites. A line of all 40 columns takes two
  // rows (the cursor wraps, then the newline).
  if (wifiFileError != NULL) term_printString(wifiFileError);
  term_printString("\n");
  term_printString("[S]ettings | [F]irmware | [C]PC status\n");
  term_printString("[E]xit desktop\n");
  atariLine(atariLineShown, sizeof(atariLineShown));
  term_printString(atariLineShown);
  term_printString("\n");
  char romLine[TERM_SCREEN_SIZE_X + 2];
  snprintf(romLine, sizeof(romLine), "CPC ROMs: %s\n", cpcroms_status());
  term_printString(romLine);

  // Display network information
  term_printNetworkInfo();

  term_printString("\n");
  term_printString("Select an option: ");
  term_markMenuPromptCursor();
  menuRefreshTime = make_timeout_time_ms(MENU_REFRESH_TIME_MS);
}

// Command handlers
void cmdMenu(const char *arg) { menu(); }

// The CPC speed test: raw speed of the emulator core on core 1, and its
// text screen, to show that it booted. Enter 'c' again to refresh, 'm' for
// the menu.
void cmdCpc(const char *arg) {
  (void)arg;
  menuScreenActive = false;
  CpcHostStats st;
  cpchost_getStats(&st);
  char line[TERM_SCREEN_SIZE_X + 8];
  showTitle();
  if (!st.running) {
    snprintf(line, sizeof(line), "CPC core not running: %s\n",
             cpcroms_status());
    term_printString(line);
    return;
  }
  // fps x10 over the last window of CPCHOST_WINDOW_FRAMES frames.
  uint32_t fps10 = st.lastWindowUs
                       ? (uint32_t)(CPCHOST_WINDOW_FRAMES * 10000000ULL /
                                    st.lastWindowUs)
                       : 0;
  snprintf(line, sizeof(line), "CPC %s, OS in %s, F%lu, MODE %u\n",
           cpcmachine_is6128() ? "6128" : "664", st.osInRam ? "RAM" : "flash",
           (unsigned long)st.frames, st.mode);
  term_printString(line);
  snprintf(line, sizeof(line), "PC %04X SP %04X AF %04X HL %04X IM%u\n",
           st.regs.pc, st.regs.sp, st.regs.af, st.regs.hl, st.regs.im);
  term_printString(line);
  // Core 1's load: emulating time per frame against the 19,968 us a CPC
  // frame may take, on average over the window and for the longest frame.
  uint32_t busyPerFrame = st.busyWindowUs / CPCHOST_WINDOW_FRAMES;
  snprintf(line, sizeof(line), "fps %lu.%lu  load %lu%%  worst %lu%%\n",
           (unsigned long)(fps10 / 10), (unsigned long)(fps10 % 10),
           (unsigned long)(busyPerFrame * 100 / CPCHOST_FRAME_US),
           (unsigned long)(st.worstFrameUs * 100 / CPCHOST_FRAME_US));
  term_printString(line);
  snprintf(line, sizeof(line), "busy %lu us/frame (worst %lu)\n",
           (unsigned long)busyPerFrame, (unsigned long)st.worstFrameUs);
  term_printString(line);
  snprintf(line, sizeof(line), "CRTC %lu us/frame, rest %lu\n",
           (unsigned long)(st.crtcWindowUs / CPCHOST_WINDOW_FRAMES),
           (unsigned long)((st.busyWindowUs - st.crtcWindowUs) /
                           CPCHOST_WINDOW_FRAMES));
  term_printString(line);
  // The upper part of the CPC's MODE 1 text screen.
  for (int row = 0; row < 12; row++) {
    char text[41];
    cpcmachine_getTextRow(row, text);
    text[39] = '\0';  // keep the terminal from wrapping
    snprintf(line, sizeof(line), "%s\n", text);
    term_printString(line);
  }
  term_printString("[C] refresh  [M] menu\n");
}

void cmdHelp(const char *arg) {
  menuScreenActive = false;
  // term_printString("\x1B" "E" "Available commands:\n");
  term_printString("Available commands:\n");
  term_printString(" General:\n");
  term_printString("  clear   - Clear the terminal screen\n");
  term_printString("  exit    - Exit the terminal\n");
  term_printString("  f       - Launch user firmware on the Atari ST\n");
  term_printString("  help    - Show available commands\n");
}

void cmdClear(const char *arg) {
  menuScreenActive = false;
  term_clearScreen();
}

void cmdExit(const char *arg) {
  menuScreenActive = false;
  term_printString("Exiting terminal...\n");
  // Send continue to desktop command
  SEND_COMMAND_TO_DISPLAY(DISPLAY_COMMAND_CONTINUE);
}

void cmdFirmware(const char *arg) {
  if (!chandler_stPresent()) {
    // The user firmware relies on what the ST publishes at boot (the machine
    // type, for a Mega STE's cache), and this RP has not heard it yet.
    term_printString("\nReset the Atari ST first.\n");
    return;
  }
  menuScreenActive = false;
  if (wifiOn) {
    wifiOn = false;
    network_wifiLeave();
  }
  term_printString("Launching user firmware on the Atari ST...\n");
  // Write CMD_START into the cartridge sentinel slot. The m68k's
  // check_commands macro polls the slot every vsync; on CMD_START it
  // beq's into rom_function, which jmp's to USERFW (target/atarist/src/
  // userfw.s). The default userfw demo prints
  // "Example firmware load..." via Cconws and returns.
  SEND_COMMAND_TO_DISPLAY(DISPLAY_COMMAND_START);
}

void cmdSettings(const char *arg) {
  menuScreenActive = false;
  term_cmdSettings(arg);
}

void cmdPrint(const char *arg) {
  menuScreenActive = false;
  term_cmdPrint(arg);
}

// SELECT held 10 s: erase the global settings and restart. Core 1 must not
// run from flash while the settings sector is erased.
static void emul_factoryReset(void) {
  cpchost_stop();
  reset_deviceAndEraseFlash();
}

// SELECT: what the CPC has written to its disc goes to the card first.
static void emul_restart(void) {
  cpchost_stop();
  reset_device();
}

void cmdSave(const char *arg) {
  menuScreenActive = false;
  cpchost_stop();  // flash write: core 1 must not run from flash
  term_cmdSave(arg);
}

void cmdErase(const char *arg) {
  menuScreenActive = false;
  cpchost_stop();  // flash write: core 1 must not run from flash
  term_cmdErase(arg);
}

void cmdGet(const char *arg) {
  menuScreenActive = false;
  term_cmdGet(arg);
}

void cmdPutInt(const char *arg) {
  menuScreenActive = false;
  term_cmdPutInt(arg);
}

void cmdPutBool(const char *arg) {
  menuScreenActive = false;
  term_cmdPutBool(arg);
}

void cmdPutString(const char *arg) {
  menuScreenActive = false;
  term_cmdPutString(arg);
}

// This section contains the functions that are called from the main loop

static void redrawMenu(void) {
  char *input = term_getInputBuffer();
  if (!menuScreenActive || (input != NULL && input[0] != '\0')) return;
  menu();
  display_refresh();
}

// Serve the Wi-Fi, connect again when it is gone, and show in the menu how it
// goes.
static void emul_networkPoll(void) {
  static absolute_time_t nextPoll;
  static absolute_time_t nextStatus;
  static wifi_sta_conn_status_t shown = DISCONNECTED;
  if (!wifiOn) return;
  if (absolute_time_diff_us(nextPoll, get_absolute_time()) < 0) return;
  network_safePoll();
  nextPoll = make_timeout_time_ms(WIFI_POLL_MS);

  wifi_sta_conn_status_t status =
      network_wifiConnStatus(&nextStatus, WIFI_STATUS_S);
  if (status != shown) {
    shown = status;
    wifiRetryAt = make_timeout_time_ms(WIFI_RETRY_MS);
    if (status == CONNECTED_WIFI_IP) fwupdate_listen();
    redrawMenu();
  }
  if (status != CONNECTED_WIFI_IP && menuScreenActive &&
      absolute_time_diff_us(wifiRetryAt, get_absolute_time()) >= 0) {
    (void)network_wifiStaConnectStart();
    wifiRetryAt = make_timeout_time_ms(WIFI_RETRY_MS);
  }
}

#define UPDATE_MESSAGE_MS 1000

// Show the message, and let the network send the PC its last answer.
static void showUpdateMessage(const char *message) {
  term_printString(message);
  display_refresh();
  absolute_time_t until = make_timeout_time_ms(UPDATE_MESSAGE_MS);
  while (absolute_time_diff_us(get_absolute_time(), until) > 0) {
    chandler_loop();
    network_safePoll();
  }
}

// A new firmware from the PC (tools/upload.py).
static void emul_updatePoll(void) {
  static bool updating = false;
  char line[TERM_SCREEN_SIZE_X + 2];
  switch (fwupdate_poll(menuScreenActive || updating)) {
    case FWUPDATE_STARTED:
      updating = true;
      menuScreenActive = false;
      cpchost_stop();  // it writes flash: core 1 must not run from flash
      showTitle();
      term_printString("\nReceiving a new firmware...\n");
      display_refresh();
      break;
    case FWUPDATE_READY:
      showUpdateMessage("Installing it. Do not switch off.\n");
      fwupdate_install();
      break;
    case FWUPDATE_FAILED:
      snprintf(line, sizeof(line), "Failed: %s\n", fwupdate_error());
      showUpdateMessage(line);
      showUpdateMessage("Nothing was changed. Restarting.\n");
      fwupdate_restart();
      break;
    default:
      break;
  }
}

static bool getKeepActive() { return keepActive; }

static void preinit() {
  // Initialize the terminal
  term_init();

  // Clear the screen
  term_clearScreen();

  // Show the title
  showTitle();
  term_printString("\n\n");
  term_printString("Configuring network... please wait...\n");

  display_refresh();
}

void failure(const char *message) {
  // Initialize the terminal
  term_init();

  // Clear the screen
  term_clearScreen();

  // Show the title
  showTitle();
  term_printString("\n\n");
  term_printString(message);

  display_refresh();
}

static void init(void) {
  // Set the command table
  term_setCommands(commands, numCommands);

  // Clear the screen
  term_clearScreen();

  // Display the menu
  menu();

  // Example 1: Move the cursor up one line.
  // VT52 sequence: ESC A (moves cursor up)
  // The escape sequence "\x1BA" will move the cursor up one line.
  // term_printString("\x1B" "A");
  // After moving up, print text that overwrites part of the previous line.
  // term_printString("Line 2 (modified by ESC A)\n");

  // Example 2: Move the cursor right one character.
  // VT52 sequence: ESC C (moves cursor right)
  // term_printString("\x1B" "C");
  // term_printString(" <-- Moved right with ESC C\n");

  // Example 3: Direct cursor addressing.
  // VT52 direct addressing uses ESC Y <row> <col>, where:
  //   row_char = row + 0x20, col_char = col + 0x20.
  // For instance, to move the cursor to row 0, column 10:
  //   row: 0 -> 0x20 (' ')
  //   col: 10 -> 0x20 + 10 = 0x2A ('*')
  // term_printString("\x1B" "Y" "\x20" "\x2A");
  // term_printString("Text at row 0, column 10 via ESC Y\n");

  // term_printString("\x1B" "Y" "\x2A" "\x20");

  display_refresh();
}

void emul_start() {
  // The anatomy of an app or microfirmware is as follows:
  // - The driver code running in the remote device (the computer)
  // - the driver code running in the host device (the rp2040/rp2350)
  //
  // The driver code running in the remote device is responsible for:
  // 1. Perform the emulation of the device (ex: a ROM cartridge)
  // 2. Handle the communication with the host device
  // 3. Handle the configuration of the driver (ex: the ROM file to load)
  // 4. Handle the communication with the user (ex: the terminal)
  //
  // The driver code running in the host device is responsible for:
  // 1. Handle the communication with the remote device
  // 2. Handle the configuration of the driver (ex: the ROM file to load)
  // 3. Handle the communication with the user (ex: the terminal)
  //
  // Hence, we effectively have two drivers running in two different devices
  // with different architectures and capabilities.
  //
  // Please read the documentation to learn to use the communication protocol
  // between the two devices in the tprotocol.h file.
  //

  // 1. Check if the host device must be initialized to perform the emulation
  //    of the device, or start in setup/configuration mode
  SettingsConfigEntry *appMode =
      settings_find_entry(aconfig_getContext(), ACONFIG_PARAM_MODE);
  int appModeValue = APP_MODE_SETUP;  // Setup menu
  if (appMode == NULL) {
    DPRINTF(
        "APP_MODE_SETUP not found in the configuration. Using default value\n");
  } else {
    appModeValue = atoi(appMode->value);
    DPRINTF("Start emulation in mode: %i\n", appModeValue);
  }

  // 2. Initialiaze the normal operation of the app, unless the configuration
  // option says to start the config app Or a SELECT button is (or was) pressed
  // to start the configuration section of the app

  // In this example, the flow will always start the configuration app first
  // The ROM Emulator app for example will check here if the start directly
  // in emulation mode is needed or not

  // 3. If we are here, it means the app is not in emulation mode, but in
  // setup/configuration mode

  // As a rule of thumb, the remote device (the computer) driver code must
  // be copied to the RAM of the host device where the emulation will take
  // place.
  // The code is stored as an array in the target_firmware.h file
  //
  // Copy the terminal firmware to RAM
  COPY_FIRMWARE_TO_RAM((uint16_t *)target_firmware, target_firmware_length);
#if defined(_DEBUG) && (_DEBUG != 0)
  // The ST must see exactly the generated image.
  if (memcmp((const void *)&__rom_in_ram_start__, target_firmware,
             (size_t)target_firmware_length * sizeof(uint16_t)) != 0) {
    DPRINTF("ERROR: cartridge image in RAM does not match target_firmware\n");
  } else {
    DPRINTF("Cartridge image in RAM verified (%u words)\n",
            (unsigned)target_firmware_length);
  }
  // Nothing from a previous run may survive past the end of the image.
  {
    const uint8_t *window = (const uint8_t *)&__rom_in_ram_start__;
    size_t used = (size_t)target_firmware_length * sizeof(uint16_t);
    size_t leftovers = 0;
    for (size_t i = used; i < ROM_SIZE_BYTES * ROM_BANKS; i++) {
      if (window[i] != 0) leftovers++;
    }
    DPRINTF("Cartridge window after the image: %u non-zero bytes\n",
            (unsigned)leftovers);
  }
#endif

  // A new boot number, before the ST can read the window: a viewer left
  // running on the ST sees it change and resets the ST into the menu.
  cpcinput_publishBootId();

  // Initialize the cartridge ROM4 read engine. ROM4 reads are served entirely
  // by chained DMAs feeding the PIO TX FIFO — no CPU/IRQ involvement.
  // Without this engine the cartridge image is unreadable from the m68k,
  // so a failure here is fatal: panic instead of stumbling on with a half-
  // configured PIO/DMA setup.
  if (init_romemul(false) < 0) {
    panic("init_romemul failed: PIO/DMA claim or program load returned <0");
  }

  // Bring up the ROM3 command capture (PIO + DMA ring on GPIO 26) and the
  // command handler that polls the ring, parses the protocol, and dispatches
  // each command to the registered callbacks. commemul is similarly load-
  // bearing — without it the m68k can issue commands but the RP never sees
  // them, so any non-OK return is fatal.
  if (commemul_init() < 0) {
    panic("commemul_init failed: PIO/DMA claim or program load returned <0");
  }
  chandler_init();
  chandler_addCB(term_command_cb);
  cpcinput_init();

  // After this point, the remote computer can execute the code

  // 4. During the setup/configuration mode, the driver code must interact
  // with the user to configure the device. To simplify the process, the
  // terminal emulator is used to interact with the user.
  // The terminal emulator is a simple text-based interface that allows the
  // user to configure the device using text commands.
  // If you want to use a custom app in the remote computer, you can do it.
  // But it's easier to debug and code in the rp2040

  // Initialize the display
  display_setupU8g2();

  // Configure the SELECT button before anything slow (the SD card, the
  // network), so a press is seen from here on; its edge interrupt catches one
  // made while a wait cannot poll. A short press restarts the RP. A press held
  // for SELECT_LONG_RESET is a factory reset: the global and the app settings
  // are erased and the RP restarts, which creates them with their defaults.
  select_configure();
  select_setResetCallback(emul_restart);
  select_setLongResetCallback(emul_factoryReset);

  // 5. Init the sd card
  // Most of the apps or microfirmwares will need to read and write files
  // to the SD card. The SD card is used to store the ROM, floppies, even
  // full hard disk files, configuration files, and other data.
  // The SD card is initialized here. If the SD card is not present, the
  // app continues and reports SD status in the terminal menu.
  // Each app or microfirmware must have a folder in the SD card where the
  // files are stored. The folder name is defined in the configuration.
  // If there is no folder in the micro SD card, the app will create it.

  // Static, not on the stack: FatFs keeps a pointer to it while the card is
  // mounted, and it would take a quarter of core 0's stack.
  static FATFS fsys;
  SettingsConfigEntry *folder =
      settings_find_entry(aconfig_getContext(), ACONFIG_PARAM_FOLDER);
  char *folderName = CPC_FOLDER;
  if (folder == NULL) {
    DPRINTF("FOLDER not found in the configuration. Using default value\n");
  } else {
    DPRINTF("FOLDER: %s\n", folder->value);
    folderName = folder->value;
  }
  int sdcardErr = sdcard_initFilesystem(&fsys, folderName);
  if (sdcardErr != SDCARD_INIT_OK) {
    DPRINTF("SD card unavailable (error %i). Continuing without SD.\n",
            sdcardErr);
  } else {
    DPRINTF("SD card found & initialized\n");
    // The discs and ROMs live here whatever FOLDER says, so a new card gets
    // both folders on the first start.
    sdcard_ensureFolder(CPC_FOLDER);
    sdcard_ensureFolder(CPCROMS_FOLDER);
  }

  // Initialize the display again (in case the terminal emulator changed it)
  display_setupU8g2();

  // Pre-init the stuff
  // In this example it only prints the please wait message, but can be used as
  // a place to put other code that needs to be run before the network is
  // initialized
  preinit();

  // 6. Init the network, if needed
  // It's always a good idea to wait for the network to be ready
  // The network's name and password come from the SD card (wififile.h) and
  // stay in the global settings. Connecting goes on in the main loop.
  wifiFileError = wififile_load();
  emul_networkStart();

  // Start the CPC core on core 1, if the SD card or the flash has its
  // ROMs. Before the menu, which shows what the ROM loader found (and
  // cpcroms_status why it did not start).
  SettingsConfigEntry *model =
      settings_find_entry(aconfig_getContext(), ACONFIG_PARAM_MODEL);
  (void)cpchost_start(model == NULL || atoi(model->value) != 664);

  // 7. Now complete the terminal emulator initialization
  // The terminal emulator is used to interact with the user to configure the
  // device.
  init();

  // Blink on
#ifdef BLINK_H
  blink_on();
#endif

  // 8. Start the main loop
  // The main loop is the core of the app. It is responsible for running the
  // app, handling the user input, and performing the tasks of the app.
  // The main loop runs until the user decides to exit.
  // For testing purposes, this app only shows commands to manage the settings
  // Debug builds only: serve the SWD mailbox of tools/dev/swd.py
  devhooks_setAppHandler(emul_devhooksApp);

  DPRINTF("Start the app loop here\n");
  if (fwupdate_consumeRestarted()) {
    // After an update the ST still shows the old firmware's menu: reset it.
    SEND_COMMAND_TO_DISPLAY(DISPLAY_COMMAND_RESET);
    emul_serviceFor(SENTINEL_HOLD_MS);
    SEND_COMMAND_TO_DISPLAY(DISPLAY_COMMAND_NOP);
  }
  while (getKeepActive()) {
    devhooks_poll();
    devdownload_poll();
    select_poll();
    // Drain the ROM3 command ring and dispatch to the registered callbacks on
    // every pass: the ST spins on its answer, so the loop never waits.
    chandler_loop();
    // The CPC's disc drive (core 1 waits for its tracks) and file menu.
    cpcdisk_poll();
    emul_diskLedPoll();
    cpcinput_poll();
    cpcmenu_poll();
    if (chandler_consumeStBoot()) {
      // A new ST session: nothing typed before the reset carries over, and
      // the ST gets a freshly drawn menu.
      term_clearInputBuffer();
      if (menuScreenActive) {
        menu();
        display_refresh();
      }
    }
    if (chandler_consumeSharedVarSet() && menuScreenActive) {
      // The ST publishes its machine and TOS just after its hello.
      char line[TERM_SCREEN_SIZE_X];
      atariLine(line, sizeof(line));
      if (strcmp(line, atariLineShown) != 0) {
        menu();
        display_refresh();
      }
    }
    emul_networkPoll();
    emul_updatePoll();

    // Run the terminal foreground (consume the published command, render
    // output, etc.).
    term_loop();

    if (menuScreenActive) {
      char *input = term_getInputBuffer();
      bool hasPendingInput = (input != NULL) && (input[0] != '\0');
      if (!hasPendingInput &&
          (absolute_time_diff_us(get_absolute_time(), menuRefreshTime) <= 0)) {
        term_refreshMenuLiveInfo();
        menuRefreshTime = make_timeout_time_ms(MENU_REFRESH_TIME_MS);
      }
    }
  }

  // 9. Send RESET computer command
  // Ok, so we are done with the setup but we want to reset the computer to
  // reboot in the same microfirmware app

  emul_serviceFor(SLEEP_LOOP_MS);
  // We must reset the computer. Hold the command long enough for the ST's
  // menu loop to see it, and keep answering: a keystroke in flight would
  // otherwise keep the ST in its send, retrying, until the hold was over.
  SEND_COMMAND_TO_DISPLAY(DISPLAY_COMMAND_RESET);
  emul_serviceFor(SENTINEL_HOLD_MS);
  reset_device();
}
