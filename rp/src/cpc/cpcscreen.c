/**
 * File: cpcscreen.c
 * Description: Turns the recorded CPC picture into an ST screen in the
 * cartridge window (see cpcscreen.h for the colours and the protocol).
 * License: GPL v3
 *
 * Core 1 posts each line of the window through the inter-core FIFO as the
 * CRTC records it, at the start of the line; the FIFO's interrupt on core 0
 * converts it straight from the CPC's RAM, whatever core 0's main loop is
 * doing. The end of a frame goes through the same FIFO, so it is handled
 * after that frame's lines. (The scheme of the C64 and 800XL emulators,
 * which post whole rendered lines; here the line's bytes are still in the
 * CPC's RAM.)
 *
 * Builds for the RP2040 and, with CPC_HOST_TEST, for the PC (tools/host),
 * where the CRTC's hooks call the converter directly.
 */

#include "cpcscreen.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "cpccrtc.h"
#include "cpcmachine.h"
#include "cpcwindow.h"

// Keeps the message's text and its flag in order for the interrupt.
#define MESSAGE_BARRIER() __asm__ volatile("" : : : "memory")
#ifdef CPC_HOST_TEST
#define CPCSCREEN_RAM
#else
#include "hardware/irq.h"
#include "pico/multicore.h"
// The line converter runs from RAM: from flash it would compete with core
// 1's Z80 for the XIP cache. It is built -O2 (CMakeLists.txt), since at
// -O3 it grows past what is left of RAM below the command ring's 16 KB
// boundary. The end of a frame, once a frame, runs from flash.
#define CPCSCREEN_RAM __attribute__((section(".time_critical.cpcscreen")))
#endif

_Static_assert(CPCWINDOW_END_OFFSET <= CHANDLER_FRAMEBUFFER_OFFSET,
               "CPC window buffers overlap the terminal framebuffer");
_Static_assert(CPCWINDOW_LINES == CPCVIDEO_LINES,
               "the window holds the recorded lines");

#define ST_COLOURS 16
#define MID_COLOURS 4  // ... in medium resolution
#define NO_COLOUR 0xFFFFu  // a free slot
#define BORDER_PEN 16      // in a recorded palette, after pens 0..15
#define ST_CHARS_LOW 20    // 16-pixel groups in a low-resolution line
#define ST_CHARS_MID 40    // in a medium-resolution line
// The last line medium resolution can start at: the ST needs some time
// after it to get ready for its bottom border.
#define MID_LAST 196
#define MID_NONE 255  // the frame is in low resolution to its end

// The CPC's hardware colours 0..31 as levels of red, green and blue
// (0, 1 = 50 %, 2 = 100 %); 0/1, 4/16, 2/17, 3/9 and 5/8 are the same.
static const uint8_t kHwLevels[32][3] = {
    {1, 1, 1}, {1, 1, 1}, {0, 2, 1}, {2, 2, 1}, {0, 0, 1}, {2, 0, 1},
    {0, 1, 1}, {2, 1, 1}, {2, 0, 1}, {2, 2, 1}, {2, 2, 0}, {2, 2, 2},
    {2, 0, 0}, {2, 0, 2}, {2, 1, 0}, {2, 1, 2}, {0, 0, 1}, {0, 2, 1},
    {0, 2, 0}, {0, 2, 2}, {0, 0, 0}, {0, 0, 2}, {0, 1, 0}, {0, 1, 2},
    {1, 0, 1}, {1, 2, 1}, {1, 2, 0}, {1, 2, 2}, {1, 0, 0}, {1, 0, 2},
    {1, 1, 0}, {1, 1, 2}};
static const uint8_t kStLevel[3] = {0, 4, 7};

