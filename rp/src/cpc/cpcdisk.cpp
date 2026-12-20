/**
 * File: cpcdisk.cpp
 * Description: Drive A with a DSK or EDSK image, one track in RAM (see
 * cpcdisk.h).
 * License: GPL v3
 *
 * An image is a 256-byte disc header and then the tracks, each a 256-byte
 * track header ("Track-Info") followed by its sectors' data. A standard
 * DSK ("MV - CPC") gives one size for all tracks; an extended one
 * ("EXTENDED") gives each track's size in the disc header and each
 * sector's in the track header. A track larger than the cache is read as
 * far as it fits; the FDC wraps around within what was read.
 */

#include "cpcdisk.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#ifndef CPC_HOST_TEST
#include "ff.h"
#include "hardware/sync.h"
#include "pico/platform.h"
#endif

// Header and the largest track read: 9 sectors of 512 bytes need 4,864.
#define DISC_HEADER_SIZE 256
#define TRACK_HEADER_SIZE 256
#define TRACK_BYTES 8192
#define NAME_SIZE 64

// The drives without their track arrays (see cpcdisk.h). fdc.cpp only
// reaches the tracks through cpcdisk_track.
alignas(t_drive) static unsigned char driveAStore[offsetof(t_drive, track)];
alignas(t_drive) static unsigned char driveBStore[offsetof(t_drive, track)];
t_drive *driveA_p = reinterpret_cast<t_drive *>(driveAStore);
t_drive *driveB_p = reinterpret_cast<t_drive *>(driveBStore);

static uint8_t discHeader[DISC_HEADER_SIZE];
static bool extended;
static unsigned discSides;  // 1 or 2
static char discName[NAME_SIZE];

#ifdef CPC_HOST_TEST
static FILE *file;
#else
static FIL file;
#endif
static bool fileOpen;

// The cached track: its header and data as read, and the sectors found in
// them. cachedIndex (track * 2 + side) is core 1's; -1 when none is.
static uint8_t trackBuffer[TRACK_BYTES];
static t_track cacheTrack;
static int cachedIndex = -1;

// Core 1 -> core 0: 1 when core 1 asks for requestIndex, 2 when core 0 has
// put it in the cache.
static volatile int requestState;
static volatile int requestIndex;

// ---------------------------------------------------------------------------
// The file
// ---------------------------------------------------------------------------

static void closeFile(void) {
  if (!fileOpen) return;
#ifdef CPC_HOST_TEST
  fclose(file);
#else
  f_close(&file);
#endif
  fileOpen = false;
}

static bool openFile(const char *path) {
#ifdef CPC_HOST_TEST
  file = fopen(path, "rb");
  fileOpen = file != nullptr;
#else
  fileOpen = f_open(&file, path, FA_READ) == FR_OK;
#endif
  return fileOpen;
}

// Read up to size bytes at offset; how many came.
static uint32_t readAt(uint32_t offset, uint8_t *dest, uint32_t size) {
  if (!fileOpen) return 0;
#ifdef CPC_HOST_TEST
  if (fseek(file, (long)offset, SEEK_SET) != 0) return 0;
  return (uint32_t)fread(dest, 1, size, file);
#else
  UINT got = 0;
  if (f_lseek(&file, offset) != FR_OK) return 0;
  if (f_read(&file, dest, size, &got) != FR_OK) return 0;
  return got;
#endif
}

// ---------------------------------------------------------------------------
// Tracks
// ---------------------------------------------------------------------------

// Where track track, side side starts in the image, and its size (0: not
// in the image).
static uint32_t trackOffset(unsigned track, unsigned side, uint32_t *size) {
  unsigned index = track * discSides + side;
  if (!extended) {
    *size = discHeader[0x32] | ((uint32_t)discHeader[0x33] << 8);
    return DISC_HEADER_SIZE + index * *size;
  }
  uint32_t offset = DISC_HEADER_SIZE;
  for (unsigned i = 0; i < index; i++) offset += discHeader[0x34 + i] * 256u;
  *size = discHeader[0x34 + index] * 256u;
  return offset;
}

