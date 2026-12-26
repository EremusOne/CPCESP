/*

UI_REM, the interface shared by the RETROESPMachine emulators, from ESPectrum's OSD

Copyright (c) 2023-2026 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]
https://github.com/EremusOne/ESPectrum

Based on ZX-ESPectrum-Wiimote
Copyright (c) 2020-2022 David Crespo [dcrespo3d]
https://github.com/dcrespo3d/ZX-ESPectrum-Wiimote

Based on previous work by Ramón Martinez and Jorge Fuertes
https://github.com/rampa069/ZX-ESPectrum

Inspired by Pete Todd's Awful Spectrum Emulator
https://github.com/retrogubbins/paseVGA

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

// Text drawing: fixed width, or the variable width variant of the same font

#include "ui_rem.h"

bool UI_REM::prop_font = false;
uint8_t UI_REM::prop_digit_w = 0;

// Columns a glyph uses, as a mask with column 0 in bit 7
static inline uint8_t glyphColumns(const unsigned char *pix, int fh) {
    uint8_t cols = 0;
    for (int r = 0; r < fh; r++) cols |= pix[r];
    return cols;
}

void UI_REM::setProportional(bool on) {

    prop_font = on;

    // The digits share the width of the widest one
    prop_digit_w = 0;
    if (!vga || !vga->font) return;
    const Font *f = vga->font;
    for (int ch = '0'; ch <= '9'; ch++) {
        uint8_t cols = glyphColumns(&f->pixels[f->charHeight * ch], f->charHeight);
        if (!cols) continue;
        int first = __builtin_clz((uint32_t) cols << 24);
        int last = 31 - __builtin_ctz((uint32_t) cols << 24);
        uint8_t adv = last - first + 2;
        if (adv > prop_digit_w) prop_digit_w = adv;
    }

}

void UI_REM::glyphMetrics(uint8_t ch, int8_t& lsb, uint8_t& adv) {

    const Font *f = vga->font;
    const int fw = f->charWidth;

    if (!prop_font) { lsb = 0; adv = fw; return; }

    const uint8_t cols = glyphColumns(&f->pixels[f->charHeight * ch], f->charHeight);

    if (!cols) { // Blank: space and friends
        lsb = 0;
        adv = fw >> 1 > 2 ? fw >> 1 : 2;
        return;
    }

    const int first = __builtin_clz((uint32_t) cols << 24);
    const int last = 31 - __builtin_ctz((uint32_t) cols << 24);

    // Box drawing and blocks (CP850 0xB0-0xDF), and anything spanning the
    // whole cell, keep their width so that they join their neighbours
    if ((ch >= 0xB0 && ch <= 0xDF) || (first == 0 && last == fw - 1)) {
        lsb = 0;
        adv = fw;
        return;
    }

    adv = last - first + 2; // Used columns plus one of spacing
    lsb = first;

    if (ch >= '0' && ch <= '9' && prop_digit_w > adv) { // Centered in the common width
        lsb -= (prop_digit_w - adv) >> 1;
        adv = prop_digit_w;
    }

}

// Icons are drawn pixel by pixel, sx x sy each: they are small and only drawn
// when the card changes
void UI_REM::drawIcon(const ui_icon_t* icon, int x, int y, int sx, int sy) {
    if (!icon || !vga) return;
    if (sy <= 0) sy = sx;
    const uint8_t *p = icon->data;
    for (int py = 0; py < icon->h; py++) {
        for (int px = 0; px < icon->w; px += 4) {
            const uint8_t b = *p++;
            for (int k = 0; k < 4; k++) {
                const uint8_t idx = (b >> (6 - 2 * k)) & 3;
                if (!idx) continue;
                const uint8_t c = icon->palette[idx];
                if (sx == 1 && sy == 1) vga->dot(x + px + k, y + py, c);
                else vga->fillRect(x + (px + k) * sx, y + py * sy, sx, sy, c);
            }
        }
    }
}

uint16_t UI_REM::textWidth(const string& s, bool mono) {
    if (!prop_font || mono) return s.length() * osd_font_w;
    uint16_t w = 0;
    int8_t lsb;
    uint8_t adv;
    for (unsigned char ch : s) {
        glyphMetrics(ch, lsb, adv);
        w += adv;
    }
    return w;
}

int UI_REM::drawText(int x, int y, const string& s, bool transparent, int max_x, bool mono) {

    if (!vga || !vga->font) return x;

    const Font *f = vga->font;
    const int fw = f->charWidth;
    const int fh = f->charHeight;

    if (!prop_font || mono) {
        // Fixed width: the same pixels vga->print() puts
        for (unsigned char ch : s) {
            if (max_x >= 0 && x + fw > max_x) break;
            if (transparent) vga->drawChar_transparent(x, y, ch); else vga->drawChar(x, y, ch);
            x += fw;
        }
        return x;
    }

    const uint8_t fc = (vga->frontColor & vga->RGBAXMask) | vga->SBits;
    const uint8_t bc = (vga->backColor & vga->RGBAXMask) | vga->SBits;

    for (unsigned char ch : s) {

        int8_t lsb;
        uint8_t adv;
        glyphMetrics(ch, lsb, adv);

        const unsigned char *pix = &f->pixels[fh * ch];

        int w = adv;
        if (max_x >= 0 && x + w > max_x) {
            // A glyph is drawn whole or not at all: only its spacing column
            // may fall outside. Its last inked column decides.
            const uint8_t cols = glyphColumns(pix, fh);
            int ink = 0;
            for (int c = 0; c < adv; c++) {
                const int bit = c + lsb;
                if (bit >= 0 && bit < fw && (cols & (0x80 >> bit))) ink = c + 1;
            }
            if (x + ink > max_x) break;
            w = max_x - x;
        }
        for (int py = 0; py < fh; py++) {
            const int lineY = y + py;
            if ((unsigned int)lineY >= (unsigned int)vga->yres) continue;
            uint8_t *lineBuf = vga->frameBuffer[lineY];
            const unsigned char dotRow = pix[py];
            for (int c = 0; c < w; c++) {
                const int pxX = x + c;
                if ((unsigned int)pxX >= (unsigned int)vga->xres) continue;
                const int bit = c + lsb;
                const bool on = bit >= 0 && bit < fw && (dotRow & (0x80 >> bit));
                if (on) lineBuf[pxX ^ 2] = fc;
                else if (!transparent) lineBuf[pxX ^ 2] = bc;
            }
        }

        x += w;

    }

    return x;

}
