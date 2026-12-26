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

// Menus and menu based controls, from ESPectrum's OSDMenu.cpp

#include "ui_rem.h"
#include <math.h>

// Scroll
#define UP true
#define DOWN false

// Row pitch: font height plus the style's gap between rows
static inline uint8_t rowPitch() { return UI_REM::osd_font_h + UI_REM::style.row_gap; }

// A "[ ]" / "[*]" checkbox: drawn fixed width so it does not move when toggled
static inline bool isCheckbox(const string& v) { return v.length() == 3 && v[0] == '[' && v[2] == ']'; }

static bool isKey(fabgl::VirtualKey vk, fabgl::VirtualKey a, fabgl::VirtualKey b, fabgl::VirtualKey c) {
    return vk == a || vk == b || vk == c;
}

void UI_REM::BoolMenu(std::string cur_menu, void* cfg_value, std::function<bool(bool)> confirm_opt, bool YES_NO) {
    const std::string marks[2] = { "[*", "[ " };
    bool cur_opt = *(bool*)cfg_value;
    if (YES_NO) cur_menu += texts.menu_yesno ? texts.menu_yesno[curLang()] : "Yes\t[ ]\nNo\t[*]\n";
    cur_menu.replace(cur_menu.find(marks[!cur_opt],0),2,marks[cur_opt]);
    cur_menu.replace(cur_menu.find(marks[cur_opt],0),2,marks[!cur_opt]);
    menu_curopt = cur_opt ? 0x81 : 0x82;
    while (true) {
        uint8_t selected_option = menuRun(cur_menu, menu_curopt);
        menu_curopt &= 0x7f; // Clear high bit for next loop iteration
        if (selected_option != 0) {
            if (selected_option != menu_curopt) {
                bool res = true;
                if (confirm_opt == nullptr) { // No confirmation function, just toggle and save
                    *(bool*)cfg_value = !cur_opt;
                    if (save_one) save_one(cfg_value);
                } else {
                    res = confirm_opt(!cur_opt); // Save should be done in the confirmation function
                }
                if (res) {
                    cur_opt = !cur_opt;
                    cur_menu.replace(cur_menu.find(marks[!cur_opt],0),2,marks[cur_opt]);
                    cur_menu.replace(cur_menu.find(marks[cur_opt],0),2,marks[!cur_opt]);
                    menu_curopt = selected_option;
                }
            }
        } else break;
    }
}

uint8_t UI_REM::OptionMenu(const char *menu, string prev_opt, CheckboxCallback onChange, void* value, uint8_t curopt) {

    uint8_t menu_curopt;

    if (!curopt) menu_curopt = 0x80;

    while (1) {
        string menu_copy = menu;
        std::vector<string> local_checkbox_values;

        int mpos = -1;
        int rpos;
        int itempos = 0;
        int current_selection = 0;

        while(1) {
            mpos = menu_copy.find("[", mpos + 1);
            if (mpos == string::npos) break;
            rpos = menu_copy.find("]", mpos + 1) - mpos - 1;
            itempos++;

            string rmenu = menu_copy.substr(mpos + 1, rpos);
            trim(rmenu);
            local_checkbox_values.push_back(rmenu);

            if (rmenu == prev_opt) {
                menu_copy.replace(mpos + 1, rpos, "*");
                current_selection = itempos;
            } else {
                menu_copy.replace(mpos + 1, rpos, " ");
            }
        }

        if (!curopt) menu_curopt += current_selection; else menu_curopt = curopt;

        uint8_t opt2 = menuRun(menu_copy, menu_curopt);
        if (opt2 == 0 || (opt2 > local_checkbox_values.size())) return opt2;
        if (opt2 != (menu_curopt & 0x7f)) {
            string new_value;
            new_value = local_checkbox_values[opt2 - 1];
            if (onChange != nullptr) {
                prev_opt = onChange(new_value, prev_opt, value);
                if (menu_exit) return 0; // Action closed the menu: don't redraw over it
            } else {
                if (new_value != prev_opt) {
                    if (save_str) save_str(value, new_value);
                    prev_opt = new_value;
                }
            }
        }

        menu_curopt = curopt = 0;

    }
}

