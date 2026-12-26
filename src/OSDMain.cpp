/*

CPCESP, a Sinclair ZX Spectrum emulator for Espressif ESP32 SoC

Copyright (c) 2023, 2024 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]
https://github.com/EremusOne/ZX-ESPectrum-IDF

Based on ZX-ESPectrum-Wiimote
Copyright (c) 2020, 2022 David Crespo [dcrespo3d]
https://github.com/dcrespo3d/ZX-ESPectrum-Wiimote

Based on previous work by Ramón Martinez and Jorge Fuertes
https://github.com/rampa069/ZX-CPCESP

Original project by Pete Todd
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

To Contact the dev team you can write to zxespectrum@gmail.com or
visit https://zxespectrum.speccy.org/contacto

*/

#include "OSDMain.h"
#include "FileUtils.h"
#include "cpuESP.h"
#include "Video.h"
#include "CPCESP.h"
#include "AudioIn.h"
#include "messages.h"
#include "Config.h"
#include "Snapshot.h"
#include "MemESP.h"
#include "Tape.h"
#include "Cartridge.h"
#include "ZXKeyb.h"
#include "CPCMouse.h"
#include "input_rem.h"
#include "pwm_audio.h"
#include "Z80_JLS/z80.h"
#include "roms.h"

#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_spi_flash.h"
#include "esp_efuse.h"
#include "soc/efuse_reg.h"

#include "fabgl.h"

#include "soc/rtc_wdt.h"
#include "esp_int_wdt.h"
#include "esp_task_wdt.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string>

#include "upd765/upd765Controller.h"
#include "upd765/dsk_loader.h"
#include "DiskFormats.h"
#include "ay_player.h"
#include "credits_data.h"
#include "welcome_data.h"
#include "egg_data.h"

#include <new>

using namespace std;

extern Font Font8x8;

char OSD::stats_lin1[25]; // "CPU: 00000 / IDL: 00000 ";
char OSD::stats_lin2[25]; // "FPS:000.00 / FND:000.00 ";

IRAM_ATTR void OSD::click() {

    return;

}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// UI_REM hooks: what the shared interface needs from the CPC
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Keyboard and joysticks as menus and dialogs read them: the PS/2 keys through
// INPUT_REM's exceptions (COPY on the Amstrad Mini is ENTER), the ZX keyboard
// injected by ZXKbdRead.
static bool UI_readKbd(fabgl::VirtualKeyItem *Nextkey) {
    if (__builtin_expect(CPCESP::boardWatch, 0)) CPCESP::boardWatchPoll();
    if (ZXKeyb::Exists) ZXKeyb::ZXKbdRead();
    CPCESP::readKbdJoy();
    if (!CPCESP::PS2Controller.keyboard()->virtualKeyAvailable()) return false;
    if (!CPCESP::readKbd(Nextkey)) return false;
    // The ZX keyboard's keys are injected, with no scancode (the board question
    // keeps the PS/2 port on or not by it)
    if (Nextkey->down) CPCESP::uiKeyPS2 = !(ZXKeyb::Exists && Nextkey->scancode[0] == 0);
    Nextkey->vk = INPUT_REM::uiKey(*Nextkey);
    return true;
}

static fabgl::Keyboard* UI_keyboard() { return CPCESP::PS2Controller.keyboard(); }

// Typing: the PS/2 keyboard as the CPC's (INPUT_REM)
static int UI_keyChar(const fabgl::VirtualKeyItem& item) {
    return INPUT_REM::uiChar(item, CPCESP::PS2Controller.keyboard());
}

static void UI_pollTextInput() {
    if (ZXKeyb::Exists) ZXKeyb::ZXKbdRead(ZXKDBREAD_MODEINPUT); // Text: as the CPC's keyboard, 0 is 0
    CPCESP::readKbdJoy();
}

// Menus start where the visible picture does in each video mode
static void UI_menuOrigin(uint16_t &x, uint16_t &y) {
    x = 0; y = 0;
    switch (OSD::scrW) {
        case 384: x = VIDEO::crtSafeX(); y = VIDEO::crtSafeY(); break;
        case 400: x = 8; y = 6; break;
        case 720: x = 8; y = 0; break;
        case 768: x = VIDEO::crtSafeX(); y = VIDEO::crtSafeY(); break;
    }
}

#define CPC_MENU_BG 0b00100000

// CPC style title: a bar in the title colour with the text cast over a black
// shadow, and on the main menu the CPCESP logo and the Amstrad diagonal bar.
static bool UI_drawTitle(const string& line, uint16_t x, uint16_t y, uint16_t w) {

    const ui_element_colors_t& c = OSD::colors;

    VIDEO::vga.fillRect(x, y, w, OSD_FONT_H + 2, c.menu_title_bg); // Title background
    VIDEO::vga.line(x + 1, y + OSD_FONT_H + 2, x + w - 2, y + OSD_FONT_H + 2, CPC_MENU_BG); // Gap between title and first row

    // The text, one pixel down and right in black, then over it in colour.
    // drawText() follows the fixed or variable width setting.
    const int fw = OSD_FONT_W;
    VIDEO::vga.setTextColor(CPC_BLACK, c.menu_title_bg);

    if (line.substr(0,3) == "CPC") {

        OSD::drawText(x + fw + 1, y + 2, "CPCESP " + Config::arch); // Shadow

        VIDEO::vga.setTextColor(c.menu_title_fg, c.menu_title_bg);
        int tx = OSD::drawText(x + fw, y + 1, "CPC", true);
        VIDEO::vga.setTextColor(CPC_BRIGHTRED, c.menu_title_bg);
        tx = OSD::drawText(tx, y + 1, "E", true);
        VIDEO::vga.setTextColor(CPC_BRIGHTGREEN, c.menu_title_bg);
        tx = OSD::drawText(tx, y + 1, "S", true);
        VIDEO::vga.setTextColor(CPC_BRIGHTBLUE, c.menu_title_bg);
        tx = OSD::drawText(tx, y + 1, "P", true);
        tx += OSD::textWidth(" ");
        VIDEO::vga.setTextColor(c.menu_title_fg, c.menu_title_bg);
        OSD::drawText(tx, y + 1, Config::arch, true);

        // Diagonal magenta Amstrad bar
        static const uint8_t amstrad_bar[10][14] = {
            {0,0,0,0,1,1,1,1,1,1,1,1,1,1},
            {0,0,0,0,1,1,1,1,1,1,1,1,1,1},
            {0,0,0,1,1,1,1,1,1,1,1,1,1,0},
            {0,0,0,1,1,1,1,1,1,1,1,1,1,0},
            {0,0,1,1,1,1,1,1,1,1,1,1,0,0},
            {0,0,1,1,1,1,1,1,1,1,1,1,0,0},
            {0,1,1,1,1,1,1,1,1,1,1,0,0,0},
            {0,1,1,1,1,1,1,1,1,1,1,0,0,0},
            {1,1,1,1,1,1,1,1,1,1,0,0,0,0},
            {1,1,1,1,1,1,1,1,1,1,0,0,0,0},
        };

        int rb_paint_x = x + w - 20;
        for (uint8_t j = 0; j < 10; j++)
            for (uint8_t i = 0; i < 14; i++)
                if (amstrad_bar[j][i]) VIDEO::vga.dotFast(rb_paint_x + i, y + j, 0b00010010);

    } else {

        // Inside the bar, a character in at each side. UI_CARD_LABEL marks a
        // part in the colour of the OSD bar's labels.
        const int right = x + w - fw;
        string bare;
        for (char ch : line) if (ch != UI_CARD_LABEL[0]) bare += ch;
        OSD::drawText(x + fw + 1, y + 2, bare, true, right + 1); // Shadow

        int tx = x + fw;
        bool label = false;
        size_t start = 0;
        while (true) {
            const size_t p = line.find(UI_CARD_LABEL[0], start);
            VIDEO::vga.setTextColor(label ? c.fd_status_key_fg : c.menu_title_fg, c.menu_title_bg);
            tx = OSD::drawText(tx, y + 1, line.substr(start, p == string::npos ? string::npos : p - start), true, right);
            if (p == string::npos) break;
            label = !label;
            start = p + 1;
        }

    }

    return true;

}

// File info card: what the CPC can tell about a snapshot or a disk image,
// read from their headers (and a disk's directory, for the free space),
// never the whole file
static void snaInfo(FILE *f, vector<string>& lines) {

    uint8_t hdr[0x70];
    if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr) || memcmp(hdr, "MV - SNA", 8)) return;

    static const char *models[7] = { "CPC 464", "CPC 664", "CPC 6128", "CPC", "6128 Plus", "464 Plus", "GX4000" };
    const uint8_t version = hdr[0x10];
    const unsigned int memKB = hdr[0x6B] | (hdr[0x6C] << 8);

    string s = string(UI_CARD_LABEL) + CARD_SNA[LANG] + UI_CARD_LABEL;
    if (version >= 2 && hdr[0x6D] < 7) s += string(models[hdr[0x6D]]) + ", ";
    s += to_string(memKB) + "K, " + CARD_MODE[LANG] + to_string(hdr[0x52] & 0x03) + " (v" + to_string(version) + ")";
    lines.push_back(s);

}

static void dskInfo(FILE *f, vector<string>& lines) {

    uint8_t hdr[0x100];
    if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr)) return;

    const bool extended = !memcmp(hdr, "EXTENDED", 8);
    if (!extended && memcmp(hdr, "MV - CPC", 8)) return;

    const uint8_t tracks = hdr[0x30];
    const uint8_t sides = hdr[0x31] ? hdr[0x31] : 1;

    // Offset of a track's info block
    auto trackOffset = [&](int t) -> long {
        long off = 0x100;
        if (extended) {
            for (int i = 0; i < t * sides; i++) off += hdr[0x34 + i] << 8;
        } else {
            off += (long) t * sides * (hdr[0x32] | (hdr[0x33] << 8));
        }
        return off;
    };

    // Track 0: its first sector ID tells the format
    uint8_t ti[0x100];
    if (fseek(f, trackOffset(0), SEEK_SET) || fread(ti, 1, sizeof(ti), f) != sizeof(ti) || memcmp(ti, "Track-Info", 10)) return;

    const uint8_t firstR = ti[0x18 + 2];
    const char *format = nullptr;
    int dirTrack = 0, dirR = 0, reservedTracks = 0;
    if ((firstR & 0xF0) == 0xC0)      { format = "DATA";   dirTrack = 0; dirR = 0xC1; reservedTracks = 0; }
    else if ((firstR & 0xF0) == 0x40) { format = "SYSTEM"; dirTrack = 2; dirR = 0x41; reservedTracks = 2; }
    else if ((firstR & 0xF0) == 0x00) { format = "IBM"; }

    string s = string(UI_CARD_LABEL) + CARD_DISK[LANG] + UI_CARD_LABEL;
    if (format) s += string(format) + ", ";
    s += to_string(tracks) + CARD_TRACKS[LANG] + ", " + to_string(sides) + CARD_SIDES[LANG][sides > 1];
    if (extended) s += " (EXT)";

    // AMSDOS directory, for the free space: 64 entries of 32 bytes in the four
    // sectors that follow the reserved tracks, 1K blocks. Only the standard one
    // sided formats.
    bool dirOk = false;
    unsigned int usedBlocks = 0;
    if (dirR && sides == 1) {
        uint8_t dti[0x100];
        const long toff = trackOffset(dirTrack);
        if (!fseek(f, toff, SEEK_SET) && fread(dti, 1, sizeof(dti), f) == sizeof(dti) && !memcmp(dti, "Track-Info", 10)) {
            const uint8_t nsec = dti[0x15];
            // 2K: in PSRAM, not on the main task's stack under the OSD call chain
            uint8_t *dir = (uint8_t *) heap_caps_malloc(2048, MALLOC_CAP_SPIRAM);
            int got = 0;
            if (dir)
            for (int want = 0; want < 4; want++) {
                long soff = toff + 0x100;
                for (int i = 0; i < nsec && i < 29; i++) {
                    const uint8_t *si = &dti[0x18 + i * 8];
                    const int len = extended ? (si[6] | (si[7] << 8)) : (128 << dti[0x14]);
                    if (si[2] == dirR + want) {
                        if (len >= 512 && !fseek(f, soff, SEEK_SET) && fread(&dir[want * 512], 1, 512, f) == 512) got++;
                        break;
                    }
                    soff += len;
                }
            }
            if (dir && got == 4) {
                dirOk = true;
                bool used[256] = { false };
                for (int e = 0; e < 64; e++) {
                    const uint8_t *de = &dir[e * 32];
                    if (de[0] > 15) continue; // Free entry
                    for (int b = 16; b < 32; b++) if (de[b] && !used[de[b]]) { used[de[b]] = true; usedBlocks++; }
                }
            }
            free(dir);
        }
    }

    if (dirOk) {
        // 1K blocks after the reserved tracks, two of them for the directory
        const int totalBlocks = ((tracks - reservedTracks) * ti[0x15] * (128 << ti[0x14])) / 1024;
        const int freeKB = totalBlocks - 2 - (int) usedBlocks;
        if (freeKB >= 0) s += ", " + string(CARD_FREE[LANG]) + to_string(freeKB) + "K";
    }
    lines.push_back(s);

}

// Card icons: a 3" disk, a tape, a chip for snapshots (cpc_icons.cpp)
extern const ui_icon_t cpc_icon_disk;
extern const ui_icon_t cpc_icon_tape;
extern const ui_icon_t cpc_icon_chip;

static const ui_icon_t* UI_fileIcon(uint8_t ftype, const string& name) {
    const string ext = OSD::getLCaseExt(name);
    if (ext == "dsk") return &cpc_icon_disk;
    if (ext == "cdt" || ext == "csw") return &cpc_icon_tape;
    if (ext == "sna") return &cpc_icon_chip;
    return nullptr;
}

static void UI_fileInfo(uint8_t ftype, const string& path, vector<string>& lines) {

    const string ext = OSD::getLCaseExt(path);

    if (ext == "sna" || ext == "dsk") {
        FILE *f = fopen(path.c_str(), "rb");
        if (f) {
            if (ext == "sna") snaInfo(f, lines); else dskInfo(f, lines);
            fclose(f);
        }
        // The write protect tab: the file's read only attribute
        if (ext == "dsk" && FileUtils::readOnly(path) == 1)
            lines.push_back(string(UI_CARD_LABEL) + CARD_PROTECTED[LANG] + UI_CARD_LABEL);
    }

    // In use
    for (int d = 0; d < 2; d++)
        if (CPCESP::upd765FDC.Drive[d].DiskLoaded && CPCESP::upd765FDC.Drive[d].currentFilePath == path)
            lines.push_back(string(UI_CARD_LABEL) + CARD_INUSE[LANG] + UI_CARD_LABEL + CARD_DRIVE[LANG] + (d ? "B" : "A"));
    if (path == Config::last_ram_file)
        lines.push_back(string(UI_CARD_LABEL) + CARD_INUSE[LANG] + UI_CARD_LABEL + CARD_LASTSNA[LANG]);
    if (Tape::tape != NULL && Tape::tapeFilePath + Tape::tapeFileName == path)
        lines.push_back(string(UI_CARD_LABEL) + CARD_INUSE[LANG] + UI_CARD_LABEL + CARD_TAPE[LANG]);

}

// File dialogs: where the visible picture starts, as menus, a step per menu level
static void UI_fileDialogOrigin(uint16_t &x, uint16_t &y) {
    uint16_t ox, oy;
    UI_menuOrigin(ox, oy);
    if (OSD::menu_level == 0) {
        x = 4 + ox;
        y = 4 + oy;
    } else {
        x = 8 + (60 * OSD::menu_level) + ox;
        y = 8 + (16 * OSD::menu_level) + oy;
    }
}

// A file about to be deleted: a disk image in a drive, or the tape in the
// deck, goes out first (a disk without saving what was written to it). A write
// protected disk loses its tab, or the card would not let it go
static void UI_fileDelete(uint8_t ftype, const string& path) {
    if (Tape::tape != NULL && Tape::tapeFilePath + Tape::tapeFileName == path) {
        Tape::EjectTape();
        return;
    }
    CPCESP::upd765FDC.EjectIfFile(path);
    if (OSD::getLCaseExt(path) == "dsk" && FileUtils::readOnly(path) == 1) FileUtils::setReadOnly(path, false);
}

// A file about to be renamed: a disk image in a drive goes out, saving what was written
// to it (Offline mode asks), as the drive holds it open and writes it again by its name
static void UI_fileRename(uint8_t ftype, const string& path) {
    for (int d = 0; d < 2; d++)
        if (CPCESP::upd765FDC.Drive[d].DiskLoaded && CPCESP::upd765FDC.Drive[d].currentFilePath == path &&
            OSD::checkDiskSave(d))
            CPCESP::upd765FDC.EjectDisk(d);
}

