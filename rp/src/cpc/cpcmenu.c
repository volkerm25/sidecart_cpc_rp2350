/**
 * File: cpcmenu.c
 * Description: The file menu over the CPC picture (see cpcmenu.h).
 * License: GPL v3
 *
 * The list shows the files in CPC_FOLDER that end in .dsk (discs) and .rom
 * (expansion ROMs, which RETURN plugs in and starts), sorted by name
 * (case ignored), a page at a time. The names are read when the menu
 * opens, into one heap block that is freed when it closes.
 *
 * F7 saves the running CPC to STATE_FOLDER, one file per game, named after
 * the disc or ROM it was started from, and F8 loads it, with the disc that was in
 * drive A. A message over the picture says what happened.
 */

#include "cpcmenu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "aconfig.h"
#include "cpcautotype.h"
#include "cpcdisk.h"
#include "cpchost.h"
#include "cpcinput.h"
#include "cpcroms.h"
#include "cpcscreen.h"
#include "ff.h"
#include "pico/time.h"

#define ROWS 25
#define COLS 40
#define LIST_FIRST_ROW 3
#define LIST_ROWS 18

#define SC_ESC 0x01
#define SC_E 0x12
#define SC_R 0x13
#define SC_Q 0x10
#define SC_RETURN 0x1C
#define SC_SPACE 0x39
#define SC_M 0x32
#define SC_N 0x31
#define SC_T 0x14
#define SC_F7 0x41  // save the state
#define SC_F8 0x42  // load it
#define SC_F10 0x44
#define SC_UP 0x48
#define SC_LEFT 0x4B
#define SC_RIGHT 0x4D
#define SC_DOWN 0x50
#define SC_ENTER 0x72

#define STATE_FOLDER CPC_FOLDER "/states"
#define STATE_EXTENSION ".cps"
#define STATUS_MS 2000

static bool menuOpen;
static int fileCount;  // matching files in the folder
static int pageStart;  // index of the first file on the page
static int selected;   // index of the chosen file
// The sorted names: fileCount pointers into one heap block (NULL while the
// menu is closed).
static char **names;
static char message[COLS + 1];
// The file the running game was started from and the disc in drive A, as
// files in CPC_FOLDER; "" for none.
static char gameName[CPCHOST_NAME_SIZE];
static char insertedName[CPCHOST_NAME_SIZE];
static bool statusShown;  // a message is over the picture
static absolute_time_t statusUntil;

static bool endsIn(const char *name, const char *extension) {
  size_t n = strlen(name);
  return n >= 4 && strcasecmp(name + n - 4, extension) == 0;
}

static bool isRom(const char *name) { return endsIn(name, ".rom"); }

static bool isListed(const char *name) {
  return endsIn(name, ".dsk") || isRom(name);
}

static void freeNames(void) {
  free(names);  // the pointers and the names are one block
  names = NULL;
  fileCount = 0;
}

static int compareNames(const void *a, const void *b) {
  return strcasecmp(*(char *const *)a, *(char *const *)b);
}

// One pass over the folder: count the matching files and the bytes of their
// names, or (into != NULL) copy up to count of them there.
static void scanFolder(int *count, size_t *bytes, char **into) {
  DIR dir;
  FILINFO info;
  int found = 0;
  size_t used = 0;
  char *text = into ? (char *)(into + *count) : NULL;
  if (f_opendir(&dir, CPC_FOLDER) == FR_OK) {
    while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != '\0') {
      if ((info.fattrib & (AM_DIR | AM_HID | AM_SYS)) || !isListed(info.fname)) {
        continue;
      }
      size_t len = strlen(info.fname) + 1;
      if (into != NULL) {
        if (found >= *count || used + len > *bytes) break;  // card changed
        into[found] = text + used;
        memcpy(text + used, info.fname, len);
      }
      found++;
      used += len;
    }
    f_closedir(&dir);
  }
  *count = found;
  *bytes = used;
}

