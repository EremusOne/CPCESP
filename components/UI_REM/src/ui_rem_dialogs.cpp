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

// Dialogs, from ESPectrum's OSDMain.cpp

#include "ui_rem.h"
#include "esp_timer.h"

// The emulated picture must be redrawn once the dialog is gone
struct DirtyPictureOnExit {
    ~DirtyPictureOnExit() { if (UI_REM::cfg_screenDirty) UI_REM::cfg_screenDirty(); }
};

// Shows a red panel with error text
void UI_REM::errorPanel(string errormsg) {

    DirtyPictureOnExit dirtyGuard;
    unsigned short x = scrAlignCenterX(OSD_W);
    unsigned short y = scrAlignCenterY(OSD_H);

    printf("%s\n", errormsg.c_str());

    if (font) vga->setFont(*font);
    vga->fillRect(x, y, OSD_W, OSD_H, colors.error_bg);
    vga->rect(x, y, OSD_W, OSD_H, colors.error_border);
    vga->rect(x + 1, y + 1, OSD_W - 2, OSD_H - 2, colors.error_title_bg);
    osdHome();
    vga->setTextColor(colors.error_title_fg, colors.error_title_bg);
    vga->print(texts.error_title);
    osdAt(2, 0);
    vga->setTextColor(colors.error_fg, colors.error_bg);
    vga->println(errormsg.c_str());
    osdAt(17, 0);
    vga->setTextColor(colors.error_title_fg, colors.error_title_bg);
    vga->print(texts.error_bottom);
}

// Error panel and infinite loop
void UI_REM::errorHalt(string errormsg) {
    errorPanel(errormsg);
    while (1) {
        vTaskDelay(5 / portTICK_PERIOD_MS);
    }
}

// Centered message
void UI_REM::osdCenteredMsg(string msg, uint8_t warn_level) {
    osdCenteredMsg(msg,warn_level,1000);
}

void UI_REM::osdCenteredMsg(string msg, uint8_t warn_level, uint16_t millispause) {

    DirtyPictureOnExit dirtyGuard;

    const unsigned short h = osd_font_h * 3;
    const unsigned short y = scrAlignCenterY(h);

    bool paused = cfg_audioPause ? cfg_audioPause() : false;

    if (msg.length() > (scrW / osd_font_w) - 10) msg = msg.substr(0,(scrW / osd_font_w) - 10);

    const unsigned short w = textWidth(msg) + (osd_font_w << 1);
    const unsigned short x = scrAlignCenterX(w);

    if (warn_level > LEVEL_ERROR) warn_level = LEVEL_INFO;
    const uint8_t ink = colors.level_fg[warn_level];
    const uint8_t paper = colors.level_bg[warn_level];

    if (millispause > 0) {
        // Save backbuffer data
        saveBackbufferData(x,y,w,h,true);
    }

    if (font) vga->setFont(*font);
    vga->fillRect(x, y, w, h, paper);
    vga->setTextColor(ink, paper);
    drawText(x + osd_font_w, y + osd_font_h, msg);

    if (millispause > 0) {

        vTaskDelay(millispause/portTICK_PERIOD_MS); // Pause if needed

        restoreBackbufferData(true);
    }

    if (paused && cfg_audioResume) cfg_audioResume();

}

// Width of msgDialog and progressDialog: the message, or the title with room
// for the decoration, plus a space at each side
static unsigned short dialogWidth(const string& title, const string& msg) {
    const uint16_t msg_w = UI_REM::textWidth(msg);
    const uint16_t title_w = UI_REM::textWidth(title) + (UI_REM::osd_font_w * 6);
    return (msg_w > title_w ? msg_w : title_w) + (UI_REM::osd_font_w << 1) + 2;
}

