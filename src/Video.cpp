/*

cpcESP, an Amstrad CPC emulator for Espressif ESP32 SoC

Copyright (c) 2024 Víctor Iborra [Eremus]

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


#include "Video.h"
#include "cpuESP.h"
#include "MemESP.h"
#include "ZXKeyb.h"
#include "Config.h"
#include "OSDMain.h"
#include "hardpins.h"
#include "Z80_JLS/z80.h"
#include "Z80_JLS/z80operations.h"

#pragma GCC optimize("O3")

VGA6Bit VIDEO::vga;

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// VGA STANDARD MODES (IN STANDARD MODE TIMING DEPENDS ON PWM_AUDIO)
#define VgaMode_384x288_60HZ { 16, 32, 48, 384, 3, 10, 10, 576, 2, 0, 0, 51,51,6,4,8,5,0 } // 35417 / 59.13
#define VgaMode_400x300_60HZ { 20, 64, 44, 400, 0, 4, 24, 600, 2, 0, 0, 0,0,6,3,6,3,0 }
#define VgaMode_720x288_60HZ { 24, 72, 96, 720, 1, 3, 17, 576, 2, 0, 0, 228,204,5,1,6,1,0 }  // 35820 / 60.0
// VGA 50HZ MODES
#define VgaMode_384x288_50HZ { 32, 24, 32, 384, 5, 5, 39, 576, 2, 0, 0, 59,221,4,4,5,4,0 } // 31300 / 50.0801282
// The vertical blanking split as in the 60 Hz mode (VESA 800x600): front porch 0, back porch 21
#define VgaMode_400x300_50HZ { 20, 64, 44, 400, 0, 4, 21, 600, 2, 0, 0, 138,145,7,5,6,4,0 } // 31300 / 50.0801282
#define VgaMode_720x288_50HZ { 24, 72, 96, 720, 22, 3, 24, 576, 2, 0, 0, 20,107,7,2,7,2,0 }  // 31300 / 50.0801282
// 576p (CEA-861 720x576 50 Hz: 864x625, negative syncs) at the CPC's 50.08 Hz, a
// pixel clock 0.16% above its 27 MHz: for capture cards, HDMI converters and
// monitors that only take standard timings. The audio is paced by the CPC's rate
// The only mode with negative syncs: the frame buffer bytes carry them (CPC_HW_COLOUR)
#define VgaMode_720x576_50HZ { 12, 64, 68, 720, 5, 5, 39, 576, 2, 1, 1, 59,209,6,2,7,2,0 }  // 31300 / 50.0801282
// TV MODES
#define VgaMode_384x288_TV { 28, 48, 52, 384, 10, 3, 11, 288, 1, 0, 0, 0,0,8,13,8,13,0 } // 15625 / 50.0801282
#define VgaMode_768x288_TV { 56, 96, 104, 768, 10, 3, 11, 288, 1, 0, 0,  51, 51, 7, 5, 7, 5, 0 }  // 15625 / 16000000 / 50.080128205128201
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
static const unsigned short int programVidmodes[][VGA_MODE_PROPERTY_COUNT] = {        
	VgaMode_384x288_60HZ , VgaMode_400x300_60HZ , VgaMode_720x288_60HZ,
    VgaMode_384x288_50HZ , VgaMode_400x300_50HZ , VgaMode_720x288_50HZ,
	VgaMode_384x288_TV   , VgaMode_384x288_TV   , VgaMode_768x288_TV,
	VgaMode_720x576_50HZ
};

// Hardware colours 1, 8, 9, 16 and 17 are duplicates of 0, 5, 3, 4 and 2
uint8_t CPC_HW_COLOUR[NUM_CPC_COLORS]={
CPC_WHITE,
CPC_WHITE,
CPC_SEAGREEN,
CPC_PASTELYELLOW,
CPC_BLUE,
CPC_PURPLE,
CPC_CYAN,
CPC_PINK,
CPC_PURPLE,
CPC_PASTELYELLOW,
CPC_BRIGHTYELLOW,
CPC_BRIGHTWHITE,
CPC_BRIGHTRED,
CPC_BRIGHTMAGENTA,
CPC_ORANGE,
CPC_PASTELMAGENTA,
CPC_BLUE,
CPC_SEAGREEN,
CPC_BRIGHTGREEN,
CPC_BRIGHTCYAN,
CPC_BLACK,
CPC_BRIGHTBLUE,
CPC_GREEN,
CPC_SKYBLUE,
CPC_MAGENTA,
CPC_PASTELGREEN,
CPC_LIME,
CPC_PASTELCYAN,
CPC_RED,
CPC_MAUVE,
CPC_YELLOW,
CPC_PASTELBLUE
};

uint16_t CPC_HW_COL16[NUM_CPC_COLORS]={
  0x1515, 0x1515, 0x1c1c, 0x1f1f, 0x1010, 0x1313, 0x1414, 0x1717,
  0x1313, 0x1f1f, 0x0f0f, 0x3f3f, 0x0303, 0x3333, 0x0707, 0x3737,
  0x1010, 0x1c1c, 0x0c0c, 0x3c3c, 0x0000, 0x3030, 0x0404, 0x3434,
  0x1111, 0x1d1d, 0x0d0d, 0x3d3d, 0x0101, 0x3131, 0x0505, 0x3535
};

uint16_t VIDEO::spectrum_colors[NUM_SPECTRUM_COLORS] = {
    BLACK,     BLUE,     RED,     MAGENTA,     GREEN,     CYAN,     YELLOW,     WHITE,
    BRI_BLACK, BRI_BLUE, BRI_RED, BRI_MAGENTA, BRI_GREEN, BRI_CYAN, BRI_YELLOW, BRI_WHITE, ORANGE
};

uint8_t** VIDEO::gb_buffer_vga;
uint32_t** VIDEO::gb_buffer_vga32;
uint8_t* VIDEO::videomem;

uint32_t VIDEO::brd;
uint32_t VIDEO::border32[NUM_CPC_COLORS];
uint8_t VIDEO::OSD = 0;
uint32_t* VIDEO::SaveRect;
uint32_t VIDEO::framecnt = 0;



static unsigned int lin_end;


void SDLClear(uint8_t color) {

 unsigned int a32= CPC_HW_COLOUR[color];
 a32= a32 | (a32<<8) | (a32<<16) | (a32<<24);
 for (int y=0; y < OSD::scrH ; y++)
  for (int x=0; x < OSD::scrW >> 2; x++)
   VIDEO::gb_buffer_vga32[y][x]= a32;

}

//
// Ring ISR: single batch, EOF on last inactive descriptor.
// When ISR fires, DMA outputs last pixel → safe to modify stqe_next + bufs.
//
volatile uint32_t VIDEO::isrWorstLate = 0, VIDEO::isrLateCount = 0, VIDEO::isrWorstFrame = 0, VIDEO::isrFrames = 0;
static uint32_t isrLast = 0, isrPrev = 0, isrUsual = 0;

void VIDEO::isrStatsReset() {
    isrUsual = 0;
    isrWorstLate = 0;
    isrLateCount = 0;
}

IRAM_ATTR void VGA6Bit::interrupt(void *arg) {

    VGA6Bit *vga = (VGA6Bit *)arg;
    DMABufferDescriptor *ring = vga->ringDesc;
    int dpb = vga->ringDescsPerBatch;
    int vgaLine = vga->ringLineIndex;

    // How late this run is: a late one leaves a short gap to the next. Two gaps alike are the
    // batch's own period; a gap shorter than it by more than a line means the DMA went on with the
    // old lines before this ran
    uint32_t now;
    asm volatile("rsr %0, ccount" : "=a"(now));
    const uint32_t gap = now - isrLast;
    isrLast = now;
    if (gap + (gap >> 6) >= isrPrev && isrPrev + (isrPrev >> 6) >= gap) isrUsual = gap;
    isrPrev = gap;
    if (isrUsual && gap < isrUsual) {
        const uint32_t late = isrUsual - gap;
        if (late > isrUsual / (uint32_t) (dpb >> 1)) VIDEO::isrLateCount = VIDEO::isrLateCount + 1;
        if (late > VIDEO::isrWorstLate) { VIDEO::isrWorstLate = late; VIDEO::isrWorstFrame = VIDEO::isrFrames; }
    }

    // Update pixel buf pointers — branch-free inner loops,
    // shift instead of division for vDiv 1 & 2
    void **fb = vga->ringFrameBuffer;
    int hRes = vga->ringHRes;

    if (vga->ringScanlineMode) {
        int blackIdx = vga->ringScanlineBlackIdx;
        for (int i = 1; i < dpb; i += 2) {
            ring[i].setBuffer(fb[(vgaLine & 1) ? blackIdx : (vgaLine >> 1)], hRes);
            vgaLine++;
        }
    } else {
        int vDiv = vga->ringVDiv;
        if (vDiv == 1) {
            for (int i = 1; i < dpb; i += 2)
                ring[i].setBuffer(fb[vgaLine++], hRes);
        } else if (vDiv == 2) {
            for (int i = 1; i < dpb; i += 2) {
                ring[i].setBuffer(fb[vgaLine >> 1], hRes);
                vgaLine++;
            }
        } else {
            for (int i = 1; i < dpb; i += 2) {
                ring[i].setBuffer(fb[vgaLine / vDiv], hRes);
                vgaLine++;
            }
        }
    }

    // Signal vsync once per frame at the precomputed line
    bool isVsync = (vgaLine == vga->ringVsyncLine);

    // Redirect or loop based on state left by previous ISR
    if (vgaLine == vga->ringVRes) {
        ring[dpb - 1].next(vga->blankDesc0[0]);
        vgaLine = 0;
    } else {
        ring[dpb - 1].next(ring[0]);
    }

    vga->ringLineIndex = vgaLine;

    if (isVsync) {
        CPCESP::VID_vsync = true;
        VIDEO::isrFrames = VIDEO::isrFrames + 1;
    }

}

void precalcborder32()
{
    for (int i = 0; i < NUM_CPC_COLORS; i++) {
        uint8_t border = CPC_HW_COLOUR[i];
        VIDEO::border32[i] = border | (border << 8) | (border << 16) | (border << 24);
    }
}

const int redPins[] = {RED_PINS_6B};
const int grePins[] = {GRE_PINS_6B};
const int bluPins[] = {BLU_PINS_6B};

void VIDEO::vgataskinit(void *unused) {

    OSD::scrW = programVidmodes[Config::videomode][vmodeproperties::hRes];
    OSD::scrH = (programVidmodes[Config::videomode][vmodeproperties::vRes] / programVidmodes[Config::videomode][vmodeproperties::vDiv]) /* >> Config::scanlines */ ;

    vga.VGA6Bit_useinterrupt=true;

    // CRT Centering, and composite sync for VGA-SCART cables without the gate
    if (Config::videoCRT()) {
        vga.CenterH = Config::CenterH;
        vga.CenterV = Config::CenterV;
        vga.compositeSync = Config::csync;
    }

    // Scanlines: the VGA modes with each line once (vDiv 1), the driver's fake
    // scanline mode puts a black line after each. Same timing and frame buffer
    // (plus the black line), so the frame pacing does not change
    static unsigned short int selectedVideoMode[VGA_MODE_PROPERTY_COUNT];
    memcpy(selectedVideoMode, programVidmodes[Config::videomode], sizeof selectedVideoMode);
    if (Config::scanlines && !Config::videoCRT()) selectedVideoMode[vmodeproperties::vDiv] = 1;

    vga.init(selectedVideoMode, redPins, grePins, bluPins, HSYNC_PIN, VSYNC_PIN); // Init mode

    vTaskDelete(NULL);

}