// Read a track into the cache. Core 0, or core 1 while core 0 waits for it.
static void loadTrack(int index) {
  unsigned track = (unsigned)index >> 1;
  unsigned side = (unsigned)index & 1u;
  cacheTrack.sectors = 0;
  cacheTrack.size = 0;
  cacheTrack.data = trackBuffer + TRACK_HEADER_SIZE;
  if (!fileOpen || track >= driveA.tracks || side >= discSides) return;
  uint32_t size = 0;
  uint32_t offset = trackOffset(track, side, &size);
  if (size <= TRACK_HEADER_SIZE) return;
  if (size > TRACK_BYTES) size = TRACK_BYTES;
  uint32_t got = readAt(offset, trackBuffer, size);
  if (got <= TRACK_HEADER_SIZE) return;

  const t_track_header *header =
      reinterpret_cast<const t_track_header *>(trackBuffer);
  unsigned sectors = header->sectors;
  if (sectors > DSK_SECTORMAX) sectors = DSK_SECTORMAX;
  const uint8_t *end = trackBuffer + got;
  uint8_t *data = trackBuffer + TRACK_HEADER_SIZE;
  dword standardSize = 128u << (header->bps & 7u);
  for (unsigned i = 0; i < sectors; i++) {
    t_sector *sector = &cacheTrack.sector[i];
    const unsigned char *info = header->sector[i];
    std::memcpy(sector->CHRN, info, 4);
    std::memcpy(sector->flags, info + 4, 4);
    dword stored =
        extended ? (dword)(info[6] | (info[7] << 8)) : standardSize;
    dword sectorSize = stored ? stored : standardSize;
    dword available = data < end ? (dword)(end - data) : 0;
    t_sector_setData(sector, available ? data : cacheTrack.data);
    t_sector_setSizes(sector, sectorSize,
                      stored < available ? stored : available);
    data += sectorSize;
  }
  cacheTrack.sectors = sectors;
  cacheTrack.size = got - TRACK_HEADER_SIZE;
}

static volatile uint32_t accesses;  // written by core 1 only

uint32_t cpcdisk_accesses(void) { return accesses; }

t_track *cpcdisk_track(t_drive *drive, unsigned track, unsigned side) {
  if (drive != driveA_p || track >= DSK_TRACKMAX) {
    cachedIndex = -1;
    cacheTrack.sectors = 0;
    return &cacheTrack;
  }
  accesses = accesses + 1;
  int index = (int)(track * 2 + (side & 1u));
  if (index == cachedIndex) return &cacheTrack;
#ifdef CPC_HOST_TEST
  loadTrack(index);
#else
  requestIndex = index;
  __dmb();
  requestState = 1;
  while (requestState != 2) tight_loop_contents();
  __dmb();
  requestState = 0;
#endif
  cachedIndex = index;
  return &cacheTrack;
}

void cpcdisk_poll(void) {
#ifndef CPC_HOST_TEST
  if (requestState != 1) return;
  __dmb();
  loadTrack(requestIndex);
  __dmb();
  requestState = 2;
#endif
}

// ---------------------------------------------------------------------------
// Discs
// ---------------------------------------------------------------------------

void cpcdisk_eject(void) {
  closeFile();
  driveA.tracks = 0;
  driveA.filename[0] = '\0';
  discName[0] = '\0';
  cachedIndex = -1;
}

const char *cpcdisk_insert(const char *path) {
  cpcdisk_eject();
  if (!openFile(path)) return "Cannot open the file.";
  if (readAt(0, discHeader, DISC_HEADER_SIZE) != DISC_HEADER_SIZE) {
    closeFile();
    return "Not a disc image (too short).";
  }
  if (std::memcmp(discHeader, "EXTENDED", 8) == 0) {
    extended = true;
  } else if (std::memcmp(discHeader, "MV - CPC", 8) == 0) {
    extended = false;
  } else {
    closeFile();
    return "Not a DSK or EDSK disc image.";
  }
  unsigned tracks = discHeader[0x30];
  unsigned sides = discHeader[0x31];
  if (tracks == 0 || sides == 0 || sides > DSK_SIDEMAX) {
    closeFile();
    return "The disc image has no tracks.";
  }
  if (tracks > DSK_TRACKMAX) tracks = DSK_TRACKMAX;
  discSides = sides;
  const char *slash = std::strrchr(path, '/');
  std::snprintf(discName, sizeof(discName), "%s", slash ? slash + 1 : path);

  t_drive *drive = driveA_p;
  drive->sides = sides - 1;  // the FDC counts from 0
  drive->current_side = 0;
  drive->current_sector = 0;
  std::snprintf(drive->filename, sizeof(drive->filename), "%s", discName);
  drive->altered = 0;
  drive->write_protected = 1;
  drive->random_DEs = 0;
  drive->flipped = 0;
  drive->ipf_id = 0;
  drive->track_hook = nullptr;
  drive->eject_hook = nullptr;
  drive->tracks = tracks;  // last: the drive now reports a disc
  return nullptr;
}

