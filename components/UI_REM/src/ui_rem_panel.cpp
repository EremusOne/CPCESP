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

// The info panel (ui_panel_t): rows of text on a window as large as they need, in
// one column or two. CPCESP's hardware info and keys help

#include "ui_rem.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define PANEL_PAD 8        // Text from the window's sides; between a label and its value
#define PANEL_COL_GAP 16   // Between two columns
#define PANEL_HEAD_GAP 3   // Under a heading's line, before its rows
#define PANEL_POLL_MS 5

struct PanelRow { bool head; string label, value; };

struct PanelCol { size_t first, count; int labelW, w; };

static PanelRow splitRow(const string& r) {
    PanelRow p;
    p.head = r.compare(0, 1, UI_PANEL_HEAD) == 0;
    const string t = p.head ? r.substr(1) : r;
    const size_t tab = t.find('\t');
    p.label = tab == string::npos ? t : t.substr(0, tab);
    p.value = tab == string::npos ? "" : t.substr(tab + 1);
    return p;
}

// A column of rows: the values start where the widest label ends
static PanelCol measure(const vector<PanelRow>& rows, size_t first, size_t count) {
    PanelCol c = { first, count, 0, 0 };
    for (size_t i = first; i < first + count; i++)
        if (!rows[i].head && !rows[i].value.empty()) c.labelW = max(c.labelW, (int) UI_REM::textWidth(rows[i].label));
    for (size_t i = first; i < first + count; i++) {
        const PanelRow& r = rows[i];
        const int w = r.head || r.value.empty() ? UI_REM::textWidth(r.label)
                                                 : c.labelW + PANEL_PAD + UI_REM::textWidth(r.value);
        c.w = max(c.w, w);
    }
    return c;
}

// The emulated picture must be redrawn once the panel is gone
struct PanelDirty {
    ~PanelDirty() { if (UI_REM::cfg_screenDirty) UI_REM::cfg_screenDirty(); }
};