string UI_REM::ComboMenu(const char *menu, string prev_opt, CheckboxCallback onChange, void* value) {

    string menu_copy = menu;
    std::vector<string> local_checkbox_values;

    // Parse "[value]" tokens into local_checkbox_values (same tokens
    // OptionMenu uses), but drop them - and the tab before them, if any -
    // from what's displayed: no checkbox glyph, just the plain label. The
    // row matching prev_opt is remembered so the menu opens with focus
    // already on it instead of marking it with a checkbox.
    int mpos = -1;
    int rpos;
    int itempos = 0;
    int current_selection = 0;

    while (1) {
        mpos = menu_copy.find("[", mpos + 1);
        if (mpos == string::npos) break;
        rpos = menu_copy.find("]", mpos + 1) - mpos - 1;
        itempos++;

        string rmenu = menu_copy.substr(mpos + 1, rpos);
        trim(rmenu);
        local_checkbox_values.push_back(rmenu);

        if (rmenu == prev_opt) current_selection = itempos;

        // Drop everything from the tab before "[value]" to the end of the row,
        // so neither the code nor its short form is shown - just the label.
        size_t erase_from = mpos;
        if (erase_from > 0 && menu_copy.at(erase_from - 1) == ASCII_TAB) erase_from--;
        size_t eol = menu_copy.find(ASCII_NL, mpos);
        if (eol == string::npos) eol = menu_copy.length();
        menu_copy.erase(erase_from, eol - erase_from);
        mpos = (int)erase_from - 1;
    }

    if (local_checkbox_values.empty()) return prev_opt;

    // Same positioning as OptionMenu()/menuRun(): a normal cascading submenu
    // window, opened with focus already on the current value - the 0x80 bit
    // tells menuRun() this is a fresh entry.
    unsigned short opt2 = menuRun(menu_copy, 0x80 + current_selection);
    // menuRun() only unwinds a submenu on its Escape path: on Enter it bumps
    // menu_level and leaves the window drawn, expecting the caller to loop
    // back into it (as OptionMenu does) and restore on the way out. ComboMenu
    // returns straight to the parent after a pick, so it has to unwind both
    // here - otherwise menu_level is left one level too deep and the popup
    // stays painted over the menu underneath.
    if (opt2 != 0) {
        restoreBackbufferData(true);
        menu_level--;
    }
    if (opt2 == 0 || (opt2 > local_checkbox_values.size())) return prev_opt;

    string new_value = local_checkbox_values[opt2 - 1];
    if (new_value != prev_opt) {
        if (onChange != nullptr) {
            prev_opt = onChange(new_value, prev_opt, value);
        } else {
            if (save_str) save_str(value, new_value);
            prev_opt = new_value;
        }
    }

    return prev_opt;
}

// Show a combo's current value inline in a list menu row
void UI_REM::setMenuRowValue(string &menu, unsigned short row, const string &value) {
    unsigned short count = 0;
    unsigned short last = 0;
    for (unsigned short i = 0; i < menu.length(); i++) {
        if (menu.at(i) == ASCII_NL) {
            if (count == row) {
                string line = menu.substr(last, i - last);
                size_t tab = line.find(ASCII_TAB);
                string label = (tab == string::npos) ? line : line.substr(0, tab);
                menu.replace(last, i - last, label + string(1, (char)ASCII_TAB) + value);
                return;
            }
            count++;
            last = i + 1;
        }
    }
}

