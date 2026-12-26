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

// File dialog, from ESPectrum's OSDFile.cpp

#include "ui_rem.h"
#include "ui_rem_texts.h"

#include <string.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/unistd.h>
#include <time.h>

static FILE *dirfile = nullptr;

unsigned int UI_REM::elements;
unsigned int UI_REM::fdSearchElements;
unsigned int UI_REM::ndirs;
unsigned int UI_REM::curDirLevel;
int8_t UI_REM::fdScrollPos;
int UI_REM::timeStartScroll;
int UI_REM::timeScroll;
uint8_t UI_REM::fdCursorFlash;
bool UI_REM::fdSearchRefresh;

#define ASCII_SPC 32

// Changes the hash an index file is checked against when the record format
// changes, so indexes written before are rebuilt once
#define FD_INDEX_FORMAT 0x00A5A501UL

// Whether the rows of the current listing come with metadata (a folder index)
// or not (a .zip listing), and the metadata of the rows on screen, by row - 2
static bool fdIndexMeta = false;
static vector<string> fdMetas;

// A row read from the index into the menu: the name goes to the menu, the
// metadata to fdMetas
static void appendRow(string& menu, const char* buf) {
    if (fdIndexMeta && strlen(buf) >= FD_RECLEN - 1) {
        menu.append(buf, FD_NAME_LEN);
        menu += '\n';
        fdMetas.push_back(string(buf + FD_NAME_LEN + 1, FD_META_LEN));
    } else {
        menu += buf;
        fdMetas.push_back(string());
    }
}

// Metadata of a list row, "" if there is none
static string rowMeta(uint8_t row) {
    return (row >= 2 && (size_t) (row - 2) < fdMetas.size()) ? fdMetas[row - 2] : string();
}

// Digits to number; atoul crashes if there are no digits in the buffer
static unsigned long getLong(char *buffer) {
    unsigned long result = 0;
    char * p = buffer;
    while (p && isdigit(*p)) {
        result = result * 10 + (*p - '0');
        ++p;
    }
    return result;
}

static inline uint8_t rowPitch() { return UI_REM::osd_font_h + UI_REM::style.row_gap; }

// The gap above a row, with row gaps: painted so nothing from underneath
// shows, up to the scroll bar column when there is one
static void rowGap(uint8_t virtual_row_num) {
    if (!UI_REM::style.row_gap || !virtual_row_num) return;
    const bool scroll = UI_REM::real_rows > UI_REM::virtual_rows;
    UI_REM::vga->fillRect(UI_REM::x + 1, UI_REM::menuRowY(virtual_row_num) - UI_REM::style.row_gap,
                          UI_REM::osd_font_w * (UI_REM::cols - (scroll ? 1 : 0)), UI_REM::style.row_gap, UI_REM::colors.menu_item_bg);
}

// A blank list row
static void blankRow(uint8_t row) {
    rowGap(row);
    UI_REM::vga->setTextColor(UI_REM::colors.menu_item_fg, UI_REM::colors.menu_item_bg);
    UI_REM::menuAt(row, 0);
    UI_REM::vga->print(std::string(UI_REM::cols, ' ').c_str());
}

// Text with '&' before each hot key letter, at the cursor
static void printHotKeys(const string& s) {
    const ui_element_colors_t& c = UI_REM::colors;
    UI_REM::vga->setTextColor(c.fd_status_fg, c.fd_status_bg);
    for (size_t i = 0; i < s.length(); i++) {
        if (s[i] == '&' && i + 1 < s.length()) {
            UI_REM::vga->setTextColor(c.fd_status_key_fg, c.fd_status_bg);
            UI_REM::vga->print(s[++i]);
            UI_REM::vga->setTextColor(c.fd_status_fg, c.fd_status_bg);
        } else {
            UI_REM::vga->print(s[i]);
        }
    }
}

// The status bar is drawn in the variable width font: the shortcuts on the
// left, the position / number of items right aligned on the right, in room for
// the widest count it can show.

// Draws in the variable width font while it lives
struct StatusProp {
    bool prev;
    StatusProp() : prev(UI_REM::proportional()) { if (!prev) UI_REM::setProportional(true); }
    ~StatusProp() { if (!prev) UI_REM::setProportional(false); }
};

// Left edge of the item counter
static int counterLeft() {
    StatusProp prop;
    return UI_REM::x + UI_REM::w - 1 - UI_REM::osd_font_w - UI_REM::textWidth("00000/00000");
}

// The item counter: position / number of items, "" for none
static void fd_Counter(const string& text) {
    StatusProp prop;
    const int row_y = UI_REM::menuRowY(UI_REM::mf_rows);
    const int left = counterLeft();
    const int right = UI_REM::x + UI_REM::w - 1 - UI_REM::osd_font_w;
    UI_REM::vga->fillRect(left, row_y, UI_REM::x + UI_REM::w - 1 - left, UI_REM::osd_font_h, UI_REM::colors.fd_status_bg);
    UI_REM::vga->setTextColor(UI_REM::colors.fd_status_fg, UI_REM::colors.fd_status_bg);
    UI_REM::drawText(right - UI_REM::textWidth(text), row_y, text, false, right);
}

void UI_REM::fd_StatusBar(const string& bar) {
    rowGap(mf_rows);
    const int row_y = menuRowY(mf_rows);
    vga->fillRect(x + 1, row_y, w - 2, osd_font_h, colors.fd_status_bg);
    const int max_x = counterLeft() - osd_font_w;
    StatusProp prop;
    int cx = x + 1;
    size_t start = 0;
    while (start < bar.length()) {
        size_t amp = bar.find('&', start);
        vga->setTextColor(colors.fd_status_fg, colors.fd_status_bg);
        cx = drawText(cx, row_y, bar.substr(start, amp == string::npos ? string::npos : amp - start), false, max_x);
        if (amp == string::npos || amp + 1 >= bar.length()) break;
        vga->setTextColor(colors.fd_status_key_fg, colors.fd_status_bg);
        cx = drawText(cx, row_y, bar.substr(amp + 1, 1), false, max_x);
        start = amp + 2;
    }
}

static void clearStatusBar(size_t len) {
    rowGap(UI_REM::mf_rows);
    UI_REM::vga->fillRect(UI_REM::x + 1, UI_REM::menuRowY(UI_REM::mf_rows), UI_REM::w - 2, UI_REM::osd_font_h, UI_REM::colors.fd_status_bg);
}

// Keeps begin_row & focus inside a dialog of mf_rows rows
static void fitPosition(ui_ftype_t& ft, unsigned int lvl) {
    const uint8_t mf_rows = UI_REM::mf_rows;
    if (ft.focus[lvl] > mf_rows - 1) {
        ft.begin_row[lvl] += ft.focus[lvl] - (mf_rows - 1);
        ft.focus[lvl] = mf_rows - 1;
    } else
    if (ft.focus[lvl] + (ft.begin_row[lvl] - 2) < mf_rows) {
        ft.focus[lvl] += ft.begin_row[lvl] - 2;
        ft.begin_row[lvl] = 2;
    }
}