// SHIFT+N in the file browsers. The name of a new file, asked on the status
// bar, with ext added if missing; after the user says yes to overwriting an
// existing one. "" if cancelled.
static string newFileName(const string& fdir, const char *ext) {

    string name = "";

    while (1) {

        name = OSD::input(1, OSD::mf_rows, OSD_TAPE_NAME[LANG], name, OSD::cols - 19, 123, OSD::colors.fd_status_fg, OSD::colors.fd_status_bg, true);
        trim(name);
        if (name == "") return "";

        if (OSD::getLCaseExt(name) != ext) name += string(".") + ext;

        struct stat stat_buf;
        if (stat((FileUtils::MountPoint + fdir + name).c_str(), &stat_buf) == 0 &&
            OSD::msgDialog(OSD_TAPE_SAVE_EXIST[LANG], OSD_DLG_SURE[LANG], MSGDIALOG_YESNO) != DLG_YES) continue;

        return name;

    }

}

// The folder has a new file: what was cached about it is stale
static void newFileMade(const string& fdir) {
    for (uint8_t t = 0; t < NUM_FTYPES; t++) OSD::invalidateDirCache(t, FileUtils::MountPoint + fdir);
}

// A new, empty tape, to SAVE to. The browser inserts it.
static string newTape(const string& fdir) {
    const string name = newFileName(fdir, "cdt");
    if (name == "") return "";
    const string fname = FileUtils::MountPoint + fdir + name;
    if (Tape::tape != NULL && Tape::tapeFilePath + Tape::tapeFileName == fname) Tape::EjectTape(); // Overwritten
    if (!Tape::createEmpty(fname)) return "";
    newFileMade(fdir);
    return "N" + name;
}

// A snapshot of the machine as it is now
static string newSnapshot(const string& fdir) {
    const string name = newFileName(fdir, "sna");
    if (name == "") return "";
    if (!FileSNA::save(FileUtils::MountPoint + fdir + name)) {
        OSD::osdCenteredMsg(OSD_SNA_SAVE_ERR[LANG], LEVEL_ERROR);
        return "";
    }
    newFileMade(fdir);
    OSD::osdCenteredMsg(OSD_SNA_SAVED[LANG], LEVEL_OK);
    return "N" + name;
}

// F7's snapshots, to the F6 browser's folder. The name offered: the one the last snapshot
// of the session got (a reset starts a new session); in a new one, the snapshot loaded
// (a snapshot load resets too), or else the tape or disk in now that went in last, or with
// none in, "snap". It can be changed every time; a name taken, or "snap", gets a number
// as ESPectrum's (" #0001")
static string qsnapSnapshot;   // The snapshot loaded this session, no extension
static string qsnapName;       // The name the session's last snapshot got ("" none yet)
static uint32_t qsnapWhen[3];  // When the tape, the disk in A and the disk in B went in (0 never)
static uint32_t qsnapCount;

uint8_t OSD::activeDrive = 0;

// A file's name without its folder, its extension and a number of F7's
// A name without F7's number (" #0001")
static string qsnapNoNumber(string n) {
    const size_t l = n.length();
    if (l > 6 && n.compare(l - 6, 2, " #") == 0 && isdigit((unsigned char) n[l - 4]) &&
        isdigit((unsigned char) n[l - 3]) && isdigit((unsigned char) n[l - 2]) && isdigit((unsigned char) n[l - 1]))
        n.erase(l - 6);
    trim(n);
    return n;
}

static string qsnapBase(const string& path) {
    string n = path.substr(path.find_last_of('/') + 1);
    const size_t dot = n.find_last_of('.');
    if (dot != string::npos) n.erase(dot);
    return qsnapNoNumber(n);
}

static bool qsnapExists(const string& folder, const string& name) {
    struct stat stat_buf;
    return stat((folder + name + ".sna").c_str(), &stat_buf) == 0;
}

// The name a snapshot of base gets in folder (no extension): base itself if it is free and
// not "snap", or else with the first number free; "" if there is none
static string qsnapFree(const string& folder, const string& base) {
    if (base != "snap" && !qsnapExists(folder, base)) return base;
    char num[8];
    for (int i = 1; i <= 9999; i++) {
        snprintf(num, sizeof(num), " #%04d", i);
        if (!qsnapExists(folder, base + num)) return base + num;
    }
    return "";
}

void OSD::quickSnapLoaded(const string& path) {
    qsnapSnapshot = qsnapBase(path);
}

void OSD::quickSnapInserted(uint8_t slot) {
    if (slot < 3) qsnapWhen[slot] = ++qsnapCount;
}

// The tape or disk in now that went in last ("" none): one taken out no longer counts
static string qsnapMedia() {
    string path;
    uint32_t when = 0;
    if (Tape::tape != NULL && qsnapWhen[QSNAP_TAPE] > when) {
        when = qsnapWhen[QSNAP_TAPE];
        path = Tape::tapeFilePath + Tape::tapeFileName;
    }
    for (int d = 0; d < 2; d++) {
        const upd765Drive& drv = CPCESP::upd765FDC.Drive[d];
        if (drv.DiskLoaded && qsnapWhen[QSNAP_DISK_A + d] > when) {
            when = qsnapWhen[QSNAP_DISK_A + d];
            path = drv.currentFilePath;
        }
    }
    return path.empty() ? "" : qsnapBase(path);
}

void OSD::quickSnapReset() {
    qsnapSnapshot.clear();
    qsnapName.clear();
}

void OSD::quickSnapshot() {

    if (!FileUtils::storageReady()) return;

    // The F6 browser's folder; the root if it is gone (deleted, another card)
    DISK_FTYPE& ft = FileUtils::fileTypes[DISK_QSNFILE];
    struct stat stat_buf;
    // (stat without the trailing '/': FatFs does not find a folder named with it)
    if (ft.Path != "/" && stat((FileUtils::MountPoint + ft.Path.substr(0, ft.Path.length() - 1)).c_str(), &stat_buf) != 0) {
        ft.Path = "/";
        ft.dirLevel = 0;
        ft.begin_row[0] = ft.focus[0] = 2;
        Config::SNA_Path = ft.Path;
        Config::save("SNA_Path");
    }
    const string& fdir = ft.Path;
    const string folder = FileUtils::MountPoint + fdir;

    // The name offered as the file will be, with its number if it gets one; always open
    // to change (a snapshot per level, say). F7 again saves, as ENTER does; ESC does not
    string base = qsnapName;
    if (base.empty()) base = qsnapSnapshot;
    if (base.empty()) base = qsnapMedia();
    if (base.empty()) base = "snap";
    string name = qsnapFree(folder, base);
    if (name.empty()) { osdCenteredMsg(OSD_SNA_SAVE_ERR[LANG], LEVEL_ERROR); return; }
    if (!inputDialog(OSD_QSNAP_TITLE[LANG], name, 30, 120, true, fabgl::VK_F7)) return;
    if (getLCaseExt(name) == "sna") name.erase(name.length() - 4);
    trim(name);
    if (name.empty()) return;

    // What was typed, as it is if it is free; taken, or "snap", with the first number free
    const string typed = name;
    if (name == "snap" || qsnapExists(folder, name)) name = qsnapFree(folder, qsnapNoNumber(name));
    if (name.empty()) { osdCenteredMsg(OSD_SNA_SAVE_ERR[LANG], LEVEL_ERROR); return; }
    const string fname = name + ".sna";

    if (!FileSNA::save(folder + fname)) {
        osdCenteredMsg(OSD_SNA_SAVE_ERR[LANG], LEVEL_ERROR);
        return;
    }
    qsnapName = qsnapNoNumber(name);
    newFileMade(fdir);
    // The name was in the dialog; a number it got after it is told, alone (" (#0002)")
    osdCenteredMsg(string(OSD_SNA_SAVED[LANG]) + (name == typed ? "" : " (" + name.substr(name.length() - 5) + ")"), LEVEL_OK);

}

// A blank disk: its format chosen from a list (CPC_DISK_FORMAT, DiskFormats.h), and for the
// 3" ones of 40 tracks how many faces, then its name. The browser inserts it
static string newDisk(const string& fdir) {

    uint8_t disk_type =  OSD::msgDialog(OSD_NEWDISK_TITLE[LANG], OSD_NEWDISK_MSG[LANG], MSGDIALOG_CUSTOM, OSD_NEWDISK_FORMATS[LANG], 1);

    if (disk_type == 0) return "";
    if (disk_type - 1 <= CPC_DISK_PARADOS41) {
        switch (OSD::msgDialog(OSD_NEWDISK_TITLE[LANG], OSD_NEWDISK_SIDES_MSG[LANG], MSGDIALOG_CUSTOM, OSD_NEWDISK_SIDES[LANG], 1)) {
            case 1: break;
            case 2: disk_type += CPC_DISK_DATA_2 - CPC_DISK_DATA; break;
            default: return "";
        }
    }

    const string name = newFileName(fdir, "dsk");
    if (name == "") return "";
    const string fname = FileUtils::MountPoint + fdir + name;
    CPCESP::upd765FDC.EjectIfFile(fname); // Overwritten: the drive lets go of it
    if (FileUtils::readOnly(fname) == 1) FileUtils::setReadOnly(fname, false); // And of its tab
    if (!DSKLoader::createBlank(fname.c_str(), CPC_DISK_FORMAT[disk_type - 1])) {
        OSD::osdCenteredMsg(OSD_NEWDISK_ERR[LANG], LEVEL_ERROR);
        return "";
    }
    newFileMade(fdir);
    return "N" + name;
}

// SHIFT+N: a new file of the browser's type; in the browser of all files, of
// the type chosen first. What it returns, "N" + the name, the browser gets.
static string UI_fileNew(uint8_t ftype, const string& fdir) {

    if (ftype == DISK_ALLFILES) {
        switch (OSD::msgDialog(OSD_NEWFILE_TITLE[LANG], OSD_NEWFILE_MSG[LANG], MSGDIALOG_CUSTOM, OSD_MSGDIALOG_FILETYPE[LANG], 1)) {
            case 1: ftype = DISK_TAPFILE; break;
            case 2: ftype = DISK_DSKFILE; break;
            case 3: ftype = DISK_SNAFILE; break;
            default: return "";
        }
    }

    switch (ftype) {
        case DISK_TAPFILE: return newTape(fdir);
        case DISK_DSKFILE: return newDisk(fdir);
        case DISK_SNAFILE:
        case DISK_QSNFILE: return newSnapshot(fdir);
    }

    return "";

}

// The CPC redraws its picture every frame, but not its border
// UI_REM pauses the real-time audio while the machine is away (a shortcut that
// stops the emulation, a message that waits): here, the real audio in, whose
// ring would go on filling with nobody reading it. Back on from an empty ring
// (not in turbo, where the frames do not keep time).
static bool UI_audioPause() {
    if (AudioIn::Status != AUDIOIN_PLAY) return false;
    AudioIn::Pause();
    return true;
}
static void UI_audioResume() {
    if (CPCESP::ESP_delay == 1) AudioIn::Resume();
}

static void UI_screenDirty() { CPCESP::crtc_jc.brdChange = 2; }

void OSD::osdInit() {

    ui_config_t ui;

    ui.vga = &VIDEO::vga;
    ui.font = &Font8x8;
    ui.lang_ptr = &Config::lang;
    ui.save_buffer = VIDEO::SaveRect;
    ui.save_buffer_size = VIDEO::SaveRect ? SAVERECT_SIZE : 0;

    // Menus: Amstrad colours
    ui.colors.menu_border = CPC_MENU_BG;
    ui.colors.menu_title_fg = CPC_BRIGHTWHITE;
    ui.colors.menu_title_bg = CPC_WHITE;
    ui.colors.menu_item_fg = CPC_BRIGHTYELLOW;
    ui.colors.menu_item_bg = CPC_MENU_BG;
    ui.colors.menu_item_focused_fg = CPC_BRIGHTBLUE;
    ui.colors.menu_item_focused_bg = CPC_BRIGHTYELLOW;
    ui.colors.menu_item_selected_fg = CPC_BRIGHTWHITE;
    ui.colors.menu_item_selected_bg = CPC_BLUE;
    ui.colors.menu_item_selected_focused_fg = CPC_BRIGHTBLUE;
    ui.colors.menu_item_selected_focused_bg = CPC_BRIGHTCYAN;
    ui.colors.menu_scrollbar_fg = 0b00101010;
    ui.colors.menu_scrollbar_bg = CPC_BLACK;

    // Windows and messages: as they were drawn before UI_REM
    ui.colors.window_fg = zxColor(7, 0);
    ui.colors.window_bg = zxColor(1, 0);
    ui.colors.frame_bg = zxColor(0, 0);
    ui.colors.outer_border_line = zxColor(0, 0);
    ui.colors.inner_border_line = zxColor(7, 0);
    ui.colors.window_title_fg = zxColor(0, 0);
    ui.colors.window_title_bg = zxColor(5, 1);

    // Dialogs as the menus (Víctor, 2026-10-18): their title bar, background,
    // text and focus
    ui.colors.dialog_border = CPC_WHITE;    // The title bar's grey: the box shows over the browser's blue
    ui.colors.dialog_title_fg = CPC_BRIGHTWHITE;
    ui.colors.dialog_title_bg = CPC_WHITE;
    ui.colors.dialog_fg = CPC_BRIGHTYELLOW;
    ui.colors.dialog_bg = CPC_MENU_BG;
    ui.colors.dialog_focused_fg = CPC_BRIGHTBLUE;
    ui.colors.dialog_focused_bg = CPC_BRIGHTYELLOW;
    ui.colors.dialog_lit = CPC_BRIGHTGREEN;

    ui.colors.level_fg[LEVEL_INFO] = zxColor(7, 0);  ui.colors.level_bg[LEVEL_INFO] = zxColor(1, 0);
    ui.colors.level_fg[LEVEL_OK] = zxColor(7, 1);    ui.colors.level_bg[LEVEL_OK] = zxColor(4, 0);
    ui.colors.level_fg[LEVEL_WARN] = zxColor(0, 0);  ui.colors.level_bg[LEVEL_WARN] = zxColor(6, 0);
    ui.colors.level_fg[LEVEL_ERROR] = zxColor(7, 1); ui.colors.level_bg[LEVEL_ERROR] = zxColor(2, 0);

    ui.colors.error_border = zxColor(7, 0);
    ui.colors.error_title_fg = zxColor(7, 1);
    ui.colors.error_title_bg = zxColor(2, 1);
    ui.colors.error_fg = zxColor(7, 1);
    ui.colors.error_bg = zxColor(0, 0);

    // Rows one line apart, Amstrad style
    ui.style.row_gap = 1;
    ui.style.submenu_dx = 60;
    ui.style.submenu_dy = 8;
    ui.style.menu_max_cols = 28;
    ui.style.menu_max_rows = 17;
    ui.style.submenu_mark = SUBMENU[0]; // Arrow character of the Amstrad font
    ui.style.title_reserve = 24;        // Amstrad bar on the main menu title
    ui.style.block_cursor = true;       // Text entry with the CPC's cursor, not ESPectrum's L / E
    ui.style.fd_info_cols = 40;         // The F2 / F5 browser shows the file info card, menu ones don't
    ui.style.fd_side_cols = 20;         // Side panel of the 720/768 modes: about 20 characters
    ui.style.fd_side_icon_sx = 2;       // Their pixels are twice as tall as wide: icon doubled
    ui.style.fd_side_icon_sy = 1;       // across only
    ui.proportional = true;            // Variable width text; fixed only where something asks for it

    ui.texts.menu_yesno = UI_MENU_YESNO;     // Indexed with Config::lang itself
    ui.texts.dialog_yesno = UI_DIALOG_YESNO;
    ui.texts.fat32_invalid = UI_FAT32_INVALIDCHAR;
    ui.texts.joy_save = UI_JOY_SAVE;
    ui.texts.joy_discard = UI_JOY_DISCARD;
    ui.texts.joy_test = UI_JOY_TEST;
    ui.texts.error_title = ERROR_TITLE;
    ui.texts.error_bottom = ERROR_BOTTOM;

    ui.readKbd = UI_readKbd;
    ui.keyboard = UI_keyboard;
    ui.pollTextInput = UI_pollTextInput;
    ui.keyChar = UI_keyChar;
    ui.click = OSD::click;
    ui.menuOrigin = UI_menuOrigin;
    ui.drawTitle = UI_drawTitle;
    ui.screenDirty = UI_screenDirty;

    // File browser
    ui.colors.fd_path_fg = CPC_BRIGHTCYAN;
    ui.colors.fd_path_bg = CPC_BLUE;
    ui.colors.fd_status_fg = CPC_BRIGHTWHITE;
    ui.colors.fd_status_bg = CPC_BLUE;
    ui.colors.fd_status_key_fg = CPC_BRIGHTCYAN;
    ui.colors.fd_card_fg = CPC_BRIGHTWHITE;
    ui.colors.fd_card_bg = CPC_WHITE;       // The title bar grey
    ui.colors.fd_card_key_fg = CPC_BRIGHTCYAN;
    ui.colors.fd_card_warn_fg = CPC_PINK;     // Soft red
    ui.colors.fd_card_name_fg = CPC_BLACK;
    ui.file_types = FileUtils::fileTypes;
    ui.num_file_types = NUM_FTYPES;
    ui.mount_point = MOUNT_POINT_SD;
    ui.tmp_dir = DISK_TMP_DIR;
    ui.fileDialogOrigin = UI_fileDialogOrigin;
    ui.storageReady = FileUtils::storageReady;
    ui.storageError = FileUtils::storageError;
    ui.fatfsPath = FileUtils::fatfsPath;
    ui.fileDelete = UI_fileDelete;
    ui.fileRename = UI_fileRename;
    ui.fileNew = UI_fileNew;
    ui.zipList = FileUtils::zipList;
    ui.zipExtract = FileUtils::zipExtract;
    ui.zipEntryInfo = FileUtils::zipEntryInfo;
    ui.fileInfo = UI_fileInfo;
    ui.fileIcon = UI_fileIcon;
    ui.fd_card_fixed = Config::osd_fdcard == 1;

    // The video mode already set the screen size UI_REM works with
    const unsigned short w = scrW, h = scrH;
    ui.audioPause = UI_audioPause;
    ui.audioResume = UI_audioResume;

    UI_REM::init(ui);

    initShortCuts();

    // The F6 browser's folder, where F7 saves, as it was left (the root at first). One
    // gone by now takes the browser back to the root (fileDialog), and F7 too
    {
        DISK_FTYPE& ft = FileUtils::fileTypes[DISK_QSNFILE];
        ft.Path = Config::SNA_Path;
        if (ft.Path.empty() || ft.Path.front() != '/' || ft.Path.back() != '/') ft.Path = "/";
        ft.dirLevel = std::count(ft.Path.begin(), ft.Path.end(), '/') - 1;
    }
    scrW = w;
    scrH = h;

    // drawOSD / HWInfo window
    OSD_W = 328;
    OSD_H = 184;
    OSD_MARGIN = 4;

}

