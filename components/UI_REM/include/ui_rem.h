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

/*

UI_REM, the user interface shared by the RETROESPMachine emulators
(ESPectrum, CPCESP, MSPX).

Rebuilt from ESPectrum's OSD, the most advanced of the three. UI_REM holds the
mechanism (windows, menus, dialogs, backbuffer); each emulator injects what is
machine specific through ui_config_t: colors, font, row style, title logo, menu
position, texts and the keyboard, audio and config hooks.

Every member is static: there is a single interface per firmware. Each
emulator declares

    class OSD : public UI_REM { ...machine specific dialogs and actions... };

so calls such as OSD::menuRun(...) resolve to UI_REM without change.

*/

#pragma once

#include "VGA6Bit.h"
#include "Font.h"
#include "fabgl.h"
#include "ui_rem_credits.h"
#include <string>
#include <vector>
#include <algorithm>
#include <functional>
#include <map>

using namespace std;

// Menu or file browser line type
#ifndef IS_TITLE
#define IS_TITLE 0
#define IS_FOCUSED 1
#define IS_NORMAL 2
#define IS_INFO 3
#define IS_SELECTED 4
#define IS_SELECTED_FOCUSED 5
#endif

// osdCenteredMsg levels
#ifndef LEVEL_INFO
#define LEVEL_INFO 0
#define LEVEL_OK 1
#define LEVEL_WARN 2
#define LEVEL_ERROR 3
#endif

// simpleMenuRun(): a position that centres the menu on the screen
#define UI_MENU_CENTER 0xFFFF

// Message dialog
#ifndef MSGDIALOG_CUSTOM
#define MSGDIALOG_CUSTOM 0
#define MSGDIALOG_YESNO 1
#endif
#ifndef DLG_CANCEL
#define DLG_CANCEL 0
#define DLG_YES 1
#define DLG_NO 2
#endif

#ifndef ASCII_NL
#define ASCII_NL 10
#endif

// File dialog actions
#ifndef FILEDIALOG_MKDIR
#define FILEDIALOG_MKDIR 0x01
#define FILEDIALOG_RENAME 0x02
#define FILEDIALOG_DELETE 0x04
#define FILEDIALOG_NEW 0x08
#endif
#define UI_CARD_LABEL "\x01"     // File info card: toggles label / value colour
#define UI_CARD_WARN "\x02"      // File info card: what follows, in the warning colour
#define FILEDIALOG_TYPES 0x10     // Offer "Type": T (or the key that opened it) returns "nfb"

#ifndef MAX_DIR_LEVELS
#define MAX_DIR_LEVELS 64
#endif
#ifndef MAXSEARCHLEN
#define MAXSEARCHLEN 16
#endif
#ifndef FILENAMELEN
#define FILENAMELEN 128           // Longest name in the directory index files, plus one
#endif
// An index record is the name padded to FD_NAME_LEN, a space, FD_META_LEN
// characters of metadata (size in 8 hex digits, FAT date and time in 4 + 4,
// 'R' read only or '-'; spaces when not known) and a newline: FD_RECLEN bytes.
// The metadata is kept there at indexing time, so the file info card needs no
// lookup in the folder.
#define FD_META_LEN 17
#define FD_NAME_LEN (FILENAMELEN - 1)
#define FD_RECLEN (FD_NAME_LEN + 1 + FD_META_LEN + 1)

// A small picture: 2 bits per pixel, 4 pixels per byte with the leftmost in
// the high bits, index 0 transparent and 1-3 from its own palette (RGB222)
struct ui_icon_t {
    uint8_t w, h;
    uint8_t palette[4];
    const uint8_t *data;
};

// Generic icons of the file info card
extern const ui_icon_t ui_icon_folder;
extern const ui_icon_t ui_icon_zip;

// A kind of file the browser lists: what the emulator declares (extensions,
// index file name, start path) and where the browser left off in it.
struct ui_ftype_t {
    std::string fileExts;         // "sna,z80,zip": comma separated, no dots
    std::string indexFilename;    // Hidden index file kept in each folder, e.g. ".se"
    std::string Path;             // Current folder, relative to the mount point, ending in '/'
    std::map<uint16_t, uint16_t> begin_row; // First row shown, per directory level
    std::map<uint16_t, uint16_t> focus;     // Focused row, per directory level
    uint8_t fdMode;               // Find mode on
    std::string fileSearch;       // Find text
    int dirLevel;                 // Depth of Path
    // .zip path (e.g. "/roms/archive.zip/") to resume browsing from, next time
    // this file type's dialog is opened, after Path has been temporarily
    // redirected to the ZIP extraction tmp dir following a selection made from
    // inside that .zip.
    std::string zipResumePath;
};