// Per hardware colour, its ST colour as RGB333 (r << 6 | g << 3 | b).
static uint16_t hwRgb[32];
// Per hardware colour, the ST index it is drawn with in this frame.
static uint8_t slotOfHw[32];
// The same for lines in medium resolution, which has ST indices 0..3 only.
static uint8_t slotOfHwMid[32];
// Per ST index, its RGB333, or NO_COLOUR.
static uint16_t slotRgb[ST_COLOURS];
// Per ST index, the index spread over the low bit of each byte: bit 8*p is
// bitplane p. Shifting eight of these into one word leaves, in byte p,
// plane p of those eight pixels.
static uint32_t planeBits[ST_COLOURS];
// Per byte of CPC screen memory, the pens of 4 low-resolution pixels, the
// first in the top nibble: MODE 0 (each pixel twice), MODE 1, MODE 2 (each
// pair as one pixel, set when either is).
static uint16_t penLut[3][256];
// Per byte, the pens it uses, one bit each (the same three modes).
static uint16_t penMask[3][256];
// Low resolution: per byte, the plane bits of its 4 pixels, in bits 0-3 of
// each byte (the first pixel highest), for the mode and the pens' plane
// bits it was built for; rebuilt when a line needs others.
static uint32_t lowTable[256];
static int lowTableLut = -1;
static uint32_t lowTableBits[16];
// Pixels of each hardware colour in the frame being converted.
static uint32_t histogram[32];
// The hardware colours its MODE 2 lines use, one bit each.
static uint32_t mode2Colours;

// Core 0 only, like the tables above.
static uint16_t renderingFrame;  // the last finished one is this - 1
// The frame being converted: medium resolution from this line on (its first
// in MODE 2), or MID_NONE; and what CPCWINDOW_REZ says of the last one.
static uint8_t midFrom;
static uint8_t publishedMidFrom;
static bool sawMode2;            // the frame has displayed MODE 2
static bool mode2Above;          // ... and another mode below it
static bool lowOnly;             // the last one had: this one stays low
static uint8_t border;           // the frame's border colour (hardware)

// A line of text over the picture's first eight lines. Written by the main
// loop while messageOn is false, read by the FIFO's interrupt.
static volatile bool messageOn;
static uint8_t messageGlyphs[40][8];
static uint8_t messageInk;    // ST indices
static uint8_t messagePaper;

// ---------------------------------------------------------------------------
// Colours
// ---------------------------------------------------------------------------

static unsigned distance(uint16_t a, uint16_t b) {
  int dr = (int)(a >> 6) - (int)(b >> 6);
  int dg = (int)((a >> 3) & 7u) - (int)((b >> 3) & 7u);
  int db = (int)(a & 7u) - (int)(b & 7u);
  // Weighted like the eye's sensitivity: green most, blue least.
  return (unsigned)(3 * dr * dr + 4 * dg * dg + 2 * db * db);
}

// Each hardware colour to its own ST colour if it has a slot, else to the
// nearest of the first slots slots.
static void mapColours(uint8_t *slotOf, unsigned slots) {
  for (unsigned c = 0; c < 32; c++) {
    unsigned best = 0;
    unsigned bestDistance = ~0u;
    for (unsigned s = 0; s < slots; s++) {
      if (slotRgb[s] == NO_COLOUR) continue;
      unsigned d = distance(hwRgb[c], slotRgb[s]);
      if (d < bestDistance) {
        bestDistance = d;
        best = s;
        if (d == 0) break;
      }
    }
    slotOf[c] = (uint8_t)best;
  }
}

static void publishPalette(void) {
  volatile uint16_t *palette = CPCWINDOW_WORDS(CPCWINDOW_PALETTE_OFFSET);
  for (unsigned s = 0; s < ST_COLOURS; s++) {
    uint16_t rgb = slotRgb[s] == NO_COLOUR ? 0 : slotRgb[s];
    palette[s] =
        (uint16_t)(((rgb >> 6) << 8) | (((rgb >> 3) & 7u) << 4) | (rgb & 7u));
  }
}

