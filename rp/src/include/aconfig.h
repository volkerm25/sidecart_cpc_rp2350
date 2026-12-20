/**
 * File: aconfig.h
 * Author: Diego Parrilla Santamaría
 * Date: February 2025, February 2026
 * Copyright: 2025-2026 - GOODDATA LABS SL
 * Description: Header file for the app configuration manager
 */

#ifndef ACONFIG_H
#define ACONFIG_H

#include "constants.h"
#include "debug.h"
#include "settings.h"

#define ACONFIG_PARAM_FOLDER "FOLDER"
#define ACONFIG_PARAM_MODE "MODE"
#define ACONFIG_PARAM_MODEL "MODEL"  // the CPC: 6128 or 664

#define ACONFIG_SUCCESS 0
#define ACONFIG_INIT_ERROR -1
#define ACONFIG_MISMATCHED_APP -2

enum {
  ACONFIG_BUFFER_SIZE = 4096,
  ACONFIG_MAGIC_NUMBER = 0x1234,
  ACONFIG_VERSION_NUMBER = 0x0001
};

/**
 * @brief Initializes the application configuration settings.
 *
 * This function initializes the application configuration settings using the
 * provided default entries. If the settings are not initialized, it initializes
 * them with the default values, in RAM only.
 *
 * @return int Returns ACONFIG_SUCCESS on success, ACONFIG_INIT_ERROR if there
 * are no valid settings in flash.
 */
int aconfig_init(void);

/**
 * @brief Returns a pointer to the global settings context of the application.
 *
 * This function allows other parts of the application to retrieve a pointer
 * to the global settings context at any time.
 *
 * @return SettingsContext* Pointer to the global settings context of the
 * application
 */
SettingsContext *aconfig_getContext(void);

#endif  // ACONFIG_H
