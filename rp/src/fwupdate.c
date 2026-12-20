/**
 * File: fwupdate.c
 * Description: A new firmware over Wi-Fi (see fwupdate.h).
 * License: GPL v3
 */

#include "fwupdate.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "build_id.h"
#include "debug.h"
#include "hardware/flash.h"
#include "hardware/structs/psm.h"
#include "hardware/structs/watchdog.h"
#include "hardware/sync.h"
#include "lwip/tcp.h"
#include "md5/md5.h"
#include "pico/stdlib.h"
#include "reset.h"

extern uint8_t __fwupdate_flash_start[];
extern uint8_t __fwupdate_flash_end[];

#define STAGING_OFFSET ((uint32_t)(uintptr_t)__fwupdate_flash_start - XIP_BASE)
#define IMAGE_MAX ((uint32_t)(__fwupdate_flash_end - __fwupdate_flash_start))
#define MD5_SIZE 16
#define IDLE_TIMEOUT_MS 10000

// The RP2350's image definition in the first 4 KB: a block's first word, and
// its image type item for an Arm executable (datasheet, "Picobin").
#define BLOCK_MARKER 0xFFFFDED3u
#define IMAGE_TYPE_ARM_EXE 0x10210142u

// In a watchdog scratch register, which survives the restart.
#define RESTART_MAGIC 0x43504355u

typedef struct {
  char magic[4];
  uint8_t command;
  uint8_t zero[3];
  uint32_t size;
  uint8_t md5[MD5_SIZE];
} Header;

typedef enum { WAIT_HEADER, WAIT_STOPPED, RECEIVING, DONE } State;

static struct tcp_pcb *listener;
static struct tcp_pcb *client;
static struct pbuf *received;  // not consumed yet
static bool closed;            // by the PC, or an error
static State state;
static Header header;
static uint32_t got;  // of the header, or of the image
static const char *error = "";
static absolute_time_t timeout;
static uint8_t sector[FLASH_SECTOR_SIZE] __attribute__((aligned(4)));

// ---------------------------------------------------------------------------
// Connection
// ---------------------------------------------------------------------------

static void dropReceived(void) {
  if (received != NULL) pbuf_free(received);
  received = NULL;
}

static void hangUp(void) {
  dropReceived();
  if (client == NULL) return;
  tcp_arg(client, NULL);
  tcp_recv(client, NULL);
  tcp_err(client, NULL);
  if (tcp_close(client) != ERR_OK) tcp_abort(client);
  client = NULL;
}

static void answer(const char *line) {
  if (client == NULL) return;
  (void)tcp_write(client, line, (u16_t)strlen(line), TCP_WRITE_FLAG_COPY);
  (void)tcp_output(client);
}

static err_t onReceive(void *arg, struct tcp_pcb *pcb, struct pbuf *p,
                       err_t err) {
  (void)arg;
  (void)pcb;
  (void)err;
  if (p == NULL) {
    closed = true;
  } else if (received == NULL) {
    received = p;
  } else {
    pbuf_cat(received, p);
  }
  return ERR_OK;
}

// lwIP has freed the pcb already.
static void onError(void *arg, err_t err) {
  (void)arg;
  (void)err;
  client = NULL;
  closed = true;
}

static err_t onAccept(void *arg, struct tcp_pcb *pcb, err_t err) {
  (void)arg;
  if (err != ERR_OK || pcb == NULL) return ERR_VAL;
  if (client != NULL || state != WAIT_HEADER) {  // one at a time
    tcp_abort(pcb);
    return ERR_ABRT;
  }
  client = pcb;
  closed = false;
  got = 0;
  timeout = make_timeout_time_ms(IDLE_TIMEOUT_MS);
  tcp_recv(pcb, onReceive);
  tcp_err(pcb, onError);
  return ERR_OK;
}