void OSD::esp_hard_reset() {
    // RESTART ESP32 (This is the most similar way to hard resetting it)

    // What was written to the disks and is not on the card yet goes first (Auto mode)
    CPCESP::upd765FDC.FlushAll();

    rtc_wdt_protect_off();
    rtc_wdt_set_stage(RTC_WDT_STAGE0, RTC_WDT_STAGE_ACTION_RESET_RTC);
    rtc_wdt_set_time(RTC_WDT_STAGE0, 100);
    rtc_wdt_enable();
    rtc_wdt_protect_on();
    while (true);

}

// What the CPC wrote to its disks, saved before they go (an eject, another disk in the
// drive, an ESP32 reset...). Auto mode saves without asking: in place, or if a track no
// longer fits there, the whole file again. Offline mode asks.
// drive: 0 A, 1 B, -1 both. False if cancelled or if a save failed: the disks must stay.
bool OSD::checkDiskSave(int drive) {

    const int first = drive < 0 ? 0 : drive;
    const int last = drive < 0 ? 1 : drive;
    bool ask[2] = { false, false };
    bool save[2] = { false, false };

    for (int d = first; d <= last; d++) {
        const rvmDisk* disk = CPCESP::upd765FDC._fdc.disk[d];
        if (!disk || !disk->dirty) continue;
        if (Config::diskWrite == 0) save[d] = true; else ask[d] = true;
    }

    if (ask[0] && ask[1]) { // Both drives
        const uint8_t r = msgDialog(OSD_DISK_SAVE[LANG], "A: B:", MSGDIALOG_CUSTOM, OSD_MSGDIALOG_DSKSAVE[LANG], 4);
        if (r == DLG_CANCEL) return false;
        save[0] = r & 1; // A:, Both
        save[1] = r & 2; // B:, Both
    } else if (ask[0] || ask[1]) {
        const int d = ask[0] ? 0 : 1;
        const uint8_t r = msgDialog(OSD_DISK_SAVE[LANG], d ? "B:" : "A:", MSGDIALOG_YESNO);
        if (r == DLG_CANCEL) return false;
        save[d] = r == DLG_YES;
    }

    for (int d = 0; d < 2; d++) {
        if (!save[d]) continue;
        rvmDisk* disk = CPCESP::upd765FDC._fdc.disk[d];
        // Tracks in place take no time; the whole file again does, so it says so
        if (!disk->canWriteInPlace || Config::diskWrite == 1) osdCenteredMsg(OSD_DISK_SAVING[LANG], LEVEL_INFO, 0);
        if (!DSKLoader::save(disk)) {
            const string& path = CPCESP::upd765FDC.Drive[d].currentFilePath;
            osdCenteredMsg(OSD_DISK_SAVE_ERR[LANG] + path.substr(path.rfind('/') + 1), LEVEL_ERROR);
            return false;
        }
    }

    return true;

}

// The video mode, as the hardware info's bottom bar shows it
static string videoModeName() {
    static const char* const names[] = {
        "VGA 384x288 60Hz", "VGA 400x300 60Hz", "VGA 720x288 60Hz",
        "VGA 384x288 50Hz", "VGA 400x300 50Hz", "VGA 720x288 50Hz",
        "CRT 384x288 50Hz", "CRT 384x288 50Hz", "CRT 768x288 50Hz",
        "VGA 720x576 50Hz" };
    return Config::videomode < sizeof(names) / sizeof(names[0]) ? names[Config::videomode] : "";
}

// The OSD bar (F8, F9/F10): left edge, text row and right edge of each video
// mode, and the band that is cleared under it (OSD_BAR_BG): as wide as the picture
// the CRTC draws (CRTC::Reset; at 400 the black HSYNC edges are left out). The
// right edge is as far from the end of the band as the left one is from its start.
struct OsdBar { uint16_t left, y, right, fillX, fillY, fillW; };
static OsdBar osdBar(bool volume) {
    OsdBar b;
    switch (OSD::scrW) {
        case 400: b = { 12, (uint16_t) (volume ? 12 : 8), 0, 4, 6, 392 }; break;
        case 720: b = { 12, (uint16_t) (volume ? 6 : 2), 0, 0, 0, 720 }; break;
        // The CRT modes (384 and 768) with the band and the text inside the overscan
        case 768: b = { (uint16_t) (VIDEO::crtSafeX() + 8), (uint16_t) (VIDEO::crtBarY() + (volume ? 6 : 2)), 0, 0, VIDEO::crtBarY(), 768 }; break;
        default:  b = { (uint16_t) (VIDEO::crtSafeX() + 4), (uint16_t) (VIDEO::crtBarY() + (volume ? 6 : 2)), 0, 0, VIDEO::crtBarY(), 384 };
    }
    b.right = b.fillX + b.fillW - (b.left - b.fillX);
    return b;
}

// Where the stats start, right aligned on the bar: the tape panel ends a
// character before it
static int statsLeft = 182;

// The drives' lights (664 and 6128), a character before the stats (drawDiskLeds)
#define DISK_LED_W 5
#define DISK_LED_HOLD 6 // Frames a light stays on once the FDC is done, so that a short read is seen
static int diskLedsWidth() {
    const int a = OSD::textWidth("A"), b = OSD::textWidth("B");
    return (a > b ? a : b) + 2 + DISK_LED_W;
}
static int diskLedsX() { return statsLeft - OSD_FONT_W - diskLedsWidth(); }

// The ZX keyboard's extended mode (drawZxMode): an E, a character before the drives'
// lights, or before the stats on the 464. Its room only on boards with a ZX keyboard.
static int zxModeX() { return (CPCESP::model ? diskLedsX() : statsLeft) - OSD_FONT_W - OSD::textWidth("E"); }

// The tape panel's right edge: a character before the stats, or before the drives'
// lights or the E, and half the bar at most (in the 720 and 768 modes the bar is
// twice as wide)
static int tapePanelRight(const OsdBar& bar) {
    const int r = (ZXKeyb::Exists ? zxModeX() : CPCESP::model ? diskLedsX() : statsLeft) - OSD_FONT_W;
    const int half = bar.left + (bar.right - bar.left) / 2;
    return r < half ? r : half;
}

// Bar text in two colours instead of separators: words (labels: CPU, PLAY...)
// in the blue of the hot keys of the file browser's shortcut bar, everything
// else (numbers) in white. Returns where it ended.
#define OSD_BAR_LABEL OSD::colors.fd_status_key_fg
#define OSD_BAR_VALUE cpcColor(HW_BRIGHT_WHITE)
static int barText(int x, int y, const string& s, int right = -1) {
    size_t i = 0;
    while (i < s.length()) {
        const bool word = isalpha((unsigned char) s[i]);
        size_t j = i;
        while (j < s.length() && (isalpha((unsigned char) s[j]) != 0) == word) j++;
        VIDEO::vga.setTextColor(word ? OSD_BAR_LABEL : OSD_BAR_VALUE, OSD_BAR_BG);
        x = OSD::drawText(x, y, s.substr(i, j - i), false, right);
        i = j;
    }
    return x;
}

void OSD::drawStats() {

    if (VIDEO::OSD & 0x04) { // Draw volume bars

        const OsdBar bar = osdBar(true);
        const uint16_t x = bar.right - 184; // Where the bars were: 16 + 4 at 9 pixels from x + 34

        VIDEO::vga.fillRect(bar.fillX, bar.fillY, bar.fillW, 20, OSD_BAR_BG);
        barText(x + 4, bar.y + 1, Config::tape_player ? "TAP" : "VOL");
        for (int i = 0; i < CPCESP::aud_volume + 16; i++)
            VIDEO::vga.fillRect(x + 34 + (i * 9) , bar.y + 1, 8, 7, OSD_BAR_VALUE);

    } else { // Stats on the right, the tape on the left

        const OsdBar bar = osdBar(false);

        // Two lines of "label TAB number TAB label TAB number", in columns: the
        // labels left aligned, the numbers right aligned, with room for
        // 000.00 so that they do not move as they change
        string tok[2][4];
        const char* lines[2] = { stats_lin1, stats_lin2 };
        for (int l = 0; l < 2; l++) {
            const string s = lines[l];
            size_t p = 0;
            for (int t = 0; t < 4; t++) {
                const size_t q = s.find('\t', p);
                tok[l][t] = s.substr(p, q == string::npos ? string::npos : q - p);
                if (q == string::npos) break;
                p = q + 1;
            }
        }
        const int sp = textWidth(" "), num = textWidth("000.00");
        int colW[4];
        for (int t = 0; t < 4; t++) {
            colW[t] = (t & 1) ? num : 0;
            for (int l = 0; l < 2; l++) {
                const int w = textWidth(tok[l][t]);
                if (w > colW[t]) colW[t] = w;
            }
        }
        const int colX1 = 0, colX2 = colW[0] + sp + colW[1] + sp * 2;
        statsLeft = bar.right - (colX2 + colW[2] + sp + colW[3]);

        VIDEO::vga.fillRect(bar.fillX, bar.fillY, bar.fillW, 20, OSD_BAR_BG);
        for (int l = 0; l < 2; l++) {
            const int y = bar.y + 8 * l;
            barText(statsLeft + colX1, y, tok[l][0]);
            barText(statsLeft + colX1 + colW[0] + sp + colW[1] - textWidth(tok[l][1]), y, tok[l][1]);
            barText(statsLeft + colX2, y, tok[l][2]);
            barText(bar.right - textWidth(tok[l][3]), y, tok[l][3]);
        }

        drawTapeStats();
        drawDiskLeds(true);
        drawZxMode(true);

    }

}

// The ZX keyboard's extended mode waiting for its key (INPUT_REM: CS and SS pressed
// and released together, the next key goes with CONTROL): a yellow E on the bar's
// top line while it waits. Every frame with the bar on (CPCESP::loop), drawing only
// when it changes; force: after the bar was cleared
void OSD::drawZxMode(bool force) {

    if (!ZXKeyb::Exists || (VIDEO::OSD & 0x07) != 2) return;

    static int8_t drawn = -1;
    const int8_t e = INPUT_REM::zxExtended();
    if (!force && e == drawn) return;
    drawn = e;

    const OsdBar bar = osdBar(false);
    const int x = zxModeX();
    VIDEO::vga.fillRect(x, bar.y, OSD::textWidth("E"), 8, OSD_BAR_BG);
    if (e) {
        VIDEO::vga.setTextColor(cpcColor(HW_BRIGHT_YELLOW), OSD_BAR_BG);
        OSD::drawText(x, bar.y, "E", false);
    }

}

// The drives' lights on the OSD bar, on the 664 and 6128: a drive a line, just before the
// stats. Its letter shows only with a disk in: in the blue of the labels, or red if the disk is
// write protected. Beside it a light: green while the FDC reads it or moves its head, red
// while it writes or formats it, magenta while something written to it only goes to the card
// on eject (Offline mode, or tracks that no longer fit in the file), none otherwise.
// Every frame with the bar on (CPCESP::loop), drawing only what changed; force: all of it,
// after the bar was cleared
void OSD::drawDiskLeds(bool force) {

    if (!CPCESP::model || (VIDEO::OSD & 0x07) != 2) return;

    enum { LED_NONE, LED_IDLE, LED_READ, LED_WRITE, LED_OWED, LED_PROTECTED = 8, LED_ACTIVE = 16 };
    static const uint8_t ledColor[5] = { HW_BLACK, HW_BLACK, HW_BRIGHT_GREEN, HW_BRIGHT_RED, HW_BRIGHT_MAGENTA };
    static uint8_t hold[2], holdLed[2], drawn[2] = { 0xff, 0xff };

    const rvmUpd765& u = CPCESP::upd765FDC._fdc;

    // The drive the FDC works on now (a command, or a seek), and what it does to it
    int active = -1;
    uint8_t activeLed = LED_READ;
    if (u.actionState != kStateIdle) {
        active = u.st0 & 0x1;
        const uint8_t cmd = u.cmd & 0x1f;
        if (cmd == kRVMUPD765CommandWriteData || cmd == kRVMUPD765CommandWriteDeletedData || cmd == kRVMUPD765CommandFormat)
            activeLed = LED_WRITE;
    }

    const OsdBar bar = osdBar(false);
    const int x = diskLedsX();

    for (int d = 0; d < 2; d++) {

        if (d == active) {
            if (!hold[d] || activeLed > holdLed[d]) holdLed[d] = activeLed; // A write shows over a read
            hold[d] = DISK_LED_HOLD;
        } else if (hold[d]) hold[d]--;

        const rvmDisk* disk = u.disk[d];
        uint8_t led = !disk ? LED_NONE : hold[d] ? holdLed[d] :
                      (disk->needsEjectToSave || (u.offline && disk->dirty)) ? LED_OWED : LED_IDLE;
        if (disk && disk->wp) led |= LED_PROTECTED;
        if (d == OSD::activeDrive) led |= LED_ACTIVE;

        if (!force && led == drawn[d]) continue;
        drawn[d] = led;

        const int y = bar.y + 8 * d;
        VIDEO::vga.fillRect(x - 1, y, diskLedsWidth() + 1, 8, OSD_BAR_BG); // The box goes a pixel left
        // The letter with a disk in: the blue of the labels, or red if it is write protected.
        // The active drive's (F4), with a disk or without, in reverse: on a box of that colour
        if ((led & 7) || (led & LED_ACTIVE)) {
            const uint8_t ink = (led & LED_PROTECTED) ? cpcColor(HW_BRIGHT_RED) : OSD_BAR_LABEL;
            const char* letter = d ? "B" : "A";
            if (led & LED_ACTIVE) {
                VIDEO::vga.fillRect(x - 1, y, OSD::textWidth(letter) + 1, 8, ink);
                VIDEO::vga.setTextColor(OSD_BAR_BG, ink);
            } else
                VIDEO::vga.setTextColor(ink, OSD_BAR_BG);
            OSD::drawText(x, y, letter, true);
        }
        if ((led & 7) > LED_IDLE) VIDEO::vga.fillRect(x + diskLedsWidth() - DISK_LED_W, y + 2, DISK_LED_W, DISK_LED_W, cpcColor(ledColor[led & 7]));

    }

}

