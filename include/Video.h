/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

Copyright (c) 2024-25 Víctor Iborra [Eremus]

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.

*/

#ifndef VIDEO_h
#define VIDEO_h

#include <inttypes.h>
#include "CPCESP.h"
#include "VGA6Bit.h"

// Monitor inertia: the shift a short HSYNC gives the picture (CRTC hsreg3ofs,
// half a us per missing us, drawn at once) fades in and out over a few lines,
// as the monitor's horizontal PLL follows it. Each row, once drawn, is moved by
// the pixels it lacks (CRTC::monInertia, monRow): the drawing does not change
#define MON_INERTIA

#define SAVERECT_SIZE 0xc000 // Bytes of VIDEO::SaveRect (UI_REM's backbuffer save area)

// Colors for 6 bit mode
#define BLACK       0b00000000
#define BLUE        0b00100000
#define RED         0b00000010
#define MAGENTA     0b00100010
#define GREEN       0b00001000
#define CYAN        0b00101000
#define YELLOW      0b00001010
#define WHITE       0b00101010
#define BRI_BLACK   0b00000000
#define BRI_BLUE    0b00110000
#define BRI_RED     0b00000011
#define BRI_MAGENTA 0b00110011
#define BRI_GREEN   0b00001100
#define BRI_CYAN    0b00111100
#define BRI_YELLOW  0b00001111
#define BRI_WHITE   0b00111111
#define ORANGE      0b00000111 // used in ESPectrum logo text

#define NUM_SPECTRUM_COLORS 17

#define NUM_CPC_COLORS 32

// Colors for 6 bit mode (darker palette)
#define CPC_BLACK           0b00000000
#define CPC_BLUE            0b00010000
#define CPC_BRIGHTBLUE      0b00110000
#define CPC_RED             0b00000001
#define CPC_MAGENTA         0b00010001
#define CPC_MAUVE           0b00110001
#define CPC_BRIGHTRED       0b00000011
#define CPC_PURPLE          0b00010011
#define CPC_BRIGHTMAGENTA   0b00110011
#define CPC_GREEN           0b00000100
#define CPC_CYAN            0b00010100
#define CPC_SKYBLUE         0b00110100
#define CPC_YELLOW          0b00000101
#define CPC_WHITE           0b00010101
#define CPC_PASTELBLUE      0b00110101
#define CPC_ORANGE          0b00000111
#define CPC_PINK            0b00010111
#define CPC_PASTELMAGENTA   0b00110111
#define CPC_BRIGHTGREEN     0b00001100
#define CPC_SEAGREEN        0b00011100
#define CPC_BRIGHTCYAN      0b00111100
#define CPC_LIME            0b00001101
#define CPC_PASTELGREEN     0b00011101
#define CPC_PASTELCYAN      0b00111101
#define CPC_BRIGHTYELLOW    0b00001111
#define CPC_PASTELYELLOW    0b00011111
#define CPC_BRIGHTWHITE     0b00111111

// CPCT_FW_Colour
// ==============
// Enumerates all 27 firmware colours

// [=================================================]
// | Identifier        |    | Identifier        |    |
// |-------------------------------------------------|
// | FW_BLACK          |  0 | FW_BLUE           |  1 |
// | FW_BRIGHT_BLUE    |  2 | FW_RED            |  3 |
// | FW_MAGENTA        |  4 | FW_MAUVE          |  5 |
// | FW_BRIGHT_RED     |  6 | FW_PURPLE         |  7 |
// | FW_BRIGHT_MAGENTA |  8 | FW_GREEN          |  9 |
// | FW_CYAN           | 10 | FW_SKY_BLUE       | 11 |
// | FW_YELLOW         | 12 | FW_WHITE          | 13 |
// | FW_PASTEL_BLUE    | 14 | FW_ORANGE         | 15 |
// | FW_PINK           | 16 | FW_PASTEL_MAGENTA | 17 |
// | FW_BRIGHT_GREEN   | 18 | FW_SEA_GREEN      | 19 |
// | FW_BRIGHT_CYAN    | 20 | FW_LIME           | 21 |
// | FW_PASTEL_GREEN   | 22 | FW_PASTEL_CYAN    | 23 |
// | FW_BRIGHT_YELLOW  | 24 | FW_PASTEL_YELLOW  | 25 |
// | FW_BRIGHT_WHITE   | 26 |                   |    |
// [=================================================]

// CPCT_HW_Colour
// ==============
// Enumerates all 27 hardware colours