void fwupdate_listen(void) {
  if (listener != NULL) return;
  struct tcp_pcb *pcb = tcp_new_ip_type(IPADDR_TYPE_V4);
  if (pcb == NULL) return;
  if (tcp_bind(pcb, IP_ANY_TYPE, FWUPDATE_PORT) != ERR_OK) {
    tcp_abort(pcb);
    return;
  }
  listener = tcp_listen_with_backlog(pcb, 1);
  if (listener == NULL) {
    tcp_abort(pcb);
    return;
  }
  tcp_accept(listener, onAccept);
}

// Take up to size bytes of what has arrived.
static uint32_t take(void *dest, uint32_t size) {
  if (received == NULL) return 0;
  uint32_t n = received->tot_len < size ? received->tot_len : size;
  pbuf_copy_partial(received, dest, (u16_t)n, 0);
  received = pbuf_free_header(received, (u16_t)n);
  if (client != NULL) tcp_recved(client, (u16_t)n);
  timeout = make_timeout_time_ms(IDLE_TIMEOUT_MS);
  return n;
}

// ---------------------------------------------------------------------------
// Image
// ---------------------------------------------------------------------------

static bool isFirmware(void) {
  const uint32_t *words = (const uint32_t *)__fwupdate_flash_start;
  for (uint32_t i = 0; i + 1 < FLASH_SECTOR_SIZE / 4; i++) {
    if (words[i] == BLOCK_MARKER) return words[i + 1] == IMAGE_TYPE_ARM_EXE;
  }
  return false;
}

static bool checksumMatches(void) {
  static MD5Context md5;
  md5Init(&md5);
  md5Update(&md5, __fwupdate_flash_start, header.size);
  md5Finalize(&md5);
  return memcmp(md5.digest, header.md5, MD5_SIZE) == 0;
}

static void writeSector(uint32_t at) {
  uint32_t irq = save_and_disable_interrupts();
  flash_range_erase(STAGING_OFFSET + at, FLASH_SECTOR_SIZE);
  flash_range_program(STAGING_OFFSET + at, sector, FLASH_SECTOR_SIZE);
  restore_interrupts(irq);
}

static FwUpdateEvent fail(const char *reason) {
  char line[64];
  error = reason;
  snprintf(line, sizeof(line), "ERR %s\n", reason);
  answer(line);
  hangUp();
  state = DONE;
  return FWUPDATE_FAILED;
}

// Refuse an upload that has not touched anything yet.
static void refuse(const char *reason) {
  (void)fail(reason);
  state = WAIT_HEADER;
}

static void handleHeader(bool allowed) {
  if (memcmp(header.magic, "CPCU", sizeof(header.magic)) != 0) {
    refuse("not an upload");
  } else if (header.command == 'I') {
    char line[96];
    snprintf(line, sizeof(line), "%s %s\n", RELEASE_VERSION, release_build_id);
    answer(line);
    hangUp();
  } else if (header.command != 'U') {
    refuse("unknown command");
  } else if (!allowed) {
    refuse("the setup menu is not shown");
  } else if (header.size < FLASH_SECTOR_SIZE || header.size > IMAGE_MAX) {
    refuse("wrong size");
  } else {
    state = WAIT_STOPPED;
  }
}

static FwUpdateEvent receiveImage(void) {
  uint32_t inSector = got % FLASH_SECTOR_SIZE;
  uint32_t want = FLASH_SECTOR_SIZE - inSector;
  if (want > header.size - got) want = header.size - got;
  uint32_t n = take(sector + inSector, want);
  if (n == 0) return FWUPDATE_NONE;
  got += n;
  inSector += n;
  if (inSector == FLASH_SECTOR_SIZE || got == header.size) {
    memset(sector + inSector, 0xFF, FLASH_SECTOR_SIZE - inSector);
    writeSector((got - 1) / FLASH_SECTOR_SIZE * FLASH_SECTOR_SIZE);
  }
  if (got < header.size) return FWUPDATE_NONE;
  if (!checksumMatches()) return fail("wrong checksum");
  if (!isFirmware()) return fail("not a Pico 2 firmware");
  answer("OK\n");
  hangUp();
  state = DONE;
  return FWUPDATE_READY;
}