void UI_REM::infoPanel(const ui_panel_t& p) {

    if (!vga) return;
    PanelDirty dirtyGuard;
    if (font) vga->setFont(*font);

    vector<PanelRow> rows;
    for (const string& r : p.rows) rows.push_back(splitRow(r));
    const size_t n = rows.size();

    const int fh = osd_font_h;
    const bool hasFoot = !p.footer.empty() || !p.footerRight.empty();
    const int titleH = fh + 4;                  // The title bar and the line under it
    const int footH = hasFoot ? fh + 2 : 0;
    const int chrome = 2 + titleH + 4 + 4 + footH; // Borders, title, space above and below the rows, footer

    // The room there is: inside the margins the menus keep (CRT overscan, wide modes)
    uint16_t ox = 0, oy = 0;
    if (cfg_menuOrigin) cfg_menuOrigin(ox, oy);
    const int availW = scrW - 2 * ox;
    const int availH = scrH - 2 * oy;

    // One column if it fits; else two, split where they halve best (at a heading, if there
    // are any); else one with the rows closer; else what fits of one. Where pixels are twice
    // as tall as wide (720x288) two columns first: one would be a tall, narrow strip. A
    // heading takes a few pixels more, under its line
    int lineH = fh + style.row_gap;
    int headGap = PANEL_HEAD_GAP;
    vector<PanelCol> cols;
    const PanelCol one = measure(rows, 0, n);
    const bool wide = scrW > 2 * scrH;
    bool anyHead = false;
    for (const PanelRow& r : rows) anyHead |= r.head;
    auto width = [](const vector<PanelCol>& c) {
        int w = 2 + 2 * PANEL_PAD;
        for (size_t i = 0; i < c.size(); i++) w += c[i].w + (i ? PANEL_COL_GAP : 0);
        return w;
    };
    auto height = [&](const vector<PanelCol>& c) {
        int m = 0;
        for (const PanelCol& k : c) {
            int t = (int) k.count * lineH;
            for (size_t i = k.first; i < k.first + k.count; i++) if (rows[i].head) t += headGap;
            m = max(m, t);
        }
        return m;
    };

    size_t best = 0, bestRows = n;
    for (size_t i = 1; i < n; i++)
        if ((rows[i].head || !anyHead) && max(i, n - i) < bestRows) { best = i; bestRows = max(i, n - i); }
    vector<PanelCol> two;
    if (best) two = { measure(rows, 0, best), measure(rows, best, n - best) };
    const bool oneFits = chrome + height({ one }) <= availH && width({ one }) <= availW;
    const bool twoFits = best && chrome + height(two) <= availH && width(two) <= availW;

    if (twoFits && (wide || !oneFits)) cols = two;
    else if (oneFits) cols = { one };
    else {
        lineH = fh;
        headGap = 0;
        cols = { one };
    }

    const int w = min(width(cols), availW);
    const int h = min(chrome + height(cols), availH);
    const int x = scrAlignCenterX(w);
    const int y = scrAlignCenterY(h);

    // The window, as the dialogs: border, body, title bar
    vga->rect(x, y, w, h, colors.dialog_border);
    vga->fillRect(x + 1, y + 1, w - 2, h - 2, colors.dialog_bg);
    if (!cfg_drawTitle || !cfg_drawTitle(p.title, x, y, w)) {
        vga->fillRect(x + 1, y + 1, w - 2, fh, colors.dialog_title_bg);
        vga->setTextColor(colors.dialog_title_fg, colors.dialog_title_bg);
        drawText(x + osd_font_w + 1, y + 1, p.title);
    }
    drawTitleDecor(x, y, w);

    // The rows: headings in the title's white over a line of the border's grey, labels
    // and values in two colours
    const int top = y + 1 + titleH + 4;
    const int bottom = y + h - 1 - footH - 4;
    const int right = x + w - 1 - PANEL_PAD;
    int cx = x + 1 + PANEL_PAD;
    for (const PanelCol& c : cols) {
        int cy = top;
        for (size_t i = c.first; i < c.first + c.count && cy + fh <= bottom; i++) {
            const PanelRow& r = rows[i];
            if (r.head) {
                vga->setTextColor(colors.dialog_title_fg, colors.dialog_bg);
                drawText(cx, cy, r.label, true, right);
                if (lineH > fh) vga->line(cx, cy + fh, min(cx + c.w, right) - 1, cy + fh, colors.dialog_border);
            } else if (r.value.empty()) {
                vga->setTextColor(colors.dialog_fg, colors.dialog_bg);
                drawText(cx, cy, r.label, true, right);
            } else {
                vga->setTextColor(colors.fd_card_key_fg, colors.dialog_bg);
                drawText(cx, cy, r.label, true, right);
                vga->setTextColor(colors.dialog_fg, colors.dialog_bg);
                drawText(cx + c.labelW + PANEL_PAD, cy, r.value, true, right);
            }
            cy += lineH + (r.head ? headGap : 0);
        }
        cx += c.w + PANEL_COL_GAP;
    }

    // The bar at the bottom, as the welcome screen's
    if (hasFoot) {
        const int by = y + h - 1 - footH;
        vga->fillRect(x + 1, by, w - 2, footH, colors.dialog_title_bg);
        vga->setTextColor(colors.dialog_title_fg, colors.dialog_title_bg);
        if (!p.footer.empty()) drawText(x + 1 + PANEL_PAD / 2, by + 1, p.footer, true);
        if (!p.footerRight.empty()) drawText(x + w - 1 - PANEL_PAD / 2 - textWidth(p.footerRight), by + 1, p.footerRight, true);
    }

    // Until ENTER, ESC, a fire button or closeKey. ENTER and closeKey count once they
    // have been up: the key that opened the panel, held, does not close it
    fabgl::Keyboard* kbd = cfg_keyboard ? cfg_keyboard() : nullptr;
    bool enterArmed = !kbd || !kbd->isVKDown(fabgl::VK_RETURN);
    bool closeArmed = p.closeKey == fabgl::VK_NONE || !kbd || !kbd->isVKDown(p.closeKey);
    while (1) {
        fabgl::VirtualKeyItem k;
        bool closed = false;
        while (readKbd(&k)) {
            if (k.vk == fabgl::VK_RETURN && !k.down) enterArmed = true;
            if (p.closeKey != fabgl::VK_NONE && k.vk == p.closeKey && !k.down) closeArmed = true;
            if (!k.down) continue;
            if ((k.vk == fabgl::VK_RETURN && enterArmed) || (k.vk == p.closeKey && closeArmed) ||
                k.vk == fabgl::VK_ESCAPE || k.vk == fabgl::VK_JOY1A || k.vk == fabgl::VK_JOY1B ||
                k.vk == fabgl::VK_JOY2A || k.vk == fabgl::VK_JOY2B) closed = true;
        }
        if (closed) break;
        vTaskDelay(PANEL_POLL_MS / portTICK_PERIOD_MS);
    }
    click();

}
