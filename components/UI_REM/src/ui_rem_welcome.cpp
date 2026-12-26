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

// The welcome screen (ui_welcome_t), from CPCESP's ShowStartMsg

#include "ui_rem.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define WELCOME_MARGIN 16   // Between the window's edge and the widest element
#define WELCOME_GAP 8       // Between the parts: band, text, cards, bottom lines
#define WELCOME_POLL_MS 20

// Pixels twice as tall as wide (720x288, 640x240): the pictures go twice as
// wide, so that a QR code stays square
static int pictureScaleX() { return UI_REM::scrW > 2 * UI_REM::scrH ? 2 : 1; }

static vector<string> splitLines(const char* text) {
    vector<string> lines;
    string s = text ? text : "";
    size_t start = 0;
    while (start <= s.size()) {
        size_t end = s.find('\n', start);
        if (end == string::npos) end = s.size();
        lines.push_back(s.substr(start, end - start));
        start = end + 1;
    }
    // Empty lines at the end would only leave a gap before the cards
    while (!lines.empty() && lines.back().empty()) lines.pop_back();
    return lines;
}

// A line centred in the window, on its background
static void centredLine(int x0, int w, int y, const string& s, uint8_t fg, uint8_t bg) {
    UI_REM::vga->fillRect(x0 + 2, y, w - 4, UI_REM::osd_font_h, bg);
    UI_REM::vga->setTextColor(fg, bg);
    UI_REM::drawText(x0 + (w - UI_REM::textWidth(s)) / 2, y, s);
}

#define WELCOME_NONE 0
#define WELCOME_ACCEPT 1    // ENTER, fire A
#define WELCOME_CANCEL 2    // ESC, fire B: they accept too, without escCloses

// Every key that comes in the meantime is taken, so none reaches the machine.
// With canClose, the answer as soon as one of those that close the screen is
// pressed; WELCOME_NONE otherwise
static int waitKeys(int ms, bool canClose, bool escCloses, const char* letters = nullptr, char* letter = nullptr) {
    for (int t = 0; t < ms; t += WELCOME_POLL_MS) {
        fabgl::VirtualKeyItem k;
        int answer = WELCOME_NONE;
        while (UI_REM::readKbd(&k)) {
            if (!k.down || answer) continue;
            // One of the letters that close it too
            const int v = k.vk;
            const char ch = v >= fabgl::VK_a && v <= fabgl::VK_z ? 'A' + (v - fabgl::VK_a)
                          : v >= fabgl::VK_A && v <= fabgl::VK_Z ? 'A' + (v - fabgl::VK_A) : 0;
            if (ch && letters && strchr(letters, ch)) {
                answer = WELCOME_ACCEPT;
                if (canClose && letter) *letter = ch;
                continue;
            }
            if (k.vk == fabgl::VK_RETURN || k.vk == fabgl::VK_JOY1A || k.vk == fabgl::VK_JOY2A) answer = WELCOME_ACCEPT;
            else if (k.vk == fabgl::VK_JOY1B || k.vk == fabgl::VK_JOY2B) answer = escCloses ? WELCOME_CANCEL : WELCOME_ACCEPT;
            else if (k.vk == fabgl::VK_ESCAPE && escCloses) answer = WELCOME_CANCEL;
        }
        if (answer && canClose) return answer;
        vTaskDelay(WELCOME_POLL_MS / portTICK_PERIOD_MS);
    }
    return WELCOME_NONE;
}

// The emulated picture must be redrawn once the screen is gone
struct WelcomeDirty {
    ~WelcomeDirty() { if (UI_REM::cfg_screenDirty) UI_REM::cfg_screenDirty(); }
};

