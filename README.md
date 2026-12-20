# Amstrad CPC Emulator for the SidecarTridge Multi-device with a Pico 2 W

Play Amstrad CPC games on your Atari ST. This firmware turns the
[SidecarTridge Multi-device](https://docs.sidecartridge.com/sidecartridge-multidevice/)
into an Amstrad CPC 6128 or 664: a Raspberry Pi Pico 2 W in the cartridge
runs the CPC, and the Atari ST shows its picture, plays its sound on the YM2149 and lends it
keyboard and joystick. Disc images come from the cartridge's SD card.

The project is young (see [CHANGELOG.md](CHANGELOG.md)). Many games run,
but not all; the [limits](#what-does-not-work-yet) below say why.

It needs a **Raspberry Pi Pico 2 W** in the cartridge in place of the Pico W
the Multi-device comes with. For the Pico W there is
[sidecart_cpc_emu](https://github.com/volkerm25/sidecart_cpc_emu), a CPC 664
that runs under the Booster. This one is a CPC 6128 with all 128 KB in RAM.
There is no Booster for the Pico 2 W: the firmware runs alone, and to use the
cartridge's other apps you put the Pico W back.

## What you need

- A SidecarTridge Multi-device whose Pico W is in a socket, and an SD card.
- A Raspberry Pi **Pico 2 W** with pin headers. A Pico 2 without the W, a
  Pico or a Pico W does not work.
- A PC and a USB cable for the first installation.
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

The first time, the firmware goes onto the Pico 2 W over USB:

1. Take the Pico 2 W out of the cartridge, or do this before you put it in.
   **Never connect USB while the Pico sits in the cartridge in the ST**: both
   would supply it with power.
2. Download `6a6d47a8-bff2-4cce-bf4c-8a155e1d6c6d-<version>.uf2` from the
   [releases](https://github.com/volkerm25/sidecart_cpc_rp2350/releases), or
   build it yourself (see [For developers](#for-developers)).
3. Hold the Pico's **BOOTSEL** button while you plug in the USB cable. A
   drive named `RP2350` appears on the PC.
4. Copy the `.uf2` file to that drive. The drive disappears, the Pico
   restarts, and after a moment its green LED stays on.
5. Unplug USB. With the ST switched off, put the Pico 2 W into the
   cartridge's socket, the same way round as the Pico W was.
6. Copy the ROM files to the folder `/cpc/roms` of the SD card, and put the
   card into the cartridge. These names work too: `664.rom` for the 664's
   system ROM, `amsdos_0.5.rom` for AMSDOS. The app creates `/cpc` and
   `/cpc/roms` at its first start if they are missing.
7. Switch the ST on. It shows the setup menu; the line `CPC ROMs` says which
   ROMs were found.

Later versions can come [over Wi-Fi](#updates-over-wi-fi), without taking
anything apart. To go back, put the Pico W with the Booster into the socket
again; nothing on it has changed.

At its first start the app copies the ROMs to the cartridge's flash. After
that the CPC runs even without them on the card.

## Updates over Wi-Fi

A new version can come from a PC in the same network, with
the cartridge left in the ST:

1. Once: put a text file `/cpc/wifi.txt` on the SD card and start the app.

   ```
   ssid=My network
   password=secret
   ```

   The app keeps both in its flash, so you can delete the file then. The
   Pico 2 W uses 2.4 GHz networks only.
2. The setup menu shows the address in the line `IP`.
3. On the PC, which needs Python 3 and a copy of this repository:
   `python3 tools/upload.py <address> <file.uf2>` sends a downloaded version;
   `make upload IP=<address>` builds the firmware and sends it. The app
   checks it, installs it and resets the ST. Do not switch off meanwhile: if
   the power fails just then, install the UF2 over USB (BOOTSEL).

The app takes updates only while the setup menu is shown, but then from
anyone in the network. From **F** on, Wi-Fi is off.

## The SD card

```
/cpc/                   disc images and expansion ROMs
/cpc/Some Game.dsk
/cpc/Some Game.rom
/cpc/roms/cpc6128.rom   the CPC ROMs, for one model or both
/cpc/roms/cpc664.rom
/cpc/roms/amsdos.rom
/cpc/states/            saved games (F7), made by the app
/cpc/wifi.txt           your Wi-Fi, for updates (see above)
```

**Discs:** DSK images, standard and extended (EDSK), in drive A. The CPC can
write to them: `SAVE` in BASIC, saved games and high scores change the image
on the card. **Keep a copy of discs you care about**, or protect them: an
image whose file has the read-only attribute (on Windows in the file's
properties) is a write-protected disc for the CPC, and the F10 menu shows
`(read only)` next to its name. **N** in the F10 menu makes an empty disc for
your own files and saved games.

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
| **N** | Make an empty disc (`disc01.dsk`, `disc02.dsk`, ...) and insert it without a reset |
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
uses its disc.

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

### Writing to discs

What the CPC writes is on the SD card about a fifth of a second later, at the
latest when you open the F10 menu, change the disc or press SELECT. Before
you switch the ST off, wait a second after the LED has stopped flickering.

A game that asks for a disc for its saved games, such as The Guild of Thieves,
gets one like this: when it says so, press **F10**, then **N** for a new disc
(next time choose that disc and press **Space**), and then the key the game
waits for. Put the game's disc back with **Space** when it asks for it.

The new discs are formatted already (178 KB, AMSDOS data format). Programs that
format discs work as long as the tracks fit into the image: an image does not
grow, so a 40-track disc cannot become an 80-track one.

If the SD card is full or cannot be written, the message `Disc not saved`
appears and the disc counts as write-protected from then on.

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
- **Drive B.** There is only drive A.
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
- **A menu ignores the digits 1 and 2:** try them on the ST's keypad. On the
  CPC these are other keys (f1, f2), and some intros, French ones above all,
  read only those.
- **A game hangs:** go back to the setup menu and press **C**. It shows
  the Z80's registers and the CPC's text screen; attach that and the
  game's name to a bug report.

## For developers

The app is built on the
[SidecarTridge microfirmware template](https://docs.sidecartridge.com/sidecartridge-multidevice/programming/).
`make build` leaves the firmware in `dist/`, `make upload IP=<address>` also
sends it to the cartridge over Wi-Fi.
`tools/host/build.sh` builds the same emulator core for a Linux PC
(`tools/host/build/cpctest`), to run a ROM, typed text and a disc image
without the hardware; `tools/host/mkdsk.py` makes a test disc or an empty one.
[AGENTS.md](AGENTS.md) describes the build host,
[programming.md](programming.md) the memory shared between the ST and the
cartridge, and [docs/ARCHITEKTUR.md](docs/ARCHITEKTUR.md) (German) the
emulator's design and what was measured on the hardware.

## Credits and licence

The CPC emulation is [Caprice32](https://github.com/ColinPitrat/caprice32)
by Ulrich Doewich, in the version of
[frank-cpc](https://github.com/rh1tech/frank-cpc). It is included
unchanged as a submodule; the app replaces its CRTC with a line-based one
of its own, and gives its disc controller one track at a time (a change
applied at build time). The firmware framework is SidecarTridge's
microfirmware template.

The source code is licensed under the GNU General Public License v3.0;
see [LICENSE](LICENSE). Amstrad's ROMs are not included.