#define HW_BLACK          0x14
#define HW_BLUE           0x04
#define HW_BRIGHT_BLUE    0x15
#define HW_RED            0x1C
#define HW_MAGENTA        0x18
#define HW_MAUVE          0x1D
#define HW_BRIGHT_RED     0x0C
#define HW_PURPLE         0x05
#define HW_BRIGHT_MAGENTA 0x0D
#define HW_GREEN          0x16
#define HW_CYAN           0x06
#define HW_SKY_BLUE       0x17
#define HW_YELLOW         0x1E
#define HW_WHITE          0x00
#define HW_PASTEL_BLUE    0x1F
#define HW_ORANGE         0x0E
#define HW_PINK           0x07
#define HW_PASTEL_MAGENTA 0x0F
#define HW_BRIGHT_GREEN   0x12
#define HW_SEA_GREEN      0x02
#define HW_BRIGHT_CYAN    0x13
#define HW_LIME           0x1A
#define HW_PASTEL_GREEN   0x19
#define HW_PASTEL_CYAN    0x1B
#define HW_BRIGHT_YELLOW  0x0A
#define HW_PASTEL_YELLOW  0x03
#define HW_BRIGHT_WHITE   0x0B

// Hardware colours 1, 8, 9, 16 and 17 are duplicates of 0, 5, 3, 4 and 2. Frame buffer
// bytes: the colour in the low six bits, the video mode's idle sync levels in the top
// two (VIDEO::Init puts them in; they are 1 in a mode with negative syncs)
extern uint8_t CPC_HW_COLOUR[NUM_CPC_COLORS];
extern uint16_t CPC_HW_COL16[NUM_CPC_COLORS];

#define TOPLINE_384x288 18
#define BOTLINE_384x288 306
#define BUFLINE_384x288 18
#define TOPLINE_OSD_384x288 28
#define BOTLINE_OSD_384x288 296
#define BUFLINE_OSD_384x288 8

// CRT modes: the TV's overscan hides the edges of the picture. The menus and the OSD
// bar start this far in (VIDEO::crtSafeX/Y; 0 in the VGA modes)
#define CRT_SAFE_X_384 16
#define CRT_SAFE_Y_384 16
#define CRT_SAFE_X_768 32
#define CRT_SAFE_Y_768 24
// The OSD bar's top row in the CRT modes (VIDEO::crtBarY, which an option for the
// user's TV could set later)
#define CRT_BAR_Y_384 16
#define CRT_BAR_Y_768 16

#define TOPLINE_400x300 18
#define BOTLINE_400x300 306
#define BUFLINE_400x300 12
#define TOPLINE_OSD_400x300 28
#define BOTLINE_OSD_400x300 296
#define BUFLINE_OSD_400x300 2

void PreparaPaletaColor();

class VIDEO
{
public:

  // Initialize video
  static void Init();

  // Reset video
  static void Reset();

  ///////////////////////////////////////////////////////////////////////////////////////////////////////
  // Video draw functions
  ///////////////////////////////////////////////////////////////////////////////////////////////////////

  static void (*CRTC_DrawLine)();

  static void vgataskinit(void *unused);

  // The ring ISR's timing, measured in it: how late it came at worst (CPU cycles: the gap to the
  // next run against the usual one), how many times by more than a line (the DMA then plays the
  // last batch of lines again and the frame is one batch longer: a monitor may lose sync), and
  // at which frame (isrFrames counts them). For the log; isrStatsReset() starts again
  static volatile uint32_t isrWorstLate, isrLateCount, isrWorstFrame, isrFrames;
  static void isrStatsReset();

  static uint8_t** gb_buffer_vga;
  static uint32_t** gb_buffer_vga32;
  static uint8_t* videomem;

  static uint16_t spectrum_colors[NUM_SPECTRUM_COLORS];

  static VGA6Bit vga;

  // The CRTC's window (topline, botline, bufline) without or with the OSD bar, whose
  // band OSD's osdBar places: at the top, lower in the CRT modes (overscan)
  static void crtcWindow(bool bar);
  static uint16_t crtSafeX();
  static uint16_t crtSafeY();
  static uint16_t crtBarY();

  static uint32_t border32[32];
  static uint32_t brd;

  static uint8_t OSD;

  static uint32_t* SaveRect;  // What the OSD windows cover, SAVERECT_SIZE bytes

  static TaskHandle_t videoTaskHandle;

  static uint32_t framecnt; // Frames elapsed

};

#define zxColor(color,bright) VIDEO::spectrum_colors[bright ? color + 8 : color]

#define cpcColor(color) CPC_HW_COLOUR[color]

void SDLClear(uint8_t color);

#endif // VIDEO_h