struct ui_element_colors_t {
    // COLORS (RGB222): SSBBGGRR -> SS = Sync bits, BB = Blue, GG = Green, RR = Red
    uint8_t red = 0b00000011;               // Highlight letters (MSPX title)
    uint8_t window_fg = 0;                      // std_window text
    uint8_t window_bg = 0;                      // std_window background
    uint8_t frame_bg = 0;                       // drawWindow background when clearing
    uint8_t outer_border_line = 0;              // Window outer border line
    uint8_t inner_border_line = 0;              // Window inner border line
    uint8_t window_title_fg = 0;                // Window title bar text
    uint8_t window_title_bg = 0;                // Window title bar background
    uint8_t menu_border = 0;                    // Menu window border
    uint8_t menu_title_fg = 0;                  // Menu title bar text
    uint8_t menu_title_bg = 0;                  // Menu title bar background
    uint8_t menu_item_fg = 0;                   // Menu item text
    uint8_t menu_item_bg = 0;                   // Menu item background
    uint8_t menu_item_focused_fg = 0;           // Focused menu item text
    uint8_t menu_item_focused_bg = 0;           // Focused menu item background
    uint8_t menu_item_selected_fg = 0;          // Selected menu item text
    uint8_t menu_item_selected_bg = 0;          // Selected menu item background
    uint8_t menu_item_selected_focused_fg = 0;  // Selected and focused menu item text
    uint8_t menu_item_selected_focused_bg = 0;  // Selected and focused menu item background
    uint8_t menu_scrollbar_fg = 0;              // Scroll bar
    uint8_t menu_scrollbar_bg = 0;              // Scroll bar background
    // File dialog: path row, status bar and file info popup
    uint8_t fd_path_fg = 0;
    uint8_t fd_path_bg = 0;
    uint8_t fd_status_fg = 0;
    uint8_t fd_status_bg = 0;
    uint8_t fd_status_key_fg = 0;               // Hot key letters in the status bar
    uint8_t fd_card_fg = 0;                     // File info card: values
    uint8_t fd_card_bg = 0;
    uint8_t fd_card_key_fg = 0;                 // File info card: labels
    uint8_t fd_card_warn_fg = 0;                // File info card: warnings
    uint8_t fd_card_name_fg = 0;                // File info card: the file name
    // Dialogs (msgDialog, progressDialog)
    uint8_t dialog_border = 0;
    uint8_t dialog_title_fg = 0;
    uint8_t dialog_title_bg = 0;
    uint8_t dialog_fg = 0;
    uint8_t dialog_bg = 0;
    uint8_t dialog_focused_fg = 0;              // Focused option, progress bar
    uint8_t dialog_focused_bg = 0;
    uint8_t dialog_lit = 0b00001100;            // joyDialog's test: a control held, over menu_item_bg
    // osdCenteredMsg, indexed by LEVEL_INFO..LEVEL_ERROR
    uint8_t level_fg[4] = {};
    uint8_t level_bg[4] = {};
    // errorPanel
    uint8_t error_border = 0;
    uint8_t error_title_fg = 0;
    uint8_t error_title_bg = 0;
    uint8_t error_fg = 0;
    uint8_t error_bg = 0;
};

// Geometry of menu rows. The defaults are ESPectrum's: rows packed one font
// height apart. CPCESP separates them with a background line (row_gap = 1).
struct ui_style_t {
    uint8_t row_gap = 0;          // Extra pixel lines between menu rows
    uint8_t submenu_dx = 54;      // Horizontal step of each submenu level
    uint8_t submenu_dy = 4;       // Submenu offset below the row that opened it
    uint8_t menu_max_cols = 32;   // Widest menu, in characters
    uint8_t menu_max_rows = 17;   // Tallest menu, title included
    char submenu_mark = '>';      // Marks rows that open a submenu: Right opens only those
    uint8_t fd_info_cols = 46;    // A file dialog this wide (text columns) or more shows the
                                  // file info card when the focus rests on a file
    uint8_t fd_card_lines = 5;    // Text lines of the fixed file info card
    uint8_t fd_card_gap = 4;      // Pixels between the file dialog and the fixed card
    uint8_t fd_side_min_cols = 70; // A file dialog this wide gets the fixed card as a panel on its right
    uint8_t fd_side_cols = 36;    // Columns the side panel takes from the dialog
    uint8_t fd_side_icon_sx = 2;  // Side panel icon scale, horizontal and vertical: video modes
    uint8_t fd_side_icon_sy = 2;  // with tall pixels look balanced with less vertical scale
    bool block_cursor = false;    // input()'s cursor: the character under it in reverse,
                                  // steady (the CPC's), not ESPectrum's blinking L / E
    uint8_t title_reserve = 0;    // Pixels kept free at the right of a menu title for its
                                  // decoration, when widths come from the variable width font
};

