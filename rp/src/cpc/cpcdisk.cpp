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
#include <cstdlib>
#include <cstring>

#ifndef CPC_HOST_TEST
#include "ff.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "pico/platform.h"
#endif

// Header and the largest track read: 9 sectors of 512 bytes need 4,864.
#define DISC_HEADER_SIZE 256
#define TRACK_HEADER_SIZE 256
#define TRACK_BYTES 8192
#define NAME_SIZE 64
// A track goes to the card this long after the last write to it.
#define SAVE_DELAY_US 200000u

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
static bool fileWritable;

// The cached track: its header and data as read, and the sectors found in
// them. cachedIndex (track * 2 + side) is core 1's; -1 when none is.
static uint8_t trackBuffer[TRACK_BYTES];
static t_track cacheTrack;
static int cachedIndex = -1;
// What core 1 finds for drive B: no sectors.
static t_track emptyTrack;

// Where the buffer's track is in the image, its bytes there, and how many a
// format may use (0: none). Set by loadTrack.
static uint32_t bufferOffset;
static uint32_t bufferBytes;
static uint32_t bufferCapacity;

// Counts core 1's changes to the buffer; core 0 has saved them up to
// savedWrites.
static volatile uint32_t writes;
static uint32_t savedWrites;
static bool saveError;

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

// For writing too if the file and the card allow it. The PC test changes
// images only when it is asked to.
static bool openFile(const char *path) {
#ifdef CPC_HOST_TEST
  file = std::getenv("CPCTEST_WRITE") ? fopen(path, "rb+") : nullptr;
  fileWritable = file != nullptr;
  if (!fileWritable) file = fopen(path, "rb");
  fileOpen = file != nullptr;
#else
  fileWritable = f_open(&file, path, FA_READ | FA_WRITE) == FR_OK;
  fileOpen = fileWritable || f_open(&file, path, FA_READ) == FR_OK;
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
  if (offset >= f_size(&file)) return 0;  // f_lseek would make it longer
  if (f_lseek(&file, offset) != FR_OK) return 0;
  if (f_read(&file, dest, size, &got) != FR_OK) return 0;
  return got;
#endif
}

static bool writeAt(uint32_t offset, const uint8_t *src, uint32_t size) {
#ifdef CPC_HOST_TEST
  return fseek(file, (long)offset, SEEK_SET) == 0 &&
         fwrite(src, 1, size, file) == size && fflush(file) == 0;
#else
  UINT done = 0;
  return f_lseek(&file, offset) == FR_OK &&
         f_write(&file, src, size, &done) == FR_OK && done == size;
#endif
}