// Text to display for a combo's stored value
string UI_REM::comboValueText(const char *menu, const string &value) {
    string m = menu;
    int mpos = -1;
    while (1) {
        mpos = m.find("[", mpos + 1);
        if (mpos == string::npos) break;
        int rpos = m.find("]", mpos + 1) - mpos - 1;

        string rmenu = m.substr(mpos + 1, rpos);
        trim(rmenu);
        if (rmenu != value) continue;

        // Optional third field after the "]": the short localized form.
        size_t tail = mpos + rpos + 2;
        if (tail < m.length() && m.at(tail) == ASCII_TAB) {
            size_t eol = m.find(ASCII_NL, tail);
            if (eol == string::npos) eol = m.length();
            return m.substr(tail + 1, eol - tail - 1);
        }

        return rmenu; // No short form: the code itself is what gets shown
    }
    return value; // No matching row: show the stored value as-is
}

// Get real row number for a virtual one
unsigned short UI_REM::menuRealRowFor(uint8_t virtual_row_num) { return begin_row + virtual_row_num - 1; }

// Pixel row where a virtual menu row is printed. With a row gap, the gap
// line goes above each row and the title bar is one gap taller on each side.
unsigned short UI_REM::menuRowY(uint8_t virtual_row_num) {
    if (virtual_row_num == 0) return y + 1;
    return y + 1 + (virtual_row_num * rowPitch()) + (style.row_gap << 1);
}

// Menu relative AT
void UI_REM::menuAt(short int row, short int col) {
    if (col < 0)
        col = cols - 2 - col;
    if (row < 0)
        row = virtual_rows - 2 - row;
    vga->setCursor(x + 1 + (col * osd_font_w), menuRowY(row));
}

void UI_REM::menuPrintRow(uint8_t virtual_row_num, uint8_t line_type) {
    PrintRow(virtual_row_num, line_type, true);
}

// Draw the complete menu
void UI_REM::WindowDraw() {

    if (font) vga->setFont(*font);

    if (menu_level == 0) SaveRectpos = 0;

    saveBackbufferData();

    // Menu border
    vga->rect(x, y, w, h, colors.menu_border);

    // Title
    PrintRow(0, IS_TITLE);

    drawTitleDecor(x, y, w);

}

