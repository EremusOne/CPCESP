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

#include "ui_rem.h"
#include "esp_log.h"
#include "esp_heap_caps.h"

static const char* TAG = "UI_REM";

bool (*UI_REM::cfg_readKbd)(fabgl::VirtualKeyItem* keyItem) = nullptr;
fabgl::Keyboard* (*UI_REM::cfg_keyboard)() = nullptr;
void (*UI_REM::cfg_pollTextInput)() = nullptr;
int (*UI_REM::cfg_keyChar)(const fabgl::VirtualKeyItem& item) = nullptr;
void (*UI_REM::cfg_click)() = nullptr;
void (*UI_REM::save_one)(void* cfg_value) = nullptr;
void (*UI_REM::save_str)(void* cfg_value, string new_value) = nullptr;
void (*UI_REM::cfg_menuOrigin)(uint16_t& x, uint16_t& y) = nullptr;
bool (*UI_REM::cfg_drawTitle)(const string& title, uint16_t x, uint16_t y, uint16_t w) = nullptr;
void (*UI_REM::cfg_drawTitleDecor)(uint16_t x, uint16_t y, uint16_t w) = nullptr;
bool (*UI_REM::cfg_audioPause)() = nullptr;
void (*UI_REM::cfg_audioResume)() = nullptr;
void (*UI_REM::cfg_screenDirty)() = nullptr;

VGA6Bit* UI_REM::vga = nullptr;
Font* UI_REM::font = nullptr;
unsigned short UI_REM::scrW = 320;
unsigned short UI_REM::scrH = 240;
uint8_t UI_REM::osd_font_h = 8;
uint8_t UI_REM::osd_font_w = 6;

uint8_t UI_REM::lang = 0;
uint8_t* UI_REM::lang_ptr = nullptr;

ui_element_colors_t UI_REM::colors;
ui_style_t UI_REM::style;
ui_texts_t UI_REM::texts;

uint16_t UI_REM::OSD_W = 248;
uint16_t UI_REM::OSD_H = 184;
uint16_t UI_REM::OSD_MARGIN = 4;

uint8_t UI_REM::menu_level = 0;
unsigned short UI_REM::menu_curopt = 1;
bool UI_REM::menu_exit = false;

uint8_t UI_REM::cols;
uint8_t UI_REM::mf_rows;
unsigned short UI_REM::real_rows;
uint8_t UI_REM::virtual_rows;

uint16_t UI_REM::w;
uint16_t UI_REM::h;
uint16_t UI_REM::x;
uint16_t UI_REM::y;
uint16_t UI_REM::prev_y[5];
unsigned short UI_REM::menu_prevopt = 1;
string UI_REM::menu;
unsigned short UI_REM::begin_row = 1;
uint8_t UI_REM::focus = 1;
uint8_t UI_REM::last_focus = 0;
unsigned short UI_REM::last_begin_row = 0;

bool UI_REM::menu_saverect = false;
unsigned int UI_REM::SaveRectpos = 0;
uint32_t* UI_REM::SaveRect = nullptr;
unsigned int UI_REM::SaveRectCap = 0;

uint8_t UI_REM::videomode = 0;

// X origin to center an element with pixel_width
unsigned short UI_REM::scrAlignCenterX(unsigned short pixel_width) { return (scrW / 2) - (pixel_width / 2); }

// Y origin to center an element with pixel_height
unsigned short UI_REM::scrAlignCenterY(unsigned short pixel_height) { return (scrH / 2) - (pixel_height / 2); }

uint8_t UI_REM::osdMaxRows() { return (OSD_H - (OSD_MARGIN * 2)) / osd_font_h; }
uint8_t UI_REM::osdMaxCols() { return (OSD_W - (OSD_MARGIN * 2)) / osd_font_w; }
unsigned short UI_REM::osdInsideX() { return scrAlignCenterX(OSD_W) + OSD_MARGIN; }
unsigned short UI_REM::osdInsideY() { return scrAlignCenterY(OSD_H) + OSD_MARGIN; }