// The deck's state as a symbol 7 pixels wide, drawn in pixels so that the
// three match: a triangle for PLAY, a square for STOP, a dot while recording.
// A pixel lower than the text row, to sit on the line of the digits.
#define TAPE_ICON_W 7
enum { TAPE_ICON_STOP, TAPE_ICON_PLAY, TAPE_ICON_REC };
static void tapeIcon(int x, int y, int icon, uint8_t color) {
    switch (icon) {
        case TAPE_ICON_PLAY: // Rows 1, 3, 5, 7, 5, 3, 1 wide, as CP850's 0x10
            for (int r = 0; r < 7; r++) VIDEO::vga.fillRect(x, y + 1 + r, 2 * (r < 3 ? r : 6 - r) + 1, 1, color);
            break;
        case TAPE_ICON_STOP:
            VIDEO::vga.fillRect(x + 1, y + 2, 5, 5, color);
            break;
        case TAPE_ICON_REC:
            VIDEO::vga.fillRect(x + 2, y + 2, 3, 1, color);
            VIDEO::vga.fillRect(x + 1, y + 3, 5, 3, color);
            VIDEO::vga.fillRect(x + 2, y + 6, 3, 1, color);
            break;
    }
}

// The tape, on the left of the OSD bar up to a character before the stats.
// On top, its type (the extension: CDT, CSW) and its name without it,
// scrolled sideways when it does not fit, as the file browser does. Below,
// BLK and the block; on the right, how far into the tape the head is, and the
// deck: a triangle with PLAY down, a square on STOP, a dot while recording
// (and for a while after a SAVE), in blue while the CPC has the motor on and
// in pink while it is off. Drawn with the stats, once a second; the name
// scrolls on its own (scrollTapeName).

// The name line: the type, and where the name starts and how far it scrolls
static string tapeLastFile, tapeType, tapeName;
static int tapeLastRight = 0, tapeNameX = 0;
static int tapeScroll = 0, tapeMaxScroll = 0, tapeRest = 0;

static void tapeNameLayout(int x, int right) {
    if (Tape::tapeFileName == tapeLastFile && right == tapeLastRight) return;
    tapeLastFile = Tape::tapeFileName;
    tapeLastRight = right;
    const size_t dot = tapeLastFile.find_last_of('.');
    tapeName = dot == string::npos ? tapeLastFile : tapeLastFile.substr(0, dot);
    tapeType = dot == string::npos ? "" : tapeLastFile.substr(dot + 1);
    std::transform(tapeType.begin(), tapeType.end(), tapeType.begin(), ::toupper);
    tapeNameX = x + (tapeType == "" ? 0 : OSD::textWidth(tapeType) + OSD::textWidth(" "));
    tapeScroll = tapeRest = tapeMaxScroll = 0;
    while (tapeMaxScroll < (int) tapeName.length() && OSD::textWidth(tapeName.substr(tapeMaxScroll)) > right - tapeNameX)
        tapeMaxScroll++;
}

static void drawTapeName(int y, int right) {
    VIDEO::vga.fillRect(tapeNameX, y, right - tapeNameX, 8, OSD_BAR_BG);
    VIDEO::vga.setTextColor(OSD_BAR_VALUE, OSD_BAR_BG);
    OSD::drawText(tapeNameX, y, tapeName.substr(tapeScroll), false, right);
}

// Every 10 frames with the tape on the OSD bar, a name that does not fit
// moves: 1 s still, a character every 200 ms, 1 s at the end, and back.
// Only the name is drawn again.
void OSD::scrollTapeName() {

    if (Tape::tape == NULL || (VIDEO::OSD & 0x07) != 2) return;

    const OsdBar bar = osdBar(false);
    const int right = tapePanelRight(bar);
    tapeNameLayout(bar.left, right);
    if (!tapeMaxScroll) return;

    if (tapeRest < 5) { tapeRest++; return; }
    if (tapeScroll < tapeMaxScroll) { if (++tapeScroll == tapeMaxScroll) tapeRest = 0; }
    else { tapeScroll = 0; tapeRest = 0; }

    drawTapeName(bar.y, right);

}

void OSD::drawTapeStats() {

    if (Tape::tape == NULL || (VIDEO::OSD & 0x04)) return;

    const OsdBar bar = osdBar(false);
    const int x = bar.left, y = bar.y;
    const int right = tapePanelRight(bar); // Before the stats, half the bar at most
    const int sp = textWidth(" ");

    tapeNameLayout(x, right);

    const int icon = Tape::recording || Tape::savedFrames ? TAPE_ICON_REC :
                     Tape::tapeStatus == TAPE_LOADING ? TAPE_ICON_PLAY : TAPE_ICON_STOP;
    const uint8_t iconColor = Tape::motorOn ? OSD_BAR_LABEL : cpcColor(HW_PINK);

    char blk[24], pct[12];
    snprintf(blk, sizeof(blk), "BLK %d/%d", Tape::tapeNumBlocks ? Tape::tapeCurBlock + 1 : 0, Tape::tapeNumBlocks);
    // In hundredths: the tape is seen moving, a step every few bytes
    const unsigned hund = Tape::tapeFileSize ? (unsigned) ((uint64_t) Tape::position() * 10000 / Tape::tapeFileSize) : 0;
    snprintf(pct, sizeof(pct), "%u.%02u%%", hund / 100, hund % 100);

    VIDEO::vga.fillRect(x, y, right - x, 16, OSD_BAR_BG);

    barText(x, y, tapeType, right);
    drawTapeName(y, right);

    // The block on the left; on the right, the percentage and the deck
    const int iconX = right - TAPE_ICON_W;
    const int pctX = iconX - sp - textWidth(pct);
    barText(x, y + 8, blk, pctX - sp);
    barText(pctX, y + 8, pct, iconX);
    tapeIcon(iconX, y + 8, icon, iconColor);

}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Menu actions
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Snapshot file browser. True when a file was chosen and the menu has to close.
static bool SnapFileBrowser(uint8_t mfcols, uint8_t mfrows) {
    string& path = FileUtils::fileTypes[DISK_SNAFILE].Path;
    string mFile = OSD::fileDialog(path, MENU_SNA_TITLE[LANG], DISK_SNAFILE, mfcols, mfrows + (Config::aspect_16_9 ? 0 : 1), 0);
    if (mFile == "") return false;
    mFile.erase(0, 1);
    string fname = FileUtils::MountPoint + path + mFile;
    if (FileSNA::load(fname,"","")) {
        Config::ram_file = fname;
        Config::last_ram_file = fname;
    }
    return true;
}

// A disk in a drive (0 A, 1 B): what was written to the one there is saved first, or
// asked about (Offline). False if it stays as it was
static bool InsertDisk(uint8_t drive, const string& fname) {
    if (!OSD::checkDiskSave(drive)) return false;
    if (!CPCESP::upd765FDC.Drive[drive].LoadDisk(fname)) {
        OSD::osdCenteredMsg(DSKLoader::lastError == DSK_ERR_MEMORY ? string(OSD_DISK_NOMEM[LANG]) :
                            OSD_DISK_LOAD_ERR[LANG] + fname.substr(fname.rfind('/') + 1), LEVEL_ERROR);
        return false;
    }
    OSD::quickSnapInserted(QSNAP_DISK_A + drive);
    return true;
}

// A drive's disk out, saving what was written to it (Offline mode asks)
static void EjectDisk(uint8_t drive) {
    if (!CPCESP::upd765FDC.Drive[drive].DiskLoaded || !OSD::checkDiskSave(drive)) return;
    CPCESP::upd765FDC.EjectDisk(drive);
    OSD::osdCenteredMsg(OSD_DISK_EJECTED[LANG], LEVEL_INFO);
}

// Whether the CPC sees the disk in a drive write protected: its file's read only attribute,
// or a file the card would not let be written for any other reason
static bool DiskProtected(uint8_t drive) {
    const rvmDisk* disk = CPCESP::upd765FDC._fdc.disk[drive];
    return disk && disk->wp;
}

// A 3" disk of two faces, which the drive menu can turn over (not an 80 track disk of two
// sides, for a two head drive)
static bool DiskFlippy(uint8_t drive) {
    const upd765Drive& drv = CPCESP::upd765FDC.Drive[drive];
    return drv.Sides() == 2 && drv.Tracks() <= CPC_DISK_FLIP_TRACKS;
}

// The write protect tab of the disk in a drive, kept with the disk: the read only attribute
// of its file. What was written to it is saved first (Offline mode asks); then the disk is
// read again from the file, which the DSK loader opens protected if it is read only
static void ToggleDiskProtect(uint8_t drive) {
    upd765Drive& drv = CPCESP::upd765FDC.Drive[drive];
    if (!drv.DiskLoaded) return;
    const bool on = !DiskProtected(drive);
    if (on && !OSD::checkDiskSave(drive)) return;
    const string path = drv.currentFilePath;
    const bool flipped = drv.Flipped();
    drv.EjectDisk(false); // Saved just now, or not wanted (Offline). The file is closed for the change
    const bool changed = FileUtils::setReadOnly(path, on);
    if (!drv.LoadDisk(path)) {
        OSD::osdCenteredMsg(OSD_DISK_LOAD_ERR[LANG] + path.substr(path.rfind('/') + 1), LEVEL_ERROR);
        return;
    }
    if (flipped) drv.Flip(); // The same face up as before
    if (!changed || DiskProtected(drive) != on) OSD::osdCenteredMsg(OSD_DISK_PROTECT_ERR[LANG], LEVEL_WARN);
    else OSD::osdCenteredMsg(on ? OSD_DISK_PROTECTED[LANG] : OSD_DISK_UNPROTECTED[LANG], LEVEL_INFO);
}

// Disk file browser for a drive (0 A, 1 B). True when a disk was inserted.
static bool DiskFileBrowser(uint8_t drive, uint8_t mfcols, uint8_t mfrows) {
    string& path = FileUtils::fileTypes[DISK_DSKFILE].Path;
    string mFile = OSD::fileDialog(path, string(MENU_DSK_TITLE[LANG]) + (drive ? " (B:)" : " (A:)"), DISK_DSKFILE, mfcols, mfrows + (Config::aspect_16_9 ? 0 : 1), 0);
    if (mFile == "") return false;
    mFile.erase(0, 1);
    string fname = FileUtils::MountPoint + path + mFile;
    InsertDisk(drive, fname);
    return true;
}

// A drive's menu (0 A, 1 B): insert, eject, write protect, and turn over a 3" disk
// of two faces. True when the main menu has to close.
static bool DriveMenu(uint8_t drive) {
    auto build = [drive]() {
        string m = MENU_BETADRIVE[LANG];
        m[m.find('#')] = 'A' + drive;
        const upd765Drive& drv = CPCESP::upd765FDC.Drive[drive];
        if (drv.DiskLoaded) {
            string name = drv.currentFilePath.substr(drv.currentFilePath.rfind('/') + 1);
            if (name.length() > 18) name = name.substr(0, 16) + "..";
            OSD::setMenuRowValue(m, 2, name);
            OSD::setMenuRowValue(m, 3, MENU_DISK_PROTECT_VALUE[LANG][DiskProtected(drive)]);
            if (DiskFlippy(drive)) {
                m += MENU_DISK_FLIP[LANG];
                OSD::setMenuRowValue(m, 4, MENU_DISK_FACE_VALUE[LANG][drv.Flipped()]);
            }
        }
        return m;
    };
    uint8_t opt = 0x81; // First entry: a level of its own
    while ((opt = OSD::menuRun(build(), opt))) {
        if (opt == 1 && DiskFileBrowser(drive, 28, 16)) return true; // Insert
        if (opt == 2) { EjectDisk(drive); return true; }             // Eject
        if (opt == 3) ToggleDiskProtect(drive);                      // Write protect tab
        if (opt == 4) CPCESP::upd765FDC.Drive[drive].Flip();          // Turn the disk over
    }
    return false;
}

// Insert a tape, and show it on the OSD bar. With autoload (the option on, and
// ENTER in the browser: SHIFT+ENTER only inserts), the CPC is reset and RUN"
// typed, with |TAPE first on the machines with a disk drive, and a key for
// "Press PLAY". BASIC takes keys about 50 frames after the reset on the 464:
// 80 to be sure.
static bool InsertTape(const string& name, const string& path, bool autoload = false) {
    bool res = Tape::Insert(name, path);
    if (res && autoload && Config::tapeAutoload) {
        CPCESP::reset();
        CPCESP::autoType(Config::arch == "464" ? "RUN\"\n\x01 " : "|TAPE\nRUN\"\n\x01 ", 80);
    }
    if (VIDEO::OSD) OSD::drawStats();
    return res;
}

// Tape file browser. True when a tape was inserted.
static bool TapeFileBrowser(uint8_t mfcols, uint8_t mfrows) {
    string& path = FileUtils::fileTypes[DISK_TAPFILE].Path;
    string mFile = OSD::fileDialog(path, MENU_FILEBROWSER_TITLES[DISK_TAPFILE][LANG], DISK_TAPFILE, mfcols, mfrows + (Config::aspect_16_9 ? 0 : 1), 0);
    if (mFile == "") return false;
    return InsertTape(mFile.substr(1), FileUtils::MountPoint + path, mFile[0] == 'R');
}

static void EjectTape() {
    if (Tape::tape == NULL) return;
    Tape::EjectTape();
    OSD::osdCenteredMsg(OSD_TAPE_EJECTED[LANG], LEVEL_INFO);
    if (VIDEO::OSD) OSD::drawStats();
}

static void PlayStopTape() {
    OSD::click();
    Tape::PlayStop();
    if (VIDEO::OSD) OSD::drawStats();
}

// The blocks of the tape (F7). ENTER takes the head to a block. On a CDT it
// can write, CPC files can be renamed, moved and deleted: SPACE marks them.
static void TapeBlockBrowser() {

    if (Tape::tape == NULL) {
        OSD::osdCenteredMsg(OSD_TAPE_SELECT_ERR[LANG], LEVEL_WARN);
        return;
    }

    if (Tape::tapeNumBlocks == 0) {
        OSD::osdCenteredMsg(OSD_TAPE_EMPTY[LANG], LEVEL_INFO);
        return;
    }

    // "Tape browser CDT name": the type in the OSD bar's label colour, the
    // name without its extension, scrolling when it does not fit
    ui_list_t l;
    {
        const string& file = Tape::tapeFileName;
        const size_t dot = file.find_last_of('.');
        string type = dot == string::npos ? "" : file.substr(dot + 1);
        std::transform(type.begin(), type.end(), type.begin(), ::toupper);
        l.title = string(OSD_TAPE_BROWSER[LANG]) + " ";
        if (type != "") l.title += UI_CARD_LABEL + type + UI_CARD_LABEL + " ";
        l.titleFixed = l.title.length();
        l.title += dot == string::npos ? file : file.substr(0, dot);
    }
    l.count = Tape::tapeNumBlocks;
    l.focus = Tape::tapeCurBlock;
    l.selectable = Tape::editable();
    l.cols = 0; // As wide as the screen allows, as the file browsers: 46 columns in the 384 and 400 modes
    l.maxRows = 20;
    l.top = osdBar(false).fillY + 20 + OSD_FONT_H + OSD::style.row_gap; // A row under the OSD bar
    if (OSD::scrW >= 720) { // Two characters further in from both sides than a file browser
        uint16_t ox, oy;
        UI_fileDialogOrigin(ox, oy);
        l.left = ox + 2 * OSD_FONT_W;
    }
    l.status = l.selectable ? TAPE_BROWSER_KEYS[LANG] : TAPE_BROWSER_READONLY[LANG];

    // A row reads its block from the card: each is made once, as the list
    // gets to it, and they are made again after an edit
    std::vector<string> rows(l.count);
    std::vector<bool> made(l.count, false);
    auto edited = [&]() {
        rows.assign(Tape::tapeNumBlocks, "");
        made.assign(Tape::tapeNumBlocks, false);
    };
    l.row = [&](int i) -> string {
        if (i < 0 || i >= (int) rows.size()) return Tape::blockRow(i);
        if (!made[i]) { rows[i] = Tape::blockRow(i); made[i] = true; }
        return rows[i];
    };

    l.onKey = [&](fabgl::VirtualKeyItem& k, int item) -> int {

        if (!l.selectable) return UI_LIST_IGNORED;

        if (k.vk == fabgl::VK_F2) { // Rename the CPC file

            uint8_t sync;
            cpc_header_t hdr;
            if (item >= l.count || !Tape::recordInfo(item, sync, &hdr)) {
                OSD::osdCenteredMsg(OSD_TAPE_NOTFILE[LANG], LEVEL_WARN, 1000);
                return UI_LIST_REDRAW;
            }
            string name = OSD::input(5, OSD::focus, "", sync == CPC_SYNC_HEADER ? hdr.name : "", 16, 16,
                                     OSD::colors.menu_item_focused_fg, OSD::colors.menu_item_focused_bg, false);
            trim(name);
            std::transform(name.begin(), name.end(), name.begin(), ::toupper); // As the firmware stores them
            if (name != "") {
                Tape::renameFile(item, name);
                edited();
            }
            return UI_LIST_REDRAW;

        } else if (k.vk == fabgl::VK_F6) { // Move the marked files before this row

            OSD::click();
            if (l.selected.empty()) {
                OSD::osdCenteredMsg(OSD_TAPE_NOSEL[LANG], LEVEL_WARN, 1000);
                return UI_LIST_REDRAW;
            }
            Tape::moveBlocks(l.selected, item);
            l.selected.clear();
            l.count = Tape::tapeNumBlocks;
            edited();
            return UI_LIST_REDRAW;

        } else if (k.vk == fabgl::VK_F8) { // Delete the marked files, or this one

            OSD::click();
            std::vector<int> blocks = l.selected;
            if (blocks.empty()) {
                if (item >= l.count) return UI_LIST_IGNORED;
                blocks.push_back(item);
            }
            if (OSD::msgDialog(MENU_TAPE_DELETE[LANG], OSD_DLG_SURE[LANG], MSGDIALOG_YESNO) == DLG_YES) {
                Tape::deleteBlocks(blocks);
                l.selected.clear();
                l.count = Tape::tapeNumBlocks;
                edited();
                if (l.focus >= l.count) l.focus = l.count ? l.count - 1 : 0;
            }
            return UI_LIST_REDRAW;

        }

        return UI_LIST_IGNORED;

    };

    int block = OSD::listDialog(l);
    if (block >= 0) Tape::Rewind(block);

    if (VIDEO::OSD) OSD::drawStats();

}