// Localized texts the generic controls need. Each one is an array indexed by
// language, owned by the emulator (its messages.h already has them), so the
// codepage of the strings matches the emulator's font.
struct ui_texts_t {
    const char * const *menu_yesno = nullptr;      // BoolMenu: "Yes\t[ ]\nNo\t[*]\n"
    const char * const *dialog_yesno = nullptr;    // msgDialog: " Yes  \n  No  \n"
    const char * const *fat32_invalid = nullptr;   // input(): invalid FAT32 character
    const char * const *joy_save = nullptr;        // joyDialog: "Save changes?"
    const char * const *joy_discard = nullptr;     // joyDialog: "Discard changes?"
    const char * const *joy_test = nullptr;        // joyDialog: its test button, "Test"
    const char *error_title = "";                  // errorPanel title row
    const char *error_bottom = "";                 // errorPanel bottom row
};

// Initial configuration
struct ui_config_t {
    VGA6Bit* vga = nullptr;          // Bitluni video object
    uint8_t videomode = 0;           // Video mode used by the UI (MSPX overscan compensation)
    Font* font = nullptr;            // UI font
    uint8_t lang = 0;                // Language, when it does not change at run time
    uint8_t* lang_ptr = nullptr;     // Language, live (&Config::lang): takes precedence over lang
    ui_element_colors_t colors;      // UI element colors
    ui_style_t style;                // Menu row geometry
    ui_texts_t texts;                // Localized texts
    bool scanlines = false;          // Scanlines halve the usable height
    bool proportional = false;       // Variable width text in menus and dialogs
    bool fd_card_fixed = false;      // File info card always shown, under the file dialog
    uint32_t* save_buffer = nullptr; // Backbuffer save area, owned by the emulator
                                     // (nullptr: UI_REM allocates 64KB in PSRAM)
    size_t save_buffer_size = 0;     // Its size in bytes: what does not fit is not saved

    // Keyboard and joystick: poll every input source and return the next key
    // event, if any, without blocking. Menus and dialogs only see this.
    bool (*readKbd)(fabgl::VirtualKeyItem* keyItem) = nullptr;
    // Text entry (input()) needs the keyboard itself, for modifiers and to
    // release them on exit, and polls the machine keyboard in text mode.
    fabgl::Keyboard* (*keyboard)() = nullptr;
    void (*pollTextInput)() = nullptr;
    // The character a key event types in input(), 0 none: the machine's
    // keyboard as mapped. nullptr: UI_REM's own table (ZX style, CTRL as SYMBOL
    // SHIFT). An event with VK_ASCII brings its character already (ASCII).
    int (*keyChar)(const fabgl::VirtualKeyItem& item) = nullptr;

    void (*click)() = nullptr;                                 // Interface click sound
    void (*save_one)(void* cfg_value) = nullptr;               // Save a config value
    void (*save_str)(void* cfg_value, string new_value) = nullptr; // Save a string config value

    // Top-left corner of a level 0 menu, before the 8 pixel margin: this is
    // where overscan compensation and wide modes are taken into account.
    void (*menuOrigin)(uint16_t& x, uint16_t& y) = nullptr;
    // Paint a menu title row at the menu window (x, y, w). Return false to get
    // the plain title. This is where a logo or a styled title bar goes.
    bool (*drawTitle)(const string& title, uint16_t x, uint16_t y, uint16_t w) = nullptr;
    // Decoration at the right end of the title bar of menus and dialogs (the
    // ESPectrum rainbow, the Amstrad bar). x, y, w: window position and width.
    void (*drawTitleDecor)(uint16_t x, uint16_t y, uint16_t w) = nullptr;

    bool (*audioPause)() = nullptr;   // Pause audio, true if it was playing
    void (*audioResume)() = nullptr;
    void (*screenDirty)() = nullptr;  // The emulated picture must be fully redrawn

