# Amstrad CPC 664 auf dem SidecarTridge Multi-device – Architektur

Stand 2026-12-19, v0.2.0. Drittes Projekt nach `sidecart_c64_emu` und
`sidecart_800xl_emu` (Nachbarordner unter `~/prj/`); deren `docs/ARCHITEKTUR.md`
enthalten die Messungen und Entscheidungen zur ST-Ein-/Ausgabe, die hier weiter gelten.

## 1. Konzept (wie C64 und 800XL)

- Der RP2040 (250 MHz, 1,15 V) emuliert den CPC auf **core 1**. Core 0 bedient das
  Template: Cartridge-Bus zum ST, Befehle, SD-Karte, Setup-Menü.
- Der Atari ST (einfacher ST, keine STE-Funktionen) zeigt nur das Bild, spielt den Ton
  auf dem YM2149 und liefert Tastatur und Joystick.
- Grundlage ist `md-microfirmware-template` v1.3.0 (Remote `template`). App-UUID
  `fb38ddf9-d35d-423e-9384-b6d7be6daf43`, Dev-UUID wie immer `44444444-…`.
- Wi-Fi bleibt aus (`CPC_NO_WIFI`, lwIP-Pools minimal), weil das RAM gebraucht wird.

## 2. Der Kern: Caprice32 aus frank-cpc

- Submodul `third_party/frank-cpc` (github.com/rh1tech/frank-cpc, GPL v3, flach
  geklont), **nie direkt ändern**. Das verschachtelte Submodul `frank-sdk` wird nur
  mitgeklont, nicht gebaut.
- frank-cpc ist für den **RP2350** mit 8 MB PSRAM gebaut (504 MHz, ~10 ms pro Frame).
  Genutzt wird nur der Kern `src/cap32/`: `z80.cpp`, `cap32.cpp` (Gate Array, PPI,
  I/O, Banking), `crtc.cpp`, `psg.cpp` (nur die AY-Register; Synthese aus mit
  `CPC.snd_enabled = 0`), `fdc.cpp`, `disk.cpp`, `tape.cpp` (z80.cpp ruft hinein),
  `asic.cpp` (CPC Plus, von cap32.cpp referenziert).
- Nicht gebaut: `cpc_adapter.cpp` (PSRAM, frank-sdk-Video/-Ton), `crtc.cpp`
  (ersetzt durch den eigenen zeilenweisen CRTC `rp/src/cpc/cpccrtc.cpp`, Abschnitt 6),
  `src/frank/`, IPF/capsimg, Cartridges, Dandanator, Multiface II.
- **`rp/src/cpc/cpcmachine.cpp`** ersetzt `cpc_adapter.cpp`: definiert die globalen
  Strukturen des Kerns (`CPC`, `CRTC`, `GateArray`, …), Stubs für Dandanator/MF2/
  Cartridge/Tape-Fastload, und legt `pbRAM` auf `ram_shadow` (z80.cpp). frank-cpc
  schreibt jedes RAM-Byte in den SRAM-Schatten *und* ins PSRAM; hier ist beides
  dasselbe Array, die 64 KB CPC-RAM kosten also 64 KB.
- `rp/src/cpc/shim/psram_allocator.h` ersetzt den gleichnamigen frank-cpc-Header
  (crtc.cpp bindet ihn ein, benutzt ihn aber nicht).
- Disc-Laufwerke: `t_drive` hält eine ganze Diskette (~168 KB). Statt dessen ein
  Track-Cache (`cpcdisk.cpp`, Abschnitt 6c); AMSDOS ist eingeblendet.
- Ton: die Synthese des Kerns (`psg.cpp`) läuft nicht (`CPC.snd_enabled = 0`); nur
  seine Register werden zum ST gereicht (Abschnitt 6d).

## 3. Dateien und ROMs

- `rp/src/cpc/cpcroms.c`: ROMs von der SD-Karte `/cpc/roms/` in den Flash-Bereich
  `CPCROMS_FLASH` (0x10113000, 52 KB, oberes Ende von `ROM_TEMP`): OS, BASIC, AMSDOS
  je 16 KB, dann ein Deskriptor-Sektor (zuletzt geschrieben). `cpc664.rom` (32 KB, OS
  + BASIC) Pflicht, `amsdos.rom` (16 KB) optional. Danach läuft der CPC auch ohne
  Karte. `CPC_ROMS_IN_RAM=1` legt das untere ROM (OS) ins RAM – noch nicht gemessen.