FwUpdateEvent fwupdate_poll(bool allowed) {
  if (state == DONE) return FWUPDATE_NONE;
  if (state == WAIT_STOPPED) {
    state = RECEIVING;
    got = 0;
    answer("READY\n");
  }
  if (state == RECEIVING) {
    FwUpdateEvent event = receiveImage();
    if (event != FWUPDATE_NONE) return event;
  } else if (client != NULL || received != NULL) {
    got += take((uint8_t *)&header + got, sizeof(header) - got);
    if (got == sizeof(header)) {
      handleHeader(allowed);
      return state == WAIT_STOPPED ? FWUPDATE_STARTED : FWUPDATE_NONE;
    }
  } else {
    return FWUPDATE_NONE;
  }
  bool timedOut = absolute_time_diff_us(get_absolute_time(), timeout) <= 0;
  if ((closed && received == NULL) || timedOut) {
    if (state == RECEIVING) return fail("the connection broke");
    hangUp();
  }
  return FWUPDATE_NONE;
}

const char *fwupdate_error(void) { return error; }

// ---------------------------------------------------------------------------
// Restart and installation
// ---------------------------------------------------------------------------

void fwupdate_restart(void) {
  watchdog_hw->scratch[0] = RESTART_MAGIC;
  reset_device();
  __builtin_unreachable();
}

bool fwupdate_consumeRestarted(void) {
  bool restarted = watchdog_hw->scratch[0] == RESTART_MAGIC;
  watchdog_hw->scratch[0] = 0;
  return restarted;
}

// Runs from RAM and calls nothing but the SDK's flash functions, which do
// too: the firmware in the flash is gone as soon as it starts. No loop may
// become a call of memcpy, which is in flash.
static void __attribute__((noreturn, noinline,
                           optimize("no-tree-loop-distribute-patterns")))
__not_in_flash_func(install)(uint32_t size) {
  const volatile uint32_t *source =
      (const volatile uint32_t *)__fwupdate_flash_start;
  uint32_t *buffer = (uint32_t *)sector;
  uint32_t sectors = (size + FLASH_SECTOR_SIZE - 1) / FLASH_SECTOR_SIZE;

  (void)save_and_disable_interrupts();
  flash_range_erase(0, FLASH_SECTOR_SIZE);
  for (uint32_t n = 1; n <= sectors; n++) {
    uint32_t s = n < sectors ? n : 0;  // the first sector last
    const volatile uint32_t *from = source + s * (FLASH_SECTOR_SIZE / 4);
    const volatile uint32_t *to =
        (const volatile uint32_t *)(XIP_BASE + s * FLASH_SECTOR_SIZE);
    for (uint32_t i = 0; i < FLASH_SECTOR_SIZE / 4; i++) buffer[i] = from[i];
    bool same;
    do {
      flash_range_erase(s * FLASH_SECTOR_SIZE, FLASH_SECTOR_SIZE);
      flash_range_program(s * FLASH_SECTOR_SIZE, sector, FLASH_SECTOR_SIZE);
      same = true;
      for (uint32_t i = 0; i < FLASH_SECTOR_SIZE / 4; i++) {
        if (to[i] != buffer[i]) same = false;
      }
    } while (!same);
  }

  // As watchdog_reboot(0, 0, 0), which is in flash.
  watchdog_hw->scratch[0] = RESTART_MAGIC;
  watchdog_hw->scratch[4] = 0;
  psm_hw->wdsel =
      PSM_WDSEL_BITS & ~(PSM_WDSEL_ROSC_BITS | PSM_WDSEL_XOSC_BITS);
  watchdog_hw->ctrl = WATCHDOG_CTRL_TRIGGER_BITS;
  while (true) tight_loop_contents();
}

void fwupdate_install(void) { install(header.size); }
