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

// A list dialog: a long list the user moves through, selects in and picks
// from, with the rows given by the emulator a page at a time. Built from
// ESPectrum's tape block browser (OSD::menuTape / tapemenuRedraw).

#include "ui_rem.h"

static inline uint8_t rowPitch() { return UI_REM::osd_font_h + UI_REM::style.row_gap; }

static bool isKey(fabgl::VirtualKey vk, fabgl::VirtualKey a, fabgl::VirtualKey b, fabgl::VirtualKey c) {
    return vk == a || vk == b || vk == c;
}

// Text with '&' before each hot key letter, at the cursor
static void statusText(const string& s, uint8_t cols) {
    const ui_element_colors_t& c = UI_REM::colors;
    UI_REM::vga->setTextColor(c.fd_status_fg, c.fd_status_bg);
    uint8_t n = 0;
    for (size_t i = 0; i < s.length() && n < cols; i++, n++) {
        if (s[i] == '&' && i + 1 < s.length()) {
            UI_REM::vga->setTextColor(c.fd_status_key_fg, c.fd_status_bg);
            UI_REM::vga->print(s[++i]);
            UI_REM::vga->setTextColor(c.fd_status_fg, c.fd_status_bg);
        } else {
            UI_REM::vga->print(s[i]);
        }
    }
    for (; n < cols; n++) UI_REM::vga->print(" ");
}

static ui_list_t* lst;

// The title's scrolling part (ui_list_t::titleFixed): where it is, how far
// it goes, and the pauses at both ends, as the OSD bar's tape name
static int titleScroll = 0, titleMaxScroll = 0, titleRest = 0, titleTicks = 0;

static uint16_t bareWidth(const string& s) {
    string bare;
    for (char ch : s) if (ch != UI_CARD_LABEL[0]) bare += ch;
    return UI_REM::textWidth(bare);
}

static string titleNow() {
    if (!titleMaxScroll) return lst->title;
    return lst->title.substr(0, lst->titleFixed) + lst->title.substr(lst->titleFixed + titleScroll);
}

static void titleLayout() {
    titleScroll = titleMaxScroll = titleRest = titleTicks = 0;
    if (!lst->titleFixed || lst->titleFixed >= lst->title.length()) return;
    const int avail = (UI_REM::cols - 2) * UI_REM::osd_font_w; // As the title is drawn: a character in at each side
    const string fixed = lst->title.substr(0, lst->titleFixed), rest = lst->title.substr(lst->titleFixed);
    while (titleMaxScroll < (int) rest.length() - 1 && bareWidth(fixed + rest.substr(titleMaxScroll)) > avail) titleMaxScroll++;
}

// Called every 5 ms: 1 s still, a character every 200 ms, 1 s at the end, back
static void titleTick() {
    if (!titleMaxScroll || ++titleTicks < 40) return;
    titleTicks = 0;
    if (titleRest < 5) { titleRest++; return; }
    if (titleScroll < titleMaxScroll) { if (++titleScroll == titleMaxScroll) titleRest = 0; }
    else { titleScroll = 0; titleRest = 0; }
    const size_t nl = UI_REM::menu.find('\n');
    UI_REM::menu = titleNow() + (nl == string::npos ? "" : UI_REM::menu.substr(nl));
    UI_REM::PrintRow(0, IS_TITLE);
}

// Items the list scrolls through: a selectable list has an empty row after
// the last item, the place to move things to the end of the list
static inline int itemCount() { return lst->count + (lst->selectable ? 1 : 0); }

static inline int itemAt(uint8_t vrow) { return UI_REM::begin_row - 1 + vrow - 1; }

static bool isSelected(int item) {
    for (int s : lst->selected) if (s == item) return true;
    return false;
}

static void printItem(uint8_t vrow) {
    const int item = itemAt(vrow);
    const bool sel = item < lst->count && isSelected(item);
    if (vrow == UI_REM::focus)
        UI_REM::PrintRow(vrow, sel ? IS_SELECTED_FOCUSED : IS_FOCUSED);
    else
        UI_REM::PrintRow(vrow, sel ? IS_SELECTED : IS_NORMAL);
}