// Pick the next frame's palette from the histogram of the
// last one (lines or pixels that use each colour): slot 0 the border, the
// others the most used colours. midColours (hardware colours, one bit each)
// go first, into the slots medium resolution has.
static void pickPalette(uint32_t midColours) {
  // The distinct ST colours of the frame and their pixels.
  uint16_t used[32];
  uint32_t usedPixels[32];
  bool usedMid[32];
  unsigned usedCount = 0;
  uint16_t borderRgb = hwRgb[border];
  for (unsigned c = 0; c < 32; c++) {
    if (histogram[c] == 0) continue;
    uint16_t rgb = hwRgb[c];
    uint32_t pixels = histogram[c];
    histogram[c] = 0;
    if (rgb == borderRgb) continue;
    unsigned i = 0;
    while (i < usedCount && used[i] != rgb) i++;
    if (i == usedCount) {
      used[usedCount] = rgb;
      usedPixels[usedCount] = 0;
      usedMid[usedCount] = false;
      usedCount++;
    }
    usedPixels[i] += pixels;
    if ((midColours >> c) & 1u) usedMid[i] = true;
  }

  // The most used colours besides the border: first those of the lines in
  // medium resolution, then all that are left.
  uint16_t chosen[ST_COLOURS - 1];
  unsigned chosenCount = 0;
  unsigned midCount = 0;
  bool midOnly = midColours != 0;
  while (chosenCount < ST_COLOURS - 1) {
    unsigned best = 0;
    uint32_t bestPixels = 0;
    for (unsigned i = 0; i < usedCount; i++) {
      if (usedPixels[i] > bestPixels && (usedMid[i] || !midOnly)) {
        bestPixels = usedPixels[i];
        best = i;
      }
    }
    if (bestPixels != 0) {
      chosen[chosenCount++] = used[best];
      usedPixels[best] = 0;
      if (midOnly) midCount = chosenCount;
    } else if (!midOnly) {
      break;
    }
    if (bestPixels == 0 || chosenCount == MID_COLOURS - 1) midOnly = false;
  }

  // Colours already in a slot keep it; the others take the slots left. The
  // ones for medium resolution come first and stay in its slots.
  uint16_t next[ST_COLOURS];
  bool taken[ST_COLOURS] = {false};
  bool placed[ST_COLOURS - 1] = {false};
  next[0] = borderRgb;
  taken[0] = true;
  for (unsigned s = 1; s < ST_COLOURS; s++) next[s] = NO_COLOUR;
  for (int group = 0; group < 2; group++) {
    unsigned from = group == 0 ? 0 : midCount;
    unsigned to = group == 0 ? midCount : chosenCount;
    unsigned end = group == 0 ? MID_COLOURS : ST_COLOURS;
    for (unsigned s = 1; s < end; s++) {
      for (unsigned i = from; i < to && !taken[s]; i++) {
        if (!placed[i] && chosen[i] == slotRgb[s]) {
          next[s] = chosen[i];
          taken[s] = true;
          placed[i] = true;
        }
      }
    }
    unsigned s = 1;
    for (unsigned i = from; i < to; i++) {
      if (placed[i]) continue;
      while (taken[s]) s++;
      next[s] = chosen[i];
      taken[s] = true;
    }
  }
  // Slots nobody needs keep their colour, unless it is there already: more
  // colours to approximate with, and nothing to change.
  for (unsigned s = 1; s < ST_COLOURS; s++) {
    if (taken[s] || slotRgb[s] == NO_COLOUR) continue;
    bool duplicate = false;
    for (unsigned t = 0; t < ST_COLOURS; t++) {
      if (taken[t] && next[t] == slotRgb[s]) duplicate = true;
    }
    if (!duplicate) next[s] = slotRgb[s];
  }

  if (memcmp(next, slotRgb, sizeof(next)) != 0) {
    memcpy(slotRgb, next, sizeof(next));
    mapColours(slotOfHw, ST_COLOURS);
    mapColours(slotOfHwMid, MID_COLOURS);
  }
}

// ---------------------------------------------------------------------------
// Set-up
// ---------------------------------------------------------------------------