    // File dialog and directory indexing
    ui_ftype_t* file_types = nullptr;    // The emulator's table, indexed by ftype
    uint8_t num_file_types = 0;
    const char* mount_point = "/sd";     // Browser paths are relative to it
    const char* tmp_dir = "/.tmp";       // Scratch folder, relative to the mount point
    // Top-left corner of a file dialog at the current menu level
    void (*fileDialogOrigin)(uint16_t& x, uint16_t& y) = nullptr;
    // The card is there and mounted, or could be mounted; false shows why and
    // the dialog is not opened
    bool (*storageReady)() = nullptr;
    // A folder could not be read: the card is gone, unmount it
    void (*storageError)() = nullptr;
    // FILEDIALOG_NEW: ask for and name a new file of this type in fdir. What it
    // returns, fileDialog returns; "" goes back to the browser.
    string (*fileNew)(uint8_t ftype, const string& fdir) = nullptr;
    // A file is about to be deleted: release it if it is in use (a drive, a tape)
    void (*fileDelete)(uint8_t ftype, const string& path) = nullptr;
    // A file is about to be renamed: release it if it is in use, keeping what was
    // written to it (a disk in a drive holds it open, by that name)
    void (*fileRename)(uint8_t ftype, const string& path) = nullptr;
    // FatFs path ("0:/...") of a VFS path, for the indexer to read size, date
    // and attributes along with the names. Without it, or if it returns "", the
    // card looks each file up when it shows it, which is slow in big folders.
    string (*fatfsPath)(const string& vfsPath) = nullptr;
    // ZIP archives. Without these, .zip files are listed as plain files.
    bool (*zipList)(const string& zipPath, vector<string>& names) = nullptr;   // Every file entry, full internal path
    bool (*zipExtract)(const string& zipPath, const string& entry, const string& destPath) = nullptr;
    // Uncompressed and compressed size of an entry; false if not found
    bool (*zipEntryInfo)(const string& zipPath, const string& entry, long& size, long& csize) = nullptr;
    // File info card: lines about a file the machine knows (format details, in
    // use in a drive...). UI_CARD_LABEL switches between label and value colours.
    // path is the real file; for an entry inside a .zip it is not called.
    void (*fileInfo)(uint8_t ftype, const string& path, vector<string>& lines) = nullptr;
    // Icon of the fixed card for a file the machine knows (a disk, a tape, a
    // snapshot); nullptr for none. Folders and .zip have UI_REM's own.
    const ui_icon_t* (*fileIcon)(uint8_t ftype, const string& name) = nullptr;
};

// Shortcuts: the keys that run an action of the emulator (runShortCut). F1-F12,
// alone, with SHIFT or with CTRL, are 36 slots the user can give any action
// (setShortCuts, from the emulator's Config); other keys (PAUSE, the volume
// keys) are fixed to theirs. From ESPectrum's OSD_ShortCut.
#ifndef SC_NO_MOD
#define SC_NO_MOD 0
#define SC_SHIFT 1
#define SC_CONTROL 2
#endif
#ifndef SC_NOACTION
#define SC_NOACTION 0x80     // A slot with no action
#endif
#define UI_SC_SLOTS 36       // F1-F12, SHIFT + F1-F12, CTRL + F1-F12

struct ui_shortcut_t {
    string description;      // A space first: a fixed key, not given to slots
    fabgl::VirtualKey key;   // Its key: the fixed ones keep it, the rest get it from the slots
    uint8_t modifier;        // SC_NO_MOD, SC_SHIFT or SC_CONTROL
    bool stopsEmulation;     // It takes the machine away a while (a menu, a browser, a dialog):
                             // the real-time audio is paused around it (audioPause / audioResume)
    std::function<uint8_t()> action;
};

// Joystick dialog (joyDialog): one joystick's 12 inputs, in fabgl's order (left,
// right, up, down, start, mode, A, B, C, X, Y, Z), each on a code the emulator
// gives meaning to. ENTER on an input opens the groups menu, then the chosen
// group's; the pick may change any input (a profile). Test lights the inputs
// held; ESC (or A held) leaves it.
#define UI_JOY_INPUTS 12

struct ui_joy_t {
    string title;
    uint16_t code[UI_JOY_INPUTS] = {};          // In: as they are; out: as accepted
    fabgl::VirtualKey firstVK = fabgl::VK_JOY1LEFT; // The joystick's first input, for the test
    string groups;                              // simpleMenuRun template: title row, groups
    std::function<string(int group)> items;     // The template of a group (1 on), title row first
    std::function<void(int group, int item, uint16_t code[UI_JOY_INPUTS], int input)> pick;
    std::function<string(uint16_t code)> label; // What a box shows, up to 8 characters
};

// List dialog (listDialog): what its onKey callback asks for
#define UI_LIST_IGNORED 0   // The key does nothing here
#define UI_LIST_REDRAW 1    // The items changed (count, focus, texts): lay out and draw again
#define UI_LIST_CLOSE 2     // Close the dialog: listDialog returns -2