static bool syncFile(void) {
#ifdef CPC_HOST_TEST
  return true;
#else
  return f_sync(&file) == FR_OK;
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

// Core 1 may go on writing meanwhile: its next count brings the track here
// again.
void cpcdisk_flush(void) {
  uint32_t count = writes;
  if (count == savedWrites) return;
  __sync_synchronize();
  if (!writeAt(bufferOffset, trackBuffer, bufferBytes) || !syncFile()) {
    saveError = true;
    driveA.write_protected = 1;
  }
  savedWrites = count;
}

bool cpcdisk_consumeSaveError(void) {
  bool error = saveError;
  saveError = false;
  return error;
}

// Read a track into the cache. Core 0, or core 1 while core 0 waits for it.
static void loadTrack(int index) {
  unsigned track = (unsigned)index >> 1;
  unsigned side = (unsigned)index & 1u;
  cpcdisk_flush();
  bufferCapacity = 0;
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
  bufferOffset = offset;
  bufferBytes = got;
  if (got == size) bufferCapacity = size;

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
    return &emptyTrack;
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

void cpcdisk_written(void) {
  t_track_header *header = reinterpret_cast<t_track_header *>(trackBuffer);
  for (unsigned i = 0; i < cacheTrack.sectors; i++) {
    std::memcpy(header->sector[i] + 4, cacheTrack.sector[i].flags, 2);
  }
  __sync_synchronize();
  writes = writes + 1;
}

bool cpcdisk_format(const uint8_t *ids, unsigned count, unsigned n,
                    uint8_t gap3, uint8_t filler) {
  if (count == 0 || count > DSK_SECTORMAX || n > 6) return false;
  uint32_t sectorSize = 128u << n;
  uint32_t size = count * sectorSize;
  if (TRACK_HEADER_SIZE + size > bufferCapacity) return false;
  unsigned track = driveA.current_track;
  unsigned side = driveA.sides ? driveA.current_side : 0;
  std::memset(trackBuffer, 0, TRACK_HEADER_SIZE);
  t_track_header *header = reinterpret_cast<t_track_header *>(trackBuffer);
  std::memcpy(header->id, "Track-Info\r\n", 12);
  header->track = (uint8_t)track;
  header->side = (uint8_t)side;
  header->bps = (uint8_t)n;
  header->sectors = (uint8_t)count;
  header->gap3 = gap3;
  header->filler = filler;
  uint8_t *data = trackBuffer + TRACK_HEADER_SIZE;
  std::memset(data, filler, bufferCapacity - TRACK_HEADER_SIZE);
  for (unsigned i = 0; i < count; i++) {
    std::memcpy(header->sector[i], ids + 4 * i, 4);
    if (extended) {
      header->sector[i][6] = (uint8_t)sectorSize;
      header->sector[i][7] = (uint8_t)(sectorSize >> 8);
    }
    t_sector *sector = &cacheTrack.sector[i];
    std::memcpy(sector->CHRN, ids + 4 * i, 4);
    std::memset(sector->flags, 0, 4);
    t_sector_setData(sector, data + i * sectorSize);
    t_sector_setSizes(sector, sectorSize, sectorSize);
  }
  bufferBytes = bufferCapacity;
  cacheTrack.sectors = count;
  cacheTrack.size = bufferCapacity - TRACK_HEADER_SIZE;
  driveA.current_sector = 0;
  cpcdisk_written();
  return true;
}

void cpcdisk_poll(void) {
#ifndef CPC_HOST_TEST
  static uint32_t seenWrites;
  static uint32_t seenUs;
  uint32_t count = writes;
  if (count != seenWrites) {
    seenWrites = count;
    seenUs = time_us_32();
  } else if (count != savedWrites && time_us_32() - seenUs >= SAVE_DELAY_US) {
    cpcdisk_flush();
  }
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
  cpcdisk_flush();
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
  drive->write_protected = fileWritable ? 0 : 1;
  drive->random_DEs = 0;
  drive->flipped = 0;
  drive->ipf_id = 0;
  drive->track_hook = nullptr;
  drive->eject_hook = nullptr;
  drive->tracks = tracks;  // last: the drive now reports a disc
  return nullptr;
}

bool cpcdisk_isWritable(void) { return driveA.write_protected == 0; }

// A standard DSK: 40 tracks of nine 512-byte sectors C1-C9, interleaved as
// AMSDOS formats them, all bytes E5.
const char *cpcdisk_create(const char *path) {
  static const uint8_t kIds[9] = {0xC1, 0xC6, 0xC2, 0xC7, 0xC3,
                                  0xC8, 0xC4, 0xC9, 0xC5};
  const unsigned tracks = 40;
  const unsigned trackSize = TRACK_HEADER_SIZE + 9 * 512;
  cpcdisk_eject();
#ifdef CPC_HOST_TEST
  file = fopen(path, "wbx");
  fileOpen = file != nullptr;
#else
  fileOpen = f_open(&file, path, FA_WRITE | FA_CREATE_NEW) == FR_OK;
#endif
  if (!fileOpen) return "Cannot create the file.";
  std::memset(trackBuffer, 0, DISC_HEADER_SIZE);
  std::memcpy(trackBuffer, "MV - CPCEMU Disk-File\r\nDisk-Info\r\n", 34);
  trackBuffer[0x30] = tracks;
  trackBuffer[0x31] = 1;
  trackBuffer[0x32] = trackSize & 0xFF;
  trackBuffer[0x33] = trackSize >> 8;
  bool ok = writeAt(0, trackBuffer, DISC_HEADER_SIZE);
  std::memset(trackBuffer, 0, TRACK_HEADER_SIZE);
  std::memset(trackBuffer + TRACK_HEADER_SIZE, 0xE5, 9 * 512);
  t_track_header *header = reinterpret_cast<t_track_header *>(trackBuffer);
  std::memcpy(header->id, "Track-Info\r\n", 12);
  header->bps = 2;
  header->sectors = 9;
  header->gap3 = 0x4E;
  header->filler = 0xE5;
  for (unsigned t = 0; t < tracks && ok; t++) {
    header->track = (uint8_t)t;
    for (unsigned i = 0; i < 9; i++) {
      header->sector[i][0] = (uint8_t)t;
      header->sector[i][2] = kIds[i];
      header->sector[i][3] = 2;
    }
    ok = writeAt(DISC_HEADER_SIZE + t * trackSize, trackBuffer, trackSize);
  }
  ok = syncFile() && ok;
  closeFile();
  if (ok) return nullptr;
#ifdef CPC_HOST_TEST
  remove(path);
#else
  f_unlink(path);
#endif
  return "Cannot write the file (card full?).";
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