static void buildPenLuts(void) {
  for (unsigned b = 0; b < 256; b++) {
    // MODE 0: pixel 0 in bits 7,3,5,1 (pen bits 0..3), pixel 1 in 6,2,4,0.
    unsigned q0 = ((b >> 7) & 1u) | (((b >> 3) & 1u) << 1) |
                  (((b >> 5) & 1u) << 2) | (((b >> 1) & 1u) << 3);
    unsigned q1 = ((b >> 6) & 1u) | (((b >> 2) & 1u) << 1) |
                  (((b >> 4) & 1u) << 2) | ((b & 1u) << 3);
    penLut[0][b] = (uint16_t)((q0 << 12) | (q0 << 8) | (q1 << 4) | q1);
    uint16_t mode1 = 0;
    uint16_t mode2 = 0;
    for (unsigned i = 0; i < 4; i++) {
      // MODE 1: pixel i in bits 7-i (pen bit 0) and 3-i (pen bit 1).
      unsigned p1 = ((b >> (7 - i)) & 1u) | (((b >> (3 - i)) & 1u) << 1);
      unsigned p2 = ((b >> (7 - 2 * i)) | (b >> (6 - 2 * i))) & 1u;
      mode1 = (uint16_t)((mode1 << 4) | p1);
      mode2 = (uint16_t)((mode2 << 4) | p2);
    }
    penLut[1][b] = mode1;
    penLut[2][b] = mode2;
  }
  for (unsigned m = 0; m < 3; m++) {
    for (unsigned b = 0; b < 256; b++) {
      uint16_t pens = penLut[m][b];
      penMask[m][b] = (uint16_t)((1u << (pens >> 12)) |
                                 (1u << ((pens >> 8) & 15u)) |
                                 (1u << ((pens >> 4) & 15u)) |
                                 (1u << (pens & 15u)));
    }
  }
}

void cpcscreen_init(void) {
  volatile uint16_t *screen = CPCWINDOW_WORDS(CPCWINDOW_SCREEN_OFFSET);
  for (unsigned i = 0; i < CPCWINDOW_SCREEN_SIZE / 2; i++) screen[i] = 0;
  for (unsigned c = 0; c < 32; c++) {
    hwRgb[c] = (uint16_t)((kStLevel[kHwLevels[c][0]] << 6) |
                          (kStLevel[kHwLevels[c][1]] << 3) |
                          kStLevel[kHwLevels[c][2]]);
  }
  for (unsigned s = 0; s < ST_COLOURS; s++) {
    slotRgb[s] = NO_COLOUR;
    planeBits[s] = (s & 1u) | ((s & 2u) << 7) | ((s & 4u) << 14) |
                   ((s & 8u) << 21);
  }
  slotRgb[0] = 0;  // black until the first frame has been counted
  mapColours(slotOfHw, ST_COLOURS);
  mapColours(slotOfHwMid, MID_COLOURS);
  buildPenLuts();
  memset(histogram, 0, sizeof(histogram));
  mode2Colours = 0;
  midFrom = MID_NONE;
  publishedMidFrom = MID_NONE;
  sawMode2 = false;
  mode2Above = false;
  lowOnly = false;
  border = 20;  // black
  // Every line counts as changed in frame 1, newer than anything an ST
  // buffer can have copied (it starts by copying everything anyway).
  renderingFrame = 1;
  CPCWINDOW_WORDS(CPCWINDOW_FRAME_OFFSET)[0] = 0;
  CPCWINDOW_WORDS(CPCWINDOW_REZ_OFFSET)[0] = 0;
  volatile uint16_t *stamps = CPCWINDOW_WORDS(CPCWINDOW_STAMPS_OFFSET);
  for (unsigned line = 0; line < CPCWINDOW_LINES; line++) {
    stamps[line] = renderingFrame;
  }
  publishPalette();
  // The YM2149 registers the viewer writes every VBL: silent (register 7,
  // the low byte of the fourth word, turns tone and noise off) until the
  // AY translation fills them.
  volatile uint16_t *ym = CPCWINDOW_WORDS(CPCWINDOW_YM_OFFSET);
  for (unsigned i = 0; i < 8; i++) ym[i] = (i == 3) ? 0x003F : 0;
}