- Amstrad-ROMs sind nicht im Repo. frank-cpc liefert sie in `sdcard/cpc.zip` mit
  (Ordner `cpc/rom/`). Zum Testen liegen Kopien in `sdcard/cpc/roms/` (gitignored).
  Offene Frage: Amstrad hat die Weitergabe der CPC-ROMs mit Emulatoren erlaubt; prüfen,
  ob wir sie dann mitliefern dürfen.

## 4. Speicher (Build nach Phase 2)

- Flash: Binary endet bei 0x1004EC10 (~315 KB).
- RAM (192 KB bis 0x20030000):
  - `.data` endet bei 0x200038A0 (14,2 KB, darin CRTC ~2 KB und Zeilenumwandler
    ~1,5 KB). Damit liegt das 16-KB-ausgerichtete `commRing` bei 0x20004000 (in
    Phase 0, mit crtc.cpp: `.data` 24,7 KB, `commRing` bei 0x20008000). **Nur noch
    ~1,9 KB bis zur Klippe:** wächst `.data` über 0x20004000, rückt alles 16 KB höher.
    Der Umwandler ist deshalb mit -O2 gebaut (bei -O3 4 KB, über der Klippe).
  - Seit 2026-12-19 dazu `pageData` (16 KB, eine Seite des zweiten 64-KB-Blocks eines
    6128): `.bss` bis 0x2002AEC4, `.data` bis 0x20003B50, Heap-Minimum auf 19,5 KB
    gesenkt, real ~21 KB. Die Zahlen darunter sind von davor. `cpcmachine.cpp` fängt
    dafür jedes OUT des Z80 ab (`--wrap` auf `z80_OUT_handler`) und blendet die Seite
    bei den RAM-Konfigurationen 4-7 in &4000-&7FFF ein; 1-3 wirken wie beim 664.
  - Die drei anderen Seiten liegen in `/cpc/extra.ram` auf der SD-Karte (`cpcpages.c`).
    Beim Wechsel wartet core 1, core 0 schreibt die alte Seite (nur wenn ihre Prüfsumme
    sich geändert hat) und liest die neue. Gemessen im Host-Test: Tetris 95 benutzt alle
    vier, im Spiel aber nur Seite 4. Programme, die ständig zwischen Seiten wechseln,
    werden langsam. Magnetic Scrolls' Spiele brauchen zusätzlich das 6128-ROM (sie
    rufen &BD5B, KL RAM SELECT, auf dem 664 der Zeileneditor).
  - `.bss` bis 0x20026C14 (Phase 4: +11 KB, Track-Puffer 8 KB, Track-Struktur,
    FatFs-Datei; darin `ram_shadow`, 64 KB CPC-RAM, die
    Zeilenaufzeichnung `video`, 1,7 KB, und die Tabellen des Umwandlers, ~4 KB).
  - Heap 24 KB (`CPC_HEAP_SIZE` in `rp/src/CMakeLists.txt`, Template-Spitze 13,1 KB
    gemessen), danach ~24 KB frei (Phase 0: 12,6 KB).
- Sparpotenzial: `asic.cpp` .bss 5,5 KB (CPC Plus, unnötig).
- **Linkerskript** (`rp/src/memmap_rp.ld`): frank-cpc markiert Z80, CRTC, PSG und
  I/O als `.time_critical.*` (→ RAM). Bei -O3 ist der Z80-Code allein ~104 KB.
  Deshalb holt die `.text`-Regel `.time_critical.z80/.cap32/.psg` in den Flash.
  Der eigene CRTC liegt in `.time_critical.cpccrtc` und damit im RAM.
- Flash schreiben nur mit gestopptem core 1 (`cpchost_stop`), wie bei C64/800XL.

## 5. Messungen

Auf dem Gerät (Setup-Menü `C`), 250 MHz, CPC 664 am BASIC-Prompt, ohne AMSDOS:

| Build | fps | Last | schlechtester Frame | CRTC / Rest pro Frame |
|---|---|---|---|---|
| Alles aus dem Flash | 27,1 | 184 % | 215 % | |
| crtc.cpp im RAM | 32 | 157 % | 186 % | 23,7 / 7,8 ms |
| eigener CRTC, erste Fassung | 44,2 | 113 % | | 9,5 / ~13 ms |
| eigener CRTC (Phase 1) | **50,0** | **47 %** | **56 %** | **1,9 / 7,6 ms** |
| mit Bild, Umwandler pro Pixel | 50,0 | 78 % | 81 % | 8,5 ms |
| mit Bild (Phase 2) | **50,0** | **44 %** | **47 %** | **1,8 ms** |

