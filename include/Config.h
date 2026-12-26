/*

ESPectrum, a Sinclair ZX Spectrum emulator for Espressif ESP32 SoC

Copyright (c) 2023, 2024 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]
https://github.com/EremusOne/ZX-ESPectrum-IDF

Based on ZX-ESPectrum-Wiimote
Copyright (c) 2020, 2022 David Crespo [dcrespo3d]
https://github.com/dcrespo3d/ZX-ESPectrum-Wiimote

Based on previous work by Ramón Martinez and Jorge Fuertes
https://github.com/rampa069/ZX-ESPectrum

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

#ifndef Config_h
#define Config_h

#include <stdio.h>
#include <inttypes.h>
#include <string>

using namespace std;

// The boards, as ESPectrum's (Config::Board): told on the first boot (clean
// NVS) and confirmed by the user
#define BOARD_LILYGO 0
#define BOARD_OLIMEX 1
#define BOARD_ESPECTRUM_NOPSRAM 2
#define BOARD_ESPECTRUM_PSRAM 3
#define BOARD_ESPECTRUMPLUS 4
#define BOARD_ROBGO_MONO 5
#define BOARD_ROBGO_STEREO 6
#define BOARD_UNSET 0xFF // Not detected yet: clean NVS

// What a short press of the board's button does (Config::rst_btn_action). The
// CPC has no NMI, so ESPectrum's NMI action is pause here. A long press is
// always an ESP32 reset, as in ESPectrum: the way back from anything.
#define RST_ACTION_RESET 0
#define RST_ACTION_PAUSE 1
#define RST_ACTION_OSD 2
#define RST_ACTION_MENU 3

class Config
{
public:

    static void load();
    static void save();
    static void save(string value);

    static void requestMachine(string newArch, string newRomSet);

    static string   arch;
    static string   romSet;
    static string   pref_arch;
    static string   ram_file;
    static string   last_ram_file;
    static bool     slog_on;
    static bool     aspect_16_9;
    static uint8_t  lang;
    static bool     flashload;
    static bool     tape_player;
    static uint8_t  videomode;  // programVidmodes (Video.cpp): 0-2 VGA 60 Hz, 3-5 VGA 50 Hz, 6-8 CRT, 9 VGA 576p
    static uint8_t  crtcType;   // CRTC 6845 type: 0 (HD6845S/UM6845) or 1 (UM6845R)
    static uint8_t  egg;        // The credits' easter egg: 0 not found yet, 1 found (the About offers it)
    static uint8_t  romLang;    // OS and BASIC ROMs: 0 English, 1 Spanish, 2 French (the 664 has English only)
    static uint8_t  dosRom;     // Disc ROM in slot 7 of the 664/6128: 0 AMSDOS 0.5, 1 ParaDOS 1.2
    static uint8_t  ramExp;     // Dk'tronics RAM expansion: 0 none (64K the 464/664, 128K the 6128), 1 128K, 2 320K, 3 576K
    static uint8_t  cartMode;   // Cartridge in the expansion port (Cartridge.h): 0 none, 1 boots from slot 0, 2 from slot 31, 3 no boot
    static string   cartFile;   // Its .rom file, as a path from the SD card's mount point
    static uint8_t  diskWrite;  // What the CPC writes to a disk: 0 Auto, to the SD card as it goes; 1 Offline, saved when asked
    static bool     diskFast;   // Disk not emulated in real time (UPD765_REM rvmUpd765SetFast)
    static uint8_t  osd_fdcard; // File info card: 0 floating, 1 fixed below the file browser
    static bool     tapeAutoload; // ENTER on a tape in the browser resets and types RUN" (SHIFT+ENTER only inserts)
    static uint8_t  loadMonitor; // Loading heard on the speaker: bit 1 tape files (bit 0: audio in, to come)
    static uint8_t  FbrowserType[2]; // File type last shown by the F2 and F3 browsers
    static uint8_t  ps2_dev2;
    static uint8_t  mouse;      // The CPC mouse the PS/2 mouse is: 0 none, 1 AMX Mouse, 2 SYMBiFACE II (CPCMouse.h)
    static uint8_t  mousedpi;   // 0 -> 25 dpi, 1 -> 50, 2 -> 100, 3 -> 200, as ESPectrum's
    static bool CursorAsJoy;
    static int8_t CenterH;
    static int8_t CenterV;

    static string   SNA_Path;      // The F6 browser's folder (DISK_QSNFILE), where F7 saves: kept

    static bool scanlines;      // VGA modes: every other line black (CRT look), applied on boot
    static bool csync;          // CRT modes: composite sync on the hsync pin, vsync pin high (VGA::compositeSync), applied on boot
    static uint8_t render;
    // Mode 2 dot pairs shown as one colour (GateArray::remake_mode2_*). Read when the
    // mode 2 LUT is rebuilt: a change at run time marks it pending (Options_Mode2Blend)
    static bool mode2Blend320;  // At 384/400 px, on by default: a pixel holds two dots, without it one is lost
    static bool mode2Blend640;  // At 720/768 px, off by default: every dot has its pixel, the blend blurs mode 2 text

    static bool StartMsg;

    static uint8_t ps2reset;
    static uint8_t ps2fastreset;

    static int8_t volume;

    static bool AudioInMode;
    static uint8_t AudioInGPIO;
    static uint8_t AudioInSR; // 0 -> Low, 1 -> Medium, 2 -> High

    static uint8_t ayConfig;  // The PSG's output: 0 mono, 1 ABC, 2 ACB stereo (stereo boards only)

    static uint8_t rst_button;     // GPIO of the button on a board whose pins are not fixed, 0 none
    static uint8_t rst_btn_action; // RST_ACTION_*, what a short press of the board's button does

    static size_t psram_size;   // KB, read at every boot
    static uint8_t Board;       // BOARD_UNSET until the user confirms the detected one
    static uint8_t McpClkRate;  // ESPectrum+ keyboard's I2C clock: (n + 1) x 100 kHz
    static uint8_t ShortCutKeys[36]; // The action (SC_*) of F1-F12, SHIFT+F1-F12, CTRL+F1-F12; SC_NOACTION none

    // What sets the video modes apart: the 15 kHz ones, and the 720/768 wide ones
    // (their frame buffer takes so much SRAM that RAM bank 0 goes to PSRAM)
    static bool videoCRT() { return videomode >= 6 && videomode <= 8; }
    static bool videoHiRes() { return videomode == 2 || videomode == 5 || videomode == 8 || videomode == 9; }

    // What sets the boards apart, for the code that depends on it
    static bool boardOnePS2() { return Board == BOARD_ESPECTRUM_NOPSRAM || Board == BOARD_ESPECTRUM_PSRAM || Board == BOARD_ESPECTRUMPLUS; }
    static bool boardStereo() { return Board == BOARD_ESPECTRUMPLUS || Board == BOARD_ROBGO_STEREO; }
    static bool boardSDMiso35() { return Board == BOARD_OLIMEX || Board == BOARD_ESPECTRUMPLUS || Board == BOARD_ROBGO_STEREO; }
    // Audio input and button wired to fixed GPIOs: no GPIO menu for either
    static bool boardFixedPins() { return Board == BOARD_ESPECTRUMPLUS || Board == BOARD_ROBGO_MONO || Board == BOARD_ROBGO_STEREO; }
    // GPIO of the board's button, 0 where there is none. Derived on the boards
    // whose pins are fixed, so a firmware update brings it to an NVS that
    // predates this; the user's (rst_button) on the rest, where a button wired
    // by hand is common on a Lilygo build
    static uint8_t rstButtonPin() { return !boardFixedPins() ? rst_button :
                                           Board == BOARD_ESPECTRUMPLUS ? 34 : 36; }
    // Boards with free input-only pads (GPI34, GPI39) where a button can be
    // wired by hand. The ESPectrum boards have their membrane keyboard, and
    // their spare pins are the second PS/2's
    static bool boardButtonSelectable() { return Board == BOARD_LILYGO || Board == BOARD_OLIMEX; }
    static const char *boardName(uint8_t board);
    static void boardDefaults(uint8_t board);

    // The version that last ran with these settings (EMU_VERSION_CODE), for
    // update decisions: 0 for none (clean NVS, or a firmware before versions
    // were kept). firstBoot: no settings at all (clean NVS, factory reset).
    // checkVersion() after load() finds them, and keeps the version running.
    static uint32_t prevVersion;
    static bool firstBoot;
    static void checkVersion();

    // The user's input changes (INPUT_REM): one blob, "keymap",
    // read after INPUT_REM::init and written when they change
    static void loadKeymap();
    static void saveKeymap();

};

#endif // Config.h