// ---------------------------------------------------------------------------
// Lines
// ---------------------------------------------------------------------------

static inline unsigned popcount16(uint32_t v) {
  v = v - ((v >> 1) & 0x5555u);
  v = (v & 0x3333u) + ((v >> 2) & 0x3333u);
  v = (v + (v >> 4)) & 0x0F0Fu;
  return (v + (v >> 8)) & 0x1Fu;
}

// Low resolution: 16 pixels (two characters) a group, four planes. Returns
// the pens the line uses in *used, one bit each.
static CPCSCREEN_RAM uint16_t convertLow(const CpcVideoLine *line,
                                         const uint8_t *ram, int first,
                                         const uint32_t *bits,
                                         uint32_t *used,
                                         volatile uint16_t *dst) {
  int lutIndex = line->mode == 1 ? 1 : line->mode == 2 ? 2 : 0;
  // Compared by hand: memcmp would run from flash.
  bool same = lutIndex == lowTableLut;
  for (int p = 0; p < 16 && same; p++) same = bits[p] == lowTableBits[p];
  if (!same) {
    const uint16_t *lut = penLut[lutIndex];
    for (int b = 0; b < 256; b++) {
      uint32_t pens = lut[b];
      lowTable[b] = (bits[pens >> 12] << 3) | (bits[(pens >> 8) & 15u] << 2) |
                    (bits[(pens >> 4) & 15u] << 1) | bits[pens & 15u];
    }
    lowTableLut = lutIndex;
    for (int p = 0; p < 16; p++) lowTableBits[p] = bits[p];
  }
  const uint16_t *mask = penMask[lutIndex];
  uint32_t borderBits = bits[BORDER_PEN] * 0xFFu;
  uint32_t pens = 0;
  int width = line->width;
  uint16_t changed = 0;
  for (int group = 0; group < ST_CHARS_LOW; group++) {
    uint32_t half[2];
    for (int h = 0; h < 2; h++) {
      int c = first + 2 * group + h;
      if (c >= 0 && c < width) {
        uint8_t b0 = ram[cpcvideo_byteAddr(line, 2 * c)];
        uint8_t b1 = ram[cpcvideo_byteAddr(line, 2 * c + 1)];
        pens |= (uint32_t)(mask[b0] | mask[b1]);
        half[h] = (lowTable[b0] << 4) | lowTable[b1];
      } else {
        half[h] = borderBits;
      }
    }
    uint32_t left = half[0];
    uint32_t right = half[1];
    uint16_t words[4] = {
        (uint16_t)(((left & 0xFFu) << 8) | (right & 0xFFu)),
        (uint16_t)((left & 0xFF00u) | ((right >> 8) & 0xFFu)),
        (uint16_t)(((left >> 8) & 0xFF00u) | ((right >> 16) & 0xFFu)),
        (uint16_t)(((left >> 16) & 0xFF00u) | (right >> 24))};
    for (int plane = 0; plane < 4; plane++) {
      changed |= (uint16_t)(dst[plane] ^ words[plane]);
      dst[plane] = words[plane];
    }
    dst += 4;
  }
  *used = pens;
  return changed;
}