// See CRT_SAFE_X_384 (Video.h)
uint16_t VIDEO::crtSafeX() {
    if (!Config::videoCRT()) return 0;
    return OSD::scrW == 768 ? CRT_SAFE_X_768 : CRT_SAFE_X_384;
}

uint16_t VIDEO::crtSafeY() {
    if (!Config::videoCRT()) return 0;
    return OSD::scrW == 768 ? CRT_SAFE_Y_768 : CRT_SAFE_Y_384;
}

uint16_t VIDEO::crtBarY() {
    if (!Config::videoCRT()) return 0;
    return OSD::scrW == 768 ? CRT_BAR_Y_768 : CRT_BAR_Y_384;
}

// With the bar the picture goes up 10 rows and the CRTC leaves out the rows of the
// bar and those above it (CRT), filled here in the bar's colour: they kept the picture
void VIDEO::crtcWindow(bool bar) {
    CRTC& c = CPCESP::crtc_jc;
    if (OSD::scrW == 400) {
        c.topline = bar ? TOPLINE_OSD_400x300 : TOPLINE_400x300;
        c.botline = bar ? BOTLINE_OSD_400x300 : BOTLINE_400x300;
        c.bufline = bar ? BUFLINE_OSD_400x300 : BUFLINE_400x300;
    } else {
        c.topline = bar ? TOPLINE_OSD_384x288 + crtBarY() : TOPLINE_384x288;
        c.botline = bar ? BOTLINE_OSD_384x288 : BOTLINE_384x288;
        c.bufline = bar ? BUFLINE_OSD_384x288 : BUFLINE_384x288;
    }
    if (bar && crtBarY()) vga.fillRect(0, 0, OSD::scrW, crtBarY(), OSD_BAR_BG);
}