Die erste Fassung des eigenen CRTC war langsam, weil GCC das Zeilenende in
`crtc_cycle` eingebettet hatte: jeder Aufruf lud ~20 CRTC-Felder in einen
220-Byte-Stackrahmen. Jetzt ist der Normalfall (nächstes Ereignis nicht erreicht)
12 Befehle, alles andere steht in der `noinline`-Funktion `passEvents`. Die 1,9 ms
enthalten die Messung selbst (SysTick und `--wrap` bei jedem Aufruf).

Aufteilung (CRTC im RAM; `crtc_cycle` per `-Wl,--wrap=_Z10crtc_cyclei` umgeleitet
und mit dem SysTick von core 1 gezählt, siehe `cpchost.c`):
**CRTC 23,7 ms pro Frame, Rest (Z80, I/O) 7,8 ms.** Ein CPC-Frame hat 19.968 µs.

Auf dem PC (`tools/host`, gprof): 71 % `crtc_cycle`, 26 % `z80_execute`. Das
Pixel-Rendern des CRTC abgeschaltet spart nur ~3 % – teuer ist das taktgenaue
Zählwerk selbst. `crtc_cycle` wird nach jedem Z80-Befehl aufgerufen (~6.800-mal pro
Frame) und läuft pro Aufruf über jede CPC-Mikrosekunde (~20.000 Durchläufe pro Frame,
auf dem M0+ ~300 Takte je Durchlauf).

**Folgerung (Phase 0):** Der Z80 (39 % eines Frames, sogar aus dem Flash) ist kein
Problem. Der CRTC von Caprice32 ist für den RP2040 zu teuer.

## 6. Eigener zeilenweiser CRTC + Gate Array (Phase 1, erledigt)

Umgesetzt in `rp/src/cpc/cpccrtc.cpp`/`.h`; `crtc.cpp` wird nicht mehr gebaut, die
Datei definiert alle Symbole, die der Rest des Kerns von dort braucht. Die Zähler
stehen in denselben `t_CRTC`-Feldern, die die Registerschreibzugriffe in cap32.cpp
benutzen (R7 startet VSYNC dort sofort). Ereignisse pro Zeile: HSYNC-Ende (R2+R3,
Gate-Array-Zähler, Interrupt, Moduswechsel) und Zeilenende (R0). Das Frame endet
wie bei Caprice32 per Monitor-Logik (VSYNC nach > 295 Zeilen, sonst nach 351).
Aufgezeichnet werden Zeilen ab Zeile 72 nach VSYNC-Beginn (`CPCVIDEO_FIRST_LINE`):
CRTC-Adresse, Rasterzeile, Modus, Breite (R1, 0 = Rand) und ein Index auf bis zu 32
Paletten-Schnappschüsse pro Frame (übernommen am Zeilenanfang).

Seit v0.3.0 sind es 248 Zeilen, so viele zeigt der ST mit offenem unterem Rand (Abschnitt
6a). Das Fenster folgt dem Bild (`fitWindow`): bleiben erste und letzte angezeigte Zeile 10
Frames gleich und beginnt das Bild über Zeile 72, beginnt das Fenster dort (Arkanoid und
Tetris 95 zeigen 256 Zeilen). Was nicht passt, fällt zu drei Vierteln unten weg. Endet ein
Frame vor dem Fenster, folgen Randzeilen. Verworfen: hohe Bilder auf 200 Zeilen stauchen,
Schriften wurden unleserlich.

Geprüft auf dem PC (`tools/host/build.sh` baut `cpctest` mit dem eigenen und
`cpctest_ref` mit Caprice32s CRTC; beide messen über `--wrap` Frame-Längen,
Interrupt-Abstände und -Phase): Frames 19.964–19.972 µs, Interrupts alle
3.324–3.332 µs, Phase im Frame auf 1–3 µs gleich, BASIC-Startbild pixelgleich.
Noch nicht geprüft: Moduswechsel und Rasterfarben (braucht Eingabe, Phase 3).

Ursprüngliche Planung:

Ziel: CRTC-Anteil von 23,7 ms auf ~1 ms, also ~9 ms pro Frame (~45 % Last).

- Rechnet **pro Rasterzeile** (alle R0+1 µs, normal 64), nicht pro µs. Pro Z80-Befehl
  nur Zyklen aufsummieren; erst bei vollendeter Zeile den Zeilenschritt ausführen.
- Zeilenschritt: Rasterzähler (C9 bis R9), Zeichenzeilen (C4 bis R4, dann vertikale
  Anpassung R5), VSYNC bei C4 == R7 für R3>>4 Zeilen (0 → 16), Display-Enable
  (C4 < R6), MA am Bildanfang aus R12/R13, je Zeichenzeile MA += R1.