// Medium resolution: 16 pixels (one character) a group, two planes. MODE 2
// maps bit for bit; the other modes show each low-resolution pixel twice.
static CPCSCREEN_RAM uint16_t convertMid(const CpcVideoLine *line,
                                         const uint8_t *ram, int first,
                                         const uint8_t *slots,
                                         uint32_t *pixels,
                                         volatile uint16_t *dst) {
  const uint16_t *lut = penLut[line->mode == 1 ? 1 : 0];
  int width = line->width;
  uint16_t changed = 0;
  for (int c = first; c < first + ST_CHARS_MID; c++) {
    uint32_t plane0;
    uint32_t plane1;
    if (c < 0 || c >= width) {
      unsigned s = slots[BORDER_PEN];
      pixels[BORDER_PEN] += 16;
      plane0 = (s & 1u) ? 0xFFFFu : 0;
      plane1 = (s & 2u) ? 0xFFFFu : 0;
    } else if (line->mode == 2) {
      uint32_t ink = ((uint32_t)ram[cpcvideo_byteAddr(line, 2 * c)] << 8) |
                     ram[cpcvideo_byteAddr(line, 2 * c + 1)];
      uint32_t paper = ~ink & 0xFFFFu;
      unsigned s0 = slots[0];
      unsigned s1 = slots[1];
      unsigned inked = popcount16(ink);
      pixels[1] += inked;
      pixels[0] += 16 - inked;
      plane0 = ((s1 & 1u) ? ink : 0) | ((s0 & 1u) ? paper : 0);
      plane1 = ((s1 & 2u) ? ink : 0) | ((s0 & 2u) ? paper : 0);
    } else {
      plane0 = 0;
      plane1 = 0;
      for (int k = 0; k < 2; k++) {
        uint32_t v = lut[ram[cpcvideo_byteAddr(line, 2 * c + k)]];
        for (int shift = 12; shift >= 0; shift -= 4) {
          unsigned pen = (v >> shift) & 15u;
          unsigned s = slots[pen];
          pixels[pen] += 2;
          plane0 = (plane0 << 2) | ((s & 1u) ? 3u : 0);
          plane1 = (plane1 << 2) | ((s & 2u) ? 3u : 0);
        }
      }
    }
    changed |= (uint16_t)(dst[0] ^ plane0) | (uint16_t)(dst[1] ^ plane1);
    dst[0] = (uint16_t)plane0;
    dst[1] = (uint16_t)plane1;
    dst += 2;
  }
  return changed;
}

// Line 0..7 of the message in place of the picture's. From flash: eight
// lines a frame, for two seconds.
static __attribute__((noinline)) uint16_t drawMessageLine(
    int index, bool mid, volatile uint16_t *dst) {
  uint16_t changed = 0;
  unsigned groups = mid ? ST_CHARS_MID : ST_CHARS_LOW;
  unsigned planes = mid ? 2 : 4;
  for (unsigned g = 0; g < groups; g++) {
    uint32_t ink = 0;
    if (!mid) {
      ink = ((uint32_t)messageGlyphs[2 * g][index] << 8) |
            messageGlyphs[2 * g + 1][index];
    } else {  // each pixel twice
      for (int bit = 7; bit >= 0; bit--) {
        ink = (ink << 2) | (((messageGlyphs[g][index] >> bit) & 1u) * 3u);
      }
    }
    for (unsigned p = 0; p < planes; p++) {
      uint32_t word = (((messageInk >> p) & 1u) ? ink : 0) |
                      (((messagePaper >> p) & 1u) ? ~ink : 0);
      changed |= (uint16_t)(dst[p] ^ word);
      dst[p] = (uint16_t)word;
    }
    dst += planes;
  }
  return changed;
}