TaskHandle_t VIDEO::videoTaskHandle;

void VIDEO::Init() {

    xTaskCreatePinnedToCore(&VIDEO::vgataskinit, "videoTask", 1024, NULL, 5, &videoTaskHandle, 1);

    // Wait for vertical sync to ensure vga.init is done
    for (;;) {
        if (CPCESP::VID_vsync) break;
    }

    // Precalculate colors for current VGA mode
    for (int i = 0; i < NUM_SPECTRUM_COLORS; i++) {
        spectrum_colors[i] = (spectrum_colors[i] & VIDEO::vga.RGBAXMask) | VIDEO::vga.SBits;
    }

    // And the CPC's, which the emulation writes to the frame buffer as they are
    for (int i = 0; i < NUM_CPC_COLORS; i++) {
        CPC_HW_COLOUR[i] = (CPC_HW_COLOUR[i] & VIDEO::vga.RGBAXMask) | VIDEO::vga.SBits;
        CPC_HW_COL16[i] = (CPC_HW_COL16[i] & (VIDEO::vga.RGBAXMask * 0x0101)) | (VIDEO::vga.SBits * 0x0101);
    }

    precalcborder32();  // Precalc border 32 bits values

    CPCESP::gate_array_chip.gaborder = 1; // Border color
    VIDEO::brd = VIDEO::border32[1];

    VIDEO::crtcWindow(false);

    SaveRect = (uint32_t *) heap_caps_malloc(SAVERECT_SIZE, MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);

    videomem = MemESP::ram_array[0];

    gb_buffer_vga = VIDEO::vga.frameBuffer;
    gb_buffer_vga32 = (uint32_t **) VIDEO::vga.frameBuffer;

}

void VIDEO::Reset() {

    OSD = 0;

    SDLClear(0x14); // Clear to black (0x14)

}
