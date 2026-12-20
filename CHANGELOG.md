# Changelog

## v0.2.1 (2026-12-20)

- **Fixed: the picture rolled in The Living Daylights**, and possibly in other
  games that split the screen.

## v0.2.0 (2026-12-20)

- **Discs can be written.** `SAVE` in BASIC, saved games, high scores and
  formatting change the disc image on the SD card. Keep copies of discs you
  care about; an image with the read-only file attribute stays
  write-protected.
- **New discs**: **N** in the F10 menu makes an empty disc and inserts it.
- The build documentation and the tools in `tools/dev` are for the Pico 2 W.

## v0.1.0 (2026-12-20)

The first version for the Raspberry Pi Pico 2 W (RP2350). It starts from
[sidecart_cpc_emu](https://github.com/volkerm25/sidecart_cpc_emu) v0.3.0,
the CPC 664 for the Pico W. Its versions follow below, then those of the
microfirmware template it was built on.

- **CPC 6128 with all 128 KB in RAM**, next to the 664: **M** in the F10 menu
  changes the model. Games that need 128 KB run, such as The Guild of
  Thieves, Jinxter and Corruption. `/cpc/extra.ram` is not used any more.
- **No Booster.** The firmware runs alone. It is installed over USB once;
  later versions come over Wi-Fi while the ST shows the setup menu
  (`tools/upload.py`).
- **80-column text below a picture is sharp.** The ST changes from low to
  medium resolution within the picture.
- **Turbo**: **T** in the F10 menu runs the CPC at twice its speed.
- **The F10 menu shows the CPC's speed** and how busy the emulation is.
- **The LED flickers** while the CPC reads its disc.
- **Fixed: after some minutes the picture could shift** and show wrong
  colours until the ST was reset.

## sidecart_cpc_emu v0.3.0 (2026-12-19) - release

Expansion ROMs, programs that need 128 KB, and tall pictures.

- **Expansion ROMs.** The F10 menu lists the `.rom` files in `/cpc` too.
  Return plugs one in, resets the CPC and starts the ROM's program. Parts
  named `_1.rom`, `_2.rom` and so on (up to four) go in together. ROMs
  that ROM-GEN makes of games have a wrong address for the 664 in them;
  it is corrected as they are read.
- **All 64 KB of the CPC 6128's extra memory** instead of one page. One
  16 KB page is in the RP2040's memory, the others in a file on the SD
  card, `/cpc/extra.ram`. Tetris 95 runs.
- **248 lines instead of 200**: the viewer opens the ST's bottom border
  with MFP Timer B. Games that display more than 200 lines, such as
  Arkanoid, lost the top and the bottom; now the picture starts where theirs
  does. For the others the CPC's bottom border shows there. An ST at 60 Hz
  keeps its 200 lines.
- States saved with v0.2.0 do not load any more ("State from another
  version"). New ones are smaller for games that use 64 KB.

## sidecart_cpc_emu v0.2.0 (2026-12-19) - release

Saved games, and more discs that start and show the right picture.

- **F7 saves the running game, F8 loads it**, for instance before a
  difficult part: the whole CPC, in one file per game in `/cpc/states` on
  the SD card. F8 puts back the disc that was in drive A. It works after
  switching off too: start the game's disc with RETURN, then press F8.
- **One 16 KB page of the CPC 6128's extra memory** (page 6) is there. A
  6128 game that uses no other page runs, such as The Great Giana
  Sisters. Games that need the whole 128 KB still do not.
- **Fixed: black areas in games that split the screen** by changing the
  CRTC's registers R4 and R6 within the picture. The display now ends
  where the CRTC ends it.
- **Fixed: some discs started the wrong program** and then asked for a
  tape ("Press PLAY then any key"). RETURN in the F10 menu now finds a
  BASIC program without a file extension and prefers it to a `.BIN` file.
- `cpctest` can save and load a state and check that the game runs on
  exactly as before (`CPCTEST_STATE`).

## sidecart_cpc_emu v0.1.0 (2026-12-18) - release

The first release of the Amstrad CPC emulator, in the store's Testing
channel. The RP2040 runs an Amstrad CPC 664 (PAL, 64 KB, AMSDOS), built
on Caprice32 in the version of frank-cpc; the Atari ST shows its picture,
plays its sound on the YM2149 and supplies keyboard and joystick. Disc
images come from the `/cpc` folder on the SD card, the CPC's ROMs from
`/cpc/roms`.

### The CPC on the ST

- **Speed.** 50 frames a second at about half of the RP2040's second
  core, thanks to a line-based CRTC and Gate Array in place of
  Caprice32's, which steps every microsecond. Interrupts and frames keep
  the CPC's timing.
- **Picture.** The 200 lines of the usual picture area. MODE 0 and 1 go
  to the ST's low resolution, a frame all in MODE 2 to its medium
  resolution. Each frame keeps the border colour and the 15 most used
  colours (3 in medium resolution); palette changes between lines show
  when the colours fit.
- **Sound.** The AY-3-8912's registers go to the YM2149 once a frame,
  with the periods doubled for the YM's clock; the hardware envelope is
  restarted only when the CPC writes its shape.
- **Keyboard.** Keys map by the labels of a German ST keyboard, several
  at once; Ü, Ö, Ä are `@ [ ]`, the keypad is the CPC's f0-f9.
- **Joystick.** The ST's joystick port is the CPC's joystick 0; a mouse
  click is fire too.

### Discs

- **Drive A** reads DSK and EDSK images, one track at a time; writes and
  formats fail as on a write-protected disc.
- **F10 menu** over the CPC picture: the images sorted by name. RETURN
  inserts the disc, resets the CPC and types the command that starts it
  (`RUN"` with the program the directory suggests, or `|CPM`), SPACE
  inserts it without a reset, E empties the drive, R resets, Q returns to
  the desktop.

### Setup menu

- `[C]PC status`: speed, the Z80's state and the CPC's text screen.
- The app creates `/cpc` and `/cpc/roms` on the SD card, and copies the
  ROMs to the cartridge's flash.

### Diagnosis

- `tools/host/build.sh` builds the emulator for a Linux PC (`cpctest`),
  to run a ROM, typed text and a disc image without the hardware, with
  Caprice32's own CRTC as the reference (`cpctest_ref`);
  `tools/host/mkdsk.py` makes a test disc.

## microfirmware template v1.3.0 (2026-09-29) - release

A reliability release. The command path between the ST and the RP now
answers at once and survives bad input, the ST says who it is at every
boot, a release build is a release build, the memory has limits that
hold, downloads can use HTTPS, and the checks this release was verified
with ship in `tools/dev/`. Measured on an ST (TOS 1.04) and a Mega STE
(TOS 2.06).

### Before you update an app built from v1.2.x

- **Release builds print nothing.** Up to v1.2.1 `DEBUG_MODE=0` still
  compiled `_DEBUG=1`, so every release UF2 was a debug build. Build
  with `debug` to get the serial console.
- **The debug console runs at 921,600 baud** (it was 115,200). Set your
  serial terminal to match.
- **Both build types are CMake `Release` (-O3)** (they were
  `MinSizeRel`); `debug` only adds `DEBUG_MODE=1`. `RP_CMAKE_BUILD_TYPE`
  builds another CMake type, with a warning. The build type must be
  `release` or `debug`, in any case; anything else stops the build.
- **`CMD_SET_SHARED_VAR` is `$FF00`** (it was 1, the terminal's
  keystroke command). The RP answers it, and the new `CMD_ST_HELLO`
  (`$FF01`), itself, before any callback.
- **SELECT's blocking helpers are gone**: `select_coreWaitPush()`,
  `select_coreWaitPushDisable()`, `select_waitPush()` and
  `select_checkPushReset()`; the first ran a watcher on core 1. Call
  `select_poll()` wherever you call `chandler_loop()`, and register the
  actions with `select_setResetCallback()` /
  `select_setLongResetCallback()`.
- **Core 0's stack is 4 KB**, all of `SCRATCH_Y` (it was 2 KB), with a
  guard at its bottom: an overflow is a HardFault instead of silent
  damage. Keep large buffers off the stack.
- **`malloc` returns NULL** instead of panicking, and the heap stops at
  the end of RAM instead of running into the cartridge window. Check
  every allocation.
- **User firmware on a Mega STE** turns the cache off around each send
  (`megaste_cache_off` / `megaste_cache_back`): with the cache on,
  commands never reach the RP. Never step the machine down to 8 MHz.
- **Every m68k module ends with a NOP tail** after
  `include "inc/sidecart_functions.s"`: `even`, eight `nop`s and a
  `<module>_end:` label.
- **Settings**: never remove an entry from an app's defaults table; add
  new ones at the end. The loader reads as many stored entries as there
  are defaults.
- **Downloads**: an `https://` URL in the default build fails with
  `DOWNLOAD_HTTPSNOTBUILT_ERROR` instead of being fetched over plain
  HTTP. Build with `APP_DOWNLOAD_HTTPS=1` to fetch it.

### Command path (ST to RP)

- **Answers at once.** The main loop drains the ROM3 ring on every pass
  and never waits; it used to wait up to 100 ms for Wi-Fi work first.
  Measured on an ST: 25.6 ms to 2.1 ms per command with a 4-byte
  payload, 324 ms to 2.5-3 ms with 1 KB. The parser's silence window is
  50 ms and restarts on every sample, so a frame that spans two drains
  is no longer thrown away.
- **An oversize frame is dropped.** A payload size past the 2 KB buffer
  used to overwrite whatever followed it (on hardware, the Wi-Fi
  driver's state, and the RP hard-faulted). The ST gets no answer, and
  the next command is answered.
- **The ST says hello at every boot.** `main.s` sends `CMD_ST_HELLO`
  until it is answered, then publishes the machine (`_MCH` cookie,
  shared variable 0) and the TOS version (variable 1).
  `chandler_stPresent()` and `chandler_consumeStBoot()` tell the app;
  `[F]irmware` waits for the hello, and an ST reset clears what was
  typed before it.
- **The senders return `d0 = 0` with Z set** on success (since the seed
  check they returned with Z clear). What each send keeps is measured
  and documented: `send_sync` keeps d1-d6, `send_write_sync` d1-d5 and
  a4.
- **The ROM3 ring is 16 KB** (8,192 samples), sized from the largest
  send with its retries. A reader that falls a whole ring behind is
  counted (`commemul_getOverruns()`) and resynchronises; the capture is
  re-armed before its transfer count runs out, so it no longer stops
  after 2^32 samples.
- **Counters.** chandler counts commands answered, dropped, repeated and
  with a bad checksum, and times them. `tools/dev/swd.py counters` reads
  them from a running RP, on a release build too.
- The exit command is held until the ST's menu loop has seen it, and
  commands are answered meanwhile.
- The cartridge image is copied into the window exactly: the last word of
  an odd-length image was dropped, and the rest of the window held an
  earlier app's code. The window is cleared first.
- Every interrupt is masked and cleared before jumping to Booster, so an
  interrupt at the jump can no longer lock the core up.

### m68k framework

- `inc/sidecart_layout.s` holds the window's layout and the command
  channel's constants, shared by `main.s` and `userfw.s`. User firmware
  includes it with the macros and the senders, so it can name the window
  and send commands. Its code must be PC-relative.
- Mega STE: `main.s` turns only the cache off from the start of the
  cartridge until it hands over, and gives back the user's setting. On a
  Mega STE with TOS 2.06 the setup menu and the user firmware at 8 MHz,
  and the command tests at 16 MHz with and without the cache, all pass.
- From md-drives-emulator: a 68030's instruction cache is cleared after
  the senders copy their wait loop (when `COMMAND_SYNC_USE_DSKBUF` is not
  0), and `inc/tos.s` gains `Mfpint` and `Flopver`.
- `programming.md` covers user firmware, what the ST and the RP may
  assume about each other, and the rules for resident trap hooks.

### Setup menu and SELECT

- The menu fits in 40 by 24 and no longer scrolls on every refresh. It
  shows the machine and TOS the ST reported, redrawn when the ST
  publishes them.
- SELECT is watched on core 0 by `select_poll()`, which never blocks; a
  GPIO edge interrupt catches a press made while nothing polls. A short
  press restarts the RP. A press held 10 s is a factory reset: the global
  settings are erased, and Booster clears every app's settings.
- After `[F]irmware` the sentinel keeps the start command, so every ST
  boot runs the user firmware again, as an app's emulation mode would. A
  short SELECT press brings the setup menu back.

### Memory

- The heap stops at the end of RAM, before the cartridge window. With
  `PICO_MALLOC_PANIC=0` a failed allocation returns NULL.
- `PICO_HEAP_SIZE` (32 KB) is the heap the link guarantees: a build
  whose static data leaves less fails to link. Measured peak: 13.1 KB.
- The large buffers are off the stack. The deepest measured use of core
  0's stack went from 7,360 bytes (past its 2 KB and through core 1's
  stack) to 1,696.

### Downloads

- `APP_DOWNLOAD_HTTPS=1` builds HTTP and HTTPS, chosen per URL, with
  mbedTLS and larger lwIP buffers (about 31 KB of static RAM, and an 8 KB
  stack for core 0). The default builds HTTP only, as before. The
  server's certificate is not verified: there is no CA bundle and no
  wall clock.
- `download_poll()` never waits: the body is written 4 KB per call, so
  the ST's commands keep flowing during a download (10 ms each, 17 ms
  over HTTPS, none lost).
- Only a 2xx response reaches the file. Any failure deletes the
  temporary file and says why (`download_getError()`,
  `download_getHttpStatus()`). Redirects are followed, up to 5, and a
  failed hop is retried twice. New error codes are appended, so the
  existing values keep their numbers.
- A URL longer than `DOWNLOAD_URL_SIZE` is refused, never cut. Explicit
  ports work, and a query string no longer ends up in the saved name.

### SD card, settings and network

- SD: the card and SPI lookups are bounded by their own tables, and
  `fatfs-sdk` is pinned to v3.6.2, which releases its locks when a read
  fails. A pulled card now fails at once instead of hanging.
- `FF_FS_TINY` is 1 for both build types.
- The Wi-Fi password is masked in every log.
- Settings: the flash size, offset and number of defaults are checked at
  run time; the `assert()`s they replace were compiled out of every
  build.
- A static IP is validated before use; a bad one leaves DHCP running and
  says why. Wi-Fi power saving stays off after every reconnect. The
  unused scan path is gone. The global defaults match Booster v2.4.1.

### Build and CI

- The build scripts stop at the first failure and leave nothing in
  `dist/`. `RELEASE_DATE` makes two builds of one commit byte-identical.
- Every build carries a build ID (`<sha7>`, `-dirty.<diff7>`, `+https`,
  `+debug`) in flash, and `rp.elf` keeps its symbols.
- mbedTLS is compiled `-Os` whatever the build type: at -O3 every TLS
  handshake failed (`library/gcm.c`).
- CI builds release and debug, HTTP and HTTPS, on every pull request,
  with ARM GNU Toolchain 14.2 and atarist-toolkit-docker v1.2.1. It used
  to be green while every m68k build failed.

### Developer tools (`tools/dev/`)

With a Raspberry Pi Debug Probe attached:

- `console.py` captures the debug console. `flash.sh` builds
  incrementally, flashes and verifies. `swd.py` reads a running RP: the
  ST's screen, the terminal, the shared variables, the heap, the
  counters, the commands in the capture ring, the last crash. On debug
  builds it also types keys and drives the firmware through a mailbox.
- Harnesses with PASS/FAIL and a JSON report: `tools_harness.py` (the
  tools), `st_harness.py` (the command path from the ST's side, with
  `--mste` for a Mega STE's speed and cache), `select_harness.py`,
  `download_harness.py` and `power_cycles.py`.
- `measure_builds.sh` and `stackdepth.py` report flash, RAM, heap and
  worst-case stack depth.

---

## microfirmware template v1.2.1 (2026-05-20) - release

### Sync ack: no false positives on missing hardware

The m68k `send_sync` / `send_sync_write` waiters previously ack'd a
command as soon as `RANDOM_TOKEN == d2` (the token the m68k sent).
That condition also holds when the cartridge is unplugged or the
microfirmware is not running, because the bus returns the same
open-bus / uninitialised value at both `RANDOM_TOKEN_ADDR` and
`RANDOM_TOKEN_SEED_ADDR` — apps would proceed as if the device had
replied.

The waiter now additionally requires `RANDOM_TOKEN_SEED_ADDR` to have
moved away from the value the m68k loaded at request time. The RP
side already writes a strictly-incrementing `incrementalCmdCount` to
the seed slot on every response, so a real reply always advances the
seed; absent hardware leaves it equal to `d2` and the loop runs to
timeout instead.

RP-side `chandler.c` gains a comment documenting the
SEED-must-advance invariant that the m68k waiter depends on.

Thanks to @neilrackett (PR #5) for the fix.

---

## microfirmware template v1.2.0 (2026-04-28) - release

### Shared 64 KB region rearranged

Single source-of-truth layout for the region mirrored at m68k
`$FA0000` / RP `0x20030000`. Cartridge code lives in the first 8 KB,
metadata block sits just above it, and the framebuffer moves to the
top so app data fills one contiguous 48 KB arena.

| m68k addr | Region                                       |
| --------- | -------------------------------------------- |
| `$FA0000` | CARTRIDGE (max 8 KB, build.sh-enforced)      |
| `$FA2000` | sentinel + random token + 60 shared vars     |
| `$FA2100` | TRANSTABLE (512 B high-res mask table)       |
| `$FA2300` | APP_FREE (~48 KB)                            |
| `$FAE0C0` | FRAMEBUFFER (8000 B)                         |

Reference offsets via the constants in `rp/src/include/chandler.h`
and `target/atarist/src/main.s`. Apps that hard-coded the old
addresses (`$FA8000` framebuffer, `$FAF000` random token) must
migrate.

### User firmware module

New per-module split via `target/atarist/src/userfw.ld`:
2 KB for `main.s` + 6 KB for the new `userfw.s` (entry at
`USERFW = $FA0800`). Pattern mirrors md-drives-emulator's
`gemdrive.ld`.

Launch path: RP terminal menu `[F]irmware` → `CMD_START = 4` on the
cartridge sentinel → `rom_function: jmp USERFW`. Default `userfw.s`
is a Cconws demo that clears the screen and prints
`Example firmware load...`.

---

## microfirmware template v1.1.0 (2026-04-27) - release

Architectural port of the framework improvements introduced in
md-drives-emulator. Apps derived from previous versions of this template
will need to migrate (see "Breaking changes" below).

### Memory layout
- RAM grown from 128 KB to 192 KB.
- ROM_IN_RAM reduced from 128 KB @ `0x20020000` to 64 KB @ `0x20030000`.
- Result: 64 KB of additional general-purpose RAM available to apps.

### ROM4 read engine (cartridge data path)
- Single-bank 64 KB ROM (ROM_BANKS 2 → 1). ROM3 is no longer a data
  bank; it is now used exclusively as the command channel.
- PIO program rewritten: waits directly on `ROM4_GPIO`, captures 16
  bits of address, two-channel chained DMA serves reads with no CPU
  or IRQ involvement.
- `ROMEMUL_BUS_BITS` 17 → 16; `FLASH_ROM3_LOAD_OFFSET` removed.

### ROM3 command channel — new (`commemul`)
- Dedicated PIO state machine on `ROM3_GPIO` captures every ROM3
  access into a 32 KB ring buffer via DMA in ring mode (no IRQ).
- `commemul_poll(callback)` drains the ring lock-free using
  `dma_hw->ch[ch].transfer_count` to derive the producer index.

### Command dispatcher — new (`chandler`)
- Polled command parser/dispatcher. `chandler_loop()` calls
  `commemul_poll`, parses via `tprotocol_parse`, and dispatches each
  command to a registered callback list.
- Apps register handlers with `chandler_addCB(callback)`.
- Replaces the previous `DMA_IRQ_1`-driven snoop in `term.c`.

### Terminal
- Removed `term_dma_irq_handler_lookup`. Terminal commands are now
  delivered through `term_command_cb`, which is registered with
  `chandler_addCB` during emulation startup.

### Orchestration (emul.c)
- Boot now calls
  `init_romemul(false); commemul_init(); chandler_init();
  chandler_addCB(term_command_cb);`.
- Main loop drains commands via `chandler_loop()` before `term_loop()`.
- WiFi polling callback drains both, so commands sent during the
  multi-second WiFi connect window are not dropped.

### m68k framework fixes
- `inc/tos.s`: fix `endmv` → `endm` typo in the `pchar2` macro.
- `inc/sidecart_functions.s`: rename transient `d0` → `d4` in the
  `_write_to_sidecart_*` loops. `d0` is the sync command reply
  register; reusing it mid-write clobbered the reply slot for any
  app that issued payload writes.
- New `COMMAND_WRITE_TIMEOUT` (defaults to `COMMAND_TIMEOUT`) used by
  `_start_sync_write_code_in_stack`, so apps can extend the write
  timeout for large payloads without affecting read-command timing.

### Breaking changes for downstream apps
- `init_romemul(IRQInterceptionCallback, IRQInterceptionCallback,
  bool)` → `init_romemul(bool)`.
- Removed: `dma_setResponseCB`, `romemul_getLookupDataRomDmaChannel`,
  `dma_irqHandlerLookup`, `dma_irqHandlerAddress`, the
  `IRQInterceptionCallback` typedef.
- `tprotocol`: `TransmissionProtocol.payload` is now `uint16_t[/2]`
  (was `unsigned char[]`). Static parser state is now extern; the
  template provides `tprotocol.c` defining the externs.
- `term.h`: `ADDRESS_HIGH_BIT` and the `ROM3_GPIO` define removed.

### Build
- Added `chandler.c`, `commemul.c` to `rp/src/CMakeLists.txt` sources.
- Added `pico_generate_pio_header` for `commemul.pio`.

---

## microfirmware template v0.0.3 (2025-07-01) - release
- First version

---