// Cursor to OSD first row,col
void UI_REM::osdHome() { vga->setCursor(osdInsideX(), osdInsideY()); }

// Cursor positioning
void UI_REM::osdAt(uint8_t row, uint8_t col) {
    if (row > osdMaxRows() - 1)
        row = 0;
    if (col > osdMaxCols() - 1)
        col = 0;
    unsigned short y = (row * osd_font_h) + osdInsideY();
    unsigned short x = (col * osd_font_w) + osdInsideX();
    vga->setCursor(x, y);
}

void UI_REM::init(const ui_config_t& config) {

    if (config.vga == nullptr) {
        ESP_LOGE(TAG, "Error: null video object");
        return;
    }

    vga = config.vga;

    scrW = vga->xres;
    scrH = vga->yres >> (config.scanlines ? 1 : 0);

    font = config.font;
    if (font) vga->setFont(*font);

    osd_font_w = vga->font->charWidth;
    osd_font_h = vga->font->charHeight;

    setProportional(config.proportional);

    colors = config.colors;
    style = config.style;
    texts = config.texts;

    lang = config.lang;
    lang_ptr = config.lang_ptr;

    cfg_readKbd = config.readKbd;
    cfg_keyboard = config.keyboard;
    cfg_pollTextInput = config.pollTextInput;
    cfg_keyChar = config.keyChar;
    cfg_click = config.click;
    save_one = config.save_one;
    save_str = config.save_str;
    cfg_menuOrigin = config.menuOrigin;
    cfg_drawTitle = config.drawTitle;
    cfg_drawTitleDecor = config.drawTitleDecor;
    cfg_audioPause = config.audioPause;
    cfg_audioResume = config.audioResume;
    cfg_screenDirty = config.screenDirty;

    videomode = config.videomode;

    fileTypes = config.file_types;
    numFileTypes = config.num_file_types;
    MountPoint = config.mount_point ? config.mount_point : "/sd";
    TmpDir = config.tmp_dir ? config.tmp_dir : "/.tmp";
    cfg_fileDialogOrigin = config.fileDialogOrigin;
    cfg_storageReady = config.storageReady;
    cfg_storageError = config.storageError;
    cfg_fileNew = config.fileNew;
    cfg_fileDelete = config.fileDelete;
    cfg_fileRename = config.fileRename;
    cfg_zipList = config.zipList;
    cfg_zipExtract = config.zipExtract;
    cfg_zipEntryInfo = config.zipEntryInfo;
    cfg_fileInfo = config.fileInfo;
    cfg_fileIcon = config.fileIcon;
    cfg_fatfsPath = config.fatfsPath;
    fdCardFixed = config.fd_card_fixed;

    if (config.save_buffer) {
        SaveRect = config.save_buffer;
        SaveRectCap = config.save_buffer_size / 4;
    } else if (!SaveRect) {
        SaveRect = (uint32_t *) heap_caps_aligned_calloc(4, 0x10000, 1, MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
        SaveRectCap = SaveRect ? 0x10000 / 4 : 0;
    }

    menu_prevopt = 1;
    begin_row = 1;
    focus = 1;
    last_focus = 0;
    last_begin_row = 0;
    menu_level = 0;
    menu_saverect = false;
    menu_exit = false;
    menu_curopt = 1;
    SaveRectpos = 0;

}

void UI_REM::restoreBackbufferData(bool force) {
    if ( !SaveRectpos ) return;
    if (menu_saverect || force) {

        // Restore backbuffer data, stored as RLE or raw blocks
        uint32_t j = SaveRect[SaveRectpos - 1];  // Block start address

        SaveRectpos = j;

        uint16_t x = SaveRect[j] >> 16;
        uint16_t y = SaveRect[j++] & 0xffff;
        uint16_t w = SaveRect[j] >> 16;
        uint16_t h = SaveRect[j++] & 0xffff;

        // Not saved, it did not fit: the emulator draws the picture again
        if (h == 0 && cfg_screenDirty) cfg_screenDirty();

        // The two high bits of each pixel are the sync bits, and they may have
        // changed since this was saved: a machine change reprograms the video
        // mode, and not every mode uses the same polarity. Restoring them as
        // they were would break the sync, so they are refreshed on write: two
        // operations on words we were writing anyway, and only over the
        // restored area instead of sweeping the whole frame buffer.
        const uint32_t colmask = 0x3f3f3f3f;
        const uint32_t sbits32 = ((uint32_t) vga->SBits) * 0x01010101UL;

        uint32_t *backbuffer32 = nullptr;
        for (uint32_t m = y; m < y + h; m++) {
            backbuffer32 = (uint32_t *)(vga->frameBuffer[m]);
            for (uint32_t x_off = x >> 2; x_off < ((x + w) >> 2) + 1;) {
                uint32_t run_length = SaveRect[j++];
                if (run_length & 0x80000000) {  // RLE block
                    run_length &= 0x7FFFFFFF;
                    uint32_t value = (SaveRect[j++] & colmask) | sbits32;
                    for (int k = 0; k < run_length; k++) {
                        backbuffer32[x_off++] = value;
                    }
                } else {  // Raw block
                    for (int k = 0; k < run_length; k++) {
                        backbuffer32[x_off++] = (SaveRect[j++] & colmask) | sbits32;
                    }
                }
            }
        }

        menu_saverect = false;
    }
}

void UI_REM::saveBackbufferData(uint16_t x, uint16_t y, uint16_t w, uint16_t h, bool force) {

    if ( force || menu_saverect ) {

        // Save backbuffer data as RLE or raw blocks
        uint32_t start_pos = SaveRectpos;

        // Room for an empty block at least, or nothing is saved (and the
        // window closing restores the one under it)
        if (start_pos + 3 > SaveRectCap) {
            printf("UI_REM: backbuffer full, %ux%u not saved\n", w, h);
            return;
        }

        SaveRect[SaveRectpos++] = ( x << 16 ) | y;
        SaveRect[SaveRectpos++] = ( w << 16 ) | h;

        // A row takes two words per word of pixels at most (a count and a
        // value): one that might not fit, with the block start after it,
        // makes this an empty block, left as it is on restore. What is
        // behind a window does not always compress: a turbo loader's border
        // stripes under a file list are about twice SaveRect, and writing on
        // past it spoilt what PSRAM had after it (the SD card's open files).
        const uint32_t rowWords = ((x + w) >> 2) - (x >> 2) + 1;

        for (uint32_t m = y; m < y + h; m++) {
            if (SaveRectpos + 2 * rowWords + 1 > SaveRectCap) {
                SaveRectpos = start_pos;
                SaveRect[SaveRectpos++] = ( x << 16 ) | y;
                SaveRect[SaveRectpos++] = 0; // w = h = 0
                SaveRect[SaveRectpos++] = start_pos;
                printf("UI_REM: backbuffer %ux%u does not fit, not saved\n", w, h);
                return;
            }
            uint32_t *backbuffer32 = (uint32_t *)(vga->frameBuffer[m]);
            uint32_t n_start = x >> 2;
            uint32_t current_value = backbuffer32[n_start];
            bool raw_mode = true;
            uint32_t count_pos = SaveRectpos;

            SaveRect[SaveRectpos++] = 1; // Count = 1
            SaveRect[SaveRectpos++] = current_value;

            for (uint32_t n = n_start + 1; n < ((x + w) >> 2) + 1; n++) {
                if (backbuffer32[n] == current_value) {
                    if ( raw_mode ) {
                        if ( SaveRect[count_pos] != 1 ) {
                            // Drop the last one from the raw block
                            SaveRect[count_pos]--;
                        } else {
                            SaveRectpos--;
                        }
                        count_pos = SaveRectpos - 1;
                        SaveRect[count_pos] = 0x80000001;

                        SaveRect[SaveRectpos++] = current_value;
                        raw_mode = false;
                    }
                    SaveRect[count_pos]++;
                } else {
                    current_value = backbuffer32[n];
                    if ( !raw_mode ) {
                        count_pos = SaveRectpos++;
                        SaveRect[count_pos] = 0; // Count = 0
                    }
                    SaveRect[count_pos]++;
                    SaveRect[SaveRectpos++] = current_value;
                    raw_mode = true;
                }
            }
        }

        // Block start address
        SaveRect[SaveRectpos++] = start_pos;
    }
}

void UI_REM::saveBackbufferData(bool force) {
    saveBackbufferData(x, y, w, h, force);
}

void UI_REM::std_window(uint16_t w, uint16_t h, uint16_t m, const string& title, const string& bottom_info) {

    OSD_W = w;
    OSD_H = h;
    OSD_MARGIN = m;

    unsigned short x = scrAlignCenterX(OSD_W);
    unsigned short y = scrAlignCenterY(OSD_H);

    if (font) vga->setFont(*font);
    vga->fillRect(x, y, OSD_W, OSD_H, colors.window_bg);
    vga->rect(x, y, OSD_W, OSD_H, colors.outer_border_line);
    vga->rect(x + 1, y + 1, OSD_W - 2, OSD_H - 2, colors.inner_border_line);
    vga->setTextColor(colors.window_title_fg, colors.window_title_bg);
    osdHome();
    vga->print(title.c_str());
    osdAt(osdMaxRows() - 1, 0);
    vga->print(bottom_info.c_str());
    osdHome();

}

void UI_REM::drawWindow(uint16_t width, uint16_t height, string top, string bottom, bool clear) {

    unsigned short x = scrAlignCenterX(width);
    unsigned short y = scrAlignCenterY(height);
    if (clear) vga->fillRect(x, y, width, height, colors.frame_bg);
    vga->rect(x, y, width , height , colors.outer_border_line);
    vga->rect(x + 1, y + 1, width - 2, height - 2, colors.inner_border_line);

    if (font) vga->setFont(*font);

    if (top != "") {
        vga->rect(x + 3, y + 3, width - 6, osd_font_h + 1, colors.window_title_bg);
        vga->setTextColor(colors.window_title_fg, colors.window_title_bg);
        vga->setCursor(x + 3, y + 4);
        vga->print(top.c_str());
    }

    if (bottom != "") {
        vga->rect(x + 3, y + height - osd_font_h - 4, width - 6, osd_font_h + 1, colors.window_title_bg);
        vga->setTextColor(colors.window_title_fg, colors.window_title_bg);
        vga->setCursor(x + 3, y + height - osd_font_h - 3);
        vga->print(bottom.c_str());
    }

}

void UI_REM::drawTitleDecor(uint16_t x, uint16_t y, uint16_t w) {
    if (cfg_drawTitleDecor) cfg_drawTitleDecor(x, y, w);
}

// Count NL chars inside a string, useful to count menu rows
unsigned short UI_REM::rowCount(string menu) {
    unsigned short count = 0;
    for (unsigned short i = 0; i < menu.length(); i++) {
        if (menu.at(i) == ASCII_NL) {
            count++;
        }
    }
    return count;
}

// Get a row text
string UI_REM::rowGet(string menu, unsigned short row) {
    unsigned short count = 0;
    unsigned short last = 0;
    for (unsigned short i = 0; i < menu.length(); i++) {
        if (menu.at(i) == ASCII_NL) {
            if (count == row) {
                return menu.substr(last,i - last);
            }
            count++;
            last = i + 1;
        }
    }
    return "<Unknown menu row>";
}