// Read and sort the names. False when they do not fit in the heap.
static bool loadNames(void) {
  freeNames();
  int count = 0;
  size_t bytes = 0;
  scanFolder(&count, &bytes, NULL);
  if (count == 0) return true;
  char **block = malloc((size_t)count * sizeof(char *) + bytes);
  if (block == NULL) return false;
  scanFolder(&count, &bytes, block);
  qsort(block, (size_t)count, sizeof(char *), compareNames);
  names = block;
  fileCount = count;
  return true;
}

// How fast the CPC ran in the last window before the menu stopped it.
static void speedLine(char *line, size_t size) {
  CpcHostStats st;
  cpchost_getStats(&st);
  if (st.lastWindowUs == 0) {
    snprintf(line, size, "Speed: not measured yet");
    return;
  }
  uint32_t fps10 =
      (uint32_t)(CPCHOST_WINDOW_FRAMES * 10000000ULL / st.lastWindowUs);
  uint32_t busyPerFrame = st.busyWindowUs / CPCHOST_WINDOW_FRAMES;
  snprintf(line, size, "Speed: %lu.%lu fps, load %lu%% (%lu us)",
           (unsigned long)(fps10 / 10), (unsigned long)(fps10 % 10),
           (unsigned long)((uint64_t)st.busyWindowUs * 100 / st.lastWindowUs),
           (unsigned long)busyPerFrame);
}

static void render(void) {
  static char text[ROWS][COLS + 1];
  const char *rows[ROWS];
  memset(text, 0, sizeof(text));
  const char *disc = cpcdisk_name();
  snprintf(text[0], COLS + 1, "Amstrad CPC %s%s - files in " CPC_FOLDER,
           cpcmachine_is6128() ? "6128" : "664",
           cpchost_isTurbo() ? " turbo" : "");
  if (disc != NULL && !cpcdisk_isWritable()) {
    snprintf(text[1], COLS + 1, "Drive A: %.19s (read only)", disc);
  } else {
    snprintf(text[1], COLS + 1, "Drive A: %.31s", disc ? disc : "empty");
  }
  speedLine(text[2], COLS + 1);
  if (fileCount == 0) {
    snprintf(text[LIST_FIRST_ROW], COLS + 1,
             " No .dsk or .rom files in " CPC_FOLDER);
  }
  for (int i = 0; i < LIST_ROWS && pageStart + i < fileCount; i++) {
    snprintf(text[LIST_FIRST_ROW + i], COLS + 1, " %.38s",
             names[pageStart + i]);
  }
  if (fileCount > LIST_ROWS) {
    snprintf(text[21], COLS + 1, " Page %d/%d  (cursor left/right)",
             pageStart / LIST_ROWS + 1,
             (fileCount + LIST_ROWS - 1) / LIST_ROWS);
  }
  snprintf(text[22], COLS + 1, "%s", message);
  snprintf(text[23], COLS + 1, "RET run SPC insert N new disc F10 back");
  snprintf(text[24], COLS + 1, "E eject R reset M model T turbo Q quit");
  for (int i = 0; i < ROWS; i++) rows[i] = text[i];
  int invertRow =
      (fileCount > 0) ? LIST_FIRST_ROW + (selected - pageStart) : -1;
  cpcscreen_showText(cpchost_font(), rows, ROWS, invertRow);
}

static void openMenu(void) {
  cpchost_setPaused(true);
  cpcinput_setMenuMode(true);
  menuOpen = true;
  message[0] = '\0';
  if (!loadNames()) {
    snprintf(message, sizeof(message), "Too many files to list.");
  }
  if (selected >= fileCount) selected = 0;
  pageStart = selected - selected % LIST_ROWS;
  render();
}

static void closeMenu(void) {
  menuOpen = false;
  freeNames();
  cpcinput_setMenuMode(false);
  cpchost_setPaused(false);
}