// Run a new menu
unsigned short UI_REM::menuRun(string new_menu, uint8_t curopt, bool refresh_saverect) {

    static uint8_t prev_menu_level = 0;
    static uint16_t prev_x[5], prev_w[5], prev_h[5]; // Last window drawn at each level

    fabgl::VirtualKeyItem Menukey;

    menu = new_menu;

    const bool reentry = curopt < 0x80; // Drawn again at the same level

    if ((curopt < 0x80) && (menu_level > 0)) menu_level--;

    if ((curopt < 0x80) && refresh_saverect) {
        restoreBackbufferData(true);
        menu_saverect = true;
    } else menu_saverect = (menu_level > prev_menu_level);

    prev_menu_level = menu_level;

    curopt &= 0x7f; // Remove first entry bit

    // Origin: overscan compensation and wide modes
    uint16_t ox = 0, oy = 0;
    if (cfg_menuOrigin) {
        cfg_menuOrigin(ox, oy);
    } else if (videomode > 1) { // CRT overscan compensation (MSPX)
        ox = 18;
        oy = videomode == 3 ? 4 : 12;
    }

    // Position
    if (menu_level == 0) {
        x = ox + 8;
        y = oy + 8;
        prev_y[0] = 0;
    } else {
        x = ox + 8 + (style.submenu_dx * menu_level);
        if (menu_saverect && !prev_y[menu_level]) {
            y += (style.submenu_dy + (rowPitch() * menu_prevopt));
            prev_y[menu_level] = y;
        } else {
            y = prev_y[menu_level];
        }
    }

    for ( int i = menu_level + 1; i < 5; i++ ) prev_y[i] = 0;

    // Rows
    real_rows = rowCount(menu);
    virtual_rows = (real_rows > style.menu_max_rows ? style.menu_max_rows : real_rows);

    // Columns
    cols = 0;
    uint8_t col_count = 0;
    for (unsigned short i = 0; i < menu.length(); i++) {
        if ((menu.at(i) == ASCII_TAB) || (menu.at(i) == ASCII_NL)) {
            if (col_count > cols) {
                cols = col_count;
            }
            while (menu.at(i) != ASCII_NL) i++;
            col_count = 0;
        }
        col_count++;
    }
    cols += 8;

    // The loop above only measures the label column, with a fixed margin that
    // assumes a short right hand side (">" or a checkbox). A two column row
    // whose value is long - a combo showing its current value - has to fit
    // whole, since PrintRow() lays out label + padding + value inside
    // cols - margin. Rows without a tab are left alone: those already get
    // truncated cleanly and widening them would change menus that work.
    const uint8_t max_cols = style.menu_max_cols;
    unsigned short row_len = 0;
    bool row_has_tab = false;
    for (unsigned short i = 0; i < menu.length(); i++) {
        if (menu.at(i) == ASCII_NL) {
            if (row_has_tab && (row_len + 4) > cols) cols = (row_len + 4) > max_cols ? max_cols : row_len + 4;
            row_len = 0;
            row_has_tab = false;
        } else {
            if (menu.at(i) == ASCII_TAB) row_has_tab = true;
            row_len++;
        }
    }

    cols = (cols > max_cols ? max_cols : cols);

    if (prop_font) {
        // Widths from the text itself: the label, and the value after the tab
        // right aligned two spaces away. One space at each side, as in the
        // fixed layout, plus the scroll bar column when the menu scrolls.
        uint16_t text_w = 0;
        for (unsigned short r = 0; r < real_rows; r++) {
            string line = rowGet(menu, r);
            size_t tab = line.find(ASCII_TAB);
            uint16_t rw;
            if (tab == string::npos) {
                rw = textWidth(line) + (r == 0 ? style.title_reserve : 0);
            } else {
                string value = line.substr(tab + 1);
                rw = textWidth(line.substr(0, tab)) + (osd_font_w << 1) + textWidth(value, isCheckbox(value));
            }
            if (rw > text_w) text_w = rw;
        }
        cols = ((text_w + osd_font_w - 1) / osd_font_w) + 2 + (real_rows > virtual_rows ? 1 : 0);
        cols = (cols > max_cols ? max_cols : cols);
    }

    // Size, and move the menu back inside the screen if needed
    w = (cols * osd_font_w) + 2;
    while ( x + w >= scrW) x -= osd_font_w;

    h = (virtual_rows * rowPitch()) + 2 + style.row_gap;
    while ( y + h >= scrH) y -= osd_font_h;

    // A menu drawn again at its level can come out of another size, when a
    // value shown in it has changed (a combo, a title), above all with the
    // variable width font. What was behind the old window is put back and
    // the new area saved: otherwise the old window shows around a smaller
    // one, and a larger one covers what will not be restored on the way out.
    // Level 0 is never saved: the emulator repaints it when the OSD closes.
    if (menu_level > 0 && menu_level < 5) {
        if (reentry && !menu_saverect &&
            (x != prev_x[menu_level] || w != prev_w[menu_level] || h != prev_h[menu_level])) {
            restoreBackbufferData(true);
            menu_saverect = true;
        }
        prev_x[menu_level] = x;
        prev_w[menu_level] = w;
        prev_h[menu_level] = h;
    }

    WindowDraw(); // Draw menu outline

    begin_row = 1;
    focus = curopt;
    last_begin_row = last_focus = 0;

    menuRedraw(); // Draw menu content

    while (1) {

        if (readKbd(&Menukey)) {
            if (!Menukey.down) continue;
            if (isKey(Menukey.vk, fabgl::VK_UP, fabgl::VK_JOY1UP, fabgl::VK_JOY2UP)) {
                if (focus == 1 and begin_row > 1) {
                    menuScroll(DOWN);
                } else {
                    last_focus = focus;
                    focus--;
                    if (focus < 1) {
                        focus = virtual_rows - 1;
                        last_begin_row = begin_row;
                        begin_row = real_rows - virtual_rows + 1;
                        menuRedraw();
                        menuPrintRow(focus, IS_FOCUSED);
                    }
                    else {
                        menuPrintRow(focus, IS_FOCUSED);
                        menuPrintRow(last_focus, IS_NORMAL);
                    }
                }
                click();
            } else if (isKey(Menukey.vk, fabgl::VK_DOWN, fabgl::VK_JOY1DOWN, fabgl::VK_JOY2DOWN)) {
                if (focus == virtual_rows - 1 && virtual_rows + begin_row - 1 < real_rows) {
                    menuScroll(UP);
                } else {
                    last_focus = focus;
                    focus++;
                    if (focus > virtual_rows - 1) {
                        focus = 1;
                        last_begin_row = begin_row;
                        begin_row = 1;
                        menuRedraw();
                        menuPrintRow(focus, IS_FOCUSED);
                    }
                    else {
                        menuPrintRow(focus, IS_FOCUSED);
                        menuPrintRow(last_focus, IS_NORMAL);
                    }
                }
                click();
            } else if (Menukey.vk == fabgl::VK_PAGEUP) {
                if (begin_row > virtual_rows) {
                    focus = 1;
                    begin_row -= virtual_rows - 1;
                } else {
                    focus = 1;
                    begin_row = 1;
                }
                menuRedraw();
                click();
            } else if (Menukey.vk == fabgl::VK_PAGEDOWN) {
                if (real_rows - begin_row - virtual_rows > virtual_rows) {
                    focus = 1;
                    begin_row += virtual_rows - 1;
                } else {
                    focus = virtual_rows - 1;
                    begin_row = real_rows - virtual_rows + 1;
                }
                menuRedraw();
                click();
            } else if (Menukey.vk == fabgl::VK_HOME) {
                focus = 1;
                begin_row = 1;
                menuRedraw();
                click();
            } else if (Menukey.vk == fabgl::VK_END) {
                focus = virtual_rows - 1;
                begin_row = real_rows - virtual_rows + 1;
                menuRedraw();
                click();
            } else if (Menukey.vk == fabgl::VK_RETURN || Menukey.vk == fabgl::VK_JOY1B || Menukey.vk == fabgl::VK_JOY1C || Menukey.vk == fabgl::VK_JOY2B || Menukey.vk == fabgl::VK_JOY2C
                    || isKey(Menukey.vk, fabgl::VK_RIGHT, fabgl::VK_JOY1RIGHT, fabgl::VK_JOY2RIGHT)) {
                bool retOK = true;
                if (isKey(Menukey.vk, fabgl::VK_RIGHT, fabgl::VK_JOY1RIGHT, fabgl::VK_JOY2RIGHT)) {
                    // Right only opens submenus
                    string line = rowGet(menu, menuRealRowFor(focus));
                    if (line.find(style.submenu_mark) == line.npos) retOK = false;
                }
                if (retOK) {
                    click();
                    menu_prevopt = menuRealRowFor(focus);
                    menu_level++;
                    return menu_prevopt;
                }
            } else if (Menukey.vk == fabgl::VK_ESCAPE || Menukey.vk == fabgl::VK_F1 || Menukey.vk == fabgl::VK_JOY1A || Menukey.vk == fabgl::VK_JOY2A
                    || isKey(Menukey.vk, fabgl::VK_LEFT, fabgl::VK_JOY1LEFT, fabgl::VK_JOY2LEFT)) {
                if (menu_level > 0) restoreBackbufferData(true);
                click();
                return 0;
            }
        }

        vTaskDelay(5 / portTICK_PERIOD_MS);

    }

}