// Common frame of msgDialog and progressDialog: border, title bar and body.
// The title as the menus draw theirs when the emulator has a hook for it
// (CPCESP's shadowed bar), so dialogs and menus look alike
static void dialogFrame(unsigned short x, unsigned short y, unsigned short w, unsigned short h, const string& title, const string& msg) {

    VGA6Bit* vga = UI_REM::vga;
    const ui_element_colors_t& c = UI_REM::colors;
    const uint8_t fw = UI_REM::osd_font_w;
    const uint8_t fh = UI_REM::osd_font_h;

    if (UI_REM::font) vga->setFont(*UI_REM::font);

    // Border and body
    vga->rect(x, y, w, h, c.dialog_border);
    vga->fillRect(x + 1, y + 1, w - 2, h - 2, c.dialog_bg);

    // Title
    if (!UI_REM::cfg_drawTitle || !UI_REM::cfg_drawTitle(title, x, y, w)) {
        vga->fillRect(x + 1, y + 1, w - 2, fh, c.dialog_title_bg);
        vga->setTextColor(c.dialog_title_fg, c.dialog_title_bg);
        UI_REM::drawText(x + fw + 1, y + 1, title);
    }

    UI_REM::drawTitleDecor(x, y, w);

    // Msg
    vga->setTextColor(c.dialog_fg, c.dialog_bg);
    UI_REM::drawText(UI_REM::scrAlignCenterX(UI_REM::textWidth(msg)), y + 1 + (fh * 2), msg);

}

// A line of text to type, in a dialog of its own centred on the screen, with a
// title. text: in, what is offered; out, what was typed. False on ESC
bool UI_REM::inputDialog(const string& title, string& text, int fieldCols, int maxSize, bool fat32mode, fabgl::VirtualKey acceptKey) {

    DirtyPictureOnExit dirtyGuard;

    // The dialog as a menu window of one row, so that input() finds its field
    // (menuAt) where the row is: the row under the title, a blank row between.
    // The field takes its columns and one more for the cursor, a column in from
    // each side
    cols = fieldCols + 3;
    const int titleCols = (textWidth(title) + osd_font_w - 1) / osd_font_w + 3;
    if (cols < titleCols) cols = titleCols;
    if ((cols * osd_font_w) + 2 > scrW - 2 * osd_font_w) cols = (scrW - 2 * osd_font_w - 2) / osd_font_w;
    w = (cols * osd_font_w) + 2;
    x = scrAlignCenterX(w);
    y = 0;
    h = menuRowY(2) + osd_font_h + 4;
    y = scrAlignCenterY(h);

    saveBackbufferData(x, y, w, h, true);
    dialogFrame(x, y, w, h, title, "");

    bool escaped = false;
    const string typed = input(1, 2, "", text, cols - 3, maxSize, colors.dialog_focused_fg, colors.dialog_focused_bg, fat32mode, nullptr, &escaped, acceptKey, true);

    restoreBackbufferData(true);

    if (escaped) return false;
    text = typed;
    return true;

}

void UI_REM::progressDialog(string title, string msg, int percent, int action) {

    static unsigned short h;
    static unsigned short y;
    static unsigned short w;
    static unsigned short x;
    static unsigned short progress_x;
    static unsigned short progress_y;

    bool curr_menu_saverect = menu_saverect;

    if (action == 0 ) { // SHOW

        h = (osd_font_h * 6) + 2;
        y = scrAlignCenterY(h);

        if (msg.length() > (scrW / osd_font_w) - 4) msg = msg.substr(0,(scrW / osd_font_w) - 4);
        if (title.length() > (scrW / osd_font_w) - 4) title = title.substr(0,(scrW / osd_font_w) - 4);

        w = dialogWidth(title, msg);
        x = scrAlignCenterX(w);

        // Save backbuffer data
        saveBackbufferData(x,y,w,h,true);

        dialogFrame(x, y, w, h, title, msg);

        // Progress bar frame
        progress_x = scrAlignCenterX(72);
        progress_y = y + (osd_font_h * 4);
        vga->rect(progress_x, progress_y, 72, osd_font_h + 2, colors.dialog_border);
        progress_x++;
        progress_y++;

    } else if (action == 1 ) { // UPDATE

        // Msg
        vga->setTextColor(colors.dialog_fg, colors.dialog_bg);
        drawText(scrAlignCenterX(textWidth(msg)), y + 1 + (osd_font_h * 2), msg);

        // Progress bar
        int barsize = (70 * percent) / 100;
        vga->fillRect(progress_x, progress_y, barsize, osd_font_h, colors.dialog_focused_bg);
        vga->fillRect(progress_x + barsize, progress_y, 70 - barsize, osd_font_h, colors.dialog_bg);

    } else if (action == 2) { // CLOSE

        // Restore backbuffer data
        restoreBackbufferData(true);
        menu_saverect = curr_menu_saverect;
    }
}