// Search mode: count the rows that match (folders always do)
static unsigned int searchCount(const string& fileSearch, unsigned int& found_files) {
    unsigned int foundcount = 0;
    found_files = 0;
    rewind(dirfile);
    char buf[FD_RECLEN + 1];
    string search = fileSearch;
    std::transform(search.begin(), search.end(), search.begin(), ::toupper);
    while (1) {
        fgets(buf, sizeof(buf), dirfile);
        if (feof(dirfile)) break;
        if (buf[0] == ASCII_SPC) {
            foundcount++;
        } else {
            if (fdIndexMeta && strlen(buf) > FD_NAME_LEN) buf[FD_NAME_LEN] = '\0'; // The name, not the metadata
            for (char *p = buf; *p; p++) *p = toupper(*p);
            if (strstr(buf, search.c_str()) != NULL) {
                foundcount++;
                found_files++;
            }
        }
    }
    return foundcount;
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// File info card
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// 65664 -> "64,1 KB (65664)", or "64,1 KB" without the byte count
static string humanSize(long bytes, uint8_t lang, bool withBytes = true) {
    char buf[40];
    if (bytes < 1024) {
        snprintf(buf, sizeof(buf), "%ld B", bytes);
    } else {
        static const char *units[4] = { "KB", "MB", "GB", "TB" };
        double v = bytes / 1024.0;
        int u = 0;
        while (v >= 1024.0 && u < 3) { v /= 1024.0; u++; }
        const char *unit = units[u];
        if (withBytes) snprintf(buf, sizeof(buf), "%.1f %s (%ld)", v, unit, bytes);
        else snprintf(buf, sizeof(buf), "%.1f %s", v, unit);
        char *dot = strchr(buf, '.');
        if (dot) *dot = DECIMAL_POINT[lang];
    }
    return buf;
}

// FAT date: year first in English, day first in the other languages
static string fmtDate(time_t t, uint8_t lang) {
    struct tm tmv;
    localtime_r(&t, &tmv);
    char buf[24];
    strftime(buf, sizeof(buf), lang == 0 ? "%Y-%m-%d %H:%M" : "%d/%m/%Y %H:%M", &tmv);
    return buf;
}

// Splits text in lines avail pixels wide, the first one first_avail wide.
// With the fixed width font this splits by characters.
static void wrapText(const string& text, int first_avail, int avail, vector<string>& out) {
    size_t start = 0;
    int room = first_avail;
    while (start < text.length()) {
        int width = 0;
        size_t end = start;
        while (end < text.length()) {
            int adv = UI_REM::textWidth(string(1, text[end]));
            if (width + adv > room && end > start) break;
            width += adv;
            end++;
        }
        out.push_back(text.substr(start, end - start));
        start = end;
        room = avail;
    }
}

// The card is always drawn in the variable width font, whatever the rest of
// the interface uses: on while one of these lives
struct PropScope {
    bool prev;
    PropScope() : prev(UI_REM::proportional()) { if (!prev) UI_REM::setProportional(true); }
    ~PropScope() { if (!prev) UI_REM::setProportional(false); }
};

// The lines of the card for a list row: what kind of entry it is, its size
// and date, its name if the row cannot show it whole, and what the emulator
// knows about the file. UI_CARD_LABEL switches label / value colours.
// Size, date and read only from the metadata of an index row. False if the
// row has none.
static bool metaStat(const string& meta, struct stat& st, bool& readOnly) {
    if (meta.length() != FD_META_LEN || meta[0] == ' ') return false;
    const unsigned long size = strtoul(meta.substr(0, 8).c_str(), nullptr, 16);
    const unsigned fdate = strtoul(meta.substr(8, 4).c_str(), nullptr, 16);
    const unsigned ftime = strtoul(meta.substr(12, 4).c_str(), nullptr, 16);
    memset(&st, 0, sizeof(st));
    st.st_size = size;
    struct tm tm = {};
    tm.tm_mday = fdate & 0x1F;
    tm.tm_mon = ((fdate >> 5) & 0x0F) - 1;
    tm.tm_year = (fdate >> 9) + 80;
    tm.tm_sec = (ftime & 0x1F) * 2;
    tm.tm_min = (ftime >> 5) & 0x3F;
    tm.tm_hour = ftime >> 11;
    tm.tm_isdst = -1;
    st.st_mtime = mktime(&tm);
    readOnly = meta[16] == 'R';
    return true;
}

static void cardLines(const string& row, const string& meta, uint8_t ftype, const string& fdir, bool zipMode, const string& zipRealPath,
                      int avail, bool nameShown, uint8_t lang, vector<string>& out, vector<string>& nameOut,
                      bool narrow, bool hasIcon) {

    const string L = UI_CARD_LABEL;

    if (row.length() < 2) return;
    const bool isDir = row[0] == ASCII_SPC;
    string name = row;
    trim(name);
    if (isDir && name == "..") return;

    const string full = UI_REM::MountPoint + fdir + name;
    // From the index if it has it; else a lookup, which in a FAT folder means
    // reading the folder up to the entry
    struct stat st;
    bool readOnly = false;
    const bool fromIndex = !zipMode && metaStat(meta, st, readOnly);
    const bool haveStat = fromIndex || (!zipMode && stat(full.c_str(), &st) == 0);
    if (haveStat && !fromIndex) readOnly = access(full.c_str(), W_OK) != 0;

    if (isDir) {

        // Entries from its index, if it has been browsed: free to know.
        // With an icon, the icon already says it is a folder.
        struct stat ist;
        if (stat((full + "/" + UI_REM::fileTypes[ftype].indexFilename).c_str(), &ist) == 0 && ist.st_size >= 20 + FD_RECLEN)
            out.push_back(L + (hasIcon ? FD_INFO_ENTRIES[lang] : FD_INFO_FOLDER[lang]) + L + to_string((ist.st_size - 20) / FD_RECLEN - 1) + FD_INFO_ITEMS[lang]);
        else
            out.push_back((hasIcon ? string() : L + FD_INFO_FOLDER[lang] + L) + UI_CARD_WARN + FD_INFO_NOINDEX[lang]);
        if (haveStat) out.push_back(L + FD_INFO_DATE[lang] + L + fmtDate(st.st_mtime, lang));

    } else {

        string ext = UI_REM::getLCaseExt(name);
        const bool isZip = ext == "zip";
        std::transform(ext.begin(), ext.end(), ext.begin(), ::toupper);
        ext += FD_INFO_FILE[lang];

        long size = 0, csize = -1;
        if (zipMode) {
            if (UI_REM::cfg_zipEntryInfo) UI_REM::cfg_zipEntryInfo(zipRealPath, name, size, csize);
        } else if (haveStat) {
            size = st.st_size;
        }

        const string dateLine = haveStat ? L + FD_INFO_DATE[lang] + L + fmtDate(st.st_mtime, lang) : string();

        if (hasIcon && !narrow && !dateLine.empty()) {
            // The icon already says what kind of file it is. Under the dialog
            // size and date share a line: the size unit grows with the size,
            // so they always fit.
            out.push_back(L + (FD_INFO_SIZE[lang] + 1) + L + humanSize(size, lang, false) + "  " + dateLine);
        } else {
            if (narrow) {
                // Panel: "33,0 KB, 33776 bytes", one value per line
                if (!hasIcon) out.push_back(L + FD_INFO_TYPE[lang] + L + ext);
                out.push_back(L + (FD_INFO_SIZE[lang] + 1) + L + humanSize(size, lang, false) + (size >= 1024 ? ", " + to_string(size) + " bytes" : ""));
            } else if (hasIcon) {
                out.push_back(L + (FD_INFO_SIZE[lang] + 1) + L + humanSize(size, lang));
            } else {
                out.push_back(L + FD_INFO_TYPE[lang] + L + ext + L + FD_INFO_SIZE[lang] + L + humanSize(size, lang));
            }
            if (!dateLine.empty()) out.push_back(dateLine);
        }

        // The percentage as an int: the IDF's small printf (NEWLIB_NANO_FORMAT) has no %lld, which
        // to_string(long long) uses, and showed "ld"
        if (zipMode && csize >= 0 && size > 0)
            out.push_back(L + FD_INFO_PACKED[lang] + L + humanSize(csize, lang, !narrow) + (narrow ? ", " : "  ") + to_string((int) ((long long) csize * 100 / size)) + "%");

        if (haveStat && readOnly)
            out.push_back(string(UI_CARD_WARN) + (FD_INFO_READONLY[lang] + 2));

        // A .zip: how many entries the browser would list inside it
        if (!zipMode && isZip && UI_REM::cfg_zipList) {
            vector<string> names;
            if (UI_REM::cfg_zipList(full, names)) {
                vector<string> exts;
                string ss = UI_REM::fileTypes[ftype].fileExts;
                size_t pos;
                while ((pos = ss.find(",")) != string::npos) { exts.push_back(ss.substr(0, pos)); ss.erase(0, pos + 1); }
                exts.push_back(ss);
                unsigned int n = 0;
                for (const string& e : names) {
                    string ee = UI_REM::getLCaseExt(e);
                    if (ee == "zip") continue;
                    for (const string& x : exts) if (ee == x) { n++; break; }
                }
                out.push_back(L + FD_INFO_ENTRIES[lang] + L + to_string(n) + FD_INFO_FILES[lang]);
            }
        }

    }

    // The name, when the list row can't show it whole. With an icon it goes
    // first, with no label, in lines of its own.
    if (!nameShown) {
        if (hasIcon) {
            wrapText(name, avail, avail, nameOut);
        } else {
            vector<string> nl;
            wrapText(name, avail - UI_REM::textWidth(FD_INFO_NAME[lang]), avail, nl);
            for (size_t i = 0; i < nl.size(); i++)
                nameOut.push_back(i ? nl[i] : L + FD_INFO_NAME[lang] + L + nl[i]);
        }
    }

    if (!zipMode && !isDir && UI_REM::cfg_fileInfo) UI_REM::cfg_fileInfo(ftype, full, out);

}

// One card line, labels in the key colour, cut at max_x
// fg, if given, replaces the value colour (the name uses the focused row's)
static void drawCardLine(int x, int y, const string& line, int max_x, int fg = -1) {
    const ui_element_colors_t& c = UI_REM::colors;
    bool label = false, warn = false;
    size_t start = 0;
    while (true) {
        size_t p = line.find_first_of("\x01\x02", start);
        string seg = line.substr(start, p == string::npos ? string::npos : p - start);
        UI_REM::vga->setTextColor(warn ? c.fd_card_warn_fg : label ? c.fd_card_key_fg : (fg >= 0 ? fg : c.fd_card_fg), c.fd_card_bg);
        x = UI_REM::drawText(x, y, seg, false, max_x);
        if (p == string::npos) break;
        if (line[p] == '\x02') warn = true; else { label = !label; warn = false; }
        start = p + 1;
    }
}

// One card line wrapped at spaces between x and max_x, from y down to max_y.
// Returns the y of the next line.
static int drawCardLineWrapped(int x, int y, const string& line, int max_x, int max_y) {
    const ui_element_colors_t& c = UI_REM::colors;
    const int pitch = UI_REM::osd_font_h + UI_REM::style.row_gap;
    if (y + UI_REM::osd_font_h > max_y) return y;
    bool label = false, warn = false;
    int cx = x;
    string word;
    auto flush = [&]() {
        if (word.empty()) return;
        string bare = word;
        while (!bare.empty() && bare.back() == ' ') bare.pop_back();
        if (cx > x && cx + UI_REM::textWidth(bare) > max_x) {
            y += pitch;
            cx = x;
            while (!word.empty() && word[0] == ' ') word.erase(0, 1);
        }
        if (y + UI_REM::osd_font_h <= max_y) {
            UI_REM::vga->setTextColor(warn ? c.fd_card_warn_fg : label ? c.fd_card_key_fg : c.fd_card_fg, c.fd_card_bg);
            cx = UI_REM::drawText(cx, y, word, false, max_x);
        }
        word.clear();
    };
    for (char ch : line) {
        if (ch == '\x01') { flush(); label = !label; warn = false; continue; }
        if (ch == '\x02') { flush(); warn = true; continue; }
        word += ch;
        if (ch == ' ') flush();
    }
    flush();
    return y + pitch;
}

// A card line laid out for the side panel: each label on a line of its own,
// and under it each of its values (split at ", "), indented. Returns the y of
// the next line.
static int drawPanelLine(int x, int y, const string& line, int max_x, int max_y) {
    bool label = false, warn = false;
    size_t start = 0;
    while (start <= line.length()) {
        size_t p = line.find_first_of("\x01\x02", start);
        string seg = line.substr(start, p == string::npos ? string::npos : p - start);
        trim(seg);
        if (!seg.empty()) {
            if (label) {
                y = drawCardLineWrapped(x, y, "\x01" + seg, max_x, max_y);
            } else {
                size_t vs = 0;
                while (vs <= seg.length()) {
                    size_t ve = seg.find(", ", vs);
                    string v = seg.substr(vs, ve == string::npos ? string::npos : ve - vs);
                    if (!v.empty()) y = drawCardLineWrapped(x, y, (warn ? "\x02 " : " ") + v, max_x, max_y);
                    if (ve == string::npos) break;
                    vs = ve + 2;
                }
            }
        }
        if (p == string::npos) break;
        if (line[p] == '\x02') warn = true; else { label = !label; warn = false; }
        start = p + 1;
    }
    return y;
}

// Icon of the card for a list row
static const ui_icon_t* cardIcon(const string& row, uint8_t ftype, bool zipMode) {
    if (row.length() < 2) return nullptr;
    string name = row;
    trim(name);
    if (row[0] == ASCII_SPC) return name == ".." ? nullptr : &ui_icon_folder;
    if (!zipMode && UI_REM::getLCaseExt(name) == "zip") return &ui_icon_zip;
    return UI_REM::cfg_fileIcon ? UI_REM::cfg_fileIcon(ftype, name) : nullptr;
}

// Run a new file menu
string UI_REM::fileDialog(string &fdir, string title, uint8_t ftype, uint8_t mfcols, uint8_t mfrows, uint8_t actions, fabgl::VirtualKey Key) {

    if (!fileTypes || ftype >= numFileTypes) return "";

    if (cfg_storageReady && !cfg_storageReady()) return "";

    // What a previous session left in the tmp dir goes once per power-up, at
    // the first dialog rather than at boot, so it never costs boot time
    static bool tmpCleaned = false;
    if (!tmpCleaned) {
        cleanTmpDir();
        tmpCleaned = true;
    }

    ui_ftype_t& ft = fileTypes[ftype];
    const uint8_t lang = uiLang(curLang());

    long dirfilesize;
    bool reIndex;
    int hfocus;

    // Path was left pointing at the ZIP extraction tmp dir by a previous call that
    // returned a file selected from inside a .zip: silently resume back inside that
    // same .zip, at the entry that was loaded (begin_row/focus for this dirLevel
    // were left untouched, still pointing at it).
    if (fdir.rfind(TmpDir + "/", 0) == 0 && !ft.zipResumePath.empty()) {
        fdir = ft.zipResumePath;
        ft.zipResumePath.clear();
    }

    menu_saverect = (menu_level > 0); // Only save rect if we come from a menu, if not just draw over it

    // Set current directory level index
    curDirLevel = ft.dirLevel;
    if (curDirLevel >= MAX_DIR_LEVELS) curDirLevel = MAX_DIR_LEVELS - 1;

    // Columns and Rows. 0 fills the screen, with the margin the dialog has on
    // the left and on top repeated on the right and at the bottom.
    const bool fillW = mfcols == 0, fillH = mfrows == 0;
    cols = mfcols;
    mf_rows = mfrows;

    // Position
    if (cfg_fileDialogOrigin) {
        cfg_fileDialogOrigin(x, y);
    } else {
        uint16_t ox = 0, oy = 0;
        if (cfg_menuOrigin) cfg_menuOrigin(ox, oy);
        if (menu_level == 0) {
            x = ox + 8;
            y = oy + 8;
        } else {
            x = ox + 4 + (48 * menu_level);
            y = oy + 8 + (4 * (menu_level - 1));
        }
    }

    // The screen the dialog may take
    const int areaX = x, areaY = y;
    const int areaW = scrW - 2 * areaX;
    const int areaH = scrH - 2 * areaY;
    if (fillW) cols = (areaW - 2) / osd_font_w;
    if (fillH) mf_rows = ((areaH - 2 - style.row_gap) / rowPitch()) - 1;

    // Adjust dialog position if needed
    w = (cols * osd_font_w) + 2;
    while ( x + w >= scrW) x -= osd_font_w;

    h = ((mf_rows + 1) * rowPitch()) + 2 + style.row_gap;
    while ( y + h >= scrH) y -= osd_font_h;

    // Fixed file info card: under the dialog, which gives up rows for it, or
    // on wide dialogs a panel on its right, which takes columns instead
    const bool cardFixed = fdCardFixed && (cols - 2) >= style.fd_info_cols;
    const bool cardSide = cardFixed && cols >= style.fd_side_min_cols;
    const bool cardOn = cardFixed;
    int cardX, cardY, cardW = w;
    int cardH = (style.fd_card_lines * rowPitch()) + 3 + 4; // Border, and 2 pixels above and below the text
    if (cardSide) {
        // The panel takes what the columns leave, to the margin
        const uint16_t total_w = fillW ? areaW : w;
        cols -= style.fd_side_cols;
        w = (cols * osd_font_w) + 2;
        cardW = total_w - w - style.fd_card_gap;
    } else if (cardOn) {
        const int bottom = fillH ? scrH - areaY : scrH - 1;
        while (mf_rows > 6 && y + h + style.fd_card_gap + cardH > bottom) {
            mf_rows--;
            h -= rowPitch();
        }
    }

    // A dialog that fills the screen leaves equal margins on both sides: what
    // whole columns and rows can't take is shared between them
    if (fillW && !cardSide) x = areaX + (areaW - w) / 2;
    if (fillH) {
        const int block_h = h + ((cardOn && !cardSide) ? style.fd_card_gap + cardH : 0);
        y = areaY + (areaH - block_h) / 2;
    }

    if (cardSide) {
        cardX = x + w + style.fd_card_gap;
        cardY = y;
        cardH = h;
    } else {
        cardX = x;
        cardY = y + h + style.fd_card_gap;
    }

    // Adjust begin_row & focus in case of values doesn't fit in current dialog size
    fitPosition(ft, curDirLevel);

    menu = title + "\n" + ( fdir.length() == 1 ? fdir : fdir.substr(0,fdir.length()-1)) + "\n";
    if (cardOn) {
        // Dialog and card saved as one area, so one restore takes both away
        const bool saverect = menu_saverect;
        if (saverect) saveBackbufferData(x, y, cardX + cardW - x, cardY + cardH - y, true);
        menu_saverect = false;
        WindowDraw(); // Draw menu outline
        menu_saverect = saverect;
        vga->rect(cardX, cardY, cardW, cardH, colors.dialog_border);
        vga->fillRect(cardX + 1, cardY + 1, cardW - 2, cardH - 2, colors.fd_card_bg);
    } else {
        WindowDraw(); // Draw menu outline
    }
    fd_PrintRow(1, IS_INFO); // Path

    const bool canNew = (actions & FILEDIALOG_NEW) && cfg_fileNew;

reset:

    // Draw blank rows
    uint8_t row = 2;
    for (; row < mf_rows; row++) blankRow(row);

    // Compose shortcut help
    string StatusBar = " ";

    if (canNew) {
        StatusBar += FD_NEW[lang];
        StatusBar += " ";
    }

    if (actions & FILEDIALOG_MKDIR) {
        StatusBar += FD_MKDIR[lang];
        StatusBar += " ";
    }

    StatusBar += FD_FIND[lang];

    if (actions & FILEDIALOG_RENAME) {
        StatusBar += " ";
        StatusBar += FD_RENAME[lang];
    }

    if (actions & FILEDIALOG_DELETE) {
        StatusBar += " ";
        StatusBar += FD_DELETE[lang];
    }

    if (actions & FILEDIALOG_TYPES) {
        StatusBar += " ";
        StatusBar += FD_TYPE[lang];
    }

    // Print status bar
    if (ft.fdMode)
        clearStatusBar(cols);
    else
        fd_StatusBar(StatusBar);

    // A folder that cannot be read: the card was taken out or changed. It is
    // unmounted, mounted again and read again in this same opening (it used
    // to take a second one); only a second failure closes the dialog.
    bool remounted = false;
    auto remount = [&]() -> bool {
        if (remounted || !cfg_storageError || !cfg_storageReady) return false;
        remounted = true;
        cfg_storageError();
        return cfg_storageReady();
    };
    // Still unreadable with the card mounted again: the folder is gone
    // (deleted from the PC, or another card). Its root, rather than a dialog
    // that fails on every opening because it remembers that folder.
    auto toRoot = [&]() -> bool {
        if (fdir == "/") return false;
        fdir = "/";
        ft.dirLevel = 0;
        curDirLevel = 0;
        ft.begin_row[0] = ft.focus[0] = 2;
        return true;
    };

    while(1) {

        fdCursorFlash = 0;

        reIndex = false;
        string filedir = MountPoint + fdir;

        string zipRealPath;
        bool zipMode = isZipPath(fdir, &zipRealPath);

        if (!zipMode) {

            std::vector<std::string> filexts;
            {
                size_t pos = 0;
                string ss = ft.fileExts;
                while ((pos = ss.find(",")) != std::string::npos) {
                    filexts.push_back(ss.substr(0, pos));
                    ss.erase(0, pos + 1);
                }
                filexts.push_back(ss);
            }

            unsigned long hash = 0; // Name checksum

            int result = getDirStats(filedir, filexts, ftype, &hash, &elements, &ndirs);
            hash ^= FD_INDEX_FORMAT;
            fdIndexMeta = true;

            std::vector<std::string>().swap(filexts);

            if ( result == -1 ) {
                printf("Error opening %s\n",filedir.c_str());
                if (remount() || toRoot()) continue;
                if (cfg_storageError) cfg_storageError();
                restoreBackbufferData();
                click();
                return "";
            }

            // Open dir file for read
            dirfile = fopen((filedir + ft.indexFilename).c_str(), "r");
            if (dirfile == NULL) {
                reIndex = true;
            } else {
                fseek(dirfile,0,SEEK_END);
                dirfilesize = ftell(dirfile);

                fseek(dirfile, dirfilesize - 20, SEEK_SET);

                char fhash[21];
                memset( fhash, '\0', sizeof(fhash));
                fgets(fhash, sizeof(fhash), dirfile);

                // If calc hash and file hash are different refresh dir index
                if ( getLong(fhash) != hash ||
                    dirfilesize - 20 != FD_RECLEN * ( ndirs+elements + ( filedir != ( MountPoint + "/" ) ? 1 : 0 ) ) ) {
                    reIndex = true;
                }
            }

            // There was no index or hashes are different: reIndex
            if (reIndex) {

                if ( dirfile ) {
                    fclose(dirfile);
                    dirfile = nullptr;
                }

                DirToFile(filedir, ftype, hash, ndirs + elements ); // Prepare filelist

                dirfile = fopen((filedir + ft.indexFilename).c_str(), "r");
                if (dirfile == NULL) {
                    printf("Error opening index file\n");
                    if (remount() || toRoot()) continue;
                    if (cfg_storageError) cfg_storageError();
                    restoreBackbufferData();
                    click();
                    return "";
                }

                fseek(dirfile,0,SEEK_END);
                dirfilesize = ftell(dirfile);

                // Reset position
                ft.begin_row[curDirLevel] = ft.focus[curDirLevel] = 2;

            }

        } else { // zipMode: flat listing of the .zip contents, showing full internal paths as names

            std::vector<std::string> filexts;
            {
                size_t pos = 0;
                string ss = ft.fileExts;
                while ((pos = ss.find(",")) != std::string::npos) {
                    string ext = ss.substr(0, pos);
                    if (ext != "zip") filexts.push_back(ext); // no nested zip-in-zip browsing
                    ss.erase(0, pos + 1);
                }
                if (ss != "" && ss != "zip") filexts.push_back(ss);
            }

            ndirs = 0;
            fdIndexMeta = true; // Same records, blank metadata

            string zipIndexPath = createTmpDir() + "/.zipindex";

            if (!zipToIndex(zipRealPath, filexts, zipIndexPath, &elements)) {
                osdCenteredMsg(FD_ZIPERROR[lang], LEVEL_WARN);
                restoreBackbufferData();
                click();
                return "";
            }

            dirfile = fopen(zipIndexPath.c_str(), "r");
            if (dirfile == NULL) {
                osdCenteredMsg(FD_ZIPERROR[lang], LEVEL_WARN);
                restoreBackbufferData();
                click();
                return "";
            }

            fseek(dirfile, 0, SEEK_END);
            dirfilesize = ftell(dirfile);
            rewind(dirfile);

        }

        if (ft.fdMode) {

            clearStatusBar(StatusBar.length());

            // Recalc items number
            long prevpos = ftell(dirfile);
            unsigned int foundcount = searchCount(ft.fileSearch, fdSearchElements);

            if (foundcount) {
                real_rows = foundcount + 2; // Add 2 for title and status bar
                virtual_rows = (real_rows > mf_rows ? mf_rows : real_rows);
                last_begin_row = last_focus = 0;
            } else {
                fseek(dirfile,prevpos,SEEK_SET);
            }

            fdSearchRefresh = false;

        } else {

            real_rows = (dirfilesize / FD_RECLEN) + 2; // Add 2 for title and status bar
            virtual_rows = (real_rows > mf_rows ? mf_rows : real_rows);

            last_begin_row = last_focus = 0;

            fdSearchElements = elements;

        }

        if ((real_rows > mf_rows) && ((ft.begin_row[curDirLevel] + mf_rows - 2) > real_rows)) {
            ft.focus[curDirLevel] += (ft.begin_row[curDirLevel] + mf_rows - 2) - real_rows;
            ft.begin_row[curDirLevel] = real_rows - (mf_rows - 2);
        }

        fd_Redraw(title, fdir, ftype); // Draw content

        // Focus line scroll position
        fdScrollPos = 0;
        timeStartScroll = 0;
        timeScroll = 0;
        hfocus = 0;
        uint8_t hwide = (real_rows > virtual_rows ? cols - 3 : cols - 2);
        const bool infoCard = hwide >= style.fd_info_cols;
        int timeStartScrollMax = infoCard ? 150 : 200;
        int cardFor = -1;      // List row the fixed card shows
        bool cardBlank = false;
        vector<string> cardName;  // Name lines of the fixed card: two shown, scrolling if more
        size_t cardNameOff = 0;
        int cardNameTick = 0;
        int nameX = 0, nameY = 0, nameMax = 0;

        fabgl::VirtualKeyItem Menukey;
        while (1) {

            if (readKbd(&Menukey)) {

                timeStartScroll = 0;
                timeScroll = 0;
                fdScrollPos = 0;

                // Print elements
                unsigned int elem = ft.fdMode ? fdSearchElements : elements;
                if (elem) {
                    int nitem = (ft.begin_row[curDirLevel] + ft.focus[curDirLevel] ) - (4 + ndirs) + (fdir.length() == 1);
                    fd_Counter(to_string(nitem > 0 ? nitem : 0) + "/" + to_string(elem));
                } else {
                    fd_Counter("");
                }

                if (!Menukey.down) continue;

                // Search first ocurrence of letter if we're not on that letter yet
                if ((!Menukey.SHIFT) && (((Menukey.vk >= fabgl::VK_a) && (Menukey.vk <= fabgl::VK_Z)) || Menukey.vk == fabgl::VK_SPACE || ((Menukey.vk >= fabgl::VK_0) && (Menukey.vk <= fabgl::VK_9)))) {

                    int fsearch = 0;
                    if (Menukey.vk==fabgl::VK_SPACE)
                        fsearch = ASCII_SPC;
                    else if (Menukey.vk<=fabgl::VK_9)
                        fsearch = Menukey.vk + 46;
                    else if (Menukey.vk<=fabgl::VK_z)
                        fsearch = Menukey.vk + 75;
                    else if (Menukey.vk<=fabgl::VK_Z)
                        fsearch = Menukey.vk + 17;

                    if (ft.fdMode) {

                        if (ft.fileSearch.length() < MAXSEARCHLEN) {
                            ft.fileSearch += char(fsearch);
                            fdSearchRefresh = true;
                            click();
                        }

                    } else if (fsearch != ASCII_SPC) {

                        string rowSearch = rowGet(menu,ft.focus[curDirLevel]);
                        uint8_t letra = rowSearch[0];
                        uint8_t atDir = 0;
                        if (letra == ASCII_SPC) {
                            letra = rowSearch[1];
                            atDir = 1;
                        }
                        if (toupper(letra) >= toupper(char(fsearch))) atDir ^= 1;

                        // Seek first ocurrence of letter/number
                        long prevpos = ftell(dirfile);
                        char buf[FD_RECLEN + 1];
                        int cnt = 0;
                        int pass = 0;
                        fseek(dirfile,0,SEEK_SET);
                        while(1) {
                            fgets(buf, sizeof(buf), dirfile);
                            if (atDir) {
                                if ((buf[0] == ASCII_SPC) && (toupper(buf[1]) == toupper(char(fsearch)))) break;
                            } else {
                                if (toupper(buf[0]) == toupper(char(fsearch))) break;
                            }
                            cnt++;
                            if(feof(dirfile)) {
                                if (pass) break;
                                fseek(dirfile,0,SEEK_SET);
                                cnt = 0;
                                pass = 1;
                                atDir ^= 1;
                            }
                        }
                        if (!feof(dirfile)) {
                            last_begin_row = ft.begin_row[curDirLevel];
                            last_focus = ft.focus[curDirLevel];
                            if (real_rows > virtual_rows) {
                                int m = cnt + virtual_rows - real_rows;
                                if (m > 0) {
                                    ft.focus[curDirLevel] = m + 2;
                                    ft.begin_row[curDirLevel] = cnt - m + 2;
                                } else {
                                    ft.focus[curDirLevel] = 2;
                                    ft.begin_row[curDirLevel] = cnt + 2;
                                }
                            } else {
                                ft.focus[curDirLevel] = cnt + 2;
                                ft.begin_row[curDirLevel] = 2;
                            }
                            fd_Redraw(title,fdir,ftype);
                            click();
                        } else
                            fseek(dirfile,prevpos,SEEK_SET);

                    }

                } else if ((Menukey.SHIFT && (Menukey.vk == FD_KEYS[lang][0] || Menukey.vk == FD_KEYS[lang][1])) && (!ft.fdMode) && canNew && !zipMode) {

                    ////////////////////////////////////////////////////////////////////////////////////////////////////
                    // New file: what to create and how to name it is the emulator's
                    ////////////////////////////////////////////////////////////////////////////////////////////////////

                    clearStatusBar(StatusBar.length());

                    string new_file = cfg_fileNew(ftype, fdir);

                    if (new_file != "") {
                        restoreBackbufferData();
                        fclose(dirfile);
                        dirfile = NULL;
                        click();
                        return new_file;
                    }

                    fd_StatusBar(StatusBar);

                } else if ((Menukey.SHIFT && (Menukey.vk == FD_KEYS[lang][2] || Menukey.vk == FD_KEYS[lang][3])) && (!ft.fdMode) && (actions & FILEDIALOG_MKDIR) && !zipMode) {

                    ////////////////////////////////////////////////////////////////////////////////////////////////////
                    // New dir (Mkdir)
                    ////////////////////////////////////////////////////////////////////////////////////////////////////

                    clearStatusBar(StatusBar.length());

                    string new_file = "";

                    while (1) {

                        new_file = input( 1, mf_rows, FD_INPUT[lang], new_file, cols - 19 , 123, colors.fd_status_fg, colors.fd_status_bg, true );

                        trim(new_file);

                        if ( new_file == "" ) break;

                        // Create dir if it doesn't exist
                        string dir = MountPoint + fdir + new_file;

                        struct stat stat_buf;
                        if (stat(dir.c_str(), &stat_buf) == 0) {
                            osdCenteredMsg(FD_DIREXISTS[lang], LEVEL_WARN);
                            continue;
                        }

                        if (mkdir(dir.c_str(),0775) != 0) {
                            string err = FD_FILEERROR[lang];
                            err += strerror(errno);
                            osdCenteredMsg(err.c_str(), LEVEL_WARN);
                            break;
                        }

                        invalidateDirCache(ftype, MountPoint + fdir);
                        fclose(dirfile);
                        dirfile = NULL;
                        goto reset;

                    }

                    fd_StatusBar(StatusBar);

                } else if (Menukey.SHIFT && (Menukey.vk == FD_KEYS[lang][4] || Menukey.vk == FD_KEYS[lang][5])) {

                    ////////////////////////////////////////////////////////////////////////////////////////////////////
                    // Find
                    ////////////////////////////////////////////////////////////////////////////////////////////////////

                    ft.fdMode ^= 1;

                    if (ft.fdMode) {

                        clearStatusBar(StatusBar.length());

                        fdCursorFlash = 63;

                        fdSearchRefresh = ft.fileSearch != "";

                    } else {

                        fd_StatusBar(StatusBar);

                        if (ft.fileSearch != "") {
                            real_rows = (dirfilesize / FD_RECLEN) + 2; // Add 2 for title and status bar
                            virtual_rows = (real_rows > mf_rows ? mf_rows : real_rows);
                            last_begin_row = last_focus = 0;
                            ft.focus[curDirLevel] = 2;
                            ft.begin_row[curDirLevel] = 2;
                            fd_Redraw(title, fdir, ftype);
                            cardFor = -1;
                        }

                    }

                    click();

                } else if ((Menukey.SHIFT && (Menukey.vk == FD_KEYS[lang][6] || Menukey.vk == FD_KEYS[lang][7])) && (!ft.fdMode) && (actions & FILEDIALOG_RENAME) && !zipMode) {

                    ////////////////////////////////////////////////////////////////////////////////////////////////////
                    // Rename
                    ////////////////////////////////////////////////////////////////////////////////////////////////////

                    string fname = rowGet(menu,ft.focus[curDirLevel]);

                    if (fname[0] != ASCII_SPC) {

                        fd_PrintRow(ft.focus[curDirLevel], IS_NORMAL);

                        rtrim(fname);
                        // The extension stays as it is: only the name is edited
                        size_t dot = fname.rfind('.');
                        string filext = dot == string::npos ? "" : fname.substr(dot);
                        string newname = fname.substr(0, fname.length() - filext.length());

                        while (1) {

                            newname = input( 1, ft.focus[curDirLevel], "", newname, cols - (real_rows > virtual_rows ? 4 : 3), 123, colors.menu_item_fg, colors.menu_item_bg, true );

                            trim(newname);

                            if ( newname == "" || fname == (newname + filext))  break;

                            if (cfg_fileRename) cfg_fileRename(ftype, MountPoint + fdir + fname); // In use: let go of it first

                            if (rename((MountPoint + fdir + fname).c_str(),(MountPoint + fdir + newname + filext).c_str()) == 0) {

                                invalidateDirCache(ftype, MountPoint + fdir);
                                fclose(dirfile);
                                dirfile = NULL;
                                goto reset;

                            } else {

                                if (errno == EEXIST) {
                                    osdCenteredMsg(FD_FILEEXISTS[lang], LEVEL_WARN);
                                } else {
                                    string err = FD_FILEERROR[lang];
                                    err += strerror(errno);
                                    osdCenteredMsg(err.c_str(), LEVEL_WARN);
                                    break;
                                }
                            }

                        }

                        fd_PrintRow(ft.focus[curDirLevel], IS_FOCUSED); // Redraw row

                    } else { // Rename dir

                        rtrim(fname);
                        string newname = fname.substr(1);
                        fname = newname;

                        if (fname.compare(" ..") != 0) {

                            fd_PrintRow(ft.focus[curDirLevel], IS_NORMAL);

                            while (1) {

                                newname = input( 1, ft.focus[curDirLevel], "", newname, cols - (real_rows > virtual_rows ? 10 : 9), 123, colors.menu_item_fg, colors.menu_item_bg, true );

                                trim(newname);

                                if ( newname == "" || fname == newname)  break;

                                if (rename((MountPoint + fdir + fname).c_str(),(MountPoint + fdir + newname).c_str()) == 0) {

                                    invalidateDirCache(ftype, MountPoint + fdir);
                                    fclose(dirfile);
                                    dirfile = NULL;
                                    goto reset;

                                } else {

                                    if (errno == EEXIST) {
                                        osdCenteredMsg(FD_DIREXISTS[lang], LEVEL_WARN);
                                    } else {
                                        string err = FD_FILEERROR[lang];
                                        err += strerror(errno);
                                        osdCenteredMsg(err.c_str(), LEVEL_WARN);
                                        break;
                                    }
                                }

                            }

                            fd_PrintRow(ft.focus[curDirLevel], IS_FOCUSED); // Redraw row

                        }

                    }

                } else if ((Menukey.SHIFT && (Menukey.vk == FD_KEYS[lang][8] || Menukey.vk == FD_KEYS[lang][9])) &&  (!ft.fdMode) && (actions & FILEDIALOG_DELETE) && !zipMode) {

                    ////////////////////////////////////////////////////////////////////////////////////////////////////
                    // Delete
                    ////////////////////////////////////////////////////////////////////////////////////////////////////

                    filedir = rowGet(menu,ft.focus[curDirLevel]);

                    if (filedir[0] != ASCII_SPC) {

                        click();
                        rtrim(filedir);
                        if ( !access(( MountPoint + fdir + filedir ).c_str(), W_OK) ) {

                            uint8_t res = msgDialog(FD_DELETE_FILE[lang], FD_SURE[lang], MSGDIALOG_YESNO);
                            menu_saverect = true;

                            if (res == DLG_YES) {

                                // Whatever has it open lets it go first: an open file deleted
                                // leaves its clusters free while it is still being written
                                if (cfg_fileDelete) cfg_fileDelete(ftype, MountPoint + fdir + filedir);

                                remove(( MountPoint + fdir + filedir ).c_str());
                                invalidateDirCache(ftype, MountPoint + fdir);
                                menu_saverect = true;
                                fclose(dirfile);
                                dirfile = NULL;
                                goto reset;
                            }
                        } else {
                            osdCenteredMsg(FD_READONLY[lang], LEVEL_WARN);
                        }
                        click();

                    } else {

                        // Rmdir

                        trim(filedir);

                        if (filedir.compare("..") != 0) {

                            click();

                            uint8_t res = msgDialog(FD_DELETE_DIR[lang], FD_SURE[lang], MSGDIALOG_YESNO);
                            if (res == DLG_YES) {

                                // Check if dir is empty (or there are only index files)
                                struct dirent *de;
                                DIR *dr = opendir((MountPoint + fdir + filedir).c_str());
                                if (dr != NULL) {

                                    while ((de = readdir(dr)) != NULL) {
                                        if (de->d_type == DT_DIR) res = 0;
                                        if (de->d_name[0] != '.') res = 0;
                                    }

                                    closedir(dr);

                                    if (res) {

                                        DIR *dr1 = opendir((MountPoint + fdir + filedir).c_str());
                                        while ((de = readdir(dr1)) != NULL) {
                                            remove((MountPoint + fdir + filedir + "/" + de->d_name).c_str());
                                        }
                                        closedir(dr1);

                                        if (rmdir((MountPoint + fdir + filedir).c_str()) == 0) {
                                            invalidateDirCache(ftype, MountPoint + fdir);
                                            fclose(dirfile);
                                            dirfile = NULL;
                                            goto reset;
                                        }

                                    }
                                }

                                if (!res) {
                                    osdCenteredMsg(FD_DIRNOTEMPTY[lang], LEVEL_WARN);
                                } else {
                                    string err = FD_FILEERROR[lang];
                                    err += strerror(errno);
                                    osdCenteredMsg(err.c_str(), LEVEL_WARN);
                                }

                            }

                        }

                    }
                } else if (Menukey.vk == fabgl::VK_UP || Menukey.vk == fabgl::VK_JOY1UP || Menukey.vk == fabgl::VK_JOY2UP) {
                    if (ft.focus[curDirLevel] == 2 && ft.begin_row[curDirLevel] > 2) {
                        last_begin_row = ft.begin_row[curDirLevel];
                        ft.begin_row[curDirLevel]--;
                        fd_Redraw(title, fdir, ftype);
                    } else if (ft.focus[curDirLevel] > 2) {
                        last_focus = ft.focus[curDirLevel];
                        if (hfocus > 0) {
                            ft.focus[curDirLevel]--;
                            fd_Redraw(title, fdir, ftype);
                            hfocus = 0;
                        } else {
                            fd_PrintRow(ft.focus[curDirLevel]--, IS_NORMAL);
                            fd_PrintRow(ft.focus[curDirLevel], IS_FOCUSED);
                        }
                    }
                    click();
                } else if (Menukey.vk == fabgl::VK_DOWN || Menukey.vk == fabgl::VK_JOY1DOWN || Menukey.vk == fabgl::VK_JOY2DOWN) {
                    if (ft.focus[curDirLevel] == virtual_rows - 1 && ft.begin_row[curDirLevel] + virtual_rows - 2 < real_rows) {
                        last_begin_row = ft.begin_row[curDirLevel];
                        ft.begin_row[curDirLevel]++;
                        fd_Redraw(title, fdir, ftype);
                    } else if (ft.focus[curDirLevel] < virtual_rows - 1) {
                        last_focus = ft.focus[curDirLevel];
                        if (hfocus > 0) {
                            ft.focus[curDirLevel]++;
                            fd_Redraw(title, fdir, ftype);
                            hfocus = 0;
                        } else {
                            fd_PrintRow(ft.focus[curDirLevel]++, IS_NORMAL);
                            fd_PrintRow(ft.focus[curDirLevel], IS_FOCUSED);
                        }
                    }
                    click();
                } else if (Menukey.vk == fabgl::VK_PAGEUP || Menukey.vk == fabgl::VK_LEFT || Menukey.vk == fabgl::VK_JOY1LEFT || Menukey.vk == fabgl::VK_JOY2LEFT) {
                    if (ft.begin_row[curDirLevel] > virtual_rows) {
                        ft.focus[curDirLevel] = 2;
                        ft.begin_row[curDirLevel] -= virtual_rows - 2;
                    } else {
                        if (ft.begin_row[curDirLevel] == 2 && ft.focus[curDirLevel] == 2) {
                            if (fdir != "/") {
                                fclose(dirfile);
                                dirfile = NULL;
                                fdir.pop_back();
                                fdir = fdir.substr(0,fdir.find_last_of("/") + 1);

                                ft.dirLevel--;
                                if (ft.dirLevel < MAX_DIR_LEVELS - 1) curDirLevel--;

                                fitPosition(ft, curDirLevel);

                                click();

                                break;

                            } else {
                                if (menu_level > 0) {
                                    // Exit if we press left and we're on top of list
                                    restoreBackbufferData();
                                    fclose(dirfile);
                                    dirfile = NULL;
                                    click();
                                    return "";
                                }
                            }
                        } else {
                            ft.focus[curDirLevel] = 2;
                            ft.begin_row[curDirLevel] = 2;
                        }
                    }
                    fd_Redraw(title, fdir, ftype);
                    click();
                } else if (Menukey.vk == fabgl::VK_PAGEDOWN || Menukey.vk == fabgl::VK_RIGHT || Menukey.vk == fabgl::VK_JOY1RIGHT || Menukey.vk == fabgl::VK_JOY2RIGHT) {
                    if (real_rows - ft.begin_row[curDirLevel]  - virtual_rows > virtual_rows) {
                        ft.focus[curDirLevel] = 2;
                        ft.begin_row[curDirLevel] += virtual_rows - 2;
                    } else {
                        ft.focus[curDirLevel] = virtual_rows - 1;
                        ft.begin_row[curDirLevel] = real_rows - virtual_rows + 2;
                    }
                    fd_Redraw(title, fdir, ftype);
                    click();
                } else if (Menukey.vk == fabgl::VK_HOME) {
                    last_focus = ft.focus[curDirLevel];
                    last_begin_row = ft.begin_row[curDirLevel];
                    ft.focus[curDirLevel] = 2;
                    ft.begin_row[curDirLevel] = 2;
                    fd_Redraw(title, fdir, ftype);
                    click();
                } else if (Menukey.vk == fabgl::VK_END) {
                    last_focus = ft.focus[curDirLevel];
                    last_begin_row = ft.begin_row[curDirLevel];
                    ft.focus[curDirLevel] = virtual_rows - 1;
                    ft.begin_row[curDirLevel] = real_rows - virtual_rows + 2;
                    fd_Redraw(title, fdir, ftype);
                    click();
                } else if (Menukey.vk == fabgl::VK_BACKSPACE) {
                    if (ft.fdMode) {
                        if (ft.fileSearch.length()) {
                            ft.fileSearch.pop_back();
                            fdSearchRefresh = true;
                            click();
                        }
                    } else {
                        if (fdir != "/") {

                            fclose(dirfile);
                            dirfile = NULL;

                            fdir.pop_back();
                            fdir = fdir.substr(0,fdir.find_last_of("/") + 1);

                            ft.dirLevel--;
                            if (ft.dirLevel < MAX_DIR_LEVELS - 1) curDirLevel--;

                            fitPosition(ft, curDirLevel);

                            click();

                            break;

                        }
                    }
                } else if (Menukey.vk == fabgl::VK_RETURN || Menukey.vk == fabgl::VK_JOY1B || Menukey.vk == fabgl::VK_JOY2B || Menukey.vk == fabgl::VK_JOY1C || Menukey.vk == fabgl::VK_JOY2C) {

                    fclose(dirfile);
                    dirfile = NULL;

                    filedir = rowGet(menu,ft.focus[curDirLevel]);
                    if (filedir[0] == ASCII_SPC) {
                        if (filedir[1] == ASCII_SPC) {
                            fdir.pop_back();
                            fdir = fdir.substr(0,fdir.find_last_of("/") + 1);
                            ft.dirLevel--;
                            if (ft.dirLevel < (MAX_DIR_LEVELS - 1)) curDirLevel--;

                            fitPosition(ft, curDirLevel);

                        } else {
                            filedir.erase(0,1);
                            trim(filedir);
                            fdir = fdir + filedir + "/";
                            ft.dirLevel++;
                            if (ft.dirLevel < MAX_DIR_LEVELS) curDirLevel++;
                            ft.begin_row[curDirLevel] = ft.focus[curDirLevel] = 2;
                        }
                        break;
                    } else {

                        rtrim(filedir);

                        if (!zipMode && cfg_zipList && getLCaseExt(filedir) == "zip") {

                            // Enter the zip: treated exactly like descending into a subdirectory,
                            // its contents get listed (flat) the next time round the outer loop.
                            click();
                            fdir = fdir + filedir + "/";
                            ft.dirLevel++;
                            if (ft.dirLevel < MAX_DIR_LEVELS) curDirLevel++;
                            ft.begin_row[curDirLevel] = ft.focus[curDirLevel] = 2;
                            break;

                        }

                        restoreBackbufferData();

                        click();

                        if (zipMode) {

                            // A file listed from inside a .zip was picked: extract it to its
                            // own numbered subfolder of the tmp dir first, then let it be
                            // loaded exactly like any other file.
                            string extractedName, extractDir;
                            if (!extractZipEntryToTmp(zipRealPath, filedir, extractedName, extractDir)) {
                                osdCenteredMsg(FD_ZIPERROR[lang], LEVEL_WARN);
                                break;
                            }

                            // Path is about to be redirected to the tmp dir for this return.
                            // Remember the .zip path itself, so that next time this file type's
                            // dialog is opened it resumes right back inside the zip.
                            // dirLevel/curDirLevel are left untouched (we never really left
                            // the zip), so begin_row/focus still point at the entry just loaded.
                            ft.zipResumePath = fdir;

                            fdir = extractDir + "/";
                            filedir = extractedName;

                        }

                        if ((Menukey.SHIFT && Menukey.vk == fabgl::VK_RETURN) || Menukey.vk == fabgl::VK_JOY1C || Menukey.vk == fabgl::VK_JOY2C)
                            return "S" + filedir;
                        else
                            return "R" + filedir;

                    }

                } else if (Menukey.vk == fabgl::VK_ESCAPE || Menukey.vk == fabgl::VK_JOY1A || Menukey.vk == fabgl::VK_JOY2A ||
                           ((actions & FILEDIALOG_TYPES) && (Menukey.vk == fabgl::VK_T || (Key != fabgl::VK_NONE && Menukey.vk == Key)))) {

                    restoreBackbufferData();

                    fclose(dirfile);
                    dirfile = NULL;
                    click();
                    if ((actions & FILEDIALOG_TYPES) && (Menukey.vk == Key || Menukey.vk == fabgl::VK_T)) return "nfb"; else return "";

                }

            } else {

                // Counts the time the focus rests; true once, when it reaches the end
                const bool rested = timeStartScroll < timeStartScrollMax && ++timeStartScroll == timeStartScrollMax;

                if (cardOn) {

                    // Fixed card: blanked as soon as the focus moves, filled
                    // once it rests a moment, so scrolling doesn't read the card
                    const int cur = ft.begin_row[curDirLevel] + ft.focus[curDirLevel];
                    if (cur != cardFor) {
                        if (!cardBlank) {
                            vga->fillRect(cardX + 1, cardY + 1, cardW - 2, cardH - 2, colors.fd_card_bg);
                            cardBlank = true;
                        }
                        cardName.clear();
                        if (timeStartScroll >= 20) {
                            const uint8_t row_margin = real_rows > virtual_rows ? 3 : 2;
                            string row = rowGet(menu, ft.focus[curDirLevel]);
                            string shown = row;
                            trim(shown);
                            const bool nameShown = textWidth(shown) <= (cols - row_margin) * osd_font_w;
                            const ui_icon_t* icon = cardIcon(row, ftype, zipMode);
                            vector<string> lines;

                            PropScope prop; // The card is always in the variable width font

                            if (cardSide) {

                                // Panel: the icon at double size on top, the lines below
                                int ty = cardY + 8;
                                if (icon) {
                                    drawIcon(icon, cardX + (cardW - icon->w * style.fd_side_icon_sx) / 2, ty, style.fd_side_icon_sx, style.fd_side_icon_sy);
                                    ty += icon->h * style.fd_side_icon_sy + 8;
                                }
                                const int textx = cardX + 1 + osd_font_w;
                                const int textmax = cardX + cardW - 1 - osd_font_w;
                                const int bottom = cardY + cardH - 2;
                                // The panel has room: the name always goes, whole, under its
                                // label, in as many lines as it takes, and doesn't scroll
                                cardLines(row, rowMeta(ft.focus[curDirLevel]), ftype, fdir, zipMode, zipRealPath, textmax - textx, true, lang, lines, cardName, true, icon != nullptr);
                                if (!lines.empty() || icon) { // ".." has nothing to show
                                    string label = FD_INFO_NAME[lang];
                                    trim(label);
                                    ty = drawCardLineWrapped(textx, ty, UI_CARD_LABEL + label, textmax, bottom);
                                    const int indent = textWidth(" ");
                                    vector<string> nl;
                                    wrapText(shown, textmax - textx - indent, textmax - textx - indent, nl);
                                    for (const string& l : nl) {
                                        if (ty + osd_font_h > bottom) break;
                                        drawCardLine(textx, ty, " " + l, textmax);
                                        ty += rowPitch();
                                    }
                                }
                                for (const string& l : lines)
                                    ty = drawPanelLine(textx, ty, l, textmax, bottom);

                            } else {

                                // Under the dialog: the icon on the left, the lines
                                // centred in the height that is left
                                int textx = cardX + 1 + osd_font_w;
                                if (icon) {
                                    drawIcon(icon, cardX + 6, cardY + (cardH - icon->h) / 2);
                                    textx = cardX + 6 + icon->w + 8;
                                }
                                const int textmax = cardX + cardW - 1 - osd_font_w;
                                cardLines(row, rowMeta(ft.focus[curDirLevel]), ftype, fdir, zipMode, zipRealPath, textmax - textx, nameShown, lang, lines, cardName, false, icon != nullptr);
                                const size_t nn = cardName.size() < 2 ? cardName.size() : 2;
                                const size_t nr = (nn + lines.size() > style.fd_card_lines) ? style.fd_card_lines - nn : lines.size();
                                int ty = cardY + (cardH - (int) (nn + nr) * rowPitch() + style.row_gap) / 2;
                                nameX = textx; nameY = ty; nameMax = textmax;
                                for (size_t i = 0; i < nn; i++, ty += rowPitch())
                                    drawCardLine(textx, ty, cardName[i], textmax, colors.fd_card_name_fg);
                                for (size_t i = 0; i < nr; i++, ty += rowPitch())
                                    drawCardLine(textx, ty, lines[i], textmax);

                            }

                            cardFor = cur;
                            cardBlank = lines.empty() && cardName.empty() && !icon;
                            cardNameOff = 0;
                            cardNameTick = 0;
                        }

                    } else if (cardName.size() > 2 && ++cardNameTick >= 240) {

                        // A name longer than its two lines scrolls up through them
                        cardNameTick = 0;
                        cardNameOff = (cardNameOff + 1) % (cardName.size() - 1);
                        PropScope prop;
                        vga->fillRect(nameX, nameY, nameMax - nameX, rowPitch() + osd_font_h, colors.fd_card_bg);
                        for (int i = 0; i < 2; i++)
                            drawCardLine(nameX, nameY + i * rowPitch(), cardName[cardNameOff + i], nameMax, colors.fd_card_name_fg);

                    }

                } else if (rested && infoCard) {

                    // Floating card, over the list, next to the focused row
                    const uint8_t row_margin = real_rows > virtual_rows ? 3 : 2;
                    string row = rowGet(menu, ft.focus[curDirLevel]);
                    string shown = row;
                    trim(shown);
                    const bool nameShown = textWidth(shown) <= (cols - row_margin) * osd_font_w;
                    const int tx = x + 1 + osd_font_w; // Column 1
                    const int avail = hwide * osd_font_w;

                    PropScope prop; // The card is always in the variable width font

                    vector<string> lines, nameLines;
                    cardLines(row, rowMeta(ft.focus[curDirLevel]), ftype, fdir, zipMode, zipRealPath, avail, nameShown, lang, lines, nameLines, false, false);
                    lines.insert(lines.begin(), nameLines.begin(), nameLines.end()); // Name first

                    if (!lines.empty()) {
                        // The lines and a margin, inside the list rows (2 to mf_rows - 1):
                        // under the focused row if it fits, else over it, else on the
                        // side with more room, with the last lines left out
                        const int frow = ft.focus[curDirLevel];
                        const int roomBelow = (mf_rows - 2) - frow;  // Box from row frow + 1
                        const int roomAbove = frow - 3;              // Box ending on row frow - 1
                        int hlines = lines.size() + 1;
                        bool below = hlines <= roomBelow || (hlines > roomAbove && roomBelow >= roomAbove);
                        const int room = below ? roomBelow : roomAbove;
                        if (hlines > room) hlines = room;
                        if (hlines >= 2) {
                            lines.resize(hlines - 1);
                            hfocus = below ? frow + 1 : frow - 1 - hlines; // The card is up: the next move redraws the list
                        } else {
                            lines.clear();
                        }
                    }

                    if (!lines.empty()) {
                        const int hlines = lines.size() + 1;
                        int infox = x + 4;
                        int infoy = menuRowY(hfocus) + 3;
                        int infoh = hlines * rowPitch();
                        int infow = (hwide + 1) * osd_font_w;
                        vga->rect(infox, infoy, infow, infoh, colors.dialog_border);
                        vga->fillRect(infox + 1, infoy + 1, infow - 2, infoh - 2, colors.fd_card_bg);
                        for (size_t i = 0; i < lines.size(); i++)
                            drawCardLine(tx, menuRowY(hfocus + 1 + i), lines[i], tx + avail);
                    }

                }
            }

            // Scroll focused line if signaled
            if (hfocus == 0 && !cardOn && timeStartScroll == timeStartScrollMax) {
                timeScroll++;
                if (timeScroll == 50) {
                    fdScrollPos++;
                    fd_PrintRow(ft.focus[curDirLevel], IS_FOCUSED);
                    timeScroll = 0;
                }
            }

            if (ft.fdMode) {

                if ((++fdCursorFlash & 0xf) == 0) {
                    rowGap(mf_rows);
                    menuAt(mf_rows, 1);
                    printHotKeys(FD_FINDPROMPT[lang]);

                    int ss_siz = ft.fileSearch.size();
                    int max_siz = cols - 20;
                    if (max_siz > MAXSEARCHLEN) max_siz = MAXSEARCHLEN;
                    if (ss_siz < max_siz)
                        vga->print(ft.fileSearch.c_str());
                    else
                        vga->print(ft.fileSearch.substr(ss_siz - max_siz).c_str());

                    if (fdCursorFlash > 63) {
                        vga->setTextColor(colors.fd_status_bg, colors.fd_status_fg);
                        if (fdCursorFlash == 128) fdCursorFlash = 0;
                    }
                    vga->print("L");
                    vga->setTextColor(colors.fd_status_fg, colors.fd_status_bg);

                    if (ss_siz < max_siz) vga->print(std::string(max_siz - ss_siz, ' ').c_str());

                }

                if (fdSearchRefresh) {

                    // Recalc items number
                    long prevpos = ftell(dirfile);
                    unsigned int foundcount = searchCount(ft.fileSearch, fdSearchElements);

                    if (foundcount) {
                        real_rows = foundcount + 2; // Add 2 for title and status bar
                        virtual_rows = (real_rows > mf_rows ? mf_rows : real_rows);
                        last_begin_row = last_focus = 0;
                        ft.focus[curDirLevel] = 2;
                        ft.begin_row[curDirLevel] = 2;
                        fd_Redraw(title, fdir, ftype);
                        cardFor = -1;
                    } else {
                        fseek(dirfile,prevpos,SEEK_SET);
                    }

                    fdSearchRefresh = false;
                }

            }

            vTaskDelay(5 / portTICK_PERIOD_MS);

        }

    }

}

// Redraw inside rows
void UI_REM::fd_Redraw(string title, string fdir, uint8_t ftype) {

    ui_ftype_t& ft = fileTypes[ftype];

    if ((ft.focus[curDirLevel] != last_focus) || (ft.begin_row[curDirLevel] != last_begin_row)) {

        // Read bunch of rows
        menu = title + "\n" + ( fdir.length() == 1 ? fdir : fdir.substr(0,fdir.length()-1)) + "\n";
        fdMetas.clear();
        char buf[FD_RECLEN + 1];
        if (ft.fdMode == 0 || ft.fileSearch == "") {
            fseek(dirfile, (ft.begin_row[curDirLevel] - 2) * FD_RECLEN, SEEK_SET);
            for (int i = 2; i < virtual_rows; i++) {
                fgets(buf, sizeof(buf), dirfile);
                if (feof(dirfile)) break;
                appendRow(menu, buf);
            }
        } else {
            rewind(dirfile);
            int i = 2;
            int count = 2;
            string search = ft.fileSearch;
            std::transform(search.begin(), search.end(), search.begin(), ::toupper);
            char upperbuf[FD_RECLEN + 1];
            while (1) {
                fgets(buf, sizeof(buf), dirfile);
                if (feof(dirfile)) break;
                if (buf[0] == ASCII_SPC) {
                    if (i >= ft.begin_row[curDirLevel]) {
                        appendRow(menu, buf);
                        if (++count == virtual_rows) break;
                    }
                    i++;
                } else {
                    int n = 0;
                    const int nlen = fdIndexMeta ? FD_NAME_LEN : FD_RECLEN; // The name, not the metadata
                    for (; buf[n] && n < nlen; n++) upperbuf[n] = toupper(buf[n]);
                    upperbuf[n] = '\0';
                    if (strstr(upperbuf, search.c_str()) != NULL) {
                        if (i >= ft.begin_row[curDirLevel]) {
                            appendRow(menu, buf);
                            if (++count == virtual_rows) break;
                        }
                        i++;
                    }
                }
            }
        }

        fd_PrintRow(1, IS_INFO); // Path

        uint8_t row = 2;
        for (; row < virtual_rows; row++) {
            if (row == ft.focus[curDirLevel]) {
                fd_PrintRow(row, IS_FOCUSED);
            } else {
                fd_PrintRow(row, IS_NORMAL);
            }
        }

        if (real_rows > virtual_rows) {
            menuScrollBar(ft.begin_row[curDirLevel]);
        } else {
            for (; row < mf_rows; row++) blankRow(row);
        }

        last_focus = ft.focus[curDirLevel];
        last_begin_row = ft.begin_row[curDirLevel];
    }

}

// Print a virtual row
void UI_REM::fd_PrintRow(uint8_t virtual_row_num, uint8_t line_type) {

    uint8_t margin;

    string line = rowGet(menu, virtual_row_num);

    bool isDir = (line[0] == ASCII_SPC);

    trim(line);

    switch (line_type) {
    case IS_TITLE:
        vga->setTextColor(colors.menu_title_fg, colors.menu_title_bg);
        margin = 2;
        break;
    case IS_INFO:
        vga->setTextColor(colors.fd_path_fg, colors.fd_path_bg);
        margin = (real_rows > virtual_rows ? 3 : 2);
        break;
    case IS_FOCUSED:
        vga->setTextColor(colors.menu_item_focused_fg, colors.menu_item_focused_bg);
        margin = (real_rows > virtual_rows ? 3 : 2);
        break;
    default:
        vga->setTextColor(colors.menu_item_fg, colors.menu_item_bg);
        margin = (real_rows > virtual_rows ? 3 : 2);
    }

    rowGap(virtual_row_num);

    if (prop_font) {

        // Same area as the fixed layout: a space, cols - margin columns, a space
        const bool scroll = real_rows > virtual_rows;
        const int row_y = menuRowY(virtual_row_num);
        const int left = x + 1;
        const int text_l = left + osd_font_w;
        const int text_r = left + (cols - margin + 1) * osd_font_w;
        vga->fillRect(left, row_y, (cols - (scroll ? 1 : 0)) * osd_font_w, osd_font_h, vga->backColor);

        int name_r = text_r;
        if (isDir) {
            const string tag = "<DIR>";
            const int tag_x = text_r - textWidth(tag);
            drawText(tag_x, row_y, tag, false, text_r);
            name_r = tag_x - osd_font_w;
        }

        const int avail = name_r - text_l;

        if (line_type == IS_INFO) {
            // A path too long shows its end
            if (textWidth(line) > avail) {
                size_t k = 0;
                while (k < line.length() && textWidth(".." + line.substr(k)) > avail) k++;
                line = ".." + line.substr(k);
            }
        } else if (line_type == IS_FOCUSED && textWidth(line) > avail) {
            // Long names scroll while focused, then start over
            if (fdScrollPos > 0 && (size_t) fdScrollPos < line.length()) line = line.substr(fdScrollPos);
            if (textWidth(line) <= avail) {
                fdScrollPos = -1;
                timeStartScroll = 0;
            }
        }

        drawText(text_l, row_y, line, false, name_r);
        return;

    }

    menuAt(virtual_row_num, 0);

    vga->print(" ");

    if (isDir) {

        // Directory
        if (line.length() <= cols - margin - 6)
            line = line + std::string(cols - margin - line.length(), ' ');
        else
            if (line_type == IS_FOCUSED) {
                line = line.substr(fdScrollPos);
                if (line.length() <= cols - margin - 6) {
                    fdScrollPos = -1;
                    timeStartScroll = 0;
                }
            }

        line = line.substr(0,cols - margin - 6) + " <DIR>";

    } else {

        if (line.length() <= cols - margin) {
            line = line + std::string(cols - margin - line.length(), ' ');
            line = line.substr(0, cols - margin);
        } else {
            if (line_type == IS_INFO) {
                line = ".." + line.substr(line.length() - (cols - margin) + 2);
            } else {
                if (line_type == IS_FOCUSED) {
                    line = line.substr(fdScrollPos);
                    if (line.length() <= cols - margin) {
                        fdScrollPos = -1;
                        timeStartScroll = 0;
                    }
                }
                line = line.substr(0, cols - margin);
            }
        }

    }

    vga->print(line.c_str());

    vga->print(" ");

}