// Run a menu at a given position, closed on any choice
unsigned short UI_REM::simpleMenuRun(string new_menu, uint16_t posx, uint16_t posy, uint8_t max_rows, uint8_t max_cols, bool escCloses) {

    fabgl::VirtualKeyItem Menukey;

    menu = new_menu;

    x = posx;
    y = posy;

    // Rows
    real_rows = rowCount(menu);
    virtual_rows = real_rows > max_rows ? max_rows : real_rows;

    // Columns: as given; with the variable width font, from the text as
    // menuRun() measures it (the title with its decoration's room), so both
    // look the same
    cols = max_cols;
    if (prop_font) {
        uint16_t text_w = 0;
        for (unsigned short r = 0; r < real_rows; r++) {
            const uint16_t rw = textWidth(rowGet(menu, r)) + (r == 0 ? style.title_reserve : 0);
            if (rw > text_w) text_w = rw;
        }
        cols = ((text_w + osd_font_w - 1) / osd_font_w) + 2 + (real_rows > virtual_rows ? 1 : 0);
        // At most the menus' width, or max_cols if the caller allows a wider one
        const uint8_t widest = max_cols > style.menu_max_cols ? max_cols : style.menu_max_cols;
        if (cols > widest) cols = widest;
    }

    // Size, and back inside the screen if needed, as menuRun(). UI_MENU_CENTER:
    // centred on the screen on that axis, now that the size is known
    w = (cols * osd_font_w) + 2;
    h = (virtual_rows * rowPitch()) + 2 + style.row_gap;
    if (posx == UI_MENU_CENTER) x = scrAlignCenterX(w);
    if (posy == UI_MENU_CENTER) y = scrAlignCenterY(h);
    while (x + w >= scrW) x -= osd_font_w;
    while (y + h >= scrH) y -= osd_font_h;

    if (font) vga->setFont(*font);

    saveBackbufferData(true);

    // Menu border
    vga->rect(x, y, w, h, colors.menu_border);

    // Title
    PrintRow(0, IS_TITLE);
    drawTitleDecor(x, y, w);

    begin_row = 1;
    focus = menu_curopt;
    last_begin_row = last_focus = 0;

    menuRedraw(); // Draw menu content

    while (1) {

        if (readKbd(&Menukey)) {
            if (!Menukey.down) continue;
            if (isKey(Menukey.vk, fabgl::VK_UP, fabgl::VK_JOY1UP, fabgl::VK_JOY2UP)) {
                if (focus == 1 and begin_row > 1) {
                    menuScroll(DOWN);
                } else {
                    last_focus = focus;
                    focus--;
                    if (focus < 1) {
                        focus = virtual_rows - 1;
                        last_begin_row = begin_row;
                        begin_row = real_rows - virtual_rows + 1;
                        menuRedraw();
                        menuPrintRow(focus, IS_FOCUSED);
                    }
                    else {
                        menuPrintRow(focus, IS_FOCUSED);
                        menuPrintRow(last_focus, IS_NORMAL);
                    }
                }
                click();
            } else if (isKey(Menukey.vk, fabgl::VK_DOWN, fabgl::VK_JOY1DOWN, fabgl::VK_JOY2DOWN)) {
                if (focus == virtual_rows - 1 && virtual_rows + begin_row - 1 < real_rows) {
                    menuScroll(UP);
                } else {
                    last_focus = focus;
                    focus++;
                    if (focus > virtual_rows - 1) {
                        focus = 1;
                        last_begin_row = begin_row;
                        begin_row = 1;
                        menuRedraw();
                        menuPrintRow(focus, IS_FOCUSED);
                    }
                    else {
                        menuPrintRow(focus, IS_FOCUSED);
                        menuPrintRow(last_focus, IS_NORMAL);
                    }
                }
                click();
            } else if (Menukey.vk == fabgl::VK_PAGEUP || isKey(Menukey.vk, fabgl::VK_LEFT, fabgl::VK_JOY1LEFT, fabgl::VK_JOY2LEFT)) {
                if (begin_row > virtual_rows) {
                    focus = 1;
                    begin_row -= virtual_rows - 1;
                } else {
                    focus = 1;
                    begin_row = 1;
                }
                menuRedraw();
                click();
            } else if (Menukey.vk == fabgl::VK_PAGEDOWN || isKey(Menukey.vk, fabgl::VK_RIGHT, fabgl::VK_JOY1RIGHT, fabgl::VK_JOY2RIGHT)) {
                if (real_rows - begin_row - virtual_rows > virtual_rows) {
                    focus = 1;
                    begin_row += virtual_rows - 1;
                } else {
                    focus = virtual_rows - 1;
                    begin_row = real_rows - virtual_rows + 1;
                }
                menuRedraw();
                click();
            } else if (Menukey.vk == fabgl::VK_HOME) {
                focus = 1;
                begin_row = 1;
                menuRedraw();
                click();
            } else if (Menukey.vk == fabgl::VK_END) {
                focus = virtual_rows - 1;
                begin_row = real_rows - virtual_rows + 1;
                menuRedraw();
                click();
            } else if (Menukey.vk == fabgl::VK_RETURN || Menukey.vk == fabgl::VK_JOY1B || Menukey.vk == fabgl::VK_JOY1C || Menukey.vk == fabgl::VK_JOY2B || Menukey.vk == fabgl::VK_JOY2C) {
                restoreBackbufferData(true);
                click();
                menu_prevopt = menuRealRowFor(focus);
                return menu_prevopt;
            } else if (escCloses && (Menukey.vk == fabgl::VK_ESCAPE || Menukey.vk == fabgl::VK_F1 || Menukey.vk == fabgl::VK_JOY1A || Menukey.vk == fabgl::VK_JOY2A)) {
                restoreBackbufferData(true);
                click();
                return 0;
            }
        }

        vTaskDelay(5 / portTICK_PERIOD_MS);

    }

}

