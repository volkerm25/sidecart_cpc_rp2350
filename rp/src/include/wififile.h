/**
 * File: wififile.h
 * Description: The Wi-Fi's name and password from a file on the SD card
 * (Booster sets them up on the RP2040; there is none here).
 * License: GPL v3
 *
 *   ssid=My network
 *   password=secret
 *   country=DE          (optional)
 *
 * They are kept in the global settings, so the file can be deleted then. No
 * password, or an empty one, means an open network.
 */

#ifndef WIFIFILE_H
#define WIFIFILE_H

#define WIFIFILE_PATH "/cpc/wifi.txt"

// Take the file over if it is there. Returns NULL, or what is wrong with it.
// Writes flash: before core 1 starts.
const char *wififile_load(void);

#endif  // WIFIFILE_H
