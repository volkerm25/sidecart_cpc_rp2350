#include "include/aconfig.h"

// We don't have any variables because this is the placeholder app
// Never remove an entry from this table, and add new ones only at the end. The
// loader reads only as many stored entries as there are defaults, so one
// default fewer silently drops the last setting a user saved. To retire a
// setting, leave its entry here and stop reading it.
static SettingsConfigEntry defaultEntries[] = {
    {ACONFIG_PARAM_FOLDER, SETTINGS_TYPE_STRING, "/cpc"},
    {ACONFIG_PARAM_MODE, SETTINGS_TYPE_INT, "255"},  // 255: Menu mode
    {ACONFIG_PARAM_MODEL, SETTINGS_TYPE_INT, "6128"},
};

// Create a global context for our settings
static SettingsContext gSettingsCtx;

int aconfig_init(void) {
  DPRINTF("Initializing app settings\n");
  int err = settings_init(&gSettingsCtx, defaultEntries,
                          sizeof(defaultEntries) / sizeof(defaultEntries[0]),
                          (unsigned int)&_config_flash_start - XIP_BASE,
                          ACONFIG_BUFFER_SIZE, ACONFIG_MAGIC_NUMBER,
                          ACONFIG_VERSION_NUMBER);

  // Not in flash: main() saves the defaults
  if (err < 0) {
    DPRINTF("Error initializing app settings.\n");
    return ACONFIG_INIT_ERROR;
  }

  DPRINTF("Settings app loaded.\n");

  settings_print(&gSettingsCtx, NULL);

  return ACONFIG_SUCCESS;
}

SettingsContext *aconfig_getContext(void) { return &gSettingsCtx; }