// The F2 / F3 file browser: each key keeps its own browser, remembering the
// file type it showed last (saved to NVS), all files at first. T, or the same
// key again, moves to the next type. A disk goes to the active drive (F4)
static bool AllFileBrowser(uint8_t mfcols, uint8_t mfrows, uint8_t slot, fabgl::VirtualKey Key) {

    static const uint8_t nextType[DISK_ALLFILES + 1] = {
        DISK_TAPFILE,   // after DISK_SNAFILE
        DISK_DSKFILE,   // after DISK_TAPFILE
        DISK_ALLFILES,  // after DISK_DSKFILE
        DISK_SNAFILE    // after DISK_ALLFILES
    };

    uint8_t& type = Config::FbrowserType[slot];
    if (type > DISK_ALLFILES) type = DISK_ALLFILES;
    const uint8_t prevType = type;

    bool res = false;

    while (1) {

        string& path = FileUtils::fileTypes[type].Path;
        string mFile = OSD::fileDialog(path, MENU_FILEBROWSER_TITLES[type][LANG], type, mfcols, mfrows ? mfrows + (Config::aspect_16_9 ? 0 : 1) : 0,
                                       FILEDIALOG_NEW | FILEDIALOG_MKDIR | FILEDIALOG_RENAME | FILEDIALOG_DELETE | FILEDIALOG_TYPES, Key);

        if (mFile == "nfb") { // Next file browser
            type = nextType[type];
            continue;
        }

        res = mFile != "";

        if (res) {
            const bool run = mFile[0] == 'R'; // ENTER; SHIFT+ENTER is 'S', a new file (SHIFT+N) 'N'
            const bool made = mFile[0] == 'N';
            mFile.erase(0, 1);
            string fname = FileUtils::MountPoint + path + mFile;
            string ext = OSD::getLCaseExt(mFile);
            if (ext == "sna") {
                // A new one was just saved from the machine as it is: nothing to load
                if (!made && FileSNA::load(fname,"","")) {
                    Config::ram_file = fname;
                    Config::last_ram_file = fname;
                }
            } else if (ext == "dsk") {
                InsertDisk(CPCESP::model ? OSD::activeDrive : 0, fname);
            } else if (ext == "cdt" || ext == "csw") {
                res = InsertTape(mFile, FileUtils::MountPoint + path, run);
            }
        }

        break;

    }

    if (type != prevType) Config::save("FbrowserType");

    if (VIDEO::OSD) OSD::drawStats(); // Redraw stats for 16:9 modes

    return res;

}

// F6: snapshots only, in a folder of their own (DISK_QSNFILE), where F7 saves them: the
// browser's actions but the change of type
static void SnapshotBrowser() {

    string& path = FileUtils::fileTypes[DISK_QSNFILE].Path;
    string mFile = OSD::fileDialog(path, MENU_SNA_TITLE[LANG], DISK_QSNFILE, 0, 0,
                                   FILEDIALOG_NEW | FILEDIALOG_MKDIR | FILEDIALOG_RENAME | FILEDIALOG_DELETE, fabgl::VK_F6);

    // ENTER or SHIFT+ENTER load it; a new one (SHIFT+N) was saved just now from the machine
    if (mFile != "" && mFile[0] != 'N') {
        mFile.erase(0, 1);
        const string fname = FileUtils::MountPoint + path + mFile;
        if (FileSNA::load(fname, "", "")) {
            Config::ram_file = fname;
            Config::last_ram_file = fname;
        }
    }

    if (path != Config::SNA_Path) {
        Config::SNA_Path = path;
        Config::save("SNA_Path");
    }

    if (VIDEO::OSD) OSD::drawStats();

}

// F4: the drive the disk keys act on and the browsers put disks in, shown on the OSD bar
static void DriveSelect() {
    if (!CPCESP::model) { OSD::osdCenteredMsg(OSD_NO_DRIVE[LANG], LEVEL_WARN); return; }
    OSD::activeDrive ^= 1;
    OSD::drawDiskLeds(true);
    OSD::osdCenteredMsg(string(OSD_DRIVE_ACTIVE[LANG]) + (char) ('A' + OSD::activeDrive), LEVEL_INFO, 500);
}

// SHIFT+F4: the active drive's disk out
static void DiskEjectActive() {
    if (!CPCESP::model) { OSD::osdCenteredMsg(OSD_NO_DRIVE[LANG], LEVEL_WARN); return; }
    const uint8_t d = OSD::activeDrive;
    if (!CPCESP::upd765FDC.Drive[d].DiskLoaded) {
        OSD::osdCenteredMsg(string(OSD_DISK_NONE[LANG]) + (char) ('A' + d), LEVEL_WARN);
        return;
    }
    EjectDisk(d);
    OSD::drawDiskLeds(true);
}

// CTRL+F4: the active drive's disk turned over, if it is a 3" disk of two faces
static void DiskFlipActive() {
    if (!CPCESP::model) { OSD::osdCenteredMsg(OSD_NO_DRIVE[LANG], LEVEL_WARN); return; }
    const uint8_t d = OSD::activeDrive;
    upd765Drive& drv = CPCESP::upd765FDC.Drive[d];
    if (!drv.DiskLoaded) { OSD::osdCenteredMsg(string(OSD_DISK_NONE[LANG]) + (char) ('A' + d), LEVEL_WARN); return; }
    if (!DiskFlippy(d)) { OSD::osdCenteredMsg(OSD_DISK_NOFLIP[LANG], LEVEL_WARN); return; }
    drv.Flip();
    OSD::osdCenteredMsg(string(1, (char) ('A' + d)) + ": " + MENU_DISK_FACE_VALUE[LANG][drv.Flipped()], LEVEL_INFO, 500);
}

// SHIFT+F5: the tape out
static void TapeEject() {
    if (Tape::tape == NULL) { OSD::osdCenteredMsg(OSD_TAPE_SELECT_ERR[LANG], LEVEL_WARN); return; }
    EjectTape();
}

// Machine change: resets the CPC, so the menu has to close
static bool SetMachine(uint8_t arch_num) {
    static const char *archs[3] = { "464", "664", "6128" };
    if (arch_num < 1 || arch_num > 3) return false;
    string arch = archs[arch_num - 1];
    if (arch != Config::arch) {
        Config::arch = arch;
        Config::save("arch");
    }
    Config::requestMachine(arch, arch);
    CPCESP::reset();
    return true;
}

static uint8_t MachineIndex(const string& arch) {
    if (arch == "664") return 1;
    if (arch == "6128") return 2;
    return 0;
}

static string SetPrefArch(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::pref_arch = new_value;
        Config::save("pref_arch");
    }
    return new_value;
}

static string SetRomLang(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::romLang = stoi(new_value);
        Config::save("romLang");
    }
    return new_value;
}

static string SetDosRom(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::dosRom = stoi(new_value);
        Config::save("dosRom");
    }
    return new_value;
}

static string SetRamExp(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::ramExp = stoi(new_value);
        Config::save("ramExp");
    }
    return new_value;
}

// RAM expansion: the choice, and the CPC reset that applies it. True when it changed,
// and the menu has to close
static bool RamExpMenu() {
    const uint8_t prev = Config::ramExp;
    OSD::OptionMenu(MENU_RAMEXP[LANG], to_string(Config::ramExp), SetRamExp, &Config::ramExp);
    if (Config::ramExp == prev) return false;
    CPCESP::reset();
    if (MemESP::ramExpShort) { // Less than asked: the size that fitted, for this session (the choice stays in the NVS)
        const uint8_t size = MemESP::ramExpBlocks >= 8 ? 3 : MemESP::ramExpBlocks >= 4 ? 2 : MemESP::ramExpBlocks;
        OSD::osdCenteredMsg(string(MSG_RAMEXP_SHORT[LANG]) + MENU_RAMEXP_SHORT[LANG][size], LEVEL_WARN, 2500);
    }
    return true;
}

// The cartridge in the expansion port (Cartridge.h): its .rom, and how it boots. Any change
// resets the CPC, which loads it
static string SetCartMode(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::cartMode = stoi(new_value);
        Config::save("cartMode");
    }
    return new_value;
}

// The .rom browser. True when one was chosen: the cartridge boots from slot 0 unless it had a mode
static bool CartFileBrowser(uint8_t mfcols, uint8_t mfrows) {
    string& path = FileUtils::fileTypes[DISK_CARTFILE].Path;
    string mFile = OSD::fileDialog(path, MENU_CART_TITLE[LANG], DISK_CARTFILE, mfcols, mfrows + (Config::aspect_16_9 ? 0 : 1), 0);
    if (mFile == "") return false;
    mFile.erase(0, 1);
    Config::cartFile = FileUtils::MountPoint + path + mFile;
    Config::save("cartFile");
    if (!Config::cartMode) {
        Config::cartMode = Cartridge::MODE_BOOT_LOW;
        Config::save("cartMode");
    }
    return true;
}

// The cartridge's menu. True when the CPC reset (it loads the cartridge) and the menu has to close
static bool CartMenu() {
    auto build = []() {
        string m = MENU_CART[LANG];
        OSD::setMenuRowValue(m, 2, MENU_CART_SHORT[LANG][Config::cartMode < 4 ? Config::cartMode : 0]); // Row 2 = boot
        return m;
    };
    uint8_t opt = 0x81;
    while ((opt = OSD::menuRun(build(), opt))) {
        const uint8_t prev = Config::cartMode;
        bool changed = false;
        if (opt == 1) changed = CartFileBrowser(28, 16);                                                        // Insert
        else if (opt == 2) {                                                                                    // Boot
            OSD::OptionMenu(MENU_CART_MODE[LANG], to_string(Config::cartMode), SetCartMode, &Config::cartMode);
            changed = Config::cartMode != prev;
        }
        else if (opt == 3 && prev) { Config::cartMode = Cartridge::MODE_NONE; Config::save("cartMode"); changed = true; } // Eject
        if (!changed) continue;
        CPCESP::reset();
        if (Config::cartMode && !Cartridge::on) // It asked for one and it did not load
            OSD::osdCenteredMsg(Cartridge::lastResult == Cartridge::ERR_SIZE ? MSG_CART_SIZE[LANG]
                              : Cartridge::lastResult == Cartridge::ERR_MEM ? MSG_CART_MEM[LANG] : MSG_CART_ERR[LANG], LEVEL_ERROR, 2500);
        return true;
    }
    return false;
}

// What the CPC writes to a disk: Auto, to the SD card as it goes; Offline, when asked
static string SetDiskWrite(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::diskWrite = stoi(new_value);
        Config::save("diskWrite");
        CPCESP::upd765FDC.SetWriteMode(Config::diskWrite);
    }
    return new_value;
}

// The disk not emulated in real time (UPD765_REM rvmUpd765SetFast)
static bool Options_DiskFast(bool new_value) {
    Config::diskFast = new_value;
    Config::save("diskFast");
    CPCESP::upd765FDC.SetFast(new_value);
    return true;
}

static string SetLanguage(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::lang = stoi(new_value);
        Config::save("language");
    }
    return new_value;
}

// Mode 2 blend: the mode 2 LUT is built with it, so it is marked out of date and
// rebuilt when the GA takes mode 2, or now if it is in mode 2
static void Mode2LutRefresh() {
    CPCESP::gate_array_chip.lutPending[2] = 0xffff;
    if (CPCESP::videoMode == 2) CPCESP::gate_array_chip.selectMode();
}

static bool Options_Mode2Blend320(bool new_value) {
    Config::mode2Blend320 = new_value;
    Config::save("mode2Blend320");
    Mode2LutRefresh();
    return true;
}

// Scanlines: the video mode is set up on boot, so the VGA modes restart (the
// disks saved first); the CRT ones have none
static bool Options_Scanlines(bool new_value) {
    Config::scanlines = new_value;
    Config::save("scanlines");
    if (!Config::videoCRT() && OSD::checkDiskSave(-1)) OSD::esp_hard_reset();
    return true;
}

// Composite sync: the same, the CRT modes restart; the VGA ones keep separate syncs
static bool Options_CSync(bool new_value) {
    Config::csync = new_value;
    Config::save("csync");
    if (Config::videoCRT() && OSD::checkDiskSave(-1)) OSD::esp_hard_reset();
    return true;
}

static bool Options_Mode2Blend640(bool new_value) {
    Config::mode2Blend640 = new_value;
    Config::save("mode2Blend640");
    Mode2LutRefresh();
    return true;
}

static string SetCRTCType(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::crtcType = stoi(new_value);
        Config::save("crtcType");
        CPCESP::crtc_jc.SetType(Config::crtcType);
    }
    return new_value;
}

// What a short press of the board's button does. A long press is always an
// ESP32 reset and is not configurable
static string SetRstBtnAction(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::rst_btn_action = stoi(new_value);
        Config::save("rst_btn_action");
    }
    return new_value;
}

static string SetFdCard(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::osd_fdcard = stoi(new_value);
        Config::save("osd_fdcard");
        OSD::setFileCardFixed(Config::osd_fdcard == 1);
    }
    return new_value;
}

static bool Options_CursorAsJoy(bool new_value) {
    Config::CursorAsJoy = new_value;
    if (CPCESP::ps2kbd) CPCESP::PS2Controller.keyboard()->toggleSCROLLLOCK();
    if (CPCESP::ps2kbd2) CPCESP::PS2Controller.keybjoystick()->toggleSCROLLLOCK();
    CPCESP::setCursorAsJoyKbd(Config::CursorAsJoy);
    Config::save("CursorAsJoy");
    return true;
}

// The ESPectrum+'s keyboard I2C clock: saved, for the next boot (MCPKeyb::setup)
static string SetMcpClkRate(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::McpClkRate = stoi(new_value);
        Config::save("McpClkRate");
        OSD::osdCenteredMsg(OSD_I2C_RESTART[LANG], LEVEL_INFO, 1500);
    }
    return new_value;
}

// The second PS/2 device: saved, for the next boot (PS2Controller.begin)
static string SetPS2Dev2(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::ps2_dev2 = stoi(new_value);
        Config::save("PS2Dev2");
        OSD::osdCenteredMsg(OSD_I2C_RESTART[LANG], LEVEL_INFO, 1500);
    }
    return new_value;
}

// The CPC mouse the PS/2 mouse is: at once. With no PS/2 mouse running the machine does not
// see it (CPCMouse::on), so the user is told where the mouse is turned on
static string SetMouse(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::mouse = stoi(new_value);
        Config::save("mouse");
        CPCMouse::apply();
        if (Config::mouse && !CPCESP::ps2mouse) OSD::osdCenteredMsg(OSD_MOUSE_NEEDED[LANG], LEVEL_WARN, 2000);
    }
    return new_value;
}

// The mouse's resolution: sent to the mouse at once
static string SetMouseDPI(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::mousedpi = stoi(new_value);
        Config::save("mousedpi");
        CPCMouse::setResolution();
    }
    return new_value;
}

// The keyboards' fast reset (both ports' bits): saved, for the next boot (PS2Controller.begin)
static string SetPS2FastReset(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::ps2fastreset = stoi(new_value);
        Config::save("ps2fastreset");
        OSD::osdCenteredMsg(OSD_I2C_RESTART[LANG], LEVEL_INFO, 1500);
    }
    return new_value;
}

static string SetLoadMonitor(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::loadMonitor = stoi(new_value);
        Config::save("loadMonitor");
    }
    return new_value;
}