// Scroll
void UI_REM::menuScroll(bool dir) {
    if ((dir == DOWN) && (begin_row > 1)) {
        last_begin_row = begin_row;
        begin_row--;
    } else if (dir == UP and (begin_row + virtual_rows - 1) < real_rows) {
        last_begin_row = begin_row;
        begin_row++;
    } else {
        return;
    }
    menuRedraw();
}

// Redraw inside rows
void UI_REM::menuRedraw() {
    if ((focus != last_focus) || (begin_row != last_begin_row)) {

        for (uint8_t row = 1; row < virtual_rows; row++) {
            if (row == focus) {
                menuPrintRow(row, IS_FOCUSED);
            } else {
                menuPrintRow(row, IS_NORMAL);
            }
        }
        menuScrollBar(begin_row);
        last_focus = focus;
        last_begin_row = begin_row;

    }

}

// Draw menu scroll bar
void UI_REM::menuScrollBar(unsigned short br) {

    if (real_rows > virtual_rows) {
        // Top handle
        menuAt(1, -1);
        vga->setTextColor(colors.menu_scrollbar_fg, colors.menu_scrollbar_bg);
        vga->print(br > 1 ? "+" : "-");

        // Complete bar, between the two handles
        unsigned short holder_x = x + (osd_font_w * (cols - 1)) + 1;
        unsigned short holder_y = menuRowY(2) - 1;
        unsigned short holder_h = menuRowY(virtual_rows - 1) - menuRowY(2);
        unsigned short holder_w = osd_font_w;
        vga->fillRect(holder_x, holder_y, holder_w, holder_h + 1, colors.menu_scrollbar_fg);
        holder_y++;

        // Scroll bar
        unsigned long shown_pct = round(((float)virtual_rows / (float)real_rows) * 100.0);
        unsigned long begin_pct = round(((float)(br - 1) / (float)real_rows) * 100.0);
        unsigned long bar_h = round(((float)holder_h / 100.0) * (float)shown_pct);
        unsigned long bar_y = round(((float)holder_h / 100.0) * (float)begin_pct);

        while ((bar_y + bar_h) >= holder_h) {
            bar_h--;
        }

        if (bar_h == 0) bar_h = 1;

        vga->fillRect(holder_x + 1, holder_y + bar_y, holder_w - 2, bar_h, colors.menu_scrollbar_bg);

        // Bottom handle
        menuAt(-1, -1);
        vga->setTextColor(colors.menu_scrollbar_fg, colors.menu_scrollbar_bg);
        vga->print((br + virtual_rows - 1) < real_rows ? "+" : "-");
    }
}