// Rows of the page shown, title first, as PrintRow() reads them
static void listRedraw(bool force) {

    if (!force && UI_REM::focus == UI_REM::last_focus && UI_REM::begin_row == UI_REM::last_begin_row) return;

    UI_REM::menu = titleNow() + "\n";
    for (uint8_t vrow = 1; vrow < UI_REM::virtual_rows; vrow++) {
        const int item = itemAt(vrow);
        if (item < lst->count) UI_REM::menu += lst->row(item);
        UI_REM::menu += "\n";
    }

    for (uint8_t vrow = 1; vrow < UI_REM::virtual_rows; vrow++) printItem(vrow);

    UI_REM::menuScrollBar(UI_REM::begin_row);

    if (lst->status != "") {
        UI_REM::menuAt(UI_REM::virtual_rows, 0);
        statusText(lst->status, UI_REM::cols);
    }

    UI_REM::last_focus = UI_REM::focus;
    UI_REM::last_begin_row = UI_REM::begin_row;

}

// Page geometry for the item count, keeping the focused item on screen
static void listLayout(int item) {

    UI_REM::real_rows = itemCount() + 1; // Title included, as in menus
    const int pageRows = UI_REM::virtual_rows - 1;

    if (item < 0) item = 0;
    if (item >= itemCount()) item = itemCount() - 1;
    if (item < 0) item = 0;

    if ((int) UI_REM::begin_row < 1) UI_REM::begin_row = 1;
    if (item < (int) UI_REM::begin_row - 1) UI_REM::begin_row = item + 1;
    if (item > (int) UI_REM::begin_row - 1 + pageRows - 1) UI_REM::begin_row = item - pageRows + 2;
    const int maxBegin = itemCount() - pageRows + 1;
    if ((int) UI_REM::begin_row > maxBegin) UI_REM::begin_row = maxBegin > 1 ? maxBegin : 1;

    UI_REM::focus = item - (UI_REM::begin_row - 1) + 1;

}

