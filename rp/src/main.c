/**
 * File: main.c
 * Author: Diego Parrilla Santamaría
 * Date: February 2025, February 2026
 * Copyright: 2023-2026 - GOODDATA LABS SL
 * Description: Main file for an app.
 */

#include "aconfig.h"
#include "constants.h"
#include "debug.h"
#include "emul.h"
#include "gconfig.h"
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "pico/stdlib.h"

// This is the main.c file for the app or microfirmware. It is the entry point
// for the application. It is the first file that is executed when the
// application is started. It is responsible for setting up the hardware and
// software environment for the application to run. It is also responsible for
// initializing the global configuration and application settings, which it
// creates with their defaults when they are missing.
// A good practice is to keep the main.c file as simple as possible. It should
// not be necessary to modify this file when adding new features to the
// application. Instead, new features should be implemented in separate files
// and functions.
//
// The last line of the main function calls the emul_start function, which is
// the entry point for the application. This function is responsible for
// starting the application and running the main loop. This the function that
// should be modified when adding new features to the application.

int main() {
  // Set the voltage first, then the clock: a higher clock may need the higher
  // voltage, so it must be in place (and settled) before the PLL is raised.
  // Be cautious with this. It's possible to make the hardware unstable.
  vreg_set_voltage(RP2040_VOLTAGE);
  sleep_ms(10);

  // Set the clock frequency. Keep in mind that if you are managing remote
  // commands you should overclock the CPU to >=225MHz
  set_sys_clock_khz(RP2040_CLOCK_FREQ_KHZ, true);

  // A note about outputting debug information through the UART. It's not
  // recommended to output debug information through the UART in a production
  // environment in the callback functions of the DMAs used to communicate with
  // the remote device. This is because the UART is not a real-time interface
  // and can introduce delays in the execution of the code. This can cause
  // problems when the code is time-sensitive.
#if defined(_DEBUG) && (_DEBUG != 0)
  // Initialize chosen serial port
  stdio_init_all();
  setvbuf(stdout, NULL, _IONBF,
          1);  // specify that the stream should be unbuffered

  // Only startup information to display
  // You should modify this to show the information you need
  DPRINTF("\n\nApp. %s (%s). %s mode.\n\n", RELEASE_VERSION, RELEASE_DATE,
          _DEBUG ? "DEBUG" : "RELEASE");

  // Show information about the frequency and voltage
  int currentClockFrequencyKhz = RP2040_CLOCK_FREQ_KHZ;
  const char *currentVoltage = VOLTAGE_VALUES[RP2040_VOLTAGE];
  DPRINTF("Clock frequency: %i KHz\n", currentClockFrequencyKhz);
  DPRINTF("Voltage: %s\n", currentVoltage);
  DPRINTF("FLASH SPI CLKDIV: %i\n", PICO_FLASH_SPI_CLKDIV);
  DPRINTF("PICO_FLASH_SIZE_BYTES: %i\n", PICO_FLASH_SIZE_BYTES);

  // Show information about the memory layout
  unsigned int romInRamLength = ROM_SIZE_BYTES * ROM_BANKS;
  unsigned int romTempLength = ROM_SIZE_BYTES * ROM_BANKS;

  DPRINTF("Flash start: 0x%X\n", (unsigned int)&__flash_binary_start);
  DPRINTF("ROM Temp start: 0x%X, length: %u bytes\n",
          (unsigned int)&_rom_temp_start, romTempLength);
  DPRINTF("Config Flash start: 0x%X\n", (unsigned int)&_config_flash_start);
  DPRINTF("Global Config Flash start: 0x%X\n",
          (unsigned int)&_global_config_flash_start);
  DPRINTF("ROM in RAM start: 0x%X, length: %u bytes\n",
          (unsigned int)&__rom_in_ram_start__, romInRamLength);

#endif

  // Load the global and the app settings. Nothing else on this device writes
  // them (there is no Booster), so whatever is missing from flash is created
  // with its defaults. A failed save leaves the defaults in RAM: carry on.
  if (gconfig_init(NULL) < 0) {
    DPRINTF("Global settings not initialized. Saving the defaults\n");
    settings_save(gconfig_getContext(), true);
  }
  if (aconfig_init() < 0) {
    DPRINTF("App settings not initialized. Saving the defaults\n");
    settings_save(aconfig_getContext(), true);
  }

  // Start the application
  emul_start();
}