uint8_t UI_REM::msgDialog(string title, string msg, uint8_t type, const char *options, uint8_t default_opt, uint32_t timeout_ms, const char *timeout_msg) {

    if (msg.length() > (scrW / osd_font_w) - 4) msg = msg.substr(0,(scrW / osd_font_w) - 4);
    if (title.length() > (scrW / osd_font_w) - 4) title = title.substr(0,(scrW / osd_font_w) - 4);

    switch (type) {
    case MSGDIALOG_CUSTOM:
        break;
    case MSGDIALOG_YESNO:
        options = texts.dialog_yesno ? texts.dialog_yesno[curLang()] : " Yes  \n  No  \n";
        default_opt = 2;
        break;
    }

    int num_opts = rowCount(options);

    // Calcular el ancho base (título y mensaje)
    unsigned short w = dialogWidth(title, msg);
    
    // Anchos de cada opción
    uint16_t opt_widths[num_opts];
    for (int i = 0; i < num_opts; i++) {
        opt_widths[i] = textWidth(rowGet(options, i)) + (osd_font_w << 1); // Ancho de la opción + margen
    }

    // Calcular la disposición de las opciones en filas (Word-wrap de botones)
    const unsigned short max_w = scrW - (osd_font_w * 2); // Ancho máximo permitido por pantalla
    int opt_rows = 1;
    unsigned short current_row_w = 0;
    unsigned short max_opt_row_w = 0;
    
    for (int i = 0; i < num_opts; i++) {
        if (current_row_w + opt_widths[i] > max_w && current_row_w > 0) {
            opt_rows++;
            if (current_row_w > max_opt_row_w) max_opt_row_w = current_row_w;
            current_row_w = opt_widths[i];
        } else {
            current_row_w += opt_widths[i];
        }
    }
    if (current_row_w > max_opt_row_w) max_opt_row_w = current_row_w;

    if (w < max_opt_row_w + 2) w = max_opt_row_w + 2;
    if (w > max_w) w = max_w;

    const unsigned short x = scrAlignCenterX(w);
    
    // Altura del diálogo ajustada a la cantidad de filas de opciones
    const unsigned short extra_rows = timeout_ms ? 2 : 0;
    const unsigned short h = (osd_font_h * (5 + extra_rows + opt_rows)) + 2;
    const unsigned short y = scrAlignCenterY(h);

    // Guardar buffer y dibujar marco
    saveBackbufferData(x, y, w, h, true);
    dialogFrame(x, y, w, h, title, msg);

    uint8_t res;
    int cur_opt = default_opt - 1;
    bool redraw = true;

    // Loop del teclado
    fabgl::VirtualKeyItem Menukey;
    int64_t deadline = timeout_ms ? esp_timer_get_time() + ((int64_t) timeout_ms * 1000) : 0;
    int last_secs = -1;
    
    while (1) {
        if (deadline) {
            int64_t left = deadline - esp_timer_get_time();
            int secs = left <= 0 ? 0 : (int) ((left + 999999) / 1000000);
            if (secs != last_secs) {
                last_secs = secs;
                string cd = (timeout_msg ? string(timeout_msg) : string("")) + to_string(secs) + "s";
                vga->fillRect(x + 1, y + h - (osd_font_h * 2) - 1, w - 2, osd_font_h, colors.dialog_bg);
                vga->setTextColor(colors.dialog_fg, colors.dialog_bg);
                drawText(scrAlignCenterX(textWidth(cd)), y + h - (osd_font_h * 2) - 1, cd);
            }
            if (secs == 0) {
                res = DLG_CANCEL;
                break;
            }
        }

        if (redraw) {
            int y_opt = y + 1 + (osd_font_h * 4);
            int current_opt_idx = 0;
            
            // Dibujar las opciones distribuyéndolas en las líneas correspondientes
            for (int r = 0; r < opt_rows; r++) {
                // Calcular botones en la fila actual para centrar
                int opts_in_this_row = 0;
                int row_width = 0;
                int temp_idx = current_opt_idx;
                
                while (temp_idx < num_opts && row_width + opt_widths[temp_idx] <= max_w) {
                    row_width += opt_widths[temp_idx];
                    opts_in_this_row++;
                    temp_idx++;
                    if (opts_in_this_row == 1 && row_width > max_w) break; // Forzar al menos 1 por fila
                }

                int w_prn = x + ((w - row_width) / 2); // Centrar la fila actual
                
                for (int i = 0; i < opts_in_this_row; i++) {
                    if (current_opt_idx == cur_opt)
                        vga->setTextColor(colors.dialog_focused_fg, colors.dialog_focused_bg);
                    else
                        vga->setTextColor(colors.dialog_fg, colors.dialog_bg);
                        
                    string str_opt = rowGet(options, current_opt_idx);
                    
                    // Centrar texto del botón dentro de su espacio (opt_widths)
                    int btn_w = opt_widths[current_opt_idx];
                    drawText(w_prn + ((btn_w - textWidth(str_opt)) / 2), y_opt, str_opt);
                    
                    w_prn += btn_w;
                    current_opt_idx++;
                }
                y_opt += osd_font_h; // Salto de línea para la siguiente fila de opciones
            }
            redraw = false;
        }

        if (readKbd(&Menukey)) {
            if (!Menukey.down) continue;
            if ((cur_opt > 0) && (Menukey.vk == fabgl::VK_LEFT || Menukey.vk == fabgl::VK_UP || Menukey.vk == fabgl::VK_JOY1LEFT || Menukey.vk == fabgl::VK_JOY2LEFT)) {
                cur_opt--;
                redraw = true;
                click();
            } else if ((cur_opt < num_opts - 1) && (Menukey.vk == fabgl::VK_RIGHT || Menukey.vk == fabgl::VK_DOWN || Menukey.vk == fabgl::VK_JOY1RIGHT || Menukey.vk == fabgl::VK_JOY2RIGHT)) {
                cur_opt++;
                redraw = true;
                click();
            } else if (Menukey.vk == fabgl::VK_RETURN || Menukey.vk == fabgl::VK_SPACE || Menukey.vk == fabgl::VK_JOY1B || Menukey.vk == fabgl::VK_JOY2B || Menukey.vk == fabgl::VK_JOY1C || Menukey.vk == fabgl::VK_JOY2C) {
                res = cur_opt + 1;
                break;
            } else if (Menukey.vk == fabgl::VK_ESCAPE || Menukey.vk == fabgl::VK_JOY1A || Menukey.vk == fabgl::VK_JOY2A) {
                res = DLG_CANCEL;
                break;
            }
        }

        vTaskDelay(5 / portTICK_PERIOD_MS);
    }

    click();
    restoreBackbufferData(true);
    return res;
}