// The PSG's output (Config::ayConfig), as ESPectrum's SetAYConfig: offered only
// on a stereo board, where pwm_audio takes one byte a sample or two
static string SetAYConfig(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::ayConfig = stoi(new_value);
        Config::save("ayConfig");
        CPCESP::ayConfigure();
        CPCESP::audioClear();
        pwm_audio_set_channel_num(CPCESP::audioChannels);
    }
    return new_value;
}

static bool Options_TapeAutoload(bool new_value) {
    Config::tapeAutoload = new_value;
    Config::save("tapeAutoload");
    return true;
}

static bool Options_Flashload(bool new_value) {
    Config::flashload = new_value;
    Config::save("flashload");
    return true;
}

// Real audio in (TAPE_REM's AudioIn), as ESPectrum's options
static bool Options_AudioIn(bool new_value) {
    if (new_value) {
        if (Config::AudioInGPIO == 0) { OSD::osdCenteredMsg(AUDIOIN_NOGPIO_ERR[LANG], LEVEL_WARN, 1500); return false; }
        if (CPCESP::ESP_delay != 1) { OSD::osdCenteredMsg(AUDIOIN_TURBO_ERR[LANG], LEVEL_WARN, 1500); return false; }
    }
    Config::AudioInMode = new_value;
    Config::save("AudioInMode");
    CPCESP::audioInApply();
    return true;
}

static string SetAudioInGPIO(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::AudioInGPIO = stoi(new_value);
        Config::save("AudioInGPIO");
        if (Config::AudioInGPIO == 0 && Config::AudioInMode) {
            Config::AudioInMode = false;
            Config::save("AudioInMode");
        }
        CPCESP::audioInApply();
    }
    return new_value;
}

// The GPIOs the board has free for it (ESPectrum's lists), none on the boards
// that have it fixed
// The GPIOs a board brings out, as option rows. The audio input and the board's
// button pick from the same list, so each hides what the other has taken
static string boardGpioRows() {
    switch (Config::Board) {
        case BOARD_ESPECTRUM_NOPSRAM: return MENU_AUDIOIN_ESPECTRUM[LANG];
        case BOARD_ESPECTRUM_PSRAM:   return MENU_AUDIOIN_ESPECTRUM_PSRAM[LANG];
        case BOARD_LILYGO:            return MENU_AUDIOIN_LILYGO[LANG];
        case BOARD_OLIMEX:            return MENU_AUDIOIN_OLIMEX[LANG];
    }
    return "";
}

// Drops the row whose value is pin, found by its "[nn]" and not by an offset
// into the text, so it survives a translation changing the labels
static void dropGpioRow(string& menu, uint8_t pin) {
    if (!pin) return;
    char tag[8];
    snprintf(tag, sizeof tag, "[%02d]", pin);
    const size_t v = menu.find(tag);
    if (v == string::npos) return;
    const size_t a = menu.rfind('\n', v) + 1, b = menu.find('\n', v) + 1;
    menu.erase(a, b - a);
}

static void AudioInGPIO() {
    string menu = MENU_AUDIOINHW_TITLE[LANG] + boardGpioRows();
    dropGpioRow(menu, Config::rst_button); // The button has it
    menu += MENU_AUDIOIN_DISABLED[LANG];
    OSD::OptionMenu(menu.c_str(), to_string(Config::AudioInGPIO), SetAudioInGPIO, nullptr);
}

static string SetAudioInSR(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::AudioInSR = stoi(new_value);
        Config::save("AudioInSR");
        CPCESP::audioInApply();
    }
    return new_value;
}

static void AudioInMenu() {
    string menu = MENU_AUDIOIN[LANG];
    const bool fixed = Config::boardFixedPins();
    if (fixed) {
        // No GPIO row: it is the board's
        const size_t a = menu.find('\n', menu.find('\n') + 1) + 1, b = menu.find('\n', a) + 1;
        menu.erase(a, b - a);
    }
    uint8_t opt = 0x81; // First entry: a level of its own
    while ((opt = OSD::menuRun(menu, opt))) {
        const uint8_t row = (fixed && opt >= 2) ? opt + 1 : opt;
        if (row == 1) OSD::BoolMenu(MENU_AUDIOIN_ENABLE[LANG], &Config::AudioInMode, Options_AudioIn, true);
        else if (row == 2) AudioInGPIO();
        else if (row == 3) OSD::OptionMenu(MENU_AUDIOIN_SAMPLERATE[LANG], to_string(Config::AudioInSR), SetAudioInSR, nullptr);
    }
}

// The board's button: its GPIO where the pins are not the board's, and what a
// short press does
static string SetRstBtnGPIO(string new_value, const string& prev_value, void* cfg_value) {
    if (new_value != prev_value) {
        Config::rst_button = stoi(new_value);
        Config::save("rst_button");
        CPCESP::rstButtonSetup();
    }
    return new_value;
}

static void RstButtonGPIO() {
    string menu = MENU_RSTBTN_GPIO_TITLE[LANG] + boardGpioRows();
    // Only the input-only pads, as in ESPectrum: GPIO26 and 27 are the second
    // PS/2's, and a button there would fight it the moment it is enabled
    dropGpioRow(menu, 26);
    dropGpioRow(menu, 27);
    // The Lilygo also has GPI36, as ESPectrum offers it there (not on the Olimex)
    if (Config::Board == BOARD_LILYGO) {
        const size_t r34 = menu.find("[34]\n");
        if (r34 != string::npos) menu.insert(r34 + 5, "GPI36\t[36]\n");
    }
    dropGpioRow(menu, Config::AudioInGPIO); // The audio input has it
    menu += MENU_AUDIOIN_DISABLED[LANG];
    OSD::OptionMenu(menu.c_str(), to_string(Config::rst_button), SetRstBtnGPIO, nullptr);
}

static string buildRstBtnMenu(bool showGpio) {
    string m = MENU_RSTBTN[LANG];
    if (showGpio)
        OSD::setMenuRowValue(m, 1, Config::rst_button ? to_string(Config::rst_button)
                                                      : string(MENU_RSTBTN_OFF[LANG]));
    else { // Row 1 = GPIO: gone, the pin is the board's
        const size_t a = m.find('\n') + 1, b = m.find('\n', a) + 1;
        m.erase(a, b - a);
    }
    // The short press row keeps its arrow: it opens a list, and the action name
    // belongs in that list and not in a value column
    return m;
}

static void RstButtonMenu() {
    // A GPIO row only where a button can be wired; elsewhere the pin is the board's
    const bool showGpio = Config::boardButtonSelectable();
    uint8_t opt = 0x81; // First entry: a level of its own
    while ((opt = OSD::menuRun(buildRstBtnMenu(showGpio), opt))) {
        const uint8_t row = showGpio ? opt : opt + 1;
        if (row == 1) RstButtonGPIO();
        else if (row == 2)
            OSD::OptionMenu(MENU_RSTBTN_ACTION[LANG], to_string(Config::rst_btn_action), SetRstBtnAction, &Config::rst_btn_action);
    }
}

// The keys (CTRL+F1, and the main menu's Help): UI_REM's info panel, by sections
static void ShowHelp() {
    ui_panel_t p;
    p.title = HELP_TITLE[LANG];
    for (int i = 0; i < HELP_ROWS_COUNT; i++) p.rows.push_back(HELP_ROWS[LANG][i]);
    p.footer = OSD_WEB;
    p.footerRight = EMU_VERSION;
    trim(p.footerRight);
    p.closeKey = fabgl::VK_F1;
    OSD::click();
    OSD::infoPanel(p);
    if (VIDEO::OSD) OSD::drawStats(); // Redraw stats for 16:9 modes
}

// The credits (UI_REM, data in credits_data.h): their frames start at the
// vertical sync, as the emulation's, and their music plays on the CPC's own AY,
// which then gets back what it had
static void creditsWaitFrame() {
    while (!CPCESP::VID_vsync) {}
    CPCESP::VID_vsync = false;
}

// The music is packed in the credits' data: CreditsInflate.cpp unpacks it (miniz)
bool creditsInflate(const uint8_t* src, uint32_t srcLen, uint8_t* dst, uint32_t dstLen);

// The easter egg (EGG_WORD typed on the credits' last screen): its snapshot, packed in the
// firmware (egg_data.h), unpacked into PSRAM and loaded from there
static void creditsEgg() {
    uint8_t* sna = (uint8_t*) heap_caps_malloc(EGG_SNA_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!sna) { printf("Credits: no room for the easter egg\n"); return; }
    if (creditsInflate(egg_sna_z, sizeof(egg_sna_z), sna, EGG_SNA_LEN))
        FileSNA::load(sna, EGG_SNA_LEN, EGG_NAME);
    else
        printf("Credits: the easter egg could not be unpacked\n");
    heap_caps_free(sna);
}

static AYPlayer* creditsPlayer = nullptr;
static AY8910* creditsSavedAY = nullptr;
static uint32_t creditsScale16;     // Periods written for another clock: x / 65536 for the CPC's 1 MHz