- Gate-Array-Interrupt: bei jedem HSYNC `GateArray.sl_count++`, bei 52 →
  `z80.int_pending = 1`, Zähler 0; zwei HSYNCs nach VSYNC-Beginn Zähler zurück (bei
  ≥ 32 vorher Interrupt). Die Z80-Seite (Bestätigung, Bit 5 löschen) steht schon in
  `z80.cpp` (Zeile ~969) und `cap32.cpp` (~436).
- `CRTC.flag_invsync` setzen/löschen (PPI Port B Bit 0, `cap32.cpp` ~331).
  `VDU.frame_completed = 1` am Bildende (z80_execute gibt dann `EC_FRAME_COMPLETE`).
- Moduswechsel (`GateArray.requested_scr_mode`) beim HSYNC übernehmen.
- **Bild:** pro sichtbarer Zeile Startadresse, Modus und ggf. geänderte Palette
  merken; core 0 wandelt direkt aus dem CPC-RAM in ST-Bitplanes (MODE 1 → ST Low-Res
  2 Planes, MODE 0 → Low-Res 4 Planes mit Pixelverdopplung, MODE 2 → ST Mid-Res).
- **Einbau ohne Submodul-Änderung:** `--wrap=_Z10crtc_cyclei` leitet die Aufrufe aus
  z80.cpp schon heute um (`cpchost.c`). Der eigene CRTC übernimmt dort, statt
  `__real_…` aufzurufen. Was crtc.cpp sonst für den Rest des Kerns liefert und
  ersetzt oder beibehalten werden muss (aus `nm`):
  - cap32.cpp: `crtc_init`, `crtc_reset`, `crtc_update_r3`, `update_skew`,
    `crtc_recompute_next_event`, `crtc_update_palette_cache`, `CharMR1/2`, `flags1`,
    `new_dt`, `crtc_type` (Registerschreibzugriffe R0–R17 laufen über
    `z80_OUT_handler` in cap32.cpp, ab ~Zeile 377).
  - asic.cpp (nur CPC Plus): `palette_byte`, `active_halfwidth_lut`,
    `crtc_active_display_offset`, `crtc_sl0_scrln`.
  - Variante: crtc.cpp ganz weglassen und diese Symbole selbst definieren, oder
    crtc.cpp gelinkt lassen (Init/Register) und nur `crtc_cycle` ersetzen.
- **Prüfen auf dem PC:** `tools/host` mit beiden CRTCs: gleiches Bild nach dem Boot,
  gleiche Interrupt-Abstände (Z80-Zyklen zwischen `int_pending`), gleiche
  Frame-Länge. Danach erst aufs Gerät.
- **Preis:** Effekte innerhalb einer Zeile (Farb-/Moduswechsel mitten in der Zeile,
  Overscan-/Rupture-Tricks mancher Demos) gehen verloren. Spiele mit Rasterfarben pro
  Zeile funktionieren.

## 6a. Bild zum ST (Phase 2, erledigt)

- **Transport** (`rp/src/cpc/cpcscreen.c`, Layout `cpcwindow.h`): der CRTC ruft für
  jede der 200 Fensterzeilen am Zeilenanfang einen Hook, `cpchost.c` hängt
  `cpcscreen_postLine` ein (Inter-Core-FIFO, inline, aus dem RAM). Core 0 wandelt
  im FIFO-Interrupt direkt aus dem CPC-RAM in ST-Bitplanes mit Zeilenstempel um;
  das Frame-Ende geht durch denselben FIFO.
- **Fenster** (ab `APP_FREE`): Bild 32.000 B, FRAME, REZ (0 Low, 1 Mid), Palette,
  Stempel 400 B, YM 12 B (stumm), QUIT, BOOT_ID.
- **Modi:** MODE 0/1 → ST Low-Res (MODE 0 Pixel doppelt). Ein Frame nur aus MODE 2 →
  ST Mid-Res (640 Pixel, Entscheidung aus dem Vorframe); in einem Low-Res-Frame zeigt
  ein MODE-2-Pixelpaar als ein Pixel (gesetzt, wenn eines gesetzt ist). Die
  Zeilenlage folgt R2 (`CPCVIDEO_STANDARD_HSYNC` 46 = Spalte 0), Zeichen außerhalb
  von R1 sind Rand.