// Print a virtual row
void UI_REM::PrintRow(uint8_t virtual_row_num, uint8_t line_type, bool is_menu) {

    uint8_t margin;

    string line = rowGet(menu, is_menu ? menuRealRowFor(virtual_row_num) : virtual_row_num);

    if (line_type == IS_TITLE && cfg_drawTitle && cfg_drawTitle(line, x, y, w)) return;

    // A title's label colour marks are for the emulator's title hook
    if (line_type == IS_TITLE) line.erase(std::remove(line.begin(), line.end(), UI_CARD_LABEL[0]), line.end());

    switch (line_type) {
    case IS_TITLE:
        vga->setTextColor(colors.menu_title_fg, colors.menu_title_bg);
        margin = 2;
        break;
    case IS_FOCUSED:
        vga->setTextColor(colors.menu_item_focused_fg, colors.menu_item_focused_bg);
        margin = (real_rows > virtual_rows ? 3 : 2);
        break;
    case IS_SELECTED:
        vga->setTextColor(colors.menu_item_selected_fg, colors.menu_item_selected_bg);
        margin = (real_rows > virtual_rows ? 3 : 2);
        break;
    case IS_SELECTED_FOCUSED:
        vga->setTextColor(colors.menu_item_selected_focused_fg, colors.menu_item_selected_focused_bg);
        margin = (real_rows > virtual_rows ? 3 : 2);
        break;
    default:
        vga->setTextColor(colors.menu_item_fg, colors.menu_item_bg);
        margin = (real_rows > virtual_rows ? 3 : 2);
    }

    // Gap line above the row, in the menu background
    if (style.row_gap && virtual_row_num > 0) {
        uint16_t gap_w = osd_font_w * (cols - (real_rows > virtual_rows ? 1 : 0)); // Up to the scroll bar
        vga->fillRect(x + 1, menuRowY(virtual_row_num) - style.row_gap, gap_w, style.row_gap, colors.menu_item_bg);
    }

    if (prop_font) {
        // Same area as the fixed layout below: a space, the text in
        // cols - margin columns, a space; the label on the left and the value
        // after the tab right aligned, with the label cut short if needed.
        const bool scroll = line_type != IS_TITLE && real_rows > virtual_rows;
        const int row_y = menuRowY(virtual_row_num);
        const int left = x + 1;
        const int text_l = left + osd_font_w;
        const int text_r = left + (cols - margin + 1) * osd_font_w;
        vga->fillRect(left, row_y, (cols - (scroll ? 1 : 0)) * osd_font_w, osd_font_h, vga->backColor);
        size_t tab = line.find(ASCII_TAB);
        if (tab == string::npos) {
            drawText(text_l, row_y, line, false, text_r);
        } else {
            string value = line.substr(tab + 1);
            const bool mono = isCheckbox(value);
            int vx = text_r - textWidth(value, mono);
            if (vx < text_l) vx = text_l;
            drawText(text_l, row_y, line.substr(0, tab), false, vx - osd_font_w);
            drawText(vx, row_y, value, false, text_r, mono);
        }
        return;
    }

    if (line.find(ASCII_TAB) != line.npos) {
        // A row wider than the window would underflow this padding, which is
        // unsigned: pad with nothing and let it be truncated below instead.
        size_t avail = (cols > margin) ? (size_t)(cols - margin) : 0;
        size_t pad = line.length() < avail ? avail - line.length() : 0;
        line = line.substr(0,line.find(ASCII_TAB)) + string(pad,' ') + line.substr(line.find(ASCII_TAB) + 1);
    }

    menuAt(virtual_row_num, 0);

    vga->print(" ");

    if (line.length() < cols - margin) {
        vga->print(line.c_str());
        for (uint8_t i = line.length(); i < (cols - margin); i++)
            vga->print(" ");
    } else {
        vga->print(line.substr(0, cols - margin).c_str());
    }

    vga->print(" ");

}