bool UI_REM::welcome(const ui_welcome_t& wc) {

    if (wc.letter) *wc.letter = 0;

    if (!vga) return false;
    WelcomeDirty dirtyGuard;
    if (font) vga->setFont(*font);

    const int sx = pictureScaleX();
    const int fh = osd_font_h;
    const int lineH = fh + 2;

    int logoW = 0, logoH = 0;
    if (wc.logo) {
        logoW = wc.logo[4] | (wc.logo[5] << 8);
        logoH = wc.logo[6] | (wc.logo[7] << 8);
    }

    const vector<string> lines = splitLines(wc.text);

    // The cards: the QR code (white, with its quiet zone) on top of the plate,
    // the mark and the name under it
    const int markGap = 4 * sx;
    const int platePad = 6 * sx;
    struct Card { const ui_welcome_card_t* c; int w, h, rowW; };
    vector<Card> cards;
    int cardsW = 0, cardsH = 0;
    for (const ui_welcome_card_t& c : wc.cards) {
        if (!c.qr) continue;
        Card k = { &c, 0, 0, 0 };
        k.rowW = textWidth(c.name) + (c.mark ? c.mark->w * sx + markGap : 0);
        k.w = max((int) c.qr->w * sx, k.rowW + 2 * platePad);
        k.h = c.qr->h + max((int) (c.mark ? c.mark->h : 0), fh) + platePad;
        cardsH = max(cardsH, k.h);
        cards.push_back(k);
    }
    // All the plates as wide and as tall as the largest one: the QR codes
    // differ with the length of their links
    int plateW = 0;
    for (const Card& k : cards) plateW = max(plateW, k.w);
    for (Card& k : cards) { k.w = plateW; k.h = cardsH; }
    if (!cards.empty()) cardsW = cards.size() * plateW + (cards.size() - 1) * 3 * WELCOME_GAP * sx;

    // The countdown at its widest
    char count[48];
    snprintf(count, sizeof(count), wc.countdown, (int) wc.seconds);

    int contentW = max(logoW * sx, cardsW);
    for (const string& l : lines) contentW = max(contentW, (int) textWidth(l));
    if (wc.warning) contentW = max(contentW, (int) textWidth(wc.warning));
    // The footer's bar: the web at its left, the version at its right
    const int barPad = 4;
    if (wc.footer || wc.footerRight)
        contentW = max(contentW, (wc.footer ? (int) textWidth(wc.footer) : 0) + 2 * WELCOME_GAP +
                                 (wc.footerRight ? (int) textWidth(wc.footerRight) : 0) + 2 * barPad);
    if (wc.bandText) contentW = max(contentW, (int) textWidth(wc.bandText));
    contentW = max(contentW, (int) textWidth(count));
    contentW = max(contentW, (int) textWidth(wc.pressKey));

    const int bandTextH = wc.bandText ? fh + WELCOME_GAP / 2 : 0;   // Under the logo
    const int bandH = logoH ? logoH + bandTextH + 2 * WELCOME_GAP : 0;
    int h = 2 + bandH + WELCOME_GAP + (int) lines.size() * lineH + WELCOME_GAP;
    if (!cards.empty()) h += cardsH + WELCOME_GAP;
    if (wc.warning) h += lineH;
    h += lineH + 4;   // The countdown, then the key to press
    const int barH = fh + 2;
    if (wc.footer || wc.footerRight) h += barH;

    const int w = min(contentW + 2 * WELCOME_MARGIN, (int) scrW);
    const int x0 = scrAlignCenterX(w);
    const int y0 = h < scrH ? scrAlignCenterY(h) : 0;

    vga->clear(wc.screenColor);
    vga->fillRect(x0, y0, w, h, wc.bg);
    vga->rect(x0, y0, w, h, wc.outerBorder);
    vga->rect(x0 + 1, y0 + 1, w - 2, h - 2, wc.innerBorder);

    int y = y0 + 2;

    // The logo on its band
    if (logoH) {
        vga->fillRect(x0 + 2, y, w - 4, bandH, wc.logoBg);
        const uint8_t* p = wc.logo + 8;
        const int lx = x0 + (w - logoW * sx) / 2, ly = y + WELCOME_GAP;
        for (int i = 0; i < logoH; i++)
            for (int n = 0; n < logoW; n++, p++)
                for (int s = 0; s < sx; s++) vga->dotFast(lx + n * sx + s, ly + i, *p);
        if (wc.bandText) centredLine(x0, w, ly + logoH + WELCOME_GAP / 2, wc.bandText, wc.bandTextColor, wc.logoBg);
        y += bandH;
    }
    y += WELCOME_GAP;

    for (size_t i = 0; i < lines.size(); i++, y += lineH)
        if (!lines[i].empty()) centredLine(x0, w, y, lines[i], i ? wc.fg : wc.titleColor, wc.bg);
    y += WELCOME_GAP;

    // The cards, side by side
    if (!cards.empty()) {
        int cx = x0 + (w - cardsW) / 2;
        for (const Card& k : cards) {
            const ui_welcome_card_t& c = *k.c;
            vga->fillRect(cx, y, k.w, k.h, wc.plateColor);
            // The QR code in the middle of what the name's row leaves, the row at the bottom
            const int rowH = max((int) (c.mark ? c.mark->h : 0), fh);
            const int ry = y + k.h - platePad - rowH;
            drawIcon(c.qr, cx + (k.w - c.qr->w * sx) / 2, y + (ry - y - c.qr->h) / 2, sx, 1);
            int rx = cx + (k.w - k.rowW) / 2;
            if (c.mark) {
                drawIcon(c.mark, rx, ry + (rowH - c.mark->h) / 2, sx, 1);
                rx += c.mark->w * sx + markGap;
            }
            vga->setTextColor(c.nameColor, wc.plateColor);
            drawText(rx, ry + (rowH - fh) / 2, c.name);
            cx += k.w + 3 * WELCOME_GAP * sx;
        }
        y += cardsH + WELCOME_GAP;
    }

    if (wc.warning) { centredLine(x0, w, y, wc.warning, wc.warnColor, wc.bg); y += lineH; }

    // The footer's bar, at the bottom of the window
    if (wc.footer || wc.footerRight) {
        const int by = y0 + h - 2 - barH;
        vga->fillRect(x0 + 2, by, w - 4, barH, wc.footerBg);
        vga->setTextColor(wc.footerColor, wc.footerBg);
        if (wc.footer) drawText(x0 + 2 + barPad, by + 1, wc.footer);
        if (wc.footerRight) drawText(x0 + w - 2 - barPad - textWidth(wc.footerRight), by + 1, wc.footerRight);
    }

    // The countdown, a second at a time; keys pressed meanwhile are dropped
    for (int s = wc.seconds; s > 0; s--) {
        snprintf(count, sizeof(count), wc.countdown, s);
        centredLine(x0, w, y, count, wc.fg, wc.bg);
        waitKeys(1000, false, wc.escCloses);
    }

    // Then the key that closes it, blinking
    int answer = WELCOME_NONE;
    for (bool on = true; !answer; on = !on) {
        if (on) centredLine(x0, w, y, wc.pressKey, wc.titleColor, wc.bg);
        else vga->fillRect(x0 + 2, y, w - 4, fh, wc.bg);
        answer = waitKeys(on ? 700 : 300, true, wc.escCloses, wc.letters, wc.letter);
    }

    click();
    vga->clear(wc.screenColor);
    return answer == WELCOME_ACCEPT;

}