- **Farben:** CPC-Stufen 0/50/100 % → ST 0/4/7. ST-Farbe 0 (= ST-Rand) ist der
  CPC-Rand, die übrigen 15 (Mid: 3) die meistgenutzten Hardwarefarben des Vorframes
  (Low-Res: Zahl der Zeilen, die eine Farbe nutzen; Mid-Res: Pixel). Farben, die im
  Satz bleiben, behalten ihren Index. Rasterfarben sind exakt, solange ein Frame ≤ 16
  Farben nutzt.
- **Tempo:** Die erste Fassung wandelte Pixel für Pixel (~30 µs pro Zeile). Core 1
  meldet die Zeilen schneller als Echtzeit, der FIFO (8 Plätze) lief voll und core 1
  wartete: Last 78 %, „CRTC“ 8,5 ms (die Messung enthält die Hooks). Jetzt baut der
  Umwandler pro Modus und Stiftfarben eine Tabelle Byte → Bitplane-Bits der 4 Pixel
  (nur bei Änderung neu), ein Byte kostet zwei Tabellenzugriffe.
- **Viewer** `target/atarist/src/userfw.s` vom 800XL: läuft aus dem ST-RAM, zwei eigene
  Bildschirme, kopiert nur gestempelte Zeilen, setzt im VBL Auflösung und Palette,
  ACIA-Handler schickt die Tastenmatrix (`CPCINPUT_CMD` $6401), YM-Register im VBL.
  Seit v0.3.0 mit offenem unterem Rand, wie beim 800XL: Timer B zählt die Zeilen des
  Shifters, am Ende von Zeile 199 schaltet der Handler kurz auf 60 Hz (`ovs_timerb`).
  Bei 60 Hz bleibt es bei 200 Zeilen. Verlassen mit F10
  (`cpcinput.c` zählt QUIT hoch), Boot-ID → ST-Reset ins Setup-Menü nach RP-Neustart.
  BOOT.BIN 4.160 Byte.
- **Prüfen auf dem PC:** `cpctest` lässt den Umwandler laufen und dekodiert das Fenster
  (640×200); der fünfte Parameter tippt Text über die CPC-Tastaturmatrix. BASIC-Start,
  `MODE 0`/`BORDER`/`INK`, `MODE 2` und `PEN`/`INK` in MODE 1 sind (auf ST-Stufen
  gerundet) pixelgleich mit `cpctest_ref`. Auf dem Gerät: Startbild korrekt, F10 geht
  zum Desktop. MODE 0/2 auf dem Gerät erst mit Tastatur (Phase 3).

## 6b. Tastatur und Joystick (Phase 3, erledigt)

- `rp/src/cpc/cpckeymap.c` (rein, auch im Host-Test): ST-Tastenzustand (16 Byte, ein
  Bit pro Scancode, vom Viewer per `CPCINPUT_CMD`) → CPC-Matrix (Zeilen 0–9, Bit 0 =
  gedrückt). `cpcinput.c` ruft sie bei jeder Änderung und schreibt über
  `cpcmachine_setKeys` in `keyboard_matrix` (core 0 schreibt, core 1 liest, byteweise).
- **Nach aufgedrucktem Zeichen** (deutsche ST-Tastatur), mehrere Tasten zugleich. Jede
  ST-Taste hat einen CPC-Eintrag ohne und mit ST-SHIFT, jeweils mit CPC-SHIFT an oder
  aus (ST SHIFT+7 → CPC `/` ohne SHIFT, ST `+` → CPC SHIFT+`;`). Die CPC-SHIFT-Taste
  folgt der zuletzt gedrückten gehaltenen Taste, sonst den ST-SHIFT-Tasten. Mit CTRL
  zählt der ungeshiftete Eintrag und die ST-SHIFT.
- Belegung: Ü/Ö/Ä → `@ [ ]` (SHIFT `\ { }`), `~` → `^` (SHIFT `|`), Backspace → DEL,
  Entf und Clr/Home → CLR, Einfg/Alternate/Help → COPY, Esc und Undo → ESC,
  Ziffernblock → CPC-Ziffernblock (f0–f9, f., ENTER, gleiche Anordnung), Ziffernblock
  `- + * / ( )` → die Zeichen. Joystick-Port (und Maustasten als Feuer) → Joystick 0
  (Zeile 9; Feuer Bit 4 = Pin 6, wo ein Ein-Knopf-Joystick sein Feuer hat und was
  Spiele lesen; anfangs Bit 5, der zweite Knopf: in BASIC ging es, in Spielen
  nicht). F10 verlässt den Viewer; Reset wie am CPC mit CTRL+SHIFT+ESC.
  ST-F1–F9 sind frei für spätere Emulator-Funktionen (Disc-Menü).