string UI_REM::input(int x, int y, string inputLabel, string text, int inputSize, int maxSize, uint16_t ink_color, uint16_t paper_color, bool fat32mode, const std::function<void()>& idle, bool* escaped, fabgl::VirtualKey acceptKey, bool propText) {

    fabgl::VirtualKeyItem Nextkey;
    const string fat32forbidden="\\/:*?\"<>|\x7F"; // Characters not valid for FAT32 filenames
    uint8_t CursorFlash = 0;
    string inputValue = text;
    bool mode_E = false;
    int cursor_pos = inputValue.size();
    size_t pos_begin = 0;
    int displayLimit = maxSize > inputSize ? inputSize : maxSize;

    fabgl::Keyboard* kbd = cfg_keyboard ? cfg_keyboard() : nullptr;

    // Without the keyboard itself, keys come through readKbd() and there are
    // no modifiers: plain letters, digits and a few punctuation keys.
    auto nextKey = [&]() -> bool {
        if (kbd) {
            if (!kbd->virtualKeyAvailable()) return false;
            kbd->getNextVirtualKey(&Nextkey);
            return true;
        }
        return readKbd(&Nextkey);
    };
    auto isDown = [&](fabgl::VirtualKey a, fabgl::VirtualKey b) -> bool {
        return kbd && (kbd->isVKDown(a) || kbd->isVKDown(b));
    };
    auto releaseModifiers = [&]() {
        if (!kbd) return;
        kbd->injectVirtualKey(fabgl::VK_LCTRL, false, false);
        kbd->injectVirtualKey(fabgl::VK_LSHIFT, false, false);
    };

    if (font) vga->setFont(*font);

    // acceptKey works as ENTER once it has been up: if it opened the field, holding
    // it on (the key's repeat) does not accept at once
    bool acceptArmed = acceptKey == fabgl::VK_NONE || !kbd || !kbd->isVKDown(acceptKey);

    // propText: what the field shows now, so that only what changes is drawn
    string shownValue;
    int shownCursor = -1, cursorX = 0;
    size_t shownBegin = 0;
    bool shownE = false, shownInverse = false;

    while (1) {

        if (cfg_pollTextInput) cfg_pollTextInput();

        while (nextKey()) {

            if (acceptKey != fabgl::VK_NONE && Nextkey.vk == acceptKey) {
                if (!Nextkey.down) { acceptArmed = true; continue; }
                if (!acceptArmed) continue;
                Nextkey.vk = fabgl::VK_RETURN;
            }

            if(!Nextkey.down) continue;

            if (Nextkey.vk == fabgl::VK_LEFT) {
                if (cursor_pos > 0) cursor_pos--;
                click();
                continue;
            } else
            if (Nextkey.vk == fabgl::VK_RIGHT) {
                if (cursor_pos < inputValue.size()) cursor_pos++;
                click();
                continue;
            } else
            if (Nextkey.vk == fabgl::VK_HOME) {
                cursor_pos = 0;
                click();
                continue;
            } else
            if (Nextkey.vk == fabgl::VK_END) {
                cursor_pos = inputValue.size();
                click();
                continue;
            } else
            if (Nextkey.vk == fabgl::VK_BACKSPACE) {
                if (cursor_pos > 0) {
                    inputValue = inputValue.substr(0,cursor_pos - 1) + inputValue.substr(cursor_pos);
                    cursor_pos--;
                }
                click();
            } else
            if (Nextkey.vk == fabgl::VK_DELETE) {
                if (cursor_pos < inputValue.size()) {
                    inputValue = inputValue.substr(0,cursor_pos) + inputValue.substr(cursor_pos + 1);
                }
                click();
            } else
            if (Nextkey.vk == fabgl::VK_RETURN) {
                click();
                releaseModifiers();
                if (escaped) *escaped = false;
                return inputValue;
            } else
            if (Nextkey.vk == fabgl::VK_ESCAPE) {
                click();
                releaseModifiers();
                if (escaped) *escaped = true;
                return "";
            } else {

                int ascii = 0;

                const bool ctrl = !cfg_keyChar && isDown(fabgl::VK_LCTRL, fabgl::VK_RCTRL);

                if (ctrl && isDown(fabgl::VK_LSHIFT, fabgl::VK_RSHIFT)) {
                    mode_E = !mode_E;
                }

                if (Nextkey.vk == fabgl::VK_ASCII) {
                    ascii = Nextkey.ASCII;
                } else if (cfg_keyChar) {
                    ascii = cfg_keyChar(Nextkey);
                } else if (ctrl) {
                    if ( !mode_E ) {
                        switch (Nextkey.vk) {

                            case fabgl::VK_1        : ascii = '!'; break; /**< Exclamation mark: ! */
                            case fabgl::VK_2        : ascii = '@'; break; /**< At: @ */
                            case fabgl::VK_3        : ascii = '#'; break; /**< Hash: # */
                            case fabgl::VK_4        : ascii = '$'; break; /**< Dollar: $ */
                            case fabgl::VK_5        : ascii = '%'; break; /**< Percent: % */
                            case fabgl::VK_6        : ascii = '&'; break; /**< Ampersand: & */
                            case fabgl::VK_7        : ascii = '\''; break; /**< Quote: ' */
                            case fabgl::VK_8        : ascii = '('; break; /**< Left parenthesis: ( */
                            case fabgl::VK_9        : ascii = ')'; break; /**< Right parenthesis: ) */
                            case fabgl::VK_0        : ascii = '_'; break; /**< Underscore: _ */

                            case fabgl::VK_r        :
                            case fabgl::VK_R        : ascii = '<'; break; /**< Less: < */

                            case fabgl::VK_t        :
                            case fabgl::VK_T        : ascii = '>'; break; /**< Greater: > */

                            case fabgl::VK_o        :
                            case fabgl::VK_O        : ascii = ';'; break; /**< Semicolon: ; */

                            case fabgl::VK_p        :
                            case fabgl::VK_P        : ascii = '"'; break; /**< Double quote: " */

                            case fabgl::VK_h        :
                            case fabgl::VK_H        : ascii = '^'; break; /**< ↑ > */

                            case fabgl::VK_j        :
                            case fabgl::VK_J        : ascii = '-'; break; /**< Minus: - */

                            case fabgl::VK_k        :
                            case fabgl::VK_K        : ascii = '+'; break; /**< Plus: + */

                            case fabgl::VK_l        :
                            case fabgl::VK_L        : ascii = '='; break; /**< Equals: = */

                            case fabgl::VK_z        :
                            case fabgl::VK_Z        : ascii = ':'; break; /**< Colon: : */

                            case fabgl::VK_x        :
                            case fabgl::VK_X        : ascii = '`'; break; /**< Pound: £ */

                            case fabgl::VK_c        :
                            case fabgl::VK_C        : ascii = '?'; break; /**< Question mark: ? */

                            case fabgl::VK_v        :
                            case fabgl::VK_V        : ascii = '/'; break; /**< Slash: / */

                            case fabgl::VK_b        :
                            case fabgl::VK_B        : ascii = '*'; break; /**< Asterisk: * */

                            case fabgl::VK_n        :
                            case fabgl::VK_N        : ascii = ','; break; /**< Comma: , */

                            case fabgl::VK_m        :
                            case fabgl::VK_M        : ascii = '.'; break; /**< Period: . */

                            default: break;

                        }

                    } else {
                        switch (Nextkey.vk) {
                            case fabgl::VK_a        :
                            case fabgl::VK_A        : ascii = '~'; break; /**< Tilde: ~ */

                            case fabgl::VK_s        :
                            case fabgl::VK_S        : ascii = '|'; break; /**< Vertical bar: | */

                            case fabgl::VK_d        :
                            case fabgl::VK_D        : ascii = '\\'; break; /**< Backslash: \ */

                            case fabgl::VK_f        :
                            case fabgl::VK_F        : ascii = '{'; break; /**< Left brace: { */

                            case fabgl::VK_g        :
                            case fabgl::VK_G        : ascii = '}'; break; /**< Right brace: } */

                            case fabgl::VK_y        :
                            case fabgl::VK_Y        : ascii = '['; break; /**< Left bracket: [ */

                            case fabgl::VK_u        :
                            case fabgl::VK_U        : ascii = ']'; break; /**< Right bracket: ] */

                            case fabgl::VK_p        :
                            case fabgl::VK_P        : ascii = 0x7f; break; /**< copyright symbol > */

                            default: break;

                        }
                    }
                } else {

                    if (Nextkey.vk >= fabgl::VK_0 && Nextkey.vk <= fabgl::VK_9)
                        ascii = Nextkey.vk + 46;
                    else if (Nextkey.vk >= fabgl::VK_a && Nextkey.vk <= fabgl::VK_z)
                        ascii = Nextkey.vk + 75;
                    else if (Nextkey.vk >= fabgl::VK_A && Nextkey.vk <= fabgl::VK_Z)
                        ascii = Nextkey.vk + 17;
                    else if (Nextkey.vk == fabgl::VK_PERIOD)
                        ascii = '.';
                    else if (Nextkey.vk == fabgl::VK_COMMA)
                        ascii = ',';
                    else if (Nextkey.vk == fabgl::VK_SEMICOLON)
                        ascii = ';';
                    else if (Nextkey.vk == fabgl::VK_QUOTE)
                        ascii = '"';

                }

                if ( !ascii && Nextkey.vk == fabgl::VK_SPACE ) {
                    ascii = ' ';
                }

                if ( ascii && inputValue.length() < maxSize ) {

                    if (!fat32mode || (fat32forbidden.find(ascii) == std::string::npos)) {
                        inputValue = inputValue.substr(0,cursor_pos) + char(ascii) + inputValue.substr(cursor_pos);
                        cursor_pos++;
                        mode_E = false;
                        click();
                    } else {
                        osdCenteredMsg(texts.fat32_invalid ? texts.fat32_invalid[curLang()] : "FAT32 invalid character", LEVEL_WARN, 500);
                    }

                }

            }

        }

        if ((++CursorFlash & 0xF) == 0 && propText && prop_font) {

            // Variable width: the field as wide as the fixed one (displayLimit characters
            // and the cursor), with as many characters as its pixels take, the cursor
            // always in. The parameter x is the column: UI_REM::x is the window's
            // Drawn over what was there, glyphs with their background, and only what
            // changed: the whole field when the text, the cursor or the mode did, else
            // the cursor alone as it blinks. Clearing it first would flicker
            const int fx = UI_REM::x + 1 + (x * osd_font_w);
            const int fy = menuRowY(y);
            // The cursor: the block (style.block_cursor) on the character under it, or a
            // space a character wide at the end; else ESPectrum's L / E, blinking
            const bool block = style.block_cursor;
            const bool atEnd = cursor_pos >= (int) inputValue.size();
            const string cursorGlyph = !block ? string(mode_E ? "E" : "L") : atEnd ? string(" ") : inputValue.substr(cursor_pos, 1);
            const bool cursorMono = !block || atEnd;
            const int restFrom = block && !atEnd ? cursor_pos + 1 : cursor_pos;
            const bool inverse = block || CursorFlash > 63;
            if (CursorFlash == 128) CursorFlash = 0;

            vga->setTextColor(ink_color, paper_color);
            const int tx = fx + textWidth(inputLabel);
            const int fieldEnd = tx + (displayLimit + 1) * osd_font_w;
            const int curW = textWidth(cursorGlyph, cursorMono);

            if (cursor_pos < (int) pos_begin) pos_begin = cursor_pos;
            while ((int) pos_begin < cursor_pos &&
                   tx + textWidth(inputValue.substr(pos_begin, cursor_pos - pos_begin)) + curW > fieldEnd) pos_begin++;

            if (inputValue != shownValue || cursor_pos != shownCursor || mode_E != shownE || pos_begin != shownBegin) {
                drawText(fx, fy, inputLabel);
                cursorX = drawText(tx, fy, inputValue.substr(pos_begin, cursor_pos - pos_begin), false, fieldEnd);
                if (inverse) vga->setTextColor(paper_color, ink_color);
                int cx = drawText(cursorX, fy, cursorGlyph, false, fieldEnd, cursorMono);
                vga->setTextColor(ink_color, paper_color);
                cx = drawText(cx, fy, inputValue.substr(restFrom), false, fieldEnd);
                if (cx < fieldEnd) vga->fillRect(cx, fy, fieldEnd - cx, osd_font_h, paper_color);
                shownValue = inputValue;
                shownCursor = cursor_pos;
                shownE = mode_E;
                shownBegin = pos_begin;
            } else if (inverse != shownInverse) {
                if (inverse) vga->setTextColor(paper_color, ink_color);
                drawText(cursorX, fy, cursorGlyph, false, fieldEnd, cursorMono);
            }
            shownInverse = inverse;

        } else if ((CursorFlash & 0xF) == 0) {

            if (cursor_pos < pos_begin)
                pos_begin = cursor_pos;
            else if (cursor_pos - pos_begin >= displayLimit)
                pos_begin = cursor_pos - displayLimit;

            std::string visibleText = inputValue.substr(pos_begin, displayLimit);

            menuAt(y, x);
            vga->setTextColor(ink_color, paper_color);
            vga->print(inputLabel.c_str());

            size_t relativeCursorPos = cursor_pos - pos_begin;
            if (relativeCursorPos > 0)
                vga->print(visibleText.substr(0, relativeCursorPos).c_str());

            if (style.block_cursor) {
                // The CPC's cursor: the character under it in reverse, steady; the text
                // takes a cell less than with L / E, one more space clears its old end
                const bool atEnd = relativeCursorPos >= visibleText.size();
                vga->setTextColor(paper_color, ink_color);
                vga->print(atEnd ? " " : visibleText.substr(relativeCursorPos, 1).c_str());
                vga->setTextColor(ink_color, paper_color);
                if (!atEnd) vga->print(visibleText.substr(relativeCursorPos + 1).c_str());
                const size_t pad = displayLimit - visibleText.size() + (atEnd ? 0 : 1);
                if (pad) vga->print(std::string(pad, ' ').c_str());
                if (CursorFlash == 128) CursorFlash = 0;
            } else {

            if (CursorFlash > 63) {
                vga->setTextColor(paper_color, ink_color);
                if (CursorFlash == 128) CursorFlash = 0;
            }
            vga->print(mode_E ? "E" : "L");

            vga->setTextColor(ink_color, paper_color);

            if (relativeCursorPos < visibleText.size())
                vga->print(visibleText.substr(relativeCursorPos).c_str());

            if (visibleText.size() < displayLimit)
                vga->print(std::string(displayLimit - visibleText.size(), ' ').c_str());

            } // ESPectrum's L / E

        }

        if (idle) idle();

        vTaskDelay(5 / portTICK_PERIOD_MS);

    }

    return "";

}
