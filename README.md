# Amstrad CPC Emulator for the SidecarTridge Multi-device

Play Amstrad CPC games on your Atari ST. This microfirmware app turns the
[SidecarTridge Multi-device](https://docs.sidecartridge.com/sidecartridge-multidevice/)
into an Amstrad CPC 6128 or 664: a Raspberry Pi Pico 2 W in the cartridge
runs the CPC, and the Atari ST shows its picture, plays its sound on the YM2149 and lends it
keyboard and joystick. Disc images come from the cartridge's SD card.

The project is young (see [CHANGELOG.md](CHANGELOG.md)) and is in the
store's **Testing** channel. Many games run, but not all; the
[limits](#what-does-not-work-yet) below say why.

## What you need

- A SidecarTridge Multi-device with the Booster firmware and an SD card.
- An Atari ST, STE, Mega ST or Mega STE with a **colour monitor**. The
  CPC's MODE 0 and MODE 1 use the ST's low resolution, MODE 2 its medium
  resolution; with MODE 2 text below a picture the ST changes between them
  on the way down. The app uses only what a plain ST has, so no STE features
  are needed.
- A joystick in the ST's joystick port (port 1, not the mouse port).
- The **CPC ROMs**, which are Amstrad's and not part of this app. Take
  them from your own machine or from an installation of a CPC emulator:
  - `cpc6128.rom` (32 KB): the CPC 6128's operating system followed by
    BASIC 1.1.
  - `cpc664.rom` (32 KB): the same for the CPC 664. One of the two is
    required; with both you can change between the models.
  - `amsdos.rom` (16 KB): the disc operating system. Without it the CPC
    starts, but cannot use discs.

## Installation

The app is in the Testing channel of the
[SidecarTridge Microfirmware Store](https://md-store.sidecartridge.com/?channel=test#atari-st).
To install it from the Booster:

1. Open the Booster's web page and go to **Apps**. Switch to the
   **Testing** channel, find **Amstrad CPC Emulator** and click
   **Download**.
2. Copy the ROM files to the folder `/cpc/roms` of the SD card. These
   names work too: `664.rom` for the system ROM, `amsdos_0.5.rom` for
   AMSDOS. The app creates `/cpc` and `/cpc/roms` at its first start if
   they are missing, so you can also launch it once and then copy the
   ROMs.
3. Launch **Amstrad CPC Emulator** from the Booster.

### Installing by hand

1. Download the release from
   [GitHub](https://github.com/volkerm25/sidecart_cpc_emu/releases):
   `fb38ddf9-d35d-423e-9384-b6d7be6daf43-<version>.uf2`
   and `fb38ddf9-d35d-423e-9384-b6d7be6daf43.json`.
2. Copy both to the `/apps` folder of the SD card. Name the `.uf2` file
   without the version: `fb38ddf9-d35d-423e-9384-b6d7be6daf43.uf2`.
3. Create the folder `/cpc/roms` and copy the ROM files into it, as in
   step 2 above.
4. Put the SD card back, open the Booster (its web page or its menu on the
   ST) and launch **Amstrad CPC Emulator**.

At its first start the app copies the ROMs to the cartridge's flash. After
that the CPC runs even without them on the card.

## Updates over Wi-Fi

On the Pico 2 W a new version can come from a PC in the same network, with
the cartridge left in the ST:

1. Once: put a text file `/cpc/wifi.txt` on the SD card and start the app.

   ```
   ssid=My network
   password=secret
   ```

   The app keeps both in its flash, so you can delete the file then. The
   Pico 2 W uses 2.4 GHz networks only.
2. The setup menu shows the address in the line `IP`.
3. On the PC: `make upload IP=<address>` builds the firmware and sends it;
   `tools/upload.py <address> <file.uf2>` sends a finished one. The app
   checks it, installs it and resets the ST. Do not switch off meanwhile: if
   the power fails just then, install the UF2 over USB (BOOTSEL).

The app takes updates only while the setup menu is shown, but then from
anyone in the network. From **F** on, Wi-Fi is off.

## The SD card

```
/apps/                  the app (see Installation)
/cpc/                   disc images and expansion ROMs
/cpc/Some Game.dsk
/cpc/Some Game.rom
/cpc/roms/cpc6128.rom   the CPC ROMs, for one model or both
/cpc/roms/cpc664.rom
/cpc/roms/amsdos.rom
/cpc/states/            saved games (F7), made by the app
/cpc/wifi.txt           your Wi-Fi, for updates (see above)
```

**Discs:** DSK images, standard and extended (EDSK), in drive A. They are
read only: a program that writes to its disc gets the answer of a
write-protected disc.

**Expansion ROMs:** files of 16 KB, with or without an AMSDOS header, as
they go into a ROM box on a real CPC. A program in several ROMs has one
file for each, `NAME_1.rom`, `NAME_2.rom` and so on, up to four.

## Using it

### The setup menu

When the ST boots with the cartridge, it shows the app's setup menu:

| Key | |
|---|---|
| **F** | Start the CPC on the ST |
| **C** | CPC status (speed, Z80, the text on the CPC's screen) |
| **S** | Settings |
| **E** | Leave to the GEM desktop |
| **X** | Back to the Booster |

The line `CPC ROMs` says which ROMs were found ("6128, 664, AMSDOS") or what is
missing. A short press on the cartridge's SELECT button restarts the app,
for instance after you have copied files to the card.

### Playing

Press **F**: the CPC starts on the ST with BASIC's `Ready`. Press
**F10** for the file menu, which lists the disc images and ROMs in
`/cpc` by name:

| Key | |
|---|---|
| Cursor up / down | Choose |
| Cursor left / right | Page |
| **Return** | Insert the disc or plug in the ROM, reset the CPC and start it |
| **Space** | Insert the disc without a reset (the next disc of a game) |
| **E** | Empty drive A and take the ROMs out (which resets the CPC) |
| **R** | Reset the CPC |
| **M** | Change between CPC 6128 and CPC 664 (which resets the CPC) |
| **T** | Turbo on or off: the CPC runs at twice its speed |
| **Q** | Leave the CPC and return to the desktop |
| **F10** or **Esc** | Close the menu |

The CPC pauses, and is silent, while the menu is open. The line `Speed`
shows how fast it ran in the last two seconds before that: the frames per
second (50 is full speed, 100 with the turbo) and how much of the time the emulation takes. **Return** types
the command that starts the disc, as you would: `RUN"` with the program
that the disc's directory suggests (`DISC` or `DISK` first, then a
`.BAS` file, a BASIC program without an extension, a `.BIN` file), or
`|CPM` for a CP/M disc. If a disc starts some other way, insert it with
**Space** and type the command yourself (`CAT` lists the disc).

For a ROM, **Return** plugs in all parts of the program, whichever you
choose, and types its command, such as `|TETRIS`. If the ROM has several
commands, the CPC stops at `Ready` and you type the one you want. The
ROMs stay in until you start a disc, press **E** or restart the app.

The app remembers the model you choose with **M**. Until you choose, it is
the 6128 if its ROM is there. The 664 has 128 KB too, as with a memory
expansion. **F8** changes to the model a game was saved on.

The green LED on the Pico is on while the app runs and flickers while the CPC
reads its disc.

The turbo shortens the waits in text adventures that load from the disc all
the time. Music, games and the key repeat run twice as fast too. It stays on
until you press **T** again or restart the app.

### Saving and loading a game

**F7** saves the state of the running game: the whole CPC, memory and
chips, as it is at that moment. **F8** puts it back, and the game goes on
from there, for instance before a difficult part. Each game has one saved
state, a file in `/cpc/states` named after the game's disc image or ROM; the next
F7 replaces it. It survives switching off.

The game is the disc you started with **Return** in the file menu; a disc
inserted with **Space** counts as its next one. F8 puts back the disc that
was in drive A when the state was saved. To go on with a game after
switching on, start its disc with **Return** and press F8. A message at
the top of the picture says what happened.

### Keyboard

Keys map to the CPC by the labels of a German ST keyboard: the ST's
`Shift`+`8` types `(`, as printed on the key. The CPC keys the ST lacks:

| ST | CPC |
|---|---|
| Ü, Ö, Ä | `@` (Shift: `\`), `[` (Shift: `{`), `]` (Shift: `}`) |
| `~` key | `^` (Shift: `|`) |
| Esc, Undo | ESC |
| Backspace | DEL |
| Delete, Clr/Home | CLR |
| Insert, Alternate, Help | COPY |
| keypad 0-9, `.`, Enter | f0-f9, f., ENTER (the CPC's keypad, laid out the same) |
| F7, F8 | save and load the game's state |
| F10 | the file menu |

Reset the CPC as on the real one with Control+Shift+Esc.

### Joystick

The ST's joystick is the CPC's joystick 0. A mouse click also counts as
fire.

## What does not work yet

- **CP/M Plus** has not been tried.
- **Writing to discs.** Discs are read only, so games cannot store high
  scores or saved games on them; F7 and F8 save and load any game instead.
  There is no drive B.
- **The picture** has 248 lines: the viewer opens the ST's bottom border,
  which works at 50 Hz; at 60 Hz there are 200. A game that displays still
  more loses the rest, and what it draws into the left and right border is
  cut. The picture has 16 colours
  at a time (the ST's limit; 4 in MODE 2): each frame keeps the border
  colour and the 15 most used colours, and the others show as the nearest
  of them. The CPC's 27 colours map onto the ST's palette.
- **The sound** is the CPC's AY-3-8912 on the ST's YM2149, which is the
  same chip family. The registers are passed on once a frame (50 times a
  second): music and effects play, but sampled sound (speech, digitised
  drums) does not.
- No tapes, no CPC Plus, no snapshot files (`.sna`). PAL (50 Hz) only.

## When something goes wrong

- **"CPC ROMs: no cpc664.rom in /cpc/roms" or "bad …"** in the setup
  menu: check the folder `/cpc/roms` and the file sizes (32 KB, 16 KB),
  then press SELECT.
- **A game hangs:** go back to the setup menu and press **C**. It shows
  the Z80's registers and the CPC's text screen; attach that and the
  game's name to a bug report.

## For developers

The app is built on the
[SidecarTridge microfirmware template](https://docs.sidecartridge.com/sidecartridge-multidevice/programming/).
`make release` builds the release (`dist/`), `make deploy` a release build
with the development UUID for a Booster in development mode.
`tools/host/build.sh` builds the same emulator core for a Linux PC
(`tools/host/build/cpctest`), to run a ROM, typed text and a disc image
without the hardware; `tools/host/mkdsk.py` makes a test disc.
[AGENTS.md](AGENTS.md) describes the build host,
[programming.md](programming.md) the memory shared between the ST and the
cartridge, and [docs/ARCHITEKTUR.md](docs/ARCHITEKTUR.md) (German) the
emulator's design and what was measured on the hardware.

## Credits and licence

The CPC emulation is [Caprice32](https://github.com/ColinPitrat/caprice32)
by Ulrich Doewich, in the RP2040 version of
[frank-cpc](https://github.com/rh1tech/frank-cpc). It is included
unchanged as a submodule; the app replaces its CRTC with a line-based one
of its own, and gives its disc controller one track at a time (a change
applied at build time). The firmware framework is SidecarTridge's
microfirmware template.

The source code is licensed under the GNU General Public License v3.0;
see [LICENSE](LICENSE). Amstrad's ROMs are not included.
