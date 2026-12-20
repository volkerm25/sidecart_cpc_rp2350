/**
 * File: cpcscreen.h
 * Description: Turns the CPC picture that the CRTC records (cpccrtc.h) into
 * an ST screen in the cartridge window (layout in cpcwindow.h), from which
 * the ST copies the lines that changed.
 * License: GPL v3
 *
 * Lines: the 248 lines of the recorded window, 40 characters each (where
 * R2 puts them; characters outside R1 and border lines show the border).
 * MODE 1 (320 pixels, 4 pens) maps 1:1 onto ST low resolution, MODE 0
 * (160 pixels, 16 pens) with each pixel twice. A frame whose displayed
 * lines are all MODE 2 (640 pixels, 2 pens) goes to ST medium resolution.
 * A frame with MODE 2 below another mode (text below a picture) is split:
 * the ST changes from low to medium resolution at the first MODE 2 line.
 * With another mode below MODE 2 the frame stays in low resolution, where a
 * MODE 2 pixel pair shows as one pixel, set when either is.
 *
 * Colours: the CPC's 27 have levels 0, 50 and 100 % per channel; the ST's
 * are 0, 4 and 7 of 7. ST colour 0, which is also the ST's border, is the
 * CPC's border; the other 15 (3 in medium resolution) are the colours the
 * last frame used most (counted in the lines that use them; in medium
 * resolution in pixels), so a frame with no more colours
 * than that, palette changes between lines included, shows exactly. A
 * colour that stays in the set keeps its index, so a stable picture keeps
 * its lines; a colour left out shows as the nearest one in the set. The
 * lines below a split have the first 4 ST colours only, so their colours
 * get those.
 *
 * Protocol: the ST keeps, per screen buffer of its own, the FRAME value it
 * last copied, and copies a line again when (int16_t)(stamp - copied) > 0.
 * A line changed while the ST copies it carries a stamp newer than the
 * FRAME the ST read before copying, so the ST takes it again on its next
 * pass. The palette and resolution published with a frame are the ones its
 * lines were converted with. Before the first line whose resolution differs
 * from the published one changes, the resolution reads
 * CPCWINDOW_REZ_CHANGING until the end of the frame: a copy made meanwhile
 * mixes both, and the ST brings it up to date before it shows it.
 */

#ifndef CPCSCREEN_H
#define CPCSCREEN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Core 0: clear the screen area, mark every line as changed, silence the
// YM2149 registers. Call before core 1 starts.
void cpcscreen_init(void);

// Convert window line 0..CPCVIDEO_LINES-1 from the recorded picture and the CPC's RAM.
void cpcscreen_convertLine(int line);

// The frame is complete: publish it with its palette and resolution, and
// pick those for the next one.
void cpcscreen_frameEnd(void);

// Core 0, while core 1 is paused: show count rows (up to 25) of text in
// place of the picture, row invertRow inverted (-1: none), white on dark
// blue in low resolution, with font (the CPC's character set, 8 bytes per
// character). The next frame core 1 finishes replaces it.
void cpcscreen_showText(const uint8_t *font, const char *const rows[],
                        int count, int invertRow);

// Core 0: show text (up to 40 characters) over the picture's first eight
// lines until called again; NULL takes it away.
void cpcscreen_setMessage(const uint8_t *font, const char *text);

#ifndef CPC_HOST_TEST
// Core 0: convert what core 1 posts, from the inter-core FIFO's interrupt.
// Start after core 1 has been launched (the launch uses the FIFO); stop
// before core 1 is reset.
void cpcscreen_startConverter(void);
void cpcscreen_stopConverter(void);

// Core 1: post a line or the end of a frame (the CRTC's hooks). Waits only
// while the FIFO is full.
void cpcscreen_postLine(int line);
void cpcscreen_postFrameEnd(void);
#endif

#ifdef __cplusplus
}
#endif

#endif  // CPCSCREEN_H