- Geprüft: Host-Test tippt über ST-Scancodes durch die Abbildung,
  `print "ab/()=?+*,;.:-_<>#'!$%&@[]{}^\yz"` kommt richtig an. Auf dem Gerät:
  Tippen, MODE 0/1/2 (Mid-Res-Umschaltung), BORDER/INK, Programm mit RUN und ESC,
  Cursor und COPY funktionieren; 50 fps, 45 % Last. (Seit Phase 4 öffnet F10 das
  Dateimenü, Q darin verlässt den Viewer.)
- **SHIFT-Nachlauf** (Phase 5 gefunden): Die CPC-Firmware nimmt eine neue Taste mit
  dem SHIFT-Zustand des vorigen Scans. ST SHIFT+`,` → CPC `;` (ohne SHIFT) kam deshalb
  als `+`. Muss eine neue Taste den CPC-SHIFT lösen, gibt `cpckeymap_apply` erst die
  Matrix ohne SHIFT und ohne die Taste zurück (Rückgabe true), `cpcinput_poll` holt
  die Taste nach `CPCKEYMAP_HOLD_MS` (40 ms) nach. SHIFT *drücken* zugleich mit der
  Taste geht (ST `+` → CPC SHIFT+`;`). Der Host-Test tippt jetzt wie ein Mensch
  (SHIFT 3 Frames vorher) und hatte den Fehler damit nachgestellt.

## 6c. Discs (Phase 4, erledigt)

- **Track-Cache statt `t_drive`:** `fdc.cpp` holt einen Track nur an einer Stelle
  (6-mal dieselbe Zeile `active_track = &active_drive->track[...][side];` am Anfang
  jedes Befehls). `rp/src/cpc/patch_fdc.cmake` schreibt beim Build eine Kopie, in der
  dort `cpcdisk_track(drive, track, side)` steht (Submodul unverändert; Host-Build
  genauso). `driveA_p`/`driveB_p` zeigen auf Speicher nur für die Felder vor dem
  Track-Array (`offsetof(t_drive, track)`). Ein Track (8 KB Puffer inkl.
  Track-Header, größere werden abgeschnitten, der FDC läuft darin im Kreis) liegt im
  RAM.
- **Laden:** core 1 meldet den Wunsch (volatile Zustand 1/2, `__dmb`) und wartet
  aktiv; core 0 liest ihn in `cpcdisk_poll` aus der Hauptschleife (`f_lseek`/`f_read`,
  Image bleibt offen). DSK (eine Trackgröße, Header 0x32) und EDSK (Größe pro Track ab
  0x34, Sektorgrößen im Track-Header) wie frank-cpc `load_dsk`.
- **Schreiben** (Fassung für den Pico 2 W): `patch_fdc.cmake` meldet jeden geschriebenen Sektor
  mit `cpcdisk_written`. Core 1 ändert nur den Track-Puffer, core 0 schreibt ihn auf die Karte
  (`cpcdisk_flush`): 200 ms nach dem letzten Sektor, sofort vor dem nächsten Track, im F10-Menü, beim
  Discwechsel, bei Q und SELECT. Formatieren (`cpcdisk_format`) ersetzt Caprice32s `new`/`delete` und
  bleibt im Platz, den der Track im Image hat; was nicht passt, wird abgelehnt.
  Schreibgeschützt sind Images mit Nur-Lesen-Attribut und jedes nach einem Schreibfehler.
  `cpcdisk_create` legt eine leere Disc an (Taste N). Laufwerk B bleibt leer.
- **Menü** (`cpcmenu.c`, wie 800XL): F10 pausiert core 1 zwischen zwei Frames
  (`cpchost_setPaused`, bedient dabei offene Track-Wünsche), zeigt `.dsk` und `.rom` aus `/cpc`
  als Text mit dem CPC-Zeichensatz (`cpcscreen_showText`: Low-Res, Farbe 1 auf 0,
  eigener Frame-Stempel; der nächste CPC-Frame überschreibt es, weil die Zeilen sich
  unterscheiden). RETURN: einlegen, Reset, Autostart; SPACE: nur einlegen; E, R, Q,
  F10/Esc. Tasten kommen als Queue aus `cpcinput.c`; im Menü sieht der CPC keine.
- **Autostart:** `cpcdisk_autorun` wie frank-cpc `cpc_disk_autorun` (Format am ersten
  Sektor-ID, Verzeichnis 64 Einträge, DISC/DISK > .BAS > BASIC ohne
  Endung laut AMSDOS-Kopf > .BIN > ohne) → `RUN"NAME`
  oder `|CPM`. `cpcautotype.c` tippt das nach dem Reset (`cpcmachine_reset` =
  `emulator_reset`) ab Frame 100, je Taste 2 Frames gedrückt, 2 los, über
  `cpckeymap_char` (Zeichen → CPC-Matrix).