const char *cpcdisk_name(void) {
  return discName[0] != '\0' ? discName : nullptr;
}

// The cached track's sector with ID r, or NULL.
static const t_sector *findSector(uint8_t r) {
  for (unsigned i = 0; i < cacheTrack.sectors; i++) {
    if (cacheTrack.sector[i].CHRN[2] == r) return &cacheTrack.sector[i];
  }
  return nullptr;
}

// Whether the file whose data starts at block (1 KB, counted from track
// dirTrack) has an AMSDOS header that says BASIC. Overwrites the cache.
static bool isBasicFile(unsigned dirTrack, uint8_t base, unsigned block) {
  unsigned track = dirTrack + block * 2 / 9;
  if (track >= driveA.tracks) return false;
  loadTrack((int)(track * 2));
  const t_sector *sector = findSector((uint8_t)(base + block * 2 % 9));
  if (sector == nullptr || sector->total_size < 128) return false;
  const uint8_t *header = sector->data;
  // Bytes 0-66 and their sum at 67; a file without a header has no such sum
  // (except one that starts with zeros). Bits 1-3 of the type: 0 is BASIC.
  unsigned sum = 0;
  for (int i = 0; i < 67; i++) sum += header[i];
  return sum != 0 && sum == (header[67] | ((unsigned)header[68] << 8)) &&
         (header[18] & 0x0E) == 0;
}

// The directory's first four sectors (64 entries), user 0, first extent;
// DISC or DISK first, then .BAS, a BASIC program without an extension (its
// header says so), .BIN, other files without an extension.
bool cpcdisk_autorun(char *line, size_t size) {
  if (!fileOpen) return false;
  loadTrack(0);
  cachedIndex = -1;  // core 1's view of the cache is gone
  if (cacheTrack.sectors == 0) return false;
  uint8_t format = cacheTrack.sector[0].CHRN[2] & 0xC0;
  unsigned dirTrack = 0;
  uint8_t base = 0xC1;  // data format
  if (format == 0x40) {  // system (vendor) format
    dirTrack = 2;
    base = 0x41;
  } else if (format == 0x00) {  // IBM format
    dirTrack = 1;
    base = 0x01;
  }
  if (dirTrack >= driveA.tracks) return false;
  int best = -1;
  char bestName[9] = {0};
  for (unsigned s = 0; s < 4; s++) {
    loadTrack((int)(dirTrack * 2));
    const t_sector *sector = findSector((uint8_t)(base + s));
    if (sector == nullptr || sector->total_size < 512) continue;
    uint8_t entries[512];  // isBasicFile takes the cache
    std::memcpy(entries, sector->data, sizeof(entries));
    for (int e = 0; e < 16; e++) {
      const uint8_t *entry = entries + e * 32;
      if (entry[0] != 0 || entry[12] != 0) continue;  // user 0, extent 0
      char file[9];
      char ext[4];
      int k;
      for (k = 0; k < 8; k++) file[k] = (char)(entry[1 + k] & 0x7F);
      file[8] = '\0';
      for (k = 7; k >= 0 && file[k] == ' '; k--) file[k] = '\0';
      for (k = 0; k < 3; k++) ext[k] = (char)(entry[9 + k] & 0x7F);
      ext[3] = '\0';
      if ((unsigned char)file[0] < 0x21) continue;
      bool printable = true;
      for (k = 0; file[k] != '\0'; k++) {
        if ((unsigned char)file[k] < 0x20 || file[k] == '"') printable = false;
      }
      if (!printable) continue;
      bool bas = std::strcmp(ext, "BAS") == 0;
      bool bin = std::strcmp(ext, "BIN") == 0;
      bool none = std::strcmp(ext, "   ") == 0;
      if (!bas && !bin && !none) continue;
      int rank;
      if (std::strcmp(file, "DISC") == 0 || std::strcmp(file, "DISK") == 0) {
        rank = 0;
      } else if (bas) {
        rank = 1;
      } else if (none && (best < 0 || best > 2) &&
                 isBasicFile(dirTrack, base, entry[16])) {
        rank = 2;
      } else if (bin) {
        rank = 3;
      } else {
        rank = 4;
      }
      if (best < 0 || rank < best) {
        best = rank;
        std::memcpy(bestName, file, sizeof(bestName));
      }
    }
  }
  if (best >= 0) {
    std::snprintf(line, size, "RUN\"%s\r", bestName);
    return true;
  }
  if (base != 0x41) return false;
  std::snprintf(line, size, "|CPM\r");
  return true;
}