void CPCSCREEN_RAM cpcscreen_convertLine(int index) {
  const CpcVideoFrame *frame = cpcvideo_frame();
  const CpcVideoLine *line = &frame->lines[index];
  const uint8_t *pal = frame->palettes[line->pal];
  const uint8_t *ram = cpcmachine_ram();
  int first = (int)line->hsync - CPCVIDEO_STANDARD_HSYNC;
  volatile uint16_t *dst = CPCWINDOW_WORDS(CPCWINDOW_SCREEN_OFFSET +
                                           index * CPCWINDOW_LINE_BYTES);

  border = pal[BORDER_PEN] & 31u;
  if (line->width != 0) {
    if (line->mode != 2) {
      if (sawMode2) mode2Above = true;
    } else {
      sawMode2 = true;
      if (midFrom == MID_NONE && !lowOnly && index <= MID_LAST) {
        midFrom = (uint8_t)index;
      }
    }
  }
  bool mid = midFrom != MID_NONE;
  if (mid != (index >= publishedMidFrom)) {
    // Before the line changes: the ST must not show it with the old word.
    CPCWINDOW_WORDS(CPCWINDOW_REZ_OFFSET)[0] = CPCWINDOW_REZ_CHANGING;
  }

  uint16_t changed;
  if (index < 8 && messageOn) {
    changed = drawMessageLine(index, mid, dst);
  } else if (!mid) {
    // The histogram counts, per pen colour, the lines that use it.
    uint32_t bits[BORDER_PEN + 1];
    for (int p = 0; p <= BORDER_PEN; p++) {
      bits[p] = planeBits[slotOfHw[pal[p] & 31u]];
    }
    uint32_t used;
    changed = convertLow(line, ram, first, bits, &used, dst);
    for (int p = 0; used != 0; p++, used >>= 1) {
      if (used & 1u) {
        histogram[pal[p] & 31u]++;
        if (line->mode == 2) mode2Colours |= 1u << (pal[p] & 31u);
      }
    }
  } else {
    // Here it counts pixels, as the medium resolution path is fast enough;
    // below a split lines, like the lines above it.
    uint32_t pixels[BORDER_PEN + 1] = {0};
    uint8_t slots[BORDER_PEN + 1];
    for (int p = 0; p <= BORDER_PEN; p++) slots[p] = slotOfHwMid[pal[p] & 31u];
    changed = convertMid(line, ram, first, slots, pixels, dst);
    for (int p = 0; p <= BORDER_PEN; p++) {
      if (pixels[p] == 0) continue;
      histogram[pal[p] & 31u] += midFrom != 0 ? 1 : pixels[p];
      if (line->mode == 2) mode2Colours |= 1u << (pal[p] & 31u);
    }
  }
  if (changed) {
    CPCWINDOW_WORDS(CPCWINDOW_STAMPS_OFFSET)[index] = renderingFrame;
  }
}

// ---------------------------------------------------------------------------
// Frames
// ---------------------------------------------------------------------------

// The message's two slots for the next frame: the lightest and the darkest
// of the palette. A palette without contrast gets black or white in a free
// slot.
static void pickMessageSlots(unsigned slots) {
  int lightest = -1;
  int darkest = 1000;
  int freeSlot = -1;
  for (unsigned s = 0; s < slots; s++) {
    if (slotRgb[s] == NO_COLOUR) {
      freeSlot = (int)s;
      continue;
    }
    int light = (int)distance(slotRgb[s], 0);
    if (light > lightest) {
      lightest = light;
      messageInk = (uint8_t)s;
    }
    if (light < darkest) {
      darkest = light;
      messagePaper = (uint8_t)s;
    }
  }
  if (lightest - darkest >= 100 || freeSlot < 0) return;
  if (darkest < 200) {
    slotRgb[freeSlot] = 0x1FF;
    messageInk = (uint8_t)freeSlot;
  } else {
    slotRgb[freeSlot] = 0;
    messagePaper = (uint8_t)freeSlot;
  }
}

void cpcscreen_setMessage(const uint8_t *font, const char *text) {
  messageOn = false;
  MESSAGE_BARRIER();
  if (text == NULL) return;
  size_t len = strlen(text);
  for (unsigned c = 0; c < 40; c++) {
    memcpy(messageGlyphs[c], font + 8 * (uint8_t)(c < len ? text[c] : ' '), 8);
  }
  MESSAGE_BARRIER();
  messageOn = true;
}

void cpcscreen_frameEnd(void) {
  // The frame's lines were converted with the current slots: publish those
  // and the resolution together, then pick the slots for the next frame.
  publishPalette();
  CPCWINDOW_WORDS(CPCWINDOW_REZ_OFFSET)[0] =
      midFrom == MID_NONE ? 0 : midFrom == 0 ? 1 : (uint16_t)(midFrom << 8);
  publishedMidFrom = midFrom;
  CPCWINDOW_WORDS(CPCWINDOW_FRAME_OFFSET)[0] = renderingFrame;
  renderingFrame++;
  bool midMessage = midFrom < 8;  // some of the message's lines are medium
  lowOnly = mode2Above;
  midFrom = MID_NONE;
  sawMode2 = false;
  mode2Above = false;
  pickPalette(lowOnly ? 0 : mode2Colours);
  mode2Colours = 0;
  if (messageOn) pickMessageSlots(midMessage ? MID_COLOURS : ST_COLOURS);
}