static void choose(int index) {
  if (fileCount == 0) return;
  if (index < 0) index = 0;
  if (index >= fileCount) index = fileCount - 1;
  selected = index;
  pageStart = selected - selected % LIST_ROWS;
}

// Change between 6128 and 664, and keep the choice for the next start.
static void switchModel(void) {
  if (!cpchost_switchModel()) {
    snprintf(message, sizeof(message), "No cpc%s.rom in " CPCROMS_FOLDER,
             cpcmachine_is6128() ? "664" : "6128");
    return;
  }
  settings_put_integer(aconfig_getContext(), ACONFIG_PARAM_MODEL,
                       cpcmachine_is6128() ? 6128 : 664);
  // Core 1 waits in RAM while the CPC is paused: the flash is free.
  settings_save(aconfig_getContext(), true);
  closeMenu();
}

// Put the disc name into drive A. The CPC must be paused. NULL or why not.
static const char *insertDisc(const char *name) {
  if (strlen(name) >= CPCHOST_NAME_SIZE) return "The file's name is too long.";
  char path[sizeof(CPC_FOLDER) + CPCHOST_NAME_SIZE + 1];
  snprintf(path, sizeof(path), CPC_FOLDER "/%s", name);
  insertedName[0] = '\0';
  const char *error = cpcdisk_insert(path);
  if (error == NULL) {
    snprintf(insertedName, sizeof(insertedName), "%s", name);
  }
  return error;
}

// Plug the chosen ROM in and start it.
static void plugSelected(void) {
  const char *name = names[selected];
  if (strlen(name) >= sizeof(gameName)) {
    snprintf(message, sizeof(message), "The file's name is too long.");
    return;
  }
  const char *error = cpchost_plugRoms(name);
  if (error != NULL) {
    gameName[0] = '\0';  // the CPC is reset
    snprintf(message, sizeof(message), "%.40s", error);
    return;
  }
  strcpy(gameName, name);
  closeMenu();
}

// Put the chosen disc into drive A; with run, reset the CPC and start it.
static void insertSelected(bool run) {
  if (fileCount == 0) return;
  if (isRom(names[selected])) {
    plugSelected();
    return;
  }
  const char *error = insertDisc(names[selected]);
  if (error != NULL) {
    snprintf(message, sizeof(message), "%.40s", error);
    return;
  }
  // Without RETURN it is the next disc of the game, unless there is none.
  if (run || gameName[0] == '\0') strcpy(gameName, insertedName);
  if (run) {
    (void)cpchost_plugRoms(NULL);
    char line[CPCAUTOTYPE_MAX + 1];
    if (!cpcdisk_autorun(line, sizeof(line))) line[0] = '\0';
    cpchost_reset(line);
  }
  closeMenu();
}

static void showStatus(const char *text);

// Make an empty disc, disc01.dsk or the next free number, and insert it.
static void newDisc(void) {
  char name[16];
  char path[sizeof(CPC_FOLDER) + sizeof(name)];
  FILINFO info;
  int number = 1;
  do {
    snprintf(name, sizeof(name), "disc%02d.dsk", number);
    snprintf(path, sizeof(path), CPC_FOLDER "/%s", name);
  } while (f_stat(path, &info) == FR_OK && ++number <= 99);
  insertedName[0] = '\0';  // cpcdisk_create empties the drive
  const char *error = number > 99 ? "disc01 to disc99 are all there."
                                  : cpcdisk_create(path);
  if (error == NULL) error = insertDisc(name);
  if (error != NULL) {
    snprintf(message, sizeof(message), "%.40s", error);
    return;
  }
  if (gameName[0] == '\0') strcpy(gameName, insertedName);
  closeMenu();
  char text[COLS + 1];
  snprintf(text, sizeof(text), "New disc in drive A: %s", name);
  showStatus(text);
}

static void showStatus(const char *text) {
  cpcscreen_setMessage(cpchost_font(), text);
  statusShown = true;
  statusUntil = make_timeout_time_ms(STATUS_MS);
}