- Test-Disc ohne Amstrad-Software: `tools/host/mkdsk.py` (Datenformat, 40 Tracks,
  `--hello`: ASCII-BASIC über zwei Tracks, `--extended`: EDSK).
- Geprüft: Host (`cpctest … amsdos.rom - hello.dsk`) startet `RUN"HELLO`, lädt über
  zwei Tracks, DSK und EDSK, `cat` listet. Auf dem Gerät: Menü, Autostart, Q; 50 fps,
  54 % Last.

## 6d. Ton (Phase 5, erledigt)

- `rp/src/cpc/cpcsound.c` (rein, auch im Host-Test): nach jedem Frame liest core 1 die
  AY-Register 0–13 (`cpcmachine_getAy`, `PSG.RegisterAY.Index`) und schreibt sie
  umgerechnet ins Fenster (`CPCWINDOW_YM_OFFSET`, jetzt 16 Byte: YM-Register 0–13,
  ein Zähler, ein Füllbyte). AY 1 MHz, YM 2 MHz: Ton-, Rausch- und Hüllkurvenperiode
  verdoppelt (0 zählt als 1), begrenzt auf 4095/31/65535. Mixer, Lautstärken
  (Bit 4 = Hüllkurve) und Form unverändert.
- **R13** (Hüllkurvenform) startet die Hüllkurve bei jedem Schreiben neu, also nur
  schreiben, wenn der CPC es tat. `psg.cpp` setzt `PSG.FirstPeriod` beim Schreiben von
  R13; sonst setzt es nur der Synthesizer zurück, der hier nicht läuft. Also: Flag am
  Frame-Ende lesen und löschen = „R13 geschrieben“ (kein Patch, kein `--wrap`). Der
  Zähler im Fenster steigt dann; der Viewer liest erst den Zähler, dann R13, das RP
  schreibt in umgekehrter Reihenfolge.
- Viewer (`userfw.s`, `ym_vbl` im VBL-Queue, läuft aus der RAM-Kopie): Register 0–12
  bei jedem VBL (R7 behält die Port-Richtungsbits des ST), R13 nur bei neuem Zähler
  (`ym_env_seen`, beim Start auf Zähler−1, damit die Form einmal geschrieben wird).
- Pause (Dateimenü): `cpchost_setPaused` schreibt Mixer aus und Lautstärken 0 ins
  Fenster; der nächste Frame stellt den Ton wieder her.
- Grenze: einmal pro VBL (50 Hz). Mehrfach pro Frame geänderte Register (Samples über
  die Lautstärke) fehlen; dafür bräuchte es wie beim C64 MFP Timer A.
- Geprüft: Host `SOUND 1,284,300,15` → YM-Periode 0x238, Lautstärke 15, Mixer 0x3E;
  `ENV 1,=10,500:SOUND 2,100,300,0,1` → Periode 1000, Form 10, Kanal B Hüllkurve,
  Zähler 1. Auf dem Gerät: SOUND, Hardware-Hüllkurve, Spielmusik klingen gut, im Menü
  still; Joystick geht; 50 fps, 46 % Last.

## 6e. Spielstände (F7/F8)

- F7 sichert den ganzen CPC nach `/cpc/states/<Disc-Image>.cps`, F8 lädt ihn, wie beim
  800XL. `cpcmenu.c` (Tasten, Name des Spiels, Meldung), `cpchost.c` (Datei: Kopf mit
  Kennung, Größe und Name der eingelegten Disc, dann ~66 KB Zustand und 16 KB je
  benutzter Seite des zweiten 64-KB-Blocks),
  `cpcmachine.cpp` `transferState` (eine Feldliste für beide Richtungen),
  `cpccrtc.cpp` `cpcvideo_state`. Keine Zeiger in der Datei; sie ist ein Abbild der
  Strukturen: ändern diese sich, passt die Größe nicht mehr („State from another
  version“). Ändern sich Felder bei gleicher Größe, `STATE_MAGIC` hochzählen.
- Nicht während einer Sektorübertragung (die Zeiger des FDC stehen dann im
  Track-Puffer): `cpcmachine_canSaveState`, F7 wartet bis zu 25 Frames auf eine Lücke.
