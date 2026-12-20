# AGENTS.md — CPC Emulator for the Pico 2 W, Playbook

**Read `CLAUDE.md` first.** It is the source of truth for what this repo is, the
build flow and its gotchas, the architecture (shared 64 KB region, command path,
flash layout), and the editing guardrails. This file does not repeat any of it.

What lives here instead: getting a host machine set up, the commands worth
copy-pasting, and a symptom → fix table for the failures this project actually
produces.

## 1. Host environment setup

- **ARM GNU Toolchain 14.2** — export `PICO_TOOLCHAIN_PATH` to its
  `bin` directory. The `Makefile` uses
  `~/opt/arm-gnu-toolchain-14.2.rel1-x86_64-arm-none-eabi/bin` if it is unset.
- **`atarist-toolkit-docker`** (provides `stcmd`) — required for the m68k
  target. It shells out to `docker run -it`, so it needs a TTY unless
  `STCMD_NO_TTY=1` is set (the build scripts set it for you).
- Git, GNU Make, CMake, Python 3, and a C++ compiler for the host test.
- Optional: a **Raspberry Pi Debug Probe** on the Pico's SWD and UART pins, an
  OpenOCD with `target/rp2350.cfg`, and VS Code with the C/C++ Extension Pack,
  CMake Tools and Cortex-Debug. The main development machine has no probe:
  what `.vscode/launch.json` and `tools/dev/` do over SWD is set up for the
  RP2350, but has not been run on one.

SDK paths — the build scripts set these from the repo if unset, so you only need
them for editor/IntelliSense integration:

```bash
export PICO_SDK_PATH=$REPO_ROOT/pico-sdk
export PICO_EXTRAS_PATH=$REPO_ROOT/pico-extras
export FATFS_SDK_PATH=$REPO_ROOT/fatfs-sdk
```

Debugger-only variables, consumed by `.vscode/launch.json` and
`.vscode/settings.json`:

```bash
export ARM_GDB_PATH=/path/to/arm-none-eabi        # launch.json appends /bin/arm-none-eabi-gdb
export PICO_OPENOCD_PATH=/path/to/openocd/tcl
```

## 2. Common commands

```bash
# The firmware: dist/<UUID>-<version>.uf2, with the clock and voltage it needs
make build
make build BUILD_TYPE=debug      # with DPRINTF output on the UART

# Over Wi-Fi into the cartridge, while the ST shows the setup menu. This
# replaces the firmware on the device: only when its owner asks for it.
python3 tools/upload.py <address>   # only asks which version runs
make upload IP=<address>            # build and send
make send IP=<address>              # send what dist/ holds

# The emulator core on the PC, without hardware: prints the CPC's text screen
tools/host/build.sh
tools/host/build/cpctest cpc6128.rom 600 out.ppm amsdos.rom 'cat|' disc.dsk
CPCTEST_WRITE=1 tools/host/build/cpctest ...   # changes the disc: use a copy

# An empty disc, or a test disc
python3 tools/host/mkdsk.py empty.dsk
python3 tools/host/mkdsk.py hello.dsk --hello

# m68k target only: a quick check that main.s / userfw.s assemble
ST_WORKING_FOLDER=$(pwd)/target/atarist STCMD_NO_TTY=1 stcmd make release

# Inspect the built firmware
$PICO_TOOLCHAIN_PATH/arm-none-eabi-nm rp/build/rp.elf
$PICO_TOOLCHAIN_PATH/arm-none-eabi-objdump -h rp/build/rp.elf
```

The first installation, and the way out when Wi-Fi does not work: take the Pico
2 W out of the cartridge, hold **BOOTSEL** while plugging it into the PC, and copy
the UF2 to the drive `RP2350`. **Never connect USB while the cartridge sits in
the ST.** There is no Booster on the Pico 2 W.

## 3. Troubleshooting

| Symptom | Fix |
| --- | --- |
| `the input device is not a TTY` from `stcmd` | Export `STCMD_NO_TTY=1`. `target/atarist/build.sh` already does this for every call it makes; you only need it when invoking `stcmd` yourself from a non-TTY context (CI, sub-shells, wrappers). |
| `arm-none-eabi-gcc not found` | `PICO_TOOLCHAIN_PATH` is unset or not pointing at the toolchain's `bin` dir. |
| Build stops on missing `CHARACTER_GAP_MS` | Re-add `#define CHARACTER_GAP_MS 700` to `rp/src/include/blink.h`. |
| `ERROR: cartridge code is N bytes; limit is 8192` | The m68k image outgrew its 8 KB budget. Trim `main.s`/`userfw.s` or move data out of the cartridge image into `APP_FREE` / the shared variables. |
| `ERROR: <script>: failed at line N` | The step on that line failed; the real error is printed just above it. Every build script stops at the first failure, and `dist/` is left empty. |
| ``region `RAM' overflowed`` at link time | Static data (`.bss`, `.data`) leaves less than the 19.5 KB heap the link guarantees (`CPC_HEAP_SIZE` in `rp/src/CMakeLists.txt`), or does not fit RAM at all. Move big buffers to the heap or shrink them. |
| No drive, or a drive `RPI-RP2`, with BOOTSEL held | `RPI-RP2` is a Pico or Pico W; the firmware is for the Pico 2 W (`RP2350`). No drive: try another cable, some only supply power. |
| `make upload` cannot connect | The ST must show the setup menu (Wi-Fi is off from **F** on), and the address is the one in its `IP` line. Without one, see `/cpc/wifi.txt` in `README.md`. |
| The CPC reports a write-protected disc | The image has the read-only file attribute, or an earlier write to the SD card failed. In the host test, `CPCTEST_WRITE=1` is missing. |
| The RP resets with a HardFault in deep app code | Probably a stack overflow into core 0's stack guard. `swd.py crash`, and `crash_info_ram` holds the faulting PC; `tools/dev/stackdepth.py` lists the big frames. |
| `ERROR: unknown build type` | The second argument must be `release` or `debug` (any case). |
| `Unable to create '.../.git/modules/<submodule>/index.lock': File exists` | A git process died in that submodule earlier. If none is running, delete the lock and build again. |
| The ST shows garbage but terminal commands still work | `target_firmware.h` is stale: a `stcmd make` run by hand failed and the previous `BOOT.BIN` survived (the build scripts stop on that failure), so the m68k is running against the wrong shared-region addresses. Compare the timestamp of `target/atarist/dist/BOOT.BIN` against the rest of `dist/`. |
| Commands from the ST are dropped or arrive late | Some loop is blocking without draining the ROM3 ring. Every blocking wait needs `chandler_loop()` — see CLAUDE.md > Command path. |
| A `release` build prints nothing on serial | Expected: `DPRINTF` and UART stdio are compiled out unless the build type is `debug`. |
| Local changes inside `pico-sdk/`, `pico-extras/` or `fatfs-sdk/` vanished | `rp/build.sh` re-checks-out the pinned revisions on every build. Never edit the submodules; FatFs config belongs in `rp/src/ff/ffconf.h`. |

## 4. Hard rules

Full guardrails and working style are in `CLAUDE.md`. The two that are
non-negotiable and cheap to violate by accident:

- **Never modify `pico-sdk/`, `pico-extras/` or `fatfs-sdk/`.** They are pinned
  submodules and the build overwrites any local change.
- **Never add AI-tool attribution** to commits, PR descriptions, code comments,
  docs, or any other artifact. No `Co-Authored-By: Claude …`, no "Generated
  with Claude Code / ChatGPT", no "AI-assisted" notes. Write everything as the
  human author.

Keep this file updated as the process evolves so every agent starts with the
latest tribal knowledge.