static void statePath(char *path, size_t size) {
  snprintf(path, size, STATE_FOLDER "/%s" STATE_EXTENSION, gameName);
}

#define STATE_PATH_SIZE \
  (sizeof(STATE_FOLDER) + CPCHOST_NAME_SIZE + sizeof(STATE_EXTENSION))

static void saveState(void) {
  if (gameName[0] == '\0') {
    showStatus("Start a game with F10 to save it");
    return;
  }
  f_mkdir(STATE_FOLDER);  // there already: FR_EXIST
  char path[STATE_PATH_SIZE];
  statePath(path, sizeof(path));
  const char *error = cpchost_saveState(path, insertedName);
  showStatus(error ? error : "State saved (F8 loads it)");
}

static void loadState(void) {
  if (gameName[0] == '\0') {
    showStatus("Start the game with F10 first");
    return;
  }
  char path[STATE_PATH_SIZE];
  statePath(path, sizeof(path));
  char disc[CPCHOST_NAME_SIZE];
  const char *error = cpchost_readStateDisc(path, disc);
  if (error == NULL && disc[0] != '\0' && strcmp(disc, insertedName) != 0) {
    cpchost_setPaused(true);
    error = insertDisc(disc);
    cpchost_setPaused(false);
  }
  if (error == NULL) error = cpchost_loadState(path);
  showStatus(error ? error : "State loaded");
}

static void handleKey(uint8_t scancode) {
  if (!menuOpen) {
    if ((scancode == SC_F7 || scancode == SC_F8) && cpchost_font() != NULL) {
      if (scancode == SC_F7) {
        saveState();
      } else {
        loadState();
      }
      return;
    }
    if (scancode != SC_F10) return;
    if (cpchost_font() == NULL) {
      cpcinput_requestQuit();  // no CPC to show a menu over
    } else {
      openMenu();
    }
    return;
  }
  message[0] = '\0';
  switch (scancode) {
    case SC_UP:
      choose(selected - 1);
      break;
    case SC_DOWN:
      choose(selected + 1);
      break;
    case SC_LEFT:
      choose(selected - LIST_ROWS);
      break;
    case SC_RIGHT:
      choose(selected + LIST_ROWS);
      break;
    case SC_RETURN:
    case SC_ENTER:
      insertSelected(true);
      if (!menuOpen) return;
      break;
    case SC_SPACE:
      insertSelected(false);
      if (!menuOpen) return;
      break;
    case SC_E:
      cpcdisk_eject();
      insertedName[0] = '\0';
      (void)cpchost_plugRoms(NULL);
      if (isRom(gameName)) gameName[0] = '\0';
      snprintf(message, sizeof(message), "Drive A is empty.");
      break;
    case SC_R:
      cpchost_reset(NULL);
      closeMenu();
      return;
    case SC_M:
      switchModel();
      if (!menuOpen) return;
      break;
    case SC_N:
      newDisc();
      if (!menuOpen) return;
      break;
    case SC_T:
      cpchost_setTurbo(!cpchost_isTurbo());
      closeMenu();
      showStatus(cpchost_isTurbo() ? "Turbo on: double speed" : "Turbo off");
      return;
    case SC_Q:
      cpcinput_requestQuit();
      closeMenu();
      return;
    case SC_F10:
    case SC_ESC:
      closeMenu();
      return;
    default:
      return;
  }
  render();
}

void cpcmenu_poll(void) {
  uint8_t scancode;
  while (cpcinput_nextKey(&scancode)) handleKey(scancode);
  if (cpcdisk_consumeSaveError()) showStatus("Disc not saved: card full or broken?");
  if (statusShown &&
      absolute_time_diff_us(get_absolute_time(), statusUntil) <= 0) {
    statusShown = false;
    cpcscreen_setMessage(NULL, NULL);
  }
}

bool cpcmenu_isOpen(void) { return menuOpen; }
