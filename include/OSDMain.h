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

#ifndef ESPECTRUM_OSD_H
#define ESPECTRUM_OSD_H

#include "fabgl.h"
#include <string>
#include <algorithm>

#include "ui_rem.h"

using namespace std;

// Defines

// Font of the CPCESP interface: the Amstrad ROM font
#define OSD_FONT_W 8
#define OSD_FONT_H 8

// OSD Interface: the shared mechanism comes from UI_REM, what is here is the CPC's
// The actions shortcuts can run: the order of osdShortCuts (OSDMain.cpp), the
// values of Config::ShortCutKeys. The keys by row: F4 the disks, F5 the tape,
// F7 / F8 with a modifier the CRT centring.
// From 1.0 on these numbers stay: new actions go at the end, and one that goes
// leaves its number unused. They end up stored (the joysticks' actions in the
// keymap blob; the keys too, once they can be edited), and a stored number must
// keep meaning the same action
#define SC_PAUSE 0
#define SC_MAINMENU 1
#define SC_FILEBROWSER 2        // F2: a browser of all files, keeping the type last shown
#define SC_FILEBROWSER2 3       // F3: another one, with a type of its own
#define SC_DRIVE_SELECT 4       // F4: the drive the disk actions (and the browsers' disks) go to
#define SC_DISK_EJECT 5
#define SC_DISK_FLIP 6
#define SC_TAPEPLAY 7
#define SC_TAPE_EJECT 8
#define SC_TAPEBROWSER 9        // The tape's blocks
#define SC_SNAPBROWSER 10       // F6: snapshots only, in a folder of their own
#define SC_QUICKSNAP 11         // F7: a snapshot saved to that folder (OSD::quickSnapshot)
#define SC_OSD_TOGGLE 12
#define SC_VOL_DOWN 13
#define SC_VOL_UP 15
#define SC_HARD_RESET 17
#define SC_ESP32_RESET 18
#define SC_SHOW_HWINFO 19
#define SC_AUDIO_IN 20
#define SC_TURBO 21
#define SC_CRT_HCENTER_MINUS 22
#define SC_CRT_HCENTER_PLUS 23
#define SC_CRT_VCENTER_MINUS 24
#define SC_CRT_VCENTER_PLUS 25
#define SC_BMP_CAPTURE 27
#define SC_CURSORJOY 28
#define SC_HELP 29              // CTRL+F1: the keys (also in the main menu)

// What F7 takes its snapshots' name from (OSD::quickSnapInserted)
#define QSNAP_TAPE 0
#define QSNAP_DISK_A 1      // + the drive

// The OSD bar's background (stats, tape, drives)
#define OSD_BAR_BG CPC_CYAN

class OSD : public UI_REM {

public:

    // OSD
    static void osdInit();
    static void drawStats();
    static void doAction(uint8_t sc); // An SC_* action: from a key bound to it (INPUT_REM) or the board's button
    static void initShortCuts();   // The keys of Config::ShortCutKeys to the actions, and those to INPUT_REM (again when they change)
    static void runMainMenu();
    static void HWInfo();
    static void AboutDlg();
    static bool welcomeScreen(bool about, uint8_t seconds = 0, char* letter = nullptr); // The welcome screen, or the About's (letter: C or I, once the easter egg is found)

    // The drive (0 A, 1 B) the disk shortcuts act on, and where the browsers put a disk
    static uint8_t activeDrive;
    // F7's snapshots: their name comes from the snapshot loaded (quickSnapLoaded), or
    // else from the tape or disk in that went in last (quickSnapInserted, a slot:
    // QSNAP_TAPE, QSNAP_DISK_A + drive); a reset starts a new session
    static void quickSnapshot();
    static void quickSnapLoaded(const string& path);
    static void quickSnapInserted(uint8_t slot);
    static void quickSnapReset();

    // Tape state on the OSD bar (the block browser is UI_REM's list dialog)
    static void drawTapeStats();
    static void drawDiskLeds(bool force = false); // The drives' lights on the OSD bar, every frame
    static void drawZxMode(bool force = false);   // The ZX keyboard's extended mode on the OSD bar, every frame
    static void scrollTapeName(); // Every 10 frames: a tape name that does not fit moves
    static void click();

    static void joystickDialog(uint8_t joynum); // A DB9 joystick's inputs (UI_REM's joyDialog, INPUT_REM)

    static void esp_hard_reset();
    static bool checkDiskSave(int drive); // What was written to the disk(s) saved, or asked about (Offline)

    static char stats_lin1[25]; // "CPU\t00000\tIDL\t00000": fields drawn in columns
    static char stats_lin2[25]; // "FPS\t000.00\tFND\t000.00"

};

#endif // ESPECTRUM_OSD_H