int UI_REM::listDialog(ui_list_t& list) {

    lst = &list;
    list.selected.clear();

    fabgl::VirtualKeyItem Menukey;

    menu_saverect = true; // It is drawn over the emulation or a menu, and restored on the way out

    // Position: where a file dialog would go
    if (cfg_fileDialogOrigin) {
        cfg_fileDialogOrigin(x, y);
    } else {
        uint16_t ox = 0, oy = 0;
        if (cfg_menuOrigin) cfg_menuOrigin(ox, oy);
        x = ox + 8;
        y = oy + 8;
    }
    if (list.top >= 0) y = list.top;
    if (list.left >= 0) x = list.left;

    // Size: the given width, and as many rows as fit
    const int areaW = scrW - 2 * x;
    cols = list.cols ? list.cols : (areaW - 2) / osd_font_w;
    if ((cols * osd_font_w) + 2 > scrW - x) cols = (scrW - x - 2) / osd_font_w;
    w = (cols * osd_font_w) + 2;

    const uint8_t extra = list.status != "" ? 1 : 0;
    int maxRows = ((scrH - y - y - 2 - style.row_gap) / rowPitch()) - extra; // Title + items
    if (maxRows > list.maxRows + 1 && list.maxRows) maxRows = list.maxRows + 1;
    if (maxRows < 3) maxRows = 3;
    const int wanted = itemCount() + 1;
    virtual_rows = wanted < maxRows ? (wanted < 2 ? 2 : wanted) : maxRows;

    h = ((virtual_rows + extra) * rowPitch()) + 2 + style.row_gap;
    while (y + h >= scrH) y -= osd_font_h;

    begin_row = 1;
    listLayout(list.focus);

    titleLayout();
    menu = titleNow() + "\n";
    WindowDraw();

    last_begin_row = last_focus = 0;
    listRedraw(true);

    while (1) {

        if (readKbd(&Menukey)) {

            if (!Menukey.down) continue;

            const int pageRows = virtual_rows - 1;
            int item = itemAt(focus);

            if (isKey(Menukey.vk, fabgl::VK_UP, fabgl::VK_JOY1UP, fabgl::VK_JOY2UP)) {
                if (item > 0) {
                    listLayout(item - 1);
                    if (begin_row != last_begin_row) listRedraw(false);
                    else { printItem(focus); printItem(last_focus); last_focus = focus; }
                    click();
                }
            } else if (isKey(Menukey.vk, fabgl::VK_DOWN, fabgl::VK_JOY1DOWN, fabgl::VK_JOY2DOWN)) {
                if (item < itemCount() - 1) {
                    listLayout(item + 1);
                    if (begin_row != last_begin_row) listRedraw(false);
                    else { printItem(focus); printItem(last_focus); last_focus = focus; }
                    click();
                }
            } else if (Menukey.vk == fabgl::VK_PAGEUP || isKey(Menukey.vk, fabgl::VK_LEFT, fabgl::VK_JOY1LEFT, fabgl::VK_JOY2LEFT)) {
                const int target = item - pageRows > 0 ? item - pageRows : 0;
                begin_row = (int) begin_row > pageRows ? begin_row - pageRows : 1;
                listLayout(target);
                listRedraw(false);
                click();
            } else if (Menukey.vk == fabgl::VK_PAGEDOWN || isKey(Menukey.vk, fabgl::VK_RIGHT, fabgl::VK_JOY1RIGHT, fabgl::VK_JOY2RIGHT)) {
                const int target = item + pageRows < itemCount() ? item + pageRows : itemCount() - 1;
                begin_row += pageRows;
                listLayout(target);
                listRedraw(false);
                click();
            } else if (Menukey.vk == fabgl::VK_HOME) {
                begin_row = 1;
                listLayout(0);
                listRedraw(false);
                click();
            } else if (Menukey.vk == fabgl::VK_END) {
                listLayout(itemCount() - 1);
                listRedraw(false);
                click();
            } else if (list.selectable && (Menukey.vk == fabgl::VK_SPACE || Menukey.vk == fabgl::VK_JOY1C || Menukey.vk == fabgl::VK_JOY2C)) {
                if (item < list.count) {
                    bool found = false;
                    for (auto it = list.selected.begin(); it != list.selected.end(); ++it)
                        if (*it == item) { list.selected.erase(it); found = true; break; }
                    if (!found) list.selected.push_back(item);
                    if (item < itemCount() - 1) listLayout(item + 1);
                    if (begin_row != last_begin_row) listRedraw(false);
                    else { printItem(focus); printItem(last_focus); last_focus = focus; }
                    click();
                }
            } else if (Menukey.vk == fabgl::VK_RETURN || Menukey.vk == fabgl::VK_JOY1B || Menukey.vk == fabgl::VK_JOY2B) {
                if (item < list.count) {
                    click();
                    list.focus = item;
                    restoreBackbufferData(true);
                    return item;
                }
            } else if (Menukey.vk == fabgl::VK_ESCAPE || Menukey.vk == fabgl::VK_JOY1A || Menukey.vk == fabgl::VK_JOY2A) {
                click();
                list.focus = item;
                restoreBackbufferData(true);
                return -1;
            } else if (list.onKey) {
                list.focus = item;
                const int res = list.onKey(Menukey, item);
                if (res == UI_LIST_CLOSE) {
                    list.focus = item;
                    restoreBackbufferData(true);
                    return -2;
                } else if (res == UI_LIST_REDRAW) {
                    // The items changed: the window keeps its size, the page is laid out again
                    listLayout(list.focus);
                    listRedraw(true);
                }
            }
        }

        titleTick();

        vTaskDelay(5 / portTICK_PERIOD_MS);

    }

}