static bool creditsMusicStart(const uint8_t* module, uint32_t len, uint32_t clock) {
    void* p = heap_caps_malloc(sizeof(AYPlayer), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    void* s = heap_caps_malloc(sizeof(AY8910), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p || !s) { heap_caps_free(p); heap_caps_free(s); return false; }
    creditsPlayer = new (p) AYPlayer();
    creditsPlayer->setChipClock(1000000);
    creditsPlayer->setSampleRate(CPCESP::Audio_freq);   // A MOD is mixed at the output's rate
    if (!creditsPlayer->load(module, len)) {
        creditsPlayer->~AYPlayer();
        heap_caps_free(p);
        heap_caps_free(s);
        creditsPlayer = nullptr;
        return false;
    }
    creditsSavedAY = new (s) AY8910(CPCESP::AY_chip);
    CPCESP::AY_chip.reset();
    // VGM comes rescaled by the player; PT3 and PSG are as written for their clock
    creditsScale16 = creditsPlayer->format() == AYPlayer::FMT_VGM || !clock ? 65536 : (uint32_t) (1000000ULL * 65536 / clock);
    return true;
}

// true if a frame of sound was made: the credits follow the music's clock
static bool creditsMusicFrame(uint8_t volume) {
    // The sound goes at its own pace, not the picture's: a frame of it only while
    // pwm_audio holds less than two. In the 60 Hz modes there are more syncs than 50 Hz
    // frames of sound, and feeding one each time filled the ring; the machine, back from
    // the credits, then met it full (its sync aims at 128 bytes queued) and the sound
    // stuttered while it drained. The song is not lost: it only moves on when it plays
    const uint32_t queued = pwm_audio_rbstats();
    if (queued >= (uint32_t) (2 * CPCESP::samplesPerFrame * CPCESP::audioChannels)) return false;

    // A MOD: its samples straight into the AY's buffers, which the AY leaves alone.
    // Rendered before the write: audioTask mixed the last frame's long ago
    if (creditsPlayer->pcm()) {
        creditsPlayer->render(CPCESP::SamplebufAY_L, CPCESP::audioChannels == 2 ? CPCESP::SamplebufAY_R : nullptr,
                              CPCESP::samplesPerFrame, volume * 16);
        CPCESP::audioFrameAway(false);
        return true;
    }
    ay_frame_t f[AYPLAYER_MAX_CHIPS];
    creditsPlayer->tick(f);
    uint8_t r[14];
    memcpy(r, f[0].regs, 14);
    if (creditsScale16 != 65536) {
        const uint32_t k = creditsScale16;
        for (int c = 0; c < 3; c++) {
            uint32_t tp = ((r[c * 2 + 1] & 0x0F) << 8 | r[c * 2]) * k + 32768 >> 16;
            if (tp > 0xFFF) tp = 0xFFF;
            r[c * 2] = tp & 0xFF;
            r[c * 2 + 1] = tp >> 8;
        }
        uint32_t np = (r[6] & 0x1F) * k + 32768 >> 16;
        r[6] = np > 0x1F ? 0x1F : np;
        uint32_t ep = (r[12] << 8 | r[11]) * k + 32768 >> 16;
        if (ep > 0xFFFF) ep = 0xFFFF;
        r[11] = ep & 0xFF;
        r[12] = ep >> 8;
    }
    // The fade as the window closes: the volumes down (the envelope's, as a fixed level)
    if (volume < 16)
        for (int c = 8; c <= 10; c++) r[c] = ((r[c] & 0x10) ? 15 : (r[c] & 0x0F)) * volume / 16;
    AY8910& ay = CPCESP::AY_chip;
    for (int i = 0; i < 13; i++) {
        ay.selectedRegister = i;
        ay.setRegisterData(r[i]);
    }
    if (f[0].env_write) {
        ay.selectedRegister = 13;
        ay.setRegisterData(r[13]);
    }
    CPCESP::audioFrameAway(true);
    return true;
}

static void creditsMusicStop() {
    CPCESP::AY_chip = *creditsSavedAY;
    creditsSavedAY->~AY8910();
    heap_caps_free(creditsSavedAY);
    creditsPlayer->~AYPlayer();
    heap_caps_free(creditsPlayer);
    creditsSavedAY = nullptr;
    creditsPlayer = nullptr;
}

// The welcome screen (UI_REM::welcome): the logo, a few words, and the cards with
// the QR codes of the ways to support CPCESP (include/welcome_data.h).
// about: the About, with the copyright, no countdown, and ENTER (true) for the
// credits or ESC (false) to leave
bool OSD::welcomeScreen(bool about, uint8_t seconds, char* letter) {

    string version = EMU_VERSION;
    trim(version);

    ui_welcome_t wc;
    wc.logo = CPCESP_logo;
    // The web and the version in a bar at the bottom, as in the hardware info
    wc.footer = OSD_WEB;
    wc.footerRight = version.c_str();
    const bool cards = true;
    if (cards) {
        wc.text = WELCOME_TEXT[LANG];
        wc.cards[0].qr = &welcome_patreon_qr;
        wc.cards[0].mark = &welcome_patreon_mark;
        wc.cards[0].name = "Patreon";
        wc.cards[0].nameColor = WELCOME_PATREON_COLOR;
        wc.cards[1].qr = WELCOME_KOFI_QR;
        wc.cards[1].mark = &welcome_kofi_mark;
        wc.cards[1].name = "Ko-fi";
        wc.cards[1].nameColor = WELCOME_KOFI_COLOR;
    }
    if (about) {
        wc.bandText = ABOUT_COPYRIGHT;
        wc.seconds = 0;
        wc.pressKey = ABOUT_CREDITS[LANG];
        // The easter egg found: C (or ENTER) for the credits, I for its game
        if (Config::egg) {
            wc.pressKey = ABOUT_CREDITS_EGG[LANG];
            wc.letters = "CI";
            wc.letter = letter;
        }
        wc.escCloses = true;
    } else {
        wc.seconds = seconds;
        wc.countdown = STARTMSG_CLOSE[LANG];
        wc.pressKey = STARTMSG_END[LANG];
    }
    wc.screenColor = CPC_BLACK;
    wc.logoBg = CPC_BLACK;
    wc.bandTextColor = CPC_WHITE;
    // The CPC's own colours at power on: yellow on blue
    wc.bg = CPC_BLUE;
    wc.fg = CPC_BRIGHTYELLOW;
    wc.titleColor = CPC_BRIGHTWHITE;
    wc.warnColor = CPC_PINK;
    wc.footerColor = CPC_BRIGHTWHITE;   // The colours of the menus' title bars
    wc.footerBg = CPC_WHITE;
    wc.outerBorder = CPC_BLACK;
    wc.innerBorder = CPC_BRIGHTWHITE;
    wc.plateColor = CPC_BRIGHTWHITE;

    return welcome(wc);

}

// The About: the welcome screen with the copyright, then, with ENTER, the credits
void OSD::AboutDlg() {

    char letter = 0;
    if (!welcomeScreen(true, 0, &letter)) {
        if (VIDEO::OSD) OSD::drawStats();
        return;
    }
    // I: the easter egg's game, once found
    if (letter == 'I') {
        creditsEgg();
        if (VIDEO::OSD) OSD::drawStats();
        return;
    }

    ui_credits_t c;
    c.data = credits_data;
    c.hscale = scrW >= 720 ? 2 : 1;
    c.waitFrame = creditsWaitFrame;
    c.inflate = creditsInflate;
    c.musicStart = creditsMusicStart;
    c.musicFrame = creditsMusicFrame;
    c.musicStop = creditsMusicStop;
    bool egg = false;
    c.secret = EGG_WORD;
    c.secretTyped = &egg;

    // The video ISR while they run: whether it ever came late (see VIDEO::isrWorstLate)
    VIDEO::isrStatsReset();
    const uint32_t frame0 = VIDEO::isrFrames;

    if (credits(c)) click();
    // The easter egg: its game, and from now on the About offers it too
    if (egg) {
        if (!Config::egg) {
            Config::egg = 1;
            Config::save("egg");
        }
        creditsEgg();
    }

    printf("  video ISR: %u times late by more than a line; at worst %u us late, frame %u of the credits\n",
           (unsigned) VIDEO::isrLateCount, (unsigned) (VIDEO::isrWorstLate / CONFIG_ESP32_DEFAULT_CPU_FREQ_MHZ),
           (unsigned) (VIDEO::isrWorstFrame - frame0));

    if (VIDEO::OSD) OSD::drawStats(); // Redraw stats for 16:9 modes

}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Main menu (F1)
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// A ROM language or a disc ROM chosen in the options takes effect on leaving the
// interface, with a reset: only if its ROMs are not the ones in use already (set back,
// the 664 with English only, the 464 with no disc ROM, a snapshot loaded or a reset
// done since)
struct RomsApply {
    ~RomsApply() { if (CPCESP::romsOutdated()) CPCESP::reset(); }
};

void OSD::runMainMenu() {
const RomsApply romsApply;
uint8_t opt = 0x81;
while (true) {

    opt = menuRun("CPCESP " + Config::arch + "\n" + MENU_MAIN[LANG], opt);
    if (!opt) break;

    uint8_t opt2 = 0x81;
    if (opt == 1) {      // SNAPSHOT MENU
        while (opt2 = menuRun(MENU_SNA[LANG], opt2)) {
            if (opt2 == 1 && SnapFileBrowser(28,16)) return; // Snapshot browser
        }
    }
    else if (opt == 2) { // DISK MENU
        while (opt2 = menuRun(MENU_BETADISK[LANG], opt2))
            if (DriveMenu(opt2 - 1)) return; // Drive A, drive B
    }
    else if (opt == 3) { // TAPE MENU
        while (opt2 = menuRun(MENU_TAPE[LANG], opt2)) {
            if (opt2 == 1 && TapeFileBrowser(28,16)) return; else    // Insert tape
            if (opt2 == 2) { PlayStopTape(); return; } else          // Play / Stop
            if (opt2 == 3) { TapeBlockBrowser(); return; } else      // Tape browser
            if (opt2 == 4) { EjectTape(); return; }                  // Eject
        }
    }
    else if (opt == 4) { // MACHINE MENU
        opt2 += MachineIndex(Config::arch);
        auto buildMachineMenu = []() {
            string m = MENU_ARCH[LANG];
            setMenuRowValue(m, 4, MENU_RAMEXP_SHORT[LANG][Config::ramExp < 4 ? Config::ramExp : 0]); // Row 4 = RAM expansion
            setMenuRowValue(m, 5, MENU_CART_SHORT[LANG][Config::cartMode < 4 ? Config::cartMode : 0]); // Row 5 = cartridge
            return m;
        };
        while (opt2 = menuRun(buildMachineMenu(), opt2)) {
            if (opt2 == 4) { if (RamExpMenu()) return; } // RAM expansion: the CPC resets, exit menu
            else if (opt2 == 5) { if (CartMenu()) return; } // Cartridge: the CPC resets, exit menu
            else if (SetMachine(opt2)) return;           // Machine changed: exit menu to apply it
        }
    }
    else if (opt == 5) { // RESET MENU
        // The hardware button's row stays on a board that has one or can have
        // one wired; it goes on a board with neither
        string mreset = MENU_RESET[LANG];
        if (!Config::rstButtonPin() && !Config::boardButtonSelectable()) {
            const size_t last = mreset.rfind('\n', mreset.size() - 2);
            if (last != string::npos) mreset.erase(last + 1);
        }
        while (opt2 = menuRun(mreset, opt2)) {
            if (opt2 == 1) { CPCESP::reset(); return; } else // Hard reset
            if (opt2 == 2) { if (checkDiskSave(-1)) esp_hard_reset(); } else // ESP32 reset, the disks saved first
            if (opt2 == 3) RstButtonMenu();                  // Its GPIO and what a short press does
        }
    }
    else if (opt == 6) { // OPTIONS MENU
        auto buildOptionsMenu = []() {
            string m = MENU_OPTIONS[LANG];
            setMenuRowValue(m, 1, comboValueText(MENU_ARCH_PREF[LANG], Config::pref_arch)); // Row 1 = Preferred machine
            setMenuRowValue(m, 2, MENU_ROMLANG_SHORT[Config::romLang < 3 ? Config::romLang : 0]); // Row 2 = ROM language
            return m;
        };
        while (opt2 = menuRun(buildOptionsMenu(), opt2)) {
            uint8_t opt3 = 0x81;
            if (opt2 == 1) {       // Preferred machine
                ComboMenu(MENU_ARCH_PREF[LANG], Config::pref_arch, SetPrefArch, &Config::pref_arch);
            }
            else if (opt2 == 2) {  // ROM language: a different OS and BASIC, the CPC resets on leaving the interface
                OptionMenu(MENU_ROMLANG[LANG], to_string(Config::romLang), SetRomLang, &Config::romLang);
            }
            else if (opt2 == 3) {  // Display
                while (opt3 = menuRun(MENU_OPT_DISPLAY[LANG], opt3)) {
                    if (opt3 == 1) OptionMenu(MENU_CRTC[LANG], to_string(Config::crtcType), SetCRTCType, &Config::crtcType); else // CRTC type
                    if (opt3 == 2) BoolMenu(MENU_MODE2BLEND320[LANG], &Config::mode2Blend320, Options_Mode2Blend320, true); else // Mode 2 blend at 384/400
                    if (opt3 == 3) BoolMenu(MENU_MODE2BLEND640[LANG], &Config::mode2Blend640, Options_Mode2Blend640, true); else // Mode 2 blend at 720/768
                    if (opt3 == 4) BoolMenu(MENU_SCANLINES[LANG], &Config::scanlines, Options_Scanlines, true); else        // Scanlines (VGA)
                    if (opt3 == 5) BoolMenu(MENU_CSYNC[LANG], &Config::csync, Options_CSync, true);                        // Composite sync (CRT)
                }
            }
            else if (opt2 == 4) {  // Sound
                while (opt3 = menuRun(MENU_OPT_SOUND[LANG], opt3)) {
                    if (opt3 == 1) // AY stereo: ABC and ACB on a stereo board only
                        OptionMenu(Config::boardStereo() ? MENU_AYSTEREO MENU_AYSTEREO_AVAILABLE : MENU_AYSTEREO, to_string(Config::ayConfig), SetAYConfig, &Config::ayConfig);
                }
            }
            else if (opt2 == 5) {  // Disk
                while (opt3 = menuRun(MENU_OPT_DISK[LANG], opt3)) {
                    if (opt3 == 1) // Disc ROM: the 664/6128 reset on leaving the interface (the 464 has none)
                        OptionMenu(MENU_DOSROM[LANG], to_string(Config::dosRom), SetDosRom, &Config::dosRom); else
                    if (opt3 == 2) OptionMenu(MENU_DISKWRITE[LANG], to_string(Config::diskWrite), SetDiskWrite, &Config::diskWrite); else // Auto / Offline
                    if (opt3 == 3) BoolMenu(MENU_DISKFAST[LANG], &Config::diskFast, Options_DiskFast, true); // Not in real time
                }
            }
            else if (opt2 == 6) {  // Tape
                while (opt3 = menuRun(MENU_OPT_TAPE[LANG], opt3)) {
                    if (opt3 == 1) BoolMenu(MENU_FLASHLOAD[LANG], &Config::flashload, Options_Flashload, true); else // Fast load: the firmware's records, trapped
                    if (opt3 == 2) BoolMenu(MENU_TAPEAUTOLOAD[LANG], &Config::tapeAutoload, Options_TapeAutoload, true); else // Autoload: ENTER in the browser resets and types RUN"
                    if (opt3 == 3) OptionMenu(MENU_LOADMON[LANG], to_string(Config::loadMonitor), SetLoadMonitor, &Config::loadMonitor); else // Load monitor: the tape heard
                    if (opt3 == 4) AudioInMenu(); // Real audio in
                }
            }
            else if (opt2 == 7) {  // Keyboard and joystick
                // The second PS/2 device and the keyboards' reset; the keyboard's I2C
                // clock on the ESPectrum+ only, as ESPectrum's
                string menu = string(MENU_JOYPS2[LANG]) + MENU_PS2DEV2[LANG] + MENU_MOUSE[LANG] + MENU_MOUSEDPI[LANG] + MENU_PS2RESET[LANG] + MENU_JOYDEF;
                if (Config::Board == BOARD_ESPECTRUMPLUS) menu += MENU_I2C[LANG];
                while (opt3 = menuRun(menu, opt3)) {
                    if (opt3 == 1) BoolMenu(MENU_CURSORJOY[LANG], &Config::CursorAsJoy, Options_CursorAsJoy, true); else // Cursor keys as joystick
                    if (opt3 == 2) OptionMenu(MENU_PS2DEV2_OPT[LANG], to_string(Config::ps2_dev2), SetPS2Dev2, &Config::ps2_dev2); else // Second PS/2 device
                    if (opt3 == 3) OptionMenu(MENU_MOUSE_OPT[LANG], to_string(Config::mouse), SetMouse, &Config::mouse); else // CPC mouse
                    if (opt3 == 4) OptionMenu(MENU_MOUSEDPI_OPT[LANG], to_string(Config::mousedpi), SetMouseDPI, &Config::mousedpi); else // Mouse resolution
                    if (opt3 == 5) OptionMenu(MENU_PS2RESET_OPT[LANG], to_string(Config::ps2fastreset), SetPS2FastReset, &Config::ps2fastreset); else // Fast or normal reset
                    if (opt3 == 6) { // Joysticks 1 and 2
                        uint8_t opt4 = 0x81; // First entry: a level of its own
                        while ((opt4 = menuRun(MENU_JOYS, opt4))) joystickDialog(opt4);
                    } else
                    if (opt3 == 7) OptionMenu(MENU_I2C_CLK[LANG], to_string(Config::McpClkRate), SetMcpClkRate, &Config::McpClkRate); // I2C clock
                }
            }
            else if (opt2 == 8) {  // Interface
                while (opt3 = menuRun(MENU_OPT_INTERFACE[LANG], opt3)) {
                    if (opt3 == 1) OptionMenu(MENU_FDCARD[LANG], to_string(Config::osd_fdcard), SetFdCard, &Config::osd_fdcard); // File info card: floating or fixed
                    else if (opt3 == 2) {  // Language
                        uint8_t prev_lang = Config::lang;
                        OptionMenu(MENU_INTERFACE_LANG[LANG], to_string(Config::lang), SetLanguage, &Config::lang);
                        if (Config::lang != prev_lang) return; // Language changed, exit menu
                    }
                }
            }
        }
    }
    else if (opt == 7) { ShowHelp(); break; } // HELP
    else if (opt == 8) { AboutDlg(); break; } // ABOUT
}
}

// OSD Main Loop
// What the shortcuts run (osdShortCuts)

static void PauseEmulation() {
    fabgl::VirtualKeyItem Nextkey;
    OSD::click();

    OSD::osdCenteredMsg(OSD_PAUSE[LANG], LEVEL_INFO, 1000);

    // The hardware button acts on its release, so it is up by the time we get
    // here: a fresh press and release leaves, which is what makes it a toggle.
    // Three samples of 5 ms before arming, so contact bounce does not count
    int btnFrames = 0;

    while (1) {

        if (CPCESP::rstButtonDown()) {
            if (btnFrames < 3) btnFrames++;
        } else if (btnFrames >= 3) {
            OSD::click();
            break;
        } else
            btnFrames = 0;

        {
            if (OSD::readKbd(&Nextkey)) {
                if(!Nextkey.down) continue;
                    if (Nextkey.vk == fabgl::VK_RETURN || Nextkey.vk == fabgl::VK_ESCAPE || Nextkey.vk == fabgl::VK_JOY1A || Nextkey.vk == fabgl::VK_JOY2A || Nextkey.vk == fabgl::VK_JOY1B || Nextkey.vk == fabgl::VK_JOY2B || Nextkey.vk == fabgl::VK_PAUSE) {
                        OSD::click();
                        break;
                    } else
                        OSD::osdCenteredMsg(OSD_PAUSE[LANG], LEVEL_INFO, 500);
            }
        }

        vTaskDelay(5 / portTICK_PERIOD_MS);

    }
}

static void OSD_switch() {
    // Show / hide OnScreen Stats
    if ((VIDEO::OSD & 0x03) == 0)
        VIDEO::OSD |= 2; // Stats, and the tape beside them
    else
        VIDEO::OSD++;

    if ((VIDEO::OSD & 0x03) > 2) {

        if ((VIDEO::OSD & 0x04) == 0) {

            VIDEO::crtcWindow(false);

        }

        VIDEO::OSD &= 0xfc;

    } else {

        if ((VIDEO::OSD & 0x04) == 0) {

            OSD::drawStats();

            VIDEO::crtcWindow(true);

        }

        // Readjust current line video output pointer
        if ((CPCESP::crtc_jc.vrealline >= CPCESP::crtc_jc.topline) && (CPCESP::crtc_jc.vrealline < CPCESP::crtc_jc.botline))
            CPCESP::crtc_jc.dest_pixel = &VIDEO::gb_buffer_vga32[CPCESP::crtc_jc.vrealline - CPCESP::crtc_jc.bufline][0];
        else
            CPCESP::crtc_jc.dest_pixel = nullptr;


    }

    OSD::click();
}

static void changeVolumeDown() {
    if (VIDEO::OSD == 0) {

        VIDEO::crtcWindow(true);

        VIDEO::OSD = 0x04;

    } else VIDEO::OSD |= 0x04;

    CPCESP::totalseconds = 0;
    CPCESP::totalsecondsnodelay = 0;
    VIDEO::framecnt = 0;

    if (CPCESP::aud_volume>ESP_VOLUME_MIN) {
        CPCESP::aud_volume--;
        pwm_audio_set_volume(CPCESP::aud_volume);
    }

    OSD::drawStats();
}

static void changeVolumeUp() {
    if (VIDEO::OSD == 0) {

        VIDEO::crtcWindow(true);

        VIDEO::OSD = 0x04;

    } else VIDEO::OSD |= 0x04;

    CPCESP::totalseconds = 0;
    CPCESP::totalsecondsnodelay = 0;
    VIDEO::framecnt = 0;

    if (CPCESP::aud_volume<ESP_VOLUME_MAX) {
        CPCESP::aud_volume++;
        pwm_audio_set_volume(CPCESP::aud_volume);
    }

    OSD::drawStats();
}

// The emulation speed, as ESPectrum's CycleTurboModes (its PWM speeds: 100%, 125%,
// 150%, Max.). Not with the real audio in on: it reads the tape at 100% only
static void CycleTurboModes() {
    if (Config::AudioInMode && AudioIn::Status != AUDIOIN_STOP) {
        OSD::osdCenteredMsg(TURBO_AUDIOIN_ERR[LANG], LEVEL_WARN, 1000);
        return;
    }
    const uint8_t maxOpt = ESP_SPEEDS;   // "Max." is the dialog's last option
    uint8_t turbo = CPCESP::ESP_delay == 0 ? maxOpt : CPCESP::ESP_delay;
    turbo = OSD::msgDialog(OSD_MSGDIALOG_TURBO_TITLE[LANG], OSD_MSGDIALOG_TURBO_TEXT[LANG], MSGDIALOG_CUSTOM, OSD_MSGDIALOG_TURBO_OPT_PWM, turbo);
    if (!turbo) return;
    if (turbo == maxOpt) turbo = 0;
    if (turbo != CPCESP::ESP_delay) CPCESP::setSpeed(turbo);
}

static void CRTCenter(uint8_t which) {
    if (which == 0 && Config::CenterH > -16) Config::CenterH--;
    if (which == 1 && Config::CenterH < 16) Config::CenterH++;
    if (which == 2 && Config::CenterV > -8) Config::CenterV--;
    if (which == 3 && Config::CenterV < 8) Config::CenterV++;
    if (which < 2) {
        Config::save("CenterH");
        OSD::osdCenteredMsg("Horiz. center: " + to_string(Config::CenterH), LEVEL_INFO, 375);
    } else {
        Config::save("CenterV");
        OSD::osdCenteredMsg("Vert. center: " + to_string(Config::CenterV), LEVEL_INFO, 375);
    }
}

// Real audio in on or off (SHIFT+F2, as ESPectrum's)
static void AudioInSwitch() {
    if (Config::AudioInGPIO == 0) { OSD::osdCenteredMsg(AUDIOIN_NOGPIO_ERR[LANG], LEVEL_WARN, 1000); return; }
    if (!Config::AudioInMode && CPCESP::ESP_delay != 1) { OSD::osdCenteredMsg(AUDIOIN_TURBO_ERR[LANG], LEVEL_WARN, 1000); return; }
    Config::AudioInMode = !Config::AudioInMode;
    Config::save("AudioInMode");
    CPCESP::audioInApply();
    OSD::osdCenteredMsg(AUDIOIN_STATE[LANG][Config::AudioInMode ? 1 : 0], LEVEL_INFO, 1000);
}

// The shortcuts (UI_REM's mechanism, ESPectrum's table). The keys of F1-F12,
// SHIFT+F1-F12 and CTRL+F1-F12 come from Config::ShortCutKeys (setShortCuts,
// in osdInit); a space first: a fixed key. stopsEmulation: a menu, a browser or
// a dialog, which take the machine away (the real audio in is paused around
// them); not the toggles that let it run on (OSD, volume, tape play/stop).
// The order is the SC_* numbers of OSDMain.h.
static std::vector<ui_shortcut_t> osdShortCuts = {
    { " Pause",              fabgl::VK_PAUSE,      SC_NO_MOD,   true,  []() { PauseEmulation(); return 0; } },
    { "Main menu",           fabgl::VK_F1,         SC_NO_MOD,   true,  []() { OSD::runMainMenu(); return 0; } },
    { "File browser",        fabgl::VK_F2,         SC_NO_MOD,   true,  []() { AllFileBrowser(0, 0, 0, fabgl::VK_F2); return 0; } },
    { "File browser 2",      fabgl::VK_F3,         SC_NO_MOD,   true,  []() { AllFileBrowser(0, 0, 1, fabgl::VK_F3); return 0; } },
    { "Active drive",        fabgl::VK_F4,         SC_NO_MOD,   true,  []() { DriveSelect(); return 0; } },
    { "Eject disk",          fabgl::VK_F4,         SC_SHIFT,    true,  []() { DiskEjectActive(); return 0; } },
    { "Turn disk over",      fabgl::VK_F4,         SC_CONTROL,  true,  []() { DiskFlipActive(); return 0; } },
    { "Play/Stop tape",      fabgl::VK_F5,         SC_NO_MOD,   false, []() { PlayStopTape(); return 0; } },
    { "Eject tape",          fabgl::VK_F5,         SC_SHIFT,    true,  []() { TapeEject(); return 0; } },
    { "Tape browser",        fabgl::VK_F5,         SC_CONTROL,  true,  []() { TapeBlockBrowser(); return 0; } },
    { "Snapshot browser",    fabgl::VK_F6,         SC_NO_MOD,   true,  []() { SnapshotBrowser(); return 0; } },
    { "Quick snapshot",      fabgl::VK_F7,         SC_NO_MOD,   true,  []() { OSD::quickSnapshot(); return 0; } },
    { "Switch OSD",          fabgl::VK_F8,         SC_NO_MOD,   false, []() { OSD_switch(); return 0; } },
    { "Volume down",         fabgl::VK_F9,         SC_NO_MOD,   false, []() { changeVolumeDown(); return 0; } },
    { " Volume down",        fabgl::VK_VOLUMEDOWN, SC_NO_MOD,   false, []() { changeVolumeDown(); return 0; } },
    { "Volume up",           fabgl::VK_F10,        SC_NO_MOD,   false, []() { changeVolumeUp(); return 0; } },
    { " Volume up",          fabgl::VK_VOLUMEUP,   SC_NO_MOD,   false, []() { changeVolumeUp(); return 0; } },
    { "Hard reset",          fabgl::VK_F11,        SC_NO_MOD,   false, []() { CPCESP::reset(); return 0; } },
    { "ESP32 reset",         fabgl::VK_F12,        SC_NO_MOD,   false, []() { if (OSD::checkDiskSave(-1)) OSD::esp_hard_reset(); return 0; } },
    { "Show hardware info",  fabgl::VK_F1,         SC_SHIFT,    true,  []() { OSD::HWInfo(); if (VIDEO::OSD) OSD::drawStats(); return 0; } },
    { "Switch audio in",     fabgl::VK_F2,         SC_SHIFT,    false, []() { AudioInSwitch(); return 0; } },
    { "Cycle turbo modes",   fabgl::VK_F2,         SC_CONTROL,  true,  []() { CycleTurboModes(); return 0; } },
    { "CRT HCenter -",       fabgl::VK_F7,         SC_SHIFT,    true,  []() { CRTCenter(0); return 0; } },
    { "CRT HCenter +",       fabgl::VK_F8,         SC_SHIFT,    true,  []() { CRTCenter(1); return 0; } },
    { "CRT VCenter -",       fabgl::VK_F7,         SC_CONTROL,  true,  []() { CRTCenter(2); return 0; } },
    { "CRT VCenter +",       fabgl::VK_F8,         SC_CONTROL,  true,  []() { CRTCenter(3); return 0; } },
    { "",                    fabgl::VK_NONE,       SC_NO_MOD,   false, []() { return 0; } }, // 26: not used, the numbers stay
    // Run from readKbd, in the interface too (CPCESP.cpp)
    { " BMP capture",        fabgl::VK_PRINTSCREEN, SC_NO_MOD,  false, []() { CaptureToBmp(); return 0; } },
    { " Cursor keys as joystick", fabgl::VK_SCROLLLOCK, SC_NO_MOD, false, []() {
        Config::CursorAsJoy = !Config::CursorAsJoy;
        CPCESP::setCursorAsJoyKbd(Config::CursorAsJoy);
        Config::save("CursorAsJoy");
        return 0; } },
    { "Help",                fabgl::VK_F1,         SC_CONTROL,  true,  []() { ShowHelp(); return 0; } },
};

void OSD::initShortCuts() {
    setShortCuts(osdShortCuts, Config::ShortCutKeys);
    CPCESP::bindActions();
}

// An action, from the key bound to it (INPUT_REM: a PS/2 key, a ZX keyboard
// combination) or the board's button: the menu state reset, UI_REM's audio
// pause through runAction, and the backbuffer unwind.
void OSD::doAction(uint8_t sc) {

    menu_level = 0; menu_saverect = false; menu_exit = false;

    runAction(sc);

    while (SaveRectpos) restoreBackbufferData(true);

}

// The hardware and memory (SHIFT+F1): UI_REM's info panel
void OSD::HWInfo() {

    ui_panel_t p;
    p.title = HWINFO_TITLE[LANG];
    auto row = [&p](const string& label, const string& value) { p.rows.push_back(label + "\t" + value); };

    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);

    string model;
    switch (esp_efuse_get_pkg_ver() & 0x7) {
        case EFUSE_RD_CHIP_VER_PKG_ESP32D0WDQ6: model = chip_info.revision == 3 ? "ESP32-D0WDQ6-V3" : "ESP32-D0WDQ6"; break;
        case EFUSE_RD_CHIP_VER_PKG_ESP32D0WDQ5: model = chip_info.revision == 3 ? "ESP32-D0WD-V3" : "ESP32-D0WD"; break;
        case EFUSE_RD_CHIP_VER_PKG_ESP32D2WDQ5: model = "ESP32-D2WD"; break;
        case EFUSE_RD_CHIP_VER_PKG_ESP32PICOD2: model = "ESP32-PICO-D2"; break;
        case EFUSE_RD_CHIP_VER_PKG_ESP32PICOD4: model = "ESP32-PICO-D4"; break;
        case EFUSE_RD_CHIP_VER_PKG_ESP32PICOV302: model = "ESP32-PICO-V3-02"; break;
        case 7: model = "ESP32-D0WDR2-V3"; break; // EFUSE_RD_CHIP_VER_PKG_ESP32D0WDR2V3: not in this IDF
        default: model = "Unknown";
    }

    multi_heap_info_t info;
    heap_caps_get_info(&info, MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
    const uint32_t psramsize = (info.total_free_bytes + info.total_allocated_bytes) >> 10;
    const uint32_t psramfree = info.total_free_bytes >> 10;

    p.rows.push_back(string(UI_PANEL_HEAD) + HWINFO_HEADS[LANG][0]);
    row("Board", Config::boardName(Config::Board));
    row("Chip model", model);
    row("Chip cores", to_string(chip_info.cores));
    row("Chip revision", to_string(chip_info.revision));
    row("Flash size", to_string(spi_flash_get_chip_size() / (1024 * 1024)) + (chip_info.features & CHIP_FEATURE_EMB_FLASH ? " MB embedded" : " MB external"));
    row("PSRAM size", psramsize == 0 ? "N/A or disabled" : to_string(psramsize) + " KB");
    row("IDF version", esp_get_idf_version());

    heap_caps_get_info(&info, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); // Internal RAM, for data or new tasks
    p.rows.push_back(string(UI_PANEL_HEAD) + HWINFO_HEADS[LANG][1]);
    row("Total free bytes", to_string(info.total_free_bytes));
    row("Minimum free ever", to_string(info.minimum_free_bytes));
    row("Largest free block", to_string(info.largest_free_block));
    row("Free (MALLOC_CAP_SPIRAM)", psramsize == 0 ? "N/A or disabled" : to_string(psramfree) + " KB");
    row("Free (MALLOC_CAP_32BIT)", to_string(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_32BIT)));
    row("Main task stack HWM", to_string(uxTaskGetStackHighWaterMark(NULL)));
    row("Audio task stack HWM", to_string(uxTaskGetStackHighWaterMark(CPCESP::audioTaskHandle)));

    p.footer = videoModeName();
    p.footerRight = EMU_VERSION;
    trim(p.footerRight);
    p.closeKey = fabgl::VK_F1;

    click();
    infoPanel(p);

}