- Geschrieben wird `state.tmp`, erst danach ersetzt sie den alten Stand.
- Die Meldung (`cpcscreen_setMessage`) belegt 2 s lang die ersten 8 Bildzeilen, mit der
  hellsten und der dunkelsten Farbe der Palette.
- Test auf dem PC: `CPCTEST_STATE=n cpctest …` sichert nach Frame n, läuft weiter, lädt
  und vergleicht RAM, Register, Bild und Ton nach denselben Frames.

## 6f. Erweiterungs-ROMs

- RETURN auf einer `.rom`-Datei im Dateimenü: `cpchost_plugRoms` liest die Datei (16 KB,
  mit oder ohne 128 Byte AMSDOS-Kopf) und ihre Geschwister `_1`…`_4` in das RAM des
  angehaltenen CPC, schreibt geänderte Sektoren nach `CPCPLUG_FLASH` (0x10103000, 64 KB)
  und steckt sie auf die ROM-Nummern ab 1. Dann Reset; `cpcplug_command` sucht in der
  Namenstabelle das einzige tippbare Kommando, `cpcautotype` tippt es.
- core 1 wartet während einer Pause in einer Funktion im RAM (`waitWhilePaused`), deshalb
  darf core 0 dann den Flash schreiben.
- Pacmania und Rick Dangerous sind mit ROM-GEN 1.16 gemacht. Deren Lader springt für ein
  BASIC-Programm in die Ausführungsschleife des BASIC-ROMs; für den 664 steht dort &DD65
  statt &DE65 (dorthin springen RUN und GOTO). `cpcplug_prepare` ändert das Byte und die
  Prüfsumme im letzten Byte.
- Test auf dem PC: `CPCTEST_ROMS=a_1.rom,a_2.rom cpctest …`.

## 7. Phasenplan

0. **Machbarkeit** – erledigt: Kern auf core 1, ROMs von SD in Flash, Messung im Menü
   `C`, Text-Erkennung des MODE-1-Bildschirms (`cpcmachine_getTextRow`), Host-Test.
1. **Eigener CRTC/Gate Array** pro Zeile (Abschnitt 6) – erledigt, 50 fps bei 47 %
   Last.
2. **Bild zum ST** (Abschnitt 6a) – erledigt, 50 fps bei 44 % Last.
3. **Eingabe** (Abschnitt 6b) – erledigt.
4. **Discs** (Abschnitt 6c) – erledigt: Track-Cache, AMSDOS, DSK/EDSK von SD
   (beim RP2040 schreibgeschützt), Dateimenü, `RUN"` automatisch. Offen: Laufwerk B.
5. **Ton** (Abschnitt 6d) – erledigt, einmal pro VBL. Offen: mehrfach pro Frame
   (MFP Timer A wie beim C64) für Sample-Wiedergabe.
6. **Release v0.1.0** – README, CHANGELOG, Icon, Version, `/cpc` und `/cpc/roms`
   werden angelegt. Store: nur im **Test-Kanal**. Der gemeinsame Katalog
   `volkerm25/sidecartridge-apps` schreibt dafür neben `apps.json` (stable: C64,
   800XL) ein `apps-test.json` (dieselben plus `TEST_SOURCES`, hier der CPC); der
   Test-Kanal-Eintrag von STarious im Store zeigt auf `apps-test.json`. Für stable
   die CPC-URL in `merge_apps.py` von `TEST_SOURCES` nach `SOURCES` verschieben.
7. **v0.2.0** – Spielstände (Abschnitt 6e), eine 6128-Speicherseite (Abschnitt 4),
   R6 wie beim echten CRTC, Autostart von BASIC-Programmen ohne Endung.
8. **v0.3.0** – Erweiterungs-ROMs (Abschnitt 6f), alle vier 6128-Seiten (Abschnitt 4),
   hohe Bilder (Abschnitt 6).

## 8. Gelernte Lektionen (aus C64/800XL, gelten weiter)

- RAM-Klippe: `commRing` ist 16-KB-ausgerichtet (siehe Abschnitt 4).
- Flash schreiben nur mit gestopptem core 1; core 1 läuft aus dem Flash (XIP).
- Kein Debug-Probe: `make deploy` (Release-Build mit Dev-UUID) bzw. `make upload
  launch`, sobald der Nutzer „Booster läuft“ sagt. Keine serielle Konsole; Diagnose
  über das Setup-Menü (`C`).
- Hypothesen mit Messungen prüfen (hier: PC-Profil + SysTick-Messung auf dem Gerät).
- Referenzemulator für Vergleiche: frank-cpc/Caprice32 selbst auf dem PC
  (`tools/host`), sonst z. B. Caprice32 oder Arnold unter Linux.