// A list the user moves through, selects in and picks from (a tape's blocks).
// The emulator gives the rows, a page at a time, and handles any key the
// dialog does not: arrows, page keys, Home/End, SPACE (select), ENTER (pick)
// and ESC are the dialog's.
struct ui_list_t {
    string title;                 // UI_CARD_LABEL marks a part in the label colour
    size_t titleFixed = 0;        // Characters of the title that stay; when it does not
                                  // fit, what follows them scrolls (0: none scrolls)
    int count = 0;                // Items
    int focus = 0;                // Focused item: on entry, and when the dialog returns
    bool selectable = false;      // SPACE selects items; an empty row after the last one
                                  // stands for "the end of the list" (a place to move to)
    uint8_t cols = 0;             // Width in characters, 0: as wide as the screen allows
    uint8_t maxRows = 0;          // Items shown at once at most, 0: as many as fit
    int16_t top = -1;             // Top edge of the window, -1: where a file dialog goes
    int16_t left = -1;            // Left edge, the same; the width (cols 0) keeps the right
                                  // margin as wide as the left one
    string status;                // Bottom row, '&' before hot key letters; "" for none
    std::function<string(int item)> row;      // Text of an item; a tab right aligns what follows
    std::function<int(fabgl::VirtualKeyItem& key, int item)> onKey; // UI_LIST_*
    std::vector<int> selected;    // Selected items, in the order they were selected
};

// Welcome screen (welcome): the emulator's logo on a band, a text, the cards of
// the ways to support it (a QR code over the service's mark and name, on a
// plate of the QR's white), and a countdown before ENTER (or fire) lets it go.
// Without the countdown and with ESC, an About screen
struct ui_welcome_card_t {
    const ui_icon_t* qr = nullptr;    // nullptr: the card is left out
    const ui_icon_t* mark = nullptr;  // The service's mark, beside its name
    const char* name = "";
    uint8_t nameColor = 0;
};

struct ui_welcome_t {
    const uint8_t* logo = nullptr;    // EBF8: "EBF8", width, height (16 bits LE), a byte a pixel
    const char* bandText = nullptr;   // A line on the logo's band, under it (a copyright), in bandTextColor
    const char* text = "";            // Lines split by '\n'; the first one in titleColor
    const char* warning = nullptr;    // A line in warnColor (pre-releases), nullptr none
    const char* footer = nullptr;     // A bar at the bottom of the window (the web), in footerColor
    const char* footerRight = nullptr; // The same bar's right end (the version)
    ui_welcome_card_t cards[2];
    uint8_t seconds = 10;             // Countdown before ENTER is taken (0: none)
    const char* countdown = "%02ds";  // printf format of the seconds left
    const char* pressKey = "";        // Shown, blinking, once the countdown is over
    bool escCloses = false;           // ESC (and fire B) close it too, and welcome returns false
    const char* letters = nullptr;    // Letters (capitals) that close it too, as ENTER: welcome returns
    char* letter = nullptr;           // true, and this says which one (0: ENTER or fire)
    uint8_t screenColor = 0;          // Around the window
    uint8_t logoBg = 0;               // The logo's band
    uint8_t bandTextColor = 0;
    uint8_t bg = 0, fg = 0, titleColor = 0, warnColor = 0, footerColor = 0, footerBg = 0;
    uint8_t outerBorder = 0, innerBorder = 0;
    uint8_t plateColor = 0b111111;    // The cards' plates
};

// Info panel (infoPanel): a window of rows as large as they need, inside the room
// the menus keep: a title bar, headings (rows starting with UI_PANEL_HEAD, over a
// line) and rows "label\tvalue" with the values aligned past the widest label, in
// one column or, when they do not fit, two split at a heading; a bar at the bottom
// with a text at each end. ENTER, ESC, a fire button or closeKey close it
#define UI_PANEL_HEAD "\x01"

struct ui_panel_t {
    string title;
    vector<string> rows;
    string footer;                    // The bottom bar's left end
    string footerRight;               // Its right end
    fabgl::VirtualKey closeKey = fabgl::VK_NONE; // Another key that closes it, once released
};

