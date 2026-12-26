/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

Copyright (c) 2024-2026 Víctor Iborra [Eremus]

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

#ifndef GATE_ARRAY_HPP
#define GATE_ARRAY_HPP

#include <cstdint>
#include "Video.h"

class GateArray {

public:

    GateArray();

    void precalculate_pen_index();

    void updaterambanking();

    // With MemESP::ramExpBlocks (the RAM expansion) the paging goes through these and not
    // through updaterambanking, which Ports.cpp keeps for the machine without one
    void ramExpWrite(uint8_t data); // 0xC0: ramconfig and ramBank
    void mrerExp();                 // 0x80: the ROM enables have changed
    void updaterambankingExp();

    void remakelookup_320();
    void remakelookup_640();
    void remakelookup_mode3();   // Pen change in mode 3

    // One LUT per video mode (lut), each always right for the pens its mode
    // uses, so taking a mode only points look8bpp to it (selectMode). A pen change
    // patches the LUT in use and leaves the pen pending in the other modes that
    // use it (lutPending); they are patched when the GA takes them.
    // remakelookup_320/640 rebuild the LUT of the present mode from scratch and
    // leave the other modes to be rebuilt too.
    // Mode 1 has four LUTs instead of one (lut1Slot), each for the colours of
    // pens 0-3 it was built with (lut1Key), and is never patched in place: a pen
    // change in mode 1, or taking mode 1, looks up the LUT for the present
    // colours (mode1Table). Rasters that switch a pen among a few colours (One
    // Screen Colonies) then only swap pointers.
    void penChanged(int pen);   // gapal[pen] has changed
    void selectMode();          // The GA has taken CPCESP::videoMode
    void patchPen(int pen);     // Patch look8bpp for one pen of the present mode

    // LUT of the present mode, lut[CPCESP::videoMode]. By VRAM byte: one uint32_t
    // (4 pixels) at 320, two (8 pixels) at 640
    uint32_t (*look8bpp)[2];
    uint16_t lutPending[4];     // Pens of each mode whose LUT entries are out of date
    uint32_t lut[4][256][2] __attribute__((aligned(32)));
    uint32_t lut1More[3][256][2] __attribute__((aligned(32)));   // Mode 1 LUTs 1-3 (0 is lut[1])
    uint32_t (*lut1Slot[4])[2];
    uint32_t lut1Key[4];        // Colours of pens 0-3 of each mode 1 LUT, ~0 when not built
    uint8_t lut1Lru[4];         // Mode 1 LUTs, most recently used first

    int gapal[16];
    unsigned char gaborder;
    int palentry;
    unsigned char ramconfig;
    unsigned char ramBank;      // 0-7, bits 3-5 of the RAM banking register; only used with the RAM expansion
    unsigned char ramconfigBefore;

    int pal_chg_mode0[16][32];

private:

    void remake320();         // Rebuild look8bpp for the present mode
    void mode1Table();        // Point look8bpp to the mode 1 LUT of the present colours
    void remake640();

    void remake_mode0_320();
    void remake_mode1_320();
    void remake_mode2_320();
    void remake_mode3_320();
    void remake_mode0_640();  // For 720/768 resolution (2 pixels doubled to 8)
    void remake_mode1_640();  // For 720/768 resolution (4 pixels doubled to 8)
    void remake_mode2_640();  // For 720/768 resolution (8 pixels per byte)
    void remake_mode3_640();  // Mode 3: mode 0 pixels, pens 0 to 3

    uint8_t precalc_mode0[512];
    uint8_t precalc_mode1[1024];

};

#endif // GATE_ARRAY_HPP