////////////////////////////////////////////////////////////////////////////////////////////////////////////
// JOYSTICK DIALOG
////////////////////////////////////////////////////////////////////////////////////////////////////////////

// The CPC's keys (line * 8 + bit) as the joystick dialog shows them, up to 8
// characters: the UK keyboard's legends, and the joysticks' lines
static const char* const cpcKeyName[INPUT_KEYS] = {
    "CurUp", "CurRight", "CurDown", "f9", "f6", "f3", "Enter", "f.",                    // 0
    "CurLeft", "Copy", "f7", "f8", "f5", "f1", "f2", "f0",                              // 1
    "Clr", "[", "Return", "]", "f4", "Shift", "\\", "Control",                        // 2
    "^", "-", "@", "P", ";", ":", "/", ".",                                             // 3
    "0", "9", "O", "I", "L", "K", "M", ",",                                             // 4
    "8", "7", "U", "Y", "H", "J", "N", "Space",                                         // 5
    "6/J2 Up", "5/J2 Dn", "R/J2 Lf", "T/J2 Rt", "G/J2 F1", "F/J2 F2", "B/J2 F3", "V",   // 6
    "4", "3", "E", "W", "S", "D", "C", "X",                                             // 7
    "1", "2", "Esc", "Q", "Tab", "A", "CapsLock", "Z",                                  // 8
    "J1 Up", "J1 Down", "J1 Left", "J1 Right", "J1 Fire1", "J1 Fire2", "J1 Fire3", "Del", // 9
};

// The groups of the dialog's menu (JOY_GROUPS): their keys, by name
static const char* const joyDirNames = "Up\nDown\nLeft\nRight\nFire 1\nFire 2\nFire 3\n";
static const uint8_t joyLetterKey[26] = {   // A-Z
    0x45, 0x36, 0x3E, 0x3D, 0x3A, 0x35, 0x34, 0x2C, 0x23, 0x2D, 0x25, 0x24, 0x26,
    0x2E, 0x22, 0x1B, 0x43, 0x32, 0x3C, 0x33, 0x2A, 0x37, 0x3B, 0x3F, 0x2B, 0x47 };
static const uint8_t joyDigitKey[10] = { 0x20, 0x40, 0x41, 0x39, 0x38, 0x31, 0x30, 0x29, 0x28, 0x21 }; // 0-9
static const uint8_t joySpecialKey[] = {    // The last, none
    0x12, 0x06, 0x2F, 0x09, 0x42, 0x44, 0x15, 0x17, 0x46, 0x4F, 0x10, 0x00, 0x02, 0x08, 0x01, INPUT_NONE };
static const uint8_t joyFKey[11] = { 0x0F, 0x0D, 0x0E, 0x05, 0x14, 0x0C, 0x04, 0x0A, 0x0B, 0x03, 0x07 }; // f0-f9, f.
static const uint8_t joyAction[11] = {      // JOY_ACTIONS
    SC_MAINMENU, SC_PAUSE, SC_FILEBROWSER, SC_SNAPBROWSER, SC_TAPEPLAY, SC_BMP_CAPTURE,
    SC_HARD_RESET, SC_TURBO, SC_OSD_TOGGLE, SC_VOL_DOWN, SC_VOL_UP };

// Profiles (JOY_PROFILES): directions and the three fire buttons
static const uint8_t joyProfile[4][7] = {
    { 0x4A, 0x4B, 0x48, 0x49, 0x4C, 0x4D, 0x4E },           // Joystick 1 (the CPC's joystick 0, line 9)
    { 0x32, 0x33, 0x30, 0x31, 0x34, 0x35, 0x36 },           // Joystick 2 (its joystick 1, line 6)
    { 0x08, 0x01, 0x00, 0x02, 0x09, 0x2F, INPUT_NONE },     // Cursors, COPY and SPACE
    { 0x22, 0x1B, 0x43, 0x45, 0x2F, INPUT_NONE, INPUT_NONE },// Q A O P, SPACE
};
static const uint8_t joyProfileInput[7] = { 0, 1, 2, 3, 6, 7, 8 }; // Left, right, up, down, A, B, C

#define JOY_EMU(key) INPUT_CODE(INPUT_DEST_EMU, key)

static string joyLabel(uint16_t code) {
    const uint8_t v = code & 0xFF;
    if (code >> 8 == INPUT_DEST_ACTION) {
        for (int i = 0; i < 11; i++) if (joyAction[i] == v) return JOY_ACTIONS[LANG][i];
        return "#" + to_string(v);
    }
    return v < INPUT_KEYS ? cpcKeyName[v] : JOY_NONE[LANG];
}

static string joyItems(int group) {
    string m;
    switch (group) {
        case 1: return string("Joy 1\n") + joyDirNames;
        case 2: return string("Joy 2\n") + joyDirNames;
        case 3: m = "A-Z\n"; for (char c = 'A'; c <= 'Z'; c++) m += string(1, c) + "\n"; return m;
        case 4: m = "0-9\n"; for (char c = '0'; c <= '9'; c++) m += string(1, c) + "\n"; return m;
        case 5:
            m = OSD::rowGet(JOY_GROUPS[LANG], 5) + "\n";
            for (int i = 0; i < sizeof(joySpecialKey) - 1; i++) m += string(cpcKeyName[joySpecialKey[i]]) + "\n";
            return m + JOY_NONE[LANG] + "\n";
        case 6: m = "f0-f9\n"; for (int i = 0; i < 11; i++) m += string(cpcKeyName[joyFKey[i]]) + "\n"; return m;
        case 7:
            m = OSD::rowGet(JOY_GROUPS[LANG], 7) + "\n";
            for (int i = 0; i < 11; i++) m += string(JOY_ACTIONS[LANG][i]) + "\n";
            return m;
        default: return JOY_PROFILES[LANG];
    }
}

static void joyPick(int group, int item, uint16_t code[UI_JOY_INPUTS], int input) {
    const int i = item - 1;
    switch (group) {
        case 1: code[input] = JOY_EMU(0x48 + i); break;
        case 2: code[input] = JOY_EMU(0x30 + i); break;
        case 3: code[input] = JOY_EMU(joyLetterKey[i]); break;
        case 4: code[input] = JOY_EMU(joyDigitKey[i]); break;
        case 5: code[input] = JOY_EMU(joySpecialKey[i]); break;
        case 6: code[input] = JOY_EMU(joyFKey[i]); break;
        case 7: code[input] = INPUT_CODE(INPUT_DEST_ACTION, joyAction[i]); break;
        default:
            for (int n = 0; n < 7; n++) code[joyProfileInput[n]] = JOY_EMU(joyProfile[i][n]);
    }
}

// A DB9 joystick (1 or 2): UI_REM's dialog on INPUT_REM's codes; accepted
// changes go to INPUT_REM and to NVS as differences from the defaults
void OSD::joystickDialog(uint8_t joynum) {

    const uint8_t base = (joynum - 1) * UI_JOY_INPUTS;

    ui_joy_t joy;
    joy.title = joynum == 1 ? "Joystick 1" : "Joystick 2";
    for (int n = 0; n < UI_JOY_INPUTS; n++) joy.code[n] = INPUT_REM::joyGet(base + n);
    joy.firstVK = joynum == 1 ? fabgl::VK_JOY1LEFT : fabgl::VK_JOY2LEFT;
    joy.groups = JOY_GROUPS[LANG];
    joy.items = joyItems;
    joy.pick = joyPick;
    joy.label = joyLabel;

    if (!UI_REM::joyDialog(joy)) return;

    for (int n = 0; n < UI_JOY_INPUTS; n++) INPUT_REM::joySet(base + n, joy.code[n]);
    Config::saveKeymap();

}