// The menu's colours (ST palette words).
#define TEXT_BACKGROUND 0x0136  // dark blue
#define TEXT_FOREGROUND 0x0777  // white

void cpcscreen_showText(const uint8_t *font, const char *const rows[],
                        int count, int invertRow) {
  if (count > CPCWINDOW_LINES / 8) count = CPCWINDOW_LINES / 8;
  if (publishedMidFrom != MID_NONE) {
    CPCWINDOW_WORDS(CPCWINDOW_REZ_OFFSET)[0] = CPCWINDOW_REZ_CHANGING;
    publishedMidFrom = MID_NONE;
  }
  volatile uint16_t *stamps = CPCWINDOW_WORDS(CPCWINDOW_STAMPS_OFFSET);
  for (int line = 0; line < CPCWINDOW_LINES; line++) {
    int row = line / 8;
    const char *text = (row < count && rows[row] != NULL) ? rows[row] : "";
    size_t len = strlen(text);
    uint8_t invert = (row == invertRow) ? 0xFF : 0x00;
    volatile uint16_t *dst = CPCWINDOW_WORDS(CPCWINDOW_SCREEN_OFFSET +
                                             line * CPCWINDOW_LINE_BYTES);
    for (size_t group = 0; group < 20; group++) {
      // Two characters per 16-pixel group, in ST colour 1 on colour 0.
      uint8_t left = (uint8_t)(2 * group < len ? text[2 * group] : ' ');
      uint8_t right =
          (uint8_t)(2 * group + 1 < len ? text[2 * group + 1] : ' ');
      uint8_t leftBits = (uint8_t)(font[left * 8 + line % 8] ^ invert);
      uint8_t rightBits = (uint8_t)(font[right * 8 + line % 8] ^ invert);
      dst[0] = (uint16_t)((leftBits << 8) | rightBits);
      dst[1] = 0;
      dst[2] = 0;
      dst[3] = 0;
      dst += 4;
    }
    stamps[line] = renderingFrame;
  }
  volatile uint16_t *palette = CPCWINDOW_WORDS(CPCWINDOW_PALETTE_OFFSET);
  palette[0] = TEXT_BACKGROUND;
  for (unsigned s = 1; s < ST_COLOURS; s++) palette[s] = TEXT_FOREGROUND;
  CPCWINDOW_WORDS(CPCWINDOW_REZ_OFFSET)[0] = 0;
  CPCWINDOW_WORDS(CPCWINDOW_FRAME_OFFSET)[0] = renderingFrame;
  renderingFrame++;
}

#ifndef CPC_HOST_TEST

#define POST_FRAME_END 0x80000000u

// Core 0: the FIFO from core 1 holds data.
static void CPCSCREEN_RAM fifoIrq(void) {
  while (multicore_fifo_rvalid()) {
    uint32_t post = sio_hw->fifo_rd;
    if (post & POST_FRAME_END) {
      cpcscreen_frameEnd();
    } else {
      cpcscreen_convertLine((int)post);
    }
  }
  multicore_fifo_clear_irq();
}

void cpcscreen_startConverter(void) {
  // No drain: the launch leaves the FIFO empty, and core 1 may already have
  // posted its first line.
  multicore_fifo_clear_irq();
  irq_set_exclusive_handler(SIO_FIFO_IRQ_NUM(0), fifoIrq);
  irq_set_enabled(SIO_FIFO_IRQ_NUM(0), true);
}

void cpcscreen_stopConverter(void) {
  irq_set_enabled(SIO_FIFO_IRQ_NUM(0), false);
}

void CPCSCREEN_RAM cpcscreen_postLine(int line) {
  multicore_fifo_push_blocking_inline((uint32_t)line);
}

void CPCSCREEN_RAM cpcscreen_postFrameEnd(void) {
  multicore_fifo_push_blocking_inline(POST_FRAME_END);
}

#endif  // CPC_HOST_TEST