// OSD Interface
class UI_REM {

public:

typedef string (*CheckboxCallback)(string new_opt, const string& prev_opt, void* value);

static void init(const ui_config_t& config);

// Calc
static unsigned short scrAlignCenterX(unsigned short pixel_width);
static unsigned short scrAlignCenterY(unsigned short pixel_height);
static uint8_t osdMaxRows();
static uint8_t osdMaxCols();
static unsigned short osdInsideX();
static unsigned short osdInsideY();
static uint8_t curLang() { return lang_ptr ? *lang_ptr : lang; }

// Text. With the variable width font on, each glyph takes the columns it
// uses plus one, measured from its own pixels: any fixed width font has a
// variable width variant without a table. Box drawing characters keep the
// full width so frames join, and digits share one width so numbers line up.
// With it off these draw exactly what vga->print() does.
static void setProportional(bool on);
static bool proportional() { return prop_font; }
static void glyphMetrics(uint8_t ch, int8_t& lsb, uint8_t& adv);
static uint16_t textWidth(const string& s, bool mono = false);
// Draws s at (x, y) in the current text colors, up to max_x (excluded) if
// given, and returns the x where the next character would go. mono forces
// the fixed width, for tokens that must not change width with their content,
// such as a "[ ]" / "[*]" checkbox.
static int drawText(int x, int y, const string& s, bool transparent = false, int max_x = -1, bool mono = false);

// Cursor
static void osdHome();
static void osdAt(uint8_t row, uint8_t col);

// Windows
static void std_window(uint16_t w, uint16_t h, uint16_t m, const string& title, const string& bottom_info);
static void drawWindow(uint16_t width, uint16_t height, string top, string bottom, bool clear);
static void WindowDraw();
static void drawTitleDecor(uint16_t x, uint16_t y, uint16_t w);

// Menu
static void menuAt(short int row, short int col);
static unsigned short menuRowY(uint8_t virtual_row_num);
static unsigned short menuRealRowFor(uint8_t virtual_row_num);
static void menuScrollBar(unsigned short br);
static void PrintRow(uint8_t virtual_row_num, uint8_t line_type, bool is_menu = false);
static void menuPrintRow(uint8_t virtual_row_num, uint8_t line_type);
static void menuRedraw();
static void menuScroll(bool dir);
static unsigned short menuRun(string new_menu, uint8_t curopt = 1, bool refresh_saverect = false);
// posx / posy UI_MENU_CENTER: centred on the screen on that axis. escCloses false: ESC
// (and F1, fire A) do nothing, a row has to be picked
static unsigned short simpleMenuRun(string new_menu, uint16_t posx, uint16_t posy, uint8_t max_rows, uint8_t max_cols, bool escCloses = true);

// Controls
static void BoolMenu(std::string cur_menu, void* cfg_value, std::function<bool(bool)> confirm_opt, bool YES_NO = false);
static uint8_t OptionMenu(const char *menu, string prev_opt, CheckboxCallback onChange, void* value, uint8_t curopt = 0);
// Combo box control: like OptionMenu(), but shows plain labels (no
// checkbox glyph) and returns to the caller after a single pick, opening
// with focus already on the row matching prev_opt, instead of looping
// until Escape. Same cascading submenu positioning as OptionMenu/menuRun.
static string ComboMenu(const char *menu, string prev_opt, CheckboxCallback onChange, void* value);
// Show a combo's current value inline in a list menu row: replaces
// everything after the row's tab column with "\t" + value.
static void setMenuRowValue(string &menu, unsigned short row, const string &value);
// Text to display for a combo's stored (language-neutral) value, so the
// same code - e.g. Config::pref_arch == "Last" - drives both logic and
// display. Scans a ComboMenu() template, whose rows are
// "Label\t[code]" plus an optional third field, "\tShort", holding the
// localized text to show inline; without it the code itself is shown,
// which already reads well when codes are names ("48K", "Pentagon").
static string comboValueText(const char *menu, const string &value);

// Shortcuts: the emulator's table, and the action each slot runs (an index
// into it, SC_NOACTION for none: Config::ShortCutKeys). Again whenever the
// slots change.
static void setShortCuts(vector<ui_shortcut_t>& table, const uint8_t slots[UI_SC_SLOTS]);
// The action of a key with its modifiers, nullptr for none
static const ui_shortcut_t* shortCut(fabgl::VirtualKey key, bool ctrl, bool shift);
// Run it: what the action returns, 0 if there is none
static uint8_t runShortCut(fabgl::VirtualKey key, bool ctrl, bool shift);
// Run an action by its index in the table, with the same audio pause a key
// would get. For what is not a key: a physical button.
static uint8_t runAction(uint8_t index);
static vector<ui_shortcut_t>* shortcuts;

// Dialogs
// timeout_ms > 0 shows a countdown and returns DLG_CANCEL when it runs
// out, for choices the user may not be able to see in order to answer.
static uint8_t msgDialog(string title, string msg, uint8_t type, const char *options = nullptr, uint8_t default_opt = 1, uint32_t timeout_ms = 0, const char *timeout_msg = nullptr);
// The joystick dialog: true when accepted with changes (joy.code has them;
// otherwise it is left as it came)
static bool joyDialog(ui_joy_t& joy);
static void progressDialog(string title, string msg, int percent, int action);
// A line of text to type, in a dialog of its own with a title, fieldCols wide:
// text comes with what is offered and goes back with what was typed. False on ESC.
// acceptKey: another key that accepts, as ENTER (the one that opened it, once released).
// The text goes in the variable width font, when it is on
static bool inputDialog(const string& title, string& text, int fieldCols, int maxSize, bool fat32mode = true, fabgl::VirtualKey acceptKey = fabgl::VK_NONE);
// idle, if given, runs on every turn of the input loop: for callers that must keep
// something going while the user types, as the AY player its audio. escaped, if
// given, tells ESC (which returns "") from ENTER on an empty text. acceptKey, if
// given, works as ENTER once it has been released. propText: the text in the
// variable width font (when it is on), more of it in the same field.
static string input(int x, int y, string inputLabel, string text, int inputSize, int maxSize, uint16_t ink_color, uint16_t paper_color, bool fat32mode, const std::function<void()>& idle = nullptr, bool* escaped = nullptr, fabgl::VirtualKey acceptKey = fabgl::VK_NONE, bool propText = false);
static void osdCenteredMsg(string msg, uint8_t warn_level);
static void osdCenteredMsg(string msg, uint8_t warn_level, uint16_t millispause);
static void errorPanel(string errormsg);
static void errorHalt(string errormsg);

// The release credits (ui_rem_credits.h): until a key closes them. false if
// there was not the memory, or no data
static bool credits(const ui_credits_t& c);

// The info panel (ui_panel_t), until a key closes it. The emulated picture is left dirty
static void infoPanel(const ui_panel_t& p);

// The welcome screen (ui_welcome_t): on the whole screen, until the countdown
// is over and ENTER or a fire button is pressed (true), or ESC or fire B with
// escCloses (false). The screen is left cleared, the emulated picture dirty
static bool welcome(const ui_welcome_t& wc);

// List dialog, placed where a file dialog would go. Returns the item picked
// with ENTER, -1 on Escape, -2 when onKey closed it.
static int listDialog(ui_list_t& list);

// File dialog of mfcols x mfrows; 0 fills the screen that way, keeping the
// left and top margins on the right and at the bottom.
// Returns "R" + name (ENTER) or "S" + name (SHIFT+ENTER, fire 2),
// with fdir left at the folder of the file; "" on Escape; "nfb" for the next
// file browser (FILEDIALOG_TYPES); or what the fileNew hook returned.
static string fileDialog(string &fdir, string title, uint8_t ftype, uint8_t mfcols, uint8_t mfrows, uint8_t actions, fabgl::VirtualKey Key = fabgl::VK_NONE);
static void fd_Redraw(string title, string fdir, uint8_t ftype);
static void fd_PrintRow(uint8_t virtual_row_num, uint8_t line_type);
static void fd_StatusBar(const string& bar);
static void setFileCardFixed(bool on) { fdCardFixed = on; }
static void drawIcon(const ui_icon_t* icon, int x, int y, int sx = 1, int sy = 0); // sy 0: as sx
static bool fdCardFixed;

// Directory indexing
static string getLCaseExt(const string& filename);
static int getDirStats(const string& filedir, const vector<string>& filexts, uint8_t ftype, unsigned long* hash, unsigned int* elements, unsigned int* ndirs);
static void invalidateDirCache(uint8_t ftype);
static void invalidateDirCache(uint8_t ftype, const string& path);
static void clearDirCache();
static void DirToFile(string fpath, uint8_t ftype, unsigned long hash, unsigned int item_count);
static bool createDirTree(const string& path);
static string createTmpDir();       // Absolute path, created if needed; "" on failure
static void cleanTmpDir();          // Empties it: leftovers of a previous session
static bool isZipPath(const string& fdir, string* zipRealPath);
static bool zipToIndex(const string& zipPath, const vector<string>& filexts, const string& outIndexPath, unsigned int* elements);
static bool extractZipEntryToTmp(const string& zipPath, const string& entryName, string& outFileName, string& outDir);

static ui_ftype_t* fileTypes;
static uint8_t numFileTypes;
static string MountPoint;
static string TmpDir;

static unsigned int elements;
static unsigned int fdSearchElements;
static unsigned int ndirs;
static unsigned int curDirLevel;
static int8_t fdScrollPos;
static int timeStartScroll;
static int timeScroll;
static uint8_t fdCursorFlash;
static bool fdSearchRefresh;

static void (*cfg_fileDialogOrigin)(uint16_t& x, uint16_t& y);
static bool (*cfg_storageReady)();
static void (*cfg_storageError)();
static string (*cfg_fileNew)(uint8_t ftype, const string& fdir);
static void (*cfg_fileDelete)(uint8_t ftype, const string& path);
static void (*cfg_fileRename)(uint8_t ftype, const string& path);
static bool (*cfg_zipList)(const string& zipPath, vector<string>& names);
static bool (*cfg_zipExtract)(const string& zipPath, const string& entry, const string& destPath);
static bool (*cfg_zipEntryInfo)(const string& zipPath, const string& entry, long& size, long& csize);
static void (*cfg_fileInfo)(uint8_t ftype, const string& path, vector<string>& lines);
static const ui_icon_t* (*cfg_fileIcon)(uint8_t ftype, const string& name);
static string (*cfg_fatfsPath)(const string& vfsPath);

// Backbuffer
static void restoreBackbufferData(bool force = false);
static void saveBackbufferData(uint16_t x, uint16_t y, uint16_t w, uint16_t h, bool force = false);
static void saveBackbufferData(bool force = false);

// Rows
static unsigned short rowCount(string menu);
static unsigned short menurowCount(string menu) { return rowCount(menu); }
static string rowGet(string menu, unsigned short row_number);

// Hooks
static bool readKbd(fabgl::VirtualKeyItem* keyItem) { return cfg_readKbd ? cfg_readKbd(keyItem) : false; }
static void click() { if (cfg_click) cfg_click(); }

static bool (*cfg_readKbd)(fabgl::VirtualKeyItem* keyItem);
static fabgl::Keyboard* (*cfg_keyboard)();
static void (*cfg_pollTextInput)();
static int (*cfg_keyChar)(const fabgl::VirtualKeyItem& item);
static void (*cfg_click)();
static void (*save_one)(void* cfg_value);
static void (*save_str)(void* cfg_value, string new_value);
static void (*cfg_menuOrigin)(uint16_t& x, uint16_t& y);
static bool (*cfg_drawTitle)(const string& title, uint16_t x, uint16_t y, uint16_t w);
static void (*cfg_drawTitleDecor)(uint16_t x, uint16_t y, uint16_t w);
static bool (*cfg_audioPause)();
static void (*cfg_audioResume)();
static void (*cfg_screenDirty)();

static VGA6Bit* vga;
static Font* font;
static unsigned short scrW, scrH;     // Current screen resolution
static uint8_t osd_font_h, osd_font_w;

static uint8_t lang;
static uint8_t* lang_ptr;

static bool prop_font;
static uint8_t prop_digit_w;           // Common width of the digits

static ui_element_colors_t colors;
static ui_style_t style;
static ui_texts_t texts;

// std_window geometry
static uint16_t OSD_W;
static uint16_t OSD_H;
static uint16_t OSD_MARGIN;

static uint8_t menu_level;
static unsigned short menu_curopt;
// Set by a menu action that leaves the menu unable to keep drawing over
// what is on screen. OptionMenu() bails out on it and the emulator's main
// menu closes the OSD.
static bool menu_exit;

static uint8_t cols;                     // Maximum columns
static uint8_t mf_rows;                  // File menu maximum rows
static unsigned short real_rows;         // Real row count
static uint8_t virtual_rows;             // Virtual maximum rows on screen

static uint16_t w;                       // Width in pixels
static uint16_t h;                       // Height in pixels
static uint16_t x;                       // X vertical position
static uint16_t y;                       // Y horizontal position
static uint16_t prev_y[5];               // Y prev. position
static unsigned short menu_prevopt;
static string menu;                      // Menu string
static unsigned short begin_row;         // First real displayed row
static uint8_t focus;                    // Focused virtual row
static uint8_t last_focus;               // To check for changes
static unsigned short last_begin_row;    // To check for changes

static bool menu_saverect;
static unsigned int SaveRectpos;
static uint32_t* SaveRect;
static unsigned int SaveRectCap;         // SaveRect's size, in words

static uint8_t videomode;                // Video mode used by the UI

};

// trim from start (in place)
static inline void ltrim(std::string &s) {
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), [](unsigned char ch) {
        return !std::isspace(ch);
    }));
}

// trim from end (in place)
static inline void rtrim(std::string &s) {
    s.erase(std::find_if(s.rbegin(), s.rend(), [](unsigned char ch) {
        return !std::isspace(ch);
    }).base(), s.end());
}

// trim from both ends (in place)
static inline void trim(std::string &s) {
    rtrim(s);
    ltrim(s);
}

// trim from start (copying)
static inline std::string ltrim_copy(std::string s) {
    ltrim(s);
    return s;
}

// trim from end (copying)
static inline std::string rtrim_copy(std::string s) {
    rtrim(s);
    return s;
}

// trim from both ends (copying)
static inline std::string trim_copy(std::string s) {
    trim(s);
    return s;
}
