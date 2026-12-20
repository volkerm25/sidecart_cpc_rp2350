/**
 * File: wififile.c
 * Description: The Wi-Fi's name and password from the SD card (see
 * wififile.h).
 * License: GPL v3
 */

#include "wififile.h"

#include <stdbool.h>
#include <string.h>
#include <strings.h>

#include "ff.h"
#include "gconfig.h"
#include "network.h"

#define FILE_MAX 511
#define SSID_MAX 32
#define PASSWORD_MIN 8
#define PASSWORD_MAX 63
#define AUTH_OPEN "0"
#define AUTH_WPA2_MIXED "8"  // network.c, getAuthPicoCode

static char *trim(char *s) {
  while (*s == ' ' || *s == '\t') s++;
  size_t len = strlen(s);
  while (len > 0 && strchr(" \t\r", s[len - 1]) != NULL) s[--len] = '\0';
  return s;
}

static bool change(const char *key, const char *value) {
  SettingsConfigEntry *entry = settings_find_entry(gconfig_getContext(), key);
  if (entry != NULL && strcmp(entry->value, value) == 0) return false;
  settings_put_string(gconfig_getContext(), key, value);
  return true;
}

const char *wififile_load(void) {
  static char text[FILE_MAX + 1];  // not on the stack
  FIL file;
  UINT got = 0;
  if (f_open(&file, WIFIFILE_PATH, FA_READ) != FR_OK) return NULL;
  FRESULT result = f_read(&file, text, FILE_MAX, &got);
  f_close(&file);
  if (result != FR_OK) return "wifi.txt: cannot read it";
  text[got] = '\0';

  const char *ssid = "";
  const char *password = "";
  const char *country = NULL;
  char *next = text;
  if (strncmp(next, "\xEF\xBB\xBF", 3) == 0) next += 3;  // Notepad's BOM
  while (next != NULL) {
    char *line = next;
    next = strchr(line, '\n');
    if (next != NULL) *next++ = '\0';
    char *value = strchr(line, '=');
    if (value == NULL) continue;
    *value++ = '\0';
    char *key = trim(line);
    value = trim(value);
    if (strcasecmp(key, "ssid") == 0) ssid = value;
    if (strcasecmp(key, "password") == 0) password = value;
    if (strcasecmp(key, "country") == 0) country = value;
  }

  size_t len = strlen(ssid);
  if (len == 0) return "wifi.txt: no ssid= line";
  if (len > SSID_MAX) return "wifi.txt: the ssid is too long";
  len = strlen(password);
  if (len != 0 && (len < PASSWORD_MIN || len > PASSWORD_MAX)) {
    return "wifi.txt: password not 8-63 long";
  }

  bool changed = change(PARAM_WIFI_SSID, ssid);
  changed |= change(PARAM_WIFI_PASSWORD, password);
  changed |= change(PARAM_WIFI_AUTH, len != 0 ? AUTH_WPA2_MIXED : AUTH_OPEN);
  if (country != NULL && strlen(country) == 2) {
    changed |= change(PARAM_WIFI_COUNTRY, country);
  }
  memset(text, 0, sizeof(text));
  if (changed && settings_save(gconfig_getContext(), true) != 0) {
    return "wifi.txt: cannot save it";
  }
  return NULL;
}
