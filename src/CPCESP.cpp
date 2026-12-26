/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

Copyright (c) 2024-26 Víctor Iborra [Eremus]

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

#include <stdio.h>
#include <string>

#include "CPCESP.h"
#include "Snapshot.h"
#include "Config.h"
#include "FileUtils.h"
#include "OSDMain.h"
#include "Ports.h"
#include "MemESP.h"
#include "cpuESP.h"
#include "Video.h"
#include "messages.h"
#include "Tape.h"
#include "Z80_JLS/z80.h"
#include "pwm_audio.h"

#include "fabgl.h"
#include "ZXKeyb.h"
#include "input_rem.h"
#include "MCPKeyb.h"
#include "CPCMouse.h"
#include "Cartridge.h"
#include "nvs_flash.h"
#include "AudioIn.h"
#include "upd765/dsk_loader.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/timer.h"
#include "soc/timer_group_struct.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_spi_flash.h"

using namespace std;

uint8_t CPCESP::model;

uint8_t CPCESP::cpckeys[17] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

// Typed keys (CPCESP::autoType)
static string autoTypeText;
static size_t autoTypePos = 0;
static uint16_t autoTypeWait = 0;
static uint8_t autoTypeKey = INPUT_NONE;   // The CPC key held (INPUT_REM), INPUT_NONE between keys
static bool autoTyping = false;

// Line and bit of a character in the CPC's keyboard matrix, and SHIFT. From the
// key tables of the lower ROM in use, so the Spanish and the French (AZERTY)
// keyboards type it too: 80 keys without SHIFT, then 80 with it, lines 2 to 8
// searched. Capitals come with SHIFT, as RUN" is typed by CTRL+ENTER (Skate
// Crazy's side B checks the line typed for it); small letters without
static bool cpcKeyFor(char ch, int8_t& line, int8_t& bit, bool& shift) {
    static const uint16_t keyTable[3] = { 0x1D69, 0x1EEF, 0x1EEF }; // 464, 664, 6128
    const uint8_t* t = MemESP::lorom + keyTable[CPCESP::model];
    const uint8_t c = ch == '\n' ? 0x0D : (uint8_t) ch;
    for (int s = 0; s < 2; s++, t += 80)
        for (int i = 16; i < 72; i++)
            if (t[i] == c) { line = i >> 3; bit = i & 7; shift = s; return true; }
    return false;
}

// The character a CPC key types, from the same key tables: without SHIFT, with
// it, with CONTROL. Only what the interface can show and a file name can hold
// (0x20-0x7E): not the control codes, the function keys' tokens or the CPC's
// graphics
static int cpcKeyChar(uint8_t key, bool shift, bool ctrl) {
    static const uint16_t keyTable[3] = { 0x1D69, 0x1EEF, 0x1EEF }; // 464, 664, 6128
    const uint8_t c = MemESP::lorom[keyTable[CPCESP::model] + (ctrl ? 160 : shift ? 80 : 0) + key];
    return c >= 0x20 && c < 0x7F ? c : 0;
}

void CPCESP::autoType(const string& text, uint16_t delay) {
    autoTypeText = text;
    autoTypePos = 0;
    autoTypeWait = delay;
    INPUT_REM::press(autoTypeKey, false);
    autoTypeKey = INPUT_NONE;
    autoTyping = true;
}

// One frame of typing: a key is held 2 frames and released 2
static void __attribute__((noinline)) autoTypeFrame() {

    if (autoTypeWait) { autoTypeWait--; return; }

    if (autoTypeKey != INPUT_NONE) { // Release
        INPUT_REM::press(autoTypeKey, false);
        autoTypeKey = INPUT_NONE;
        autoTypeWait = 1;
        return;
    }

    while (autoTypePos < autoTypeText.length()) {
        const char ch = autoTypeText[autoTypePos++];
        if (ch == '\x01') { autoTypeWait = 14; return; }
        int8_t line, bit;
        bool shift;
        if (cpcKeyFor(ch, line, bit, shift)) { // Press, with SHIFT through INPUT_REM's modifier A
            autoTypeKey = (line << 3 | bit) + (shift ? INPUT_WITH_A : 0);
            INPUT_REM::press(autoTypeKey, true);
            autoTypeWait = 1;
            return;
        }
    }

    autoTyping = false;

}

void rebuildmem() {
    MemESP::read_ram[0]=MemESP::lorom;
    MemESP::read_ram[1]=MemESP::ram_array[0] + 0x4000;
    MemESP::read_ram[2]=MemESP::ram_array[0] + 0x8000;
    MemESP::read_ram[3]=MemESP::ram_array[0] + 0xc000;
    MemESP::write_ram[0]=MemESP::ram_array[0];
    MemESP::write_ram[1]=MemESP::ram_array[0] + 0x4000;
    MemESP::write_ram[2]=MemESP::ram_array[0] + 0x8000;
    MemESP::write_ram[3]=MemESP::ram_array[0] + 0xc000;
}

void initz80() {

for (int i=0;i<MemESP::ramBlocks;i++)
    memset(MemESP::ram_array[i],1,0x10000);

rebuildmem();

}

// OS and BASIC by model and Config::romLang (0 English, 1 Spanish, 2 French). The 664 has English only,
// and the Spanish 464 runs the English BASIC 1.0
static const unsigned char *const roms[3][3][2] = {
    { { gb_rom_464_0, gb_rom_464_1 }, { gb_rom_464_0_es, gb_rom_464_1 }, { gb_rom_464_0_fr, gb_rom_464_1_fr } },
    { { gb_rom_664_0, gb_rom_664_1 }, { gb_rom_664_0, gb_rom_664_1 }, { gb_rom_664_0, gb_rom_664_1 } },
    { { gb_rom_6128_0, gb_rom_6128_1 }, { gb_rom_6128_0_es, gb_rom_6128_1_es }, { gb_rom_6128_0_fr, gb_rom_6128_1_fr } },
};

// The disc ROM in slot 7 by model and Config::dosRom: none in the 464
static const unsigned char* discRom(uint8_t model) {
    if (!model) return NULL;
    return Config::dosRom == 1 ? gb_rom_parados_1_2 : gb_rom_amsdos;
}

// Whether the ROMs in use are not the ones Config::romLang and Config::dosRom select
// for the model: a ROM language or a disc ROM chosen in the interface, waiting for
// its reset
bool CPCESP::romsOutdated() {
    const uint8_t lang = Config::romLang > 2 ? 0 : Config::romLang;
    return MemESP::lorom != roms[model][lang][0] || MemESP::hirom[0] != roms[model][lang][1]
        || MemESP::hirom[7] != discRom(model);
}

void loadroms2FlashModel() {

uint8_t lang = Config::romLang > 2 ? 0 : Config::romLang;
MemESP::lorom = (unsigned char*)roms[CPCESP::model][lang][0];
MemESP::hirom[0] = (unsigned char*)roms[CPCESP::model][lang][1];

MemESP::hirom[7] = (unsigned char *) discRom(CPCESP::model); // Disc ROM only in 664/6128

CPCESP::gate_array_chip.ramconfigBefore= 255; //force bank switch
MemESP::curhromBefore= 255;

}

void resetz80() {

for (int i=0;i<MemESP::ramBlocks;i++)
    memset(MemESP::ram_array[i],0,0x10000); //65536 64 KB

MemESP::loromena=1;
MemESP::hiromena=0;

Ports::output(0x7fff, 0xC0);

}

//=======================================================================================
// KEYBOARD
//=======================================================================================
fabgl::PS2Controller CPCESP::PS2Controller;
bool CPCESP::ps2kbd = false;
bool CPCESP::ps2kbd2 = false;
bool CPCESP::ps2mouse = false;

// CPC Keyboard info: https://www.cpcwiki.eu/index.php/Programming:Keyboard_scanning
//
// English table
//
// Line/Bit	7           6	            5	            4	            3	            2	            1	            0
//  &40	    FDot	    ENTER	        F3	            F6	            F9	            CURDOWN	        CURRIGHT	    CURUP
//  &41	    F0	        F2	            F1	            F5	            F8	            F7	            COPY	        CURLEFT
//  &42	    CONTROL	    \`	            SHIFT	        F4	            ]}	            RETURN	        [{	            CLR
//  &43	    .>	        /?	            :*	            ;+	            P	            @¦	            -=	            ^£
//  &44	    ,<	        M	            K           	L           	I	            O	            9)	            0_
//  &45	    SPACE	    N	            J	            H           	Y           	U           	7'          	8(
//  &46	    V	        B / Joy2Fire3	F / Joy2Fire2	G / Joy2Fire1   T / Joy2Right	R / Joy2Left	5% / Joy2Down	6& /Joy2Up
//  &47	    X	        C	            D	            S	            W           	E           	3#          	4$
//  &48	    Z	        CAPSLOCK	    A	            TAB         	Q           	ESC         	2"          	1!
//  &49	    DEL	        Joy1Fire3	    Joy1Fire2	    Joy1Fire1	    Joy1Right	    Joy1Left	    Joy1Down	    Joy1Up

// PS/2 key id (INPUT_REM) -> CPC key, line * 8 + bit (0xFF none).
// Generated from the VK-indexed table it replaced, through fabgl's US layout:
// the same keys as before, but by physical key, so SHIFT, NUMLOCK and CAPSLOCK
// no longer change where a key goes (the keypad gives f0-f9 with NUMLOCK off
// too) and the ISO key, by left SHIFT, is the US backslash key. RALT and RGUI
// are fire 1 and 2 (left ALT and GUI, which mirrored them, give nothing: a remap
// can put them back); the cursor keys as CursorAsJoy off leaves them.
static const uint8_t cpcDefPS2[256] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x44, 0x16, 0xFF,  // 00
    0xFF, 0xFF, 0x15, 0xFF, 0x17, 0x43, 0x40, 0xFF, 0xFF, 0xFF, 0x47, 0x3C, 0x45, 0x3B, 0x41, 0xFF,  // 10
    0xFF, 0x3E, 0x3F, 0x3D, 0x3A, 0x38, 0x39, 0xFF, 0xFF, 0x2F, 0x37, 0x35, 0x33, 0x32, 0x31, 0xFF,  // 20
    0xFF, 0x2E, 0x36, 0x2C, 0x34, 0x2B, 0x30, 0xFF, 0xFF, 0xFF, 0x26, 0x2D, 0x2A, 0x29, 0x28, 0xFF,  // 30
    0xFF, 0x27, 0x25, 0x23, 0x22, 0x20, 0x21, 0xFF, 0xFF, 0x1F, 0x1E, 0x24, 0x1D, 0x1B, 0x19, 0xFF,  // 40
    0xFF, 0xFF, 0x1C, 0xFF, 0x1A, 0x18, 0xFF, 0xFF, 0x46, 0x15, 0x12, 0x11, 0xFF, 0x13, 0xFF, 0xFF,  // 50
    0xFF, 0x13, 0xFF, 0xFF, 0xFF, 0xFF, 0x4F, 0xFF, 0xFF, 0x0D, 0xFF, 0x14, 0x0A, 0xFF, 0xFF, 0xFF,  // 60
    0x0F, 0x07, 0x0E, 0x0C, 0x04, 0x0B, 0x42, 0xFF, 0xFF, 0xFF, 0x05, 0xFF, 0xFF, 0x03, 0xFF, 0xFF,  // 70
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  // 80
    0xFF, 0x4C, 0xFF, 0xFF, 0x17, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  // 90
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x4D, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x09,  // A0
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  // B0
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  // C0
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x06, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  // D0
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x09, 0xFF, 0x08, 0xFF, 0xFF, 0xFF, 0xFF,  // E0
    0xFF, 0x10, 0x02, 0xFF, 0x01, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  // F0
};

// Joystick input (INPUT_REM: left, right, up, down, start, mode, A, B, C, X, Y,
// Z) -> CPC key. Joystick 1 is the CPC's joystick 0 (line 9), joystick 2 its
// joystick 1 (line 6, shared with 6 5 R T G F B as on the real machine); A, B
// and C are fire 1, 2 and 3, as RALT, RGUI and the Menu key with cursor keys
// as joystick
static const uint8_t cpcDefJOY[INPUT_JOY_INPUTS] = {
    0x4A, 0x4B, 0x48, 0x49, 0xFF, 0xFF, 0x4C, 0x4D, 0x4E, 0xFF, 0xFF, 0xFF,
    0x32, 0x33, 0x30, 0x31, 0xFF, 0xFF, 0x34, 0x35, 0x36, 0xFF, 0xFF, 0xFF,
};

// The CPC's SHIFT and CONTROL, the modifiers a table entry can add
#define CPC_KEY_SHIFT   0x15    // Line 2, bit 5
#define CPC_KEY_CONTROL 0x17    // Line 2, bit 7

// INPUT_REM's overlay: cursor keys as joystick 0
#define OVERLAY_CURSORJOY 0

// Fire 3 on the Menu key, next to the fire buttons RALT and RGUI: it is COPY
// with the overlay off (the Amstrad Mini's COPY sends it; PC keyboards have
// COPY on End too)
static const input_entry_t cursorJoy[] = {
    { 0xEB, 0x4A }, { 0xF4, 0x4B }, { 0xF5, 0x48 }, { 0xF2, 0x49 },  // Left, right, up, down: line 9 bits 2, 3, 0, 1
    { 0xAF, 0x4E },                                                  // Menu: fire 3, line 9 bit 6
};

// A CPC key down or up (INPUT_REM counts the sources holding it)
static void cpcKeyChange(uint8_t key, bool down) {
    bitWrite(CPCESP::cpckeys[key >> 3], key & 7, !down);
}

// The ZX keyboard (the ESPectrum's membrane, the ESPectrum+'s MCP23017) as the
// CPC's: INPUT_REM's ZX layers, 40 keys each (key = row * 5 + column of
// ZXKeyb::ZXcols). 0xFE: as the base layer, with CS and SS as keys; 0xFF:
// nothing. +0x50: with SHIFT.
// - Base: the keys of the same name; CS is SHIFT, SS alone gives nothing.
// - CS: SHIFT with every key, as on the CPC, except the cursors on 5-8, CAPS
//   LOCK on 1, CLR on 9, DEL on 0 and ESC on SPACE (BREAK on the Spectrum; the
//   firmware types SHIFT + SPACE as a plain space).
// - SS: the characters printed on the Spectrum's keys that the CPC has, its
//   symbols and the 128's E mode ones ([ ] { } \ | on Y U F G D S), typed with
//   the CPC's keys (UK layout); and on keys with none, COPY (SPACE), TAB (I, AT
//   on the Spectrum) and the small ENTER (ENTER).
// - CS + SS: nothing; held with a key they open the interface (zxKeyboard),
//   pressed and released alone they switch INPUT_REM's extended mode (an E on
//   the OSD bar).
// - E, the extended mode: 5-8 move the copy cursor (SHIFT + cursors) and SPACE
//   is COPY, and the mode stays on while they are used; any other key ends it,
//   plain once those were used, or else with CONTROL, as on the CPC (E, then SS
//   + ENTER, is RUN"; E, then CS + 5, is CONTROL + left).
static const uint8_t cpcDefZX[200] = {
    // Base     CS    Z     X     C     V  |  A     S     D     F     G
                0x15, 0x47, 0x3F, 0x3E, 0x37,   0x45, 0x3C, 0x3D, 0x35, 0x34,
    //          Q     W     E     R     T  |  1     2     3     4     5
                0x43, 0x3B, 0x3A, 0x32, 0x33,   0x40, 0x41, 0x39, 0x38, 0x31,
    //          0     9     8     7     6  |  P     O     I     U     Y
                0x20, 0x21, 0x28, 0x29, 0x30,   0x1B, 0x22, 0x23, 0x2A, 0x2B,
    //          ENTER L     K     J     H  |  SPACE SS    M     N     B
                0x12, 0x24, 0x25, 0x2D, 0x2C,   0x2F, 0xFF, 0x26, 0x2E, 0x36,
    // CS
                0xFE, 0xFE, 0xFE, 0xFE, 0xFE,   0xFE, 0xFE, 0xFE, 0xFE, 0xFE,
    //                                       |  CAPS                    LEFT
                0xFE, 0xFE, 0xFE, 0xFE, 0xFE,   0x46, 0xFE, 0xFE, 0xFE, 0x08,
    //          DEL   CLR   RIGHT UP    DOWN
                0x4F, 0x10, 0x01, 0x00, 0x02,   0xFE, 0xFE, 0xFE, 0xFE, 0xFE,
    //                                       |  ESC
                0xFE, 0xFE, 0xFE, 0xFE, 0xFE,   0x42, 0xFE, 0xFE, 0xFE, 0xFE,
                0xFF, 0x1D, 0x68, 0x6E, 0x1E,   0xFF, 0x6A, 0x16, 0x61, 0x63,
    //                            <     >  |  !     @     #     $     %
                0xFF, 0xFF, 0xFF, 0x77, 0x6F,   0x90, 0x1A, 0x89, 0x88, 0x81,
    //          _     )     (     '     &  |  "     ;     TAB   ]     [
                0x70, 0x71, 0x78, 0x79, 0x80,   0x91, 0x1C, 0x44, 0x13, 0x11,
    //          ENTER =     +     -     ^  |  COPY        .     ,     *
                0x06, 0x69, 0x6C, 0x19, 0x18,   0x09, 0xFF, 0x1F, 0x27, 0x6D,
    // CS + SS
                0xFF, 0xFF, 0xFF, 0xFF, 0xFF,   0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                0xFF, 0xFF, 0xFF, 0xFF, 0xFF,   0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                0xFF, 0xFF, 0xFF, 0xFF, 0xFF,   0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                0xFF, 0xFF, 0xFF, 0xFF, 0xFF,   0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    // E: the copy cursor (SHIFT + cursors) and COPY; 0xFE, the keys that end it
                0xFE, 0xFE, 0xFE, 0xFE, 0xFE,   0xFE, 0xFE, 0xFE, 0xFE, 0xFE,
    //                                       |                          S+LEFT
                0xFE, 0xFE, 0xFE, 0xFE, 0xFE,   0xFE, 0xFE, 0xFE, 0xFE, 0x58,
    //                      S+RGT S+UP  S+DOWN
                0xFE, 0xFE, 0x51, 0x50, 0x52,   0xFE, 0xFE, 0xFE, 0xFE, 0xFE,
    //                                       |  COPY
                0xFE, 0xFE, 0xFE, 0xFE, 0xFE,   0x09, 0xFE, 0xFE, 0xFE, 0xFE,
};

// The interface's exceptions: COPY on the Amstrad Mini (the PC's menu key, E0
// 2F) is ENTER everywhere in the interface
static const input_ui_t cpcDefUI[] = {
    { INPUT_SRC_PS2, 0xAF, fabgl::VK_RETURN },
};

// CS + SS + a key: the interface, as ESPectrum's. Each on the action of a PS/2
// key with its modifiers, so that 1-0, Q and W follow the F-key slots the user
// gave (bindActions); VK_PAUSE and VK_PRINTSCREEN are fixed keys.
struct zx_action_t { uint8_t key; fabgl::VirtualKey vk; bool ctrl, shift; };
static const zx_action_t zxActions[] = {
    { 15, fabgl::VK_F1, 0, 0 }, { 16, fabgl::VK_F2, 0, 0 }, { 17, fabgl::VK_F3, 0, 0 },  // 1 2 3
    { 18, fabgl::VK_F4, 0, 0 }, { 19, fabgl::VK_F5, 0, 0 }, { 24, fabgl::VK_F6, 0, 0 },  // 4 5 6
    { 23, fabgl::VK_F7, 0, 0 }, { 22, fabgl::VK_F8, 0, 0 }, { 21, fabgl::VK_F9, 0, 0 },  // 7 8 9
    { 20, fabgl::VK_F10, 0, 0 }, { 10, fabgl::VK_F11, 0, 0 }, { 11, fabgl::VK_F12, 0, 0 }, // 0 Q W
    { 25, fabgl::VK_PAUSE, 0, 0 },                                                         // P: pause
    { 27, fabgl::VK_F1, 0, 1 }, { 34, fabgl::VK_F1, 1, 0 },                                // I: hardware info, H: help
    {  8, fabgl::VK_F2, 1, 0 },                                                            // F: turbo
    { 31, fabgl::VK_F2, 0, 1 },                                                            // L: audio in
    {  1, fabgl::VK_F7, 0, 1 }, {  2, fabgl::VK_F8, 0, 1 },                                // Z X: CRT H centre
    {  3, fabgl::VK_F7, 1, 0 }, {  4, fabgl::VK_F8, 1, 0 },                                // C V: CRT V centre
    { 12, fabgl::VK_F4, 0, 1 }, { 13, fabgl::VK_F4, 1, 0 },                                // E R: eject, turn over the disk
    { 14, fabgl::VK_F5, 1, 0 }, { 28, fabgl::VK_F5, 0, 1 },                                // T U: tape blocks, eject the tape
    { 39, fabgl::VK_PRINTSCREEN, 0, 0 },                                                   // B: BMP capture
};

#define ZX_KEY_L 31

static inline bool zxDown(const uint8_t cols[8], int k) {
    return !(cols[k / 5] & (1 << (k % 5)));
}

// The keys of the interface's actions to INPUT_REM: each action of the table
// on the PS/2 key UI_REM gave it (the slots of Config::ShortCutKeys, the fixed
// keys), and the ZX keyboard's CS + SS + key on the action of its PS/2 key.
// Again whenever the slots change (OSD::initShortCuts).
void CPCESP::bindActions() {

    if (!OSD::shortcuts) return;
    const std::vector<ui_shortcut_t>& t = *OSD::shortcuts;

    input_bind_t b[INPUT_BINDS];
    int n = 0;

    for (size_t a = 0; a < t.size() && n < INPUT_BINDS; a++) {
        const uint8_t id = INPUT_REM::ps2IdOf(t[a].key);
        if (id != INPUT_NONE) b[n++] = { INPUT_SRC_PS2, t[a].modifier, id, (uint8_t) a };
    }

    for (const auto& z : zxActions) {
        const ui_shortcut_t* sc = OSD::shortCut(z.vk, z.ctrl, z.shift);
        if (sc && n < INPUT_BINDS)
            b[n++] = { INPUT_SRC_ZX, INPUT_ZX_LAYER_CS | INPUT_ZX_LAYER_SS, z.key, (uint8_t) (sc - &t[0]) };
    }

    INPUT_REM::setBinds(b, n);

}

// Once a frame, from processKeyboard: the matrix the audio task scanned, to the
// interface (CS + SS + a key just pressed) or to the CPC (INPUT_REM)
static void __attribute__((noinline)) zxKeyboard() {

    static uint8_t prev[8] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    uint8_t cols[8];
    memcpy(cols, ZXKeyb::ZXcols, sizeof(cols));     // The audio task writes it, on the other core

    // Audio in on the ESPectrum's EAR (GPIO3, the keyboard's column 0): the
    // column is not read and CS with it, so SS + L switches the audio in, as
    // in ESPectrum
    const bool col0Audio = Config::AudioInMode && Config::AudioInGPIO == KM_COL_0;

    // The keys bound to actions (INPUT_REM, bindActions); SS + L is fixed
    int action = INPUT_REM::zxAction(cols);
    if (action == INPUT_NO_ACTION && col0Audio && zxDown(cols, INPUT_ZX_SS)
        && zxDown(cols, ZX_KEY_L) && !zxDown(prev, ZX_KEY_L))
        action = SC_AUDIO_IN;

    memcpy(prev, cols, sizeof(prev));

    if (action != INPUT_NO_ACTION) {
        ZXKeyb::holdOff = true;     // The interface ignores this keyboard until its keys are up
        const int64_t osd_start = esp_timer_get_time();
        OSD::doAction(action);
        // The keys held go up, and stay out of the CPC until released (INPUT_REM)
        CPCESP::afterOSD(osd_start);
        return;
    }

    INPUT_REM::zxScan(cols);

}

//=======================================================================================
// AUDIO
//=======================================================================================
uint8_t* CPCESP::audioBuffer = nullptr;
int CPCESP::audioChannels = 1;

AY8910 CPCESP::AY_chip;
uint8_t CPCESP::SamplebufAY_L[ESP_AUDIO_SAMPLES_48] = { 0 };
uint8_t* CPCESP::SamplebufAY_R = nullptr;

// What the PSG's port A reads as an input: the keyboard matrix's line (the PPI's
// port C bits 3-0)
IRAM_ATTR static uint8_t psgPortA(void*) {
    return CPCESP::cpckeys[Ports::keyboardLine];
}

// The same with the AMX Mouse: its pulses and buttons join the joystick 0 on line 9 (both
// active low). Only set while the AMX Mouse is on, so the other case reads as it did
IRAM_ATTR static uint8_t psgPortAAmx(void*) {
    const uint8_t line = Ports::keyboardLine;
    return line == 9 ? CPCESP::cpckeys[9] & CPCMouse::amxRead() : CPCESP::cpckeys[line];
}

// The PSG: its 1 MHz clock, the output's rate, its channels (ABC or ACB only with
// the right channel's buffer, a stereo board) and the keyboard on its port A
void CPCESP::ayConfigure() {
    ay_config_t c = {};
    c.chip_clock = 1000000;
    c.sample_rate = Audio_freq;
    c.mix = Config::ayConfig;
    c.buf_l = SamplebufAY_L;
    c.buf_r = SamplebufAY_R;
    c.read_port_a = CPCMouse::amx ? psgPortAAmx : psgPortA;
    AY_chip.configure(c);
    audioChannels = (Config::ayConfig && SamplebufAY_R) ? 2 : 1;
}

void CPCESP::audioClear() {
    memset(overSamplebuf, 0, ESP_AUDIO_SAMPLES_48 * sizeof(uint32_t));
    memset(audioBuffer, 0, ESP_AUDIO_SAMPLES_48 * (SamplebufAY_R ? 2 : 1));
    memset(SamplebufAY_L, 0, ESP_AUDIO_SAMPLES_48);
    if (SamplebufAY_R) memset(SamplebufAY_R, 0, ESP_AUDIO_SAMPLES_48);
}
uint32_t* CPCESP::overSamplebuf;

signed char CPCESP::aud_volume = ESP_VOLUME_DEFAULT;

uint32_t CPCESP::audbufcnt = 0;
uint32_t CPCESP::audbufcntover = 0;
uint32_t CPCESP::faudbufcnt = 0;
uint32_t CPCESP::audbufcntAY = 0;
uint32_t CPCESP::faudbufcntAY = 0;
int CPCESP::lastaudioBit = 0;
int CPCESP::faudioBit = 0;
int CPCESP::samplesPerFrame;
bool CPCESP::AY_emu = false;
int CPCESP::Audio_freq;
unsigned char CPCESP::audioSampleDivider;
QueueHandle_t audioTaskQueue;
TaskHandle_t CPCESP::audioTaskHandle;
uint8_t *param;

//=======================================================================================
// TAPE OSD
//=======================================================================================


//=======================================================================================
// ARDUINO FUNCTIONS
//=======================================================================================

#define NOP() {for(int i=0;i<1000;i++){}}

IRAM_ATTR void delayMicroseconds(int64_t us)
{
    int64_t m = esp_timer_get_time();
    if(us){
        int64_t e = (m + us);
        if(m > e){ //overflow
            while(esp_timer_get_time() > e){
                NOP();
            }
        }
        while(esp_timer_get_time() < e){
            NOP();
        }
    }
}

//=======================================================================================
// TIMING / SYNC
//=======================================================================================

double CPCESP::totalseconds = 0;
double CPCESP::totalsecondsnodelay = 0;
int64_t CPCESP::target;
int CPCESP::sync_cnt = 0;
volatile bool CPCESP::VID_vsync = false;
int64_t CPCESP::ts_start;
int64_t CPCESP::elapsed;
int64_t CPCESP::idle;
uint8_t CPCESP::ESP_delay = 1;
int CPCESP::ESPoffset = 0;

//=======================================================================================
// LOGGING / TESTING
//=======================================================================================

extern Font Font8x8;

void showMemInfo(const char* caption = "ZX-CPCESP-IDF") {

multi_heap_info_t info;

heap_caps_get_info(&info, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); // internal RAM, memory capable to store data or to create new task
printf("=========================================================================\n");
printf(" %s - Mem info:\n",caption);
printf("-------------------------------------------------------------------------\n");
printf("Total currently free in all non-continues blocks: %d\n", info.total_free_bytes);
printf("Minimum free ever: %d\n", info.minimum_free_bytes);
printf("Largest continues block to allocate big array: %d\n", info.largest_free_block);
printf("Heap caps get free size (MALLOC_CAP_8BIT): %d\n", heap_caps_get_free_size(MALLOC_CAP_8BIT));
printf("Heap caps get free size (MALLOC_CAP_32BIT): %d\n", heap_caps_get_free_size(MALLOC_CAP_32BIT));
printf("Heap caps get free size (MALLOC_CAP_INTERNAL): %d\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
printf("=========================================================================\n\n");

}

//=======================================================================================
// BOOT KEYBOARD
//=======================================================================================
// The MCP23017's I2C driver installed (detectBoard or bootKeyboard): once a boot
static bool mcpSetUp = false;

void CPCESP::bootKeyboard() {

    // The board's own keyboard is read too (ZX membrane on the ESPectrum, MCP23017 on
    // the ESPectrum+), so that a board with no PS/2 keyboard can be recovered
    uint8_t boardKbd = 0;
    if (Config::Board == BOARD_ESPECTRUM_NOPSRAM || Config::Board == BOARD_ESPECTRUM_PSRAM) {
        ZXKeyb::setup();
        boardKbd = 1;
    } else if (Config::Board == BOARD_ESPECTRUMPLUS) {
        if (!mcpSetUp) { MCPKeyb::setup(); mcpSetUp = ZXKeyb::Exists == 2; }
        if (mcpSetUp) boardKbd = 2;
    }
    ZXKeyb::Exists = 0; // Set after the boot keys, which read it themselves

    auto Kbd = PS2Controller.keyboard();
    fabgl::VirtualKeyItem NextKey;
    int i = 0;
    string s = "99"; // '9': no key yet

    for (; i < 200; i++) {

        if (boardKbd) {

            if (boardKbd == 1) ZXKeyb::process(); else MCPKeyb::process();

            if (ZXKBD_0) s[0] = '0';
            else if (ZXKBD_1) s[0] = '1';
            else if (ZXKBD_2) s[0] = '2';
            else if (ZXKBD_3) s[0] = '3';
            else if (ZXKBD_4) s[0] = '4';

            if (ZXKBD_Q) s[1] = 'Q';
            else if (ZXKBD_W) s[1] = 'W';
            else if (ZXKBD_E) s[1] = 'E';
            else if (ZXKBD_Z) s[1] = 'Z';

        }

        while (Kbd->virtualKeyAvailable()) {

            bool r = Kbd->getNextVirtualKey(&NextKey);

            if (r && NextKey.down) {

                switch (NextKey.vk) {
                    case fabgl::VK_0:
                        s[0] = '0';
                        break;
                    case fabgl::VK_1:
                        s[0] = '1';
                        break;
                    case fabgl::VK_2:
                        s[0] = '2';
                        break;
                    case fabgl::VK_3:
                        s[0] = '3';
                        break;
                    case fabgl::VK_4:
                        s[0] = '4';
                        break;
                    case fabgl::VK_Q:
                    case fabgl::VK_q:
                        s[1] = 'Q';
                        break;
                    case fabgl::VK_W:
                    case fabgl::VK_w:
                        s[1] = 'W';
                        break;
                    case fabgl::VK_E:
                    case fabgl::VK_e:
                        s[1] = 'E';
                        break;
                    case fabgl::VK_Z:
                    case fabgl::VK_z:
                        s[1] = 'Z';
                        break;
                }

            }

        }

        if (s.find('9') == std::string::npos) break;

        delayMicroseconds(1000);

    }

    // From here on the board's keyboard is the CPC's too (zxKeyboard)
    ZXKeyb::Exists = boardKbd;

    if (i == 200) return;

    if (s[0] == '0') {

        // 0 + Z: factory reset, as ESPectrum's. CPCESP's settings go, its namespace
        // only (the board too: detected again and confirmed on the next boot); the
        // partition is shared with the other emulators of the board, so it is
        // never erased here, not even if it cannot be opened
        if (s[1] == 'Z') {
            nvs_handle_t handle;
            if (nvs_flash_init() == ESP_OK && nvs_open("cpcesp", NVS_READWRITE, &handle) == ESP_OK) {
                nvs_erase_all(handle);
                nvs_commit(handle);
                nvs_close(handle);
            }
            OSD::esp_hard_reset();
        }

    } else if (s[1] != 'Z') {

        // 1/2/3 + Q/W/E: the video mode; 4 + W: 576p (50 Hz VGA only)
        if (s[0] == '4') {
            if (s[1] != 'W') return;
            Config::videomode = 9;
        } else {
            Config::videomode = (s[0] == '1') ? 0 : (s[0] == '2') ? 1 : 2;
            Config::videomode += (s[1] == 'Q') ? 0 : (s[1] == 'W') ? 3 : 6;
        }
        Config::save("videomode");

    }

}

GateArray CPCESP::gate_array_chip;
CRTC CPCESP::crtc_jc;

uint8_t CPCESP::penS,CPCESP::gateArray,CPCESP::vsync;
uint8_t CPCESP::gaIntLine,CPCESP::gaIntDelay,CPCESP::gaInterrupt;
uint8_t CPCESP::romSelect,CPCESP::videoMode;
uint32_t CPCESP::gaIntTS = 0;
uint32_t CPCESP::ma;
uint8_t CPCESP::byteL;
uint8_t CPCESP::deL[16];
uint8_t CPCESP::raL[16];

uint32_t CPCESP::controlLines = 0;

upd765DiskController CPCESP::upd765FDC;

void CPCESP::Ack() {
    gaInterrupt = 0;
    gaIntLine &= 0x1f;
}

//=======================================================================================
// BOARD DETECTION (as ESPectrum's)
//=======================================================================================

// The RobGo-RG Stereo passes for an Olimex (both read the SD card on GPI35), but its
// second PS/2 port has the clock on GPIO2 (GPIO26 is its left audio). A device there
// tells them apart: a PS/2 request to send on the port's data line, GPIO27 on every
// two port board, and the device's clock pulses looked for on GPIO2. GPIO2 is only
// read, never driven: on the Olimex it is the IO expander's UART (U1TXD), on the
// Lilygo and the RobGo-RG Mono the SD card's MISO. The data line released at the
// first pulse makes the byte 0xFF with its parity and stop bits, the device's own
// reset command. Up to a second with nothing on the port, on the first boot only.
static bool robgoStereoPort2() {

    const gpio_num_t clk = GPIO_NUM_2, dat = GPIO_NUM_27;

    gpio_reset_pin(clk);
    gpio_set_direction(clk, GPIO_MODE_INPUT);
    gpio_set_pull_mode(clk, GPIO_PULLUP_ONLY);
    gpio_reset_pin(dat);
    gpio_set_level(dat, 1);
    gpio_set_direction(dat, GPIO_MODE_INPUT_OUTPUT_OD);
    esp_rom_delay_us(100);

    // An idle PS/2 clock is high
    bool found = false;
    if (gpio_get_level(clk)) {

        gpio_set_level(dat, 0); // Request to send: the device clocks the byte in

        int64_t until = esp_timer_get_time() + 1000000;
        while (esp_timer_get_time() < until && gpio_get_level(clk));

        if (!gpio_get_level(clk)) {
            gpio_set_level(dat, 1); // The data bits, parity and stop: all 1, 0xFF
            // More pulses, as a PS/2 device gives: not a glitch
            int edges = 0;
            bool last = false;
            until = esp_timer_get_time() + 3000;
            while (esp_timer_get_time() < until && edges < 3) {
                const bool level = gpio_get_level(clk);
                if (last && !level) edges++;
                last = level;
            }
            found = edges >= 3;
        }

        gpio_set_level(dat, 1);

    }

    gpio_set_direction(dat, GPIO_MODE_INPUT);
    gpio_set_pull_mode(clk, GPIO_FLOATING);
    if (found) vTaskDelay(20 / portTICK_PERIOD_MS); // The device ends its frame and acknowledges

    return found;

}

// A guess from what can be probed: the MCP23017 answers or not, the ZX keyboard has to
// show its pull-ups steady, and the rest only differ in the pin the SD card answers on
static uint8_t detectBoard() {

    // ESPectrum+: MCP23017 keyboard on the I2C bus (GPIO0/27). Tried first, so its GPI34
    // (button) and GPI35 (SD MISO) never get the chance to pass the ZX keyboard check
    MCPKeyb::setup();
    if (ZXKeyb::Exists == 2) { mcpSetUp = true; return BOARD_ESPECTRUMPLUS; }

    // Lilygo, ESPectrum and RobGo-RG Mono read the SD card on GPIO2, Olimex and RobGo-RG
    // Stereo on GPI35, and nothing else tells the pairs apart: a card picks the pair, the
    // user the board. A card answering on GPI35 also rules out the ZX keyboard, which has a
    // column there
    if (FileUtils::mountSDCard(PIN_NUM_MISO_SBCFABGL, PIN_NUM_MOSI_SBCFABGL, PIN_NUM_CLK_SBCFABGL, PIN_NUM_CS_SBCFABGL)) {
        FileUtils::unmountSDCard();
        return robgoStereoPort2() ? BOARD_ROBGO_STEREO : BOARD_OLIMEX;
    }

    // ESPectrum: ZX membrane keyboard
    ZXKeyb::check();
    if (ZXKeyb::Exists == 1) return Config::psram_size ? BOARD_ESPECTRUM_PSRAM : BOARD_ESPECTRUM_NOPSRAM;

    if (FileUtils::mountSDCard(PIN_NUM_MISO_LILYGO_ESPECTRUM, PIN_NUM_MOSI_LILYGO_ESPECTRUM, PIN_NUM_CLK_LILYGO_ESPECTRUM, PIN_NUM_CS_LILYGO_ESPECTRUM)) {
        FileUtils::unmountSDCard();
        return BOARD_LILYGO;
    }

    // No card: the chip revision
    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);
    if (chip_info.revision < 3) return BOARD_LILYGO;
    return robgoStereoPort2() ? BOARD_ROBGO_STEREO : BOARD_OLIMEX;

}

// The same, by listening: a device on the RobGo-RG Stereo's second port that does
// not answer the request to send still clocks on GPIO2 when its keys are pressed
// (its ZX keyboard, a PS/2 one to the firmware). While the first boot's board
// question is open on an Olimex guess, an interrupt counts GPIO2's falling edges
// (GPIO2 only read, as there); a whole byte of them (11) and the board is the
// Stereo. UI_readKbd polls it, as every dialog reads the keyboard through it.
static volatile uint32_t gpio2Edges = 0;
bool CPCESP::boardWatch = false;

static void IRAM_ATTR gpio2Edge(void*) { gpio2Edges++; }

static void boardWatchStart() {
    gpio_reset_pin(GPIO_NUM_2);
    gpio_set_direction(GPIO_NUM_2, GPIO_MODE_INPUT);
    gpio_set_pull_mode(GPIO_NUM_2, GPIO_PULLUP_ONLY);
    gpio_set_intr_type(GPIO_NUM_2, GPIO_INTR_NEGEDGE);
    const esp_err_t e = gpio_install_isr_service(0);
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) return; // Already installed is fine
    gpio2Edges = 0;
    CPCESP::boardWatch = gpio_isr_handler_add(GPIO_NUM_2, gpio2Edge, nullptr) == ESP_OK;
}

static void boardWatchStop() {
    if (!CPCESP::boardWatch) return;
    CPCESP::boardWatch = false;
    gpio_isr_handler_remove(GPIO_NUM_2);
    gpio_set_intr_type(GPIO_NUM_2, GPIO_INTR_DISABLE);
}

void CPCESP::boardWatchPoll() {
    if (gpio2Edges < 11) return;
    boardWatchStop();
    printf("Board: clock on GPIO2, RobGo-RG Stereo\n");
    OSD::osdCenteredMsg(Config::boardName(BOARD_ROBGO_STEREO), LEVEL_INFO, 1500);
    Config::Board = BOARD_ROBGO_STEREO;
    Config::boardDefaults(BOARD_ROBGO_STEREO);
    Config::save();
    OSD::esp_hard_reset();
}

// The second PS/2 device from the board question's answer (Víctor): on the
// ESPectrum and ESPectrum+, their PS/2 port, on when the board was confirmed from a
// PS/2 keyboard, off (a faster boot) when from the ZX keyboard, which needs no
// port; on the RobGo-RG boards, whose ZX keyboard is a PS/2 one on port 0, the
// second port, on when a key came from it
bool CPCESP::uiKeyPS2 = true;
bool CPCESP::port2Used = false;

static void boardPS2Answer(uint8_t board) {
    if (board == BOARD_ESPECTRUM_NOPSRAM || board == BOARD_ESPECTRUM_PSRAM || board == BOARD_ESPECTRUMPLUS)
        Config::ps2_dev2 = CPCESP::uiKeyPS2 ? 1 : 0;
    else if (board == BOARD_ROBGO_MONO || board == BOARD_ROBGO_STEREO)
        Config::ps2_dev2 = CPCESP::port2Used ? 1 : 0;
}

// How long the detected board waits for an answer before it is taken as right

// The user confirms the detected board or picks another. No answer (or ESC) keeps the
// detected one, so nobody without a working keyboard is left waiting here.
static void confirmBoard() {

    uint8_t board = Config::Board;

    if (board == BOARD_OLIMEX) boardWatchStart();

    string msg = string(Config::boardName(board)) + ". " + OSD_BOARD_CONFIRM[LANG];

    uint8_t res;

    while (1) {
        res = OSD::msgDialog(OSD_BOARD_TITLE[LANG], msg, MSGDIALOG_CUSTOM, OSD_MSGDIALOG_YESNO[LANG], 2);
        if (res != DLG_CANCEL) break;
    }

    if (res == DLG_NO) {
        // The ESPectrum board's two versions are told apart by the PSRAM itself
        const uint8_t boards[] = { BOARD_LILYGO, BOARD_OLIMEX,
                                   (uint8_t) (Config::psram_size ? BOARD_ESPECTRUM_PSRAM : BOARD_ESPECTRUM_NOPSRAM),
                                   BOARD_ESPECTRUMPLUS, BOARD_ROBGO_MONO, BOARD_ROBGO_STEREO };
        string menu = string(OSD_BOARD_SELECT[LANG]) + "\n";
        uint8_t sel_board = 0;
        for (int i = 0; i < sizeof(boards); i++) {
            menu += string(Config::boardName(boards[i]));
            if (boards[i] == board) {
                menu += OSD_BOARD_DETECTED[LANG];
                sel_board = i + 1;
            }
            menu += "\n";
        }
        // Centred on the screen, as the question before it, and with no way out but a board:
        // ESC does nothing
        OSD::menu_curopt = sel_board ? sel_board : 1;
        const uint8_t opt = OSD::simpleMenuRun(menu, UI_MENU_CENTER, UI_MENU_CENTER, 10, 36, false); // 36: room for "(detected)"
        if (opt) board = boards[opt - 1];   // Always a row: no ESC here
    }

    boardWatchStop();

    if (board != Config::Board) {
        // Keyboards and SD card were set up for the detected board: start again
        Config::Board = board;
        Config::boardDefaults(board);
        boardPS2Answer(board);
        Config::save();
        OSD::esp_hard_reset();
    }

    boardPS2Answer(board);
    Config::save(); // The board and its settings

}

// The mouse as the second PS/2 device: started with the preset that has it, and if it
// does not answer, the controller begins again with the preset without it. Nothing is
// saved (ESPectrum stores a step and restarts the board). The ULP program is loaded
// at the first begin with the pins that call gives, so the preset with the mouse has
// to be the first one: going back from it is fine, the unused port just stays served
static void startMouse(PS2Preset with, PS2Preset without) {
    CPCESP::PS2Controller.begin(with, KbdMode::CreateVirtualKeysQueue, Config::ps2reset, Config::ps2fastreset);
    CPCESP::ps2mouse = CPCESP::PS2Controller.mouse()->isMouseAvailable();
    printf("PS/2 mouse %s\n", CPCESP::ps2mouse ? "detected" : "not detected");
    if (!CPCESP::ps2mouse)
        CPCESP::PS2Controller.begin(without, KbdMode::CreateVirtualKeysQueue, Config::ps2reset, Config::ps2fastreset);
}

//=======================================================================================
// SETUP
//=======================================================================================

unsigned char model;

void CPCESP::setup() {

    if (Config::slog_on) {

        printf("------------------------------------\n");
        printf("| CPCESP: booting               |\n");
        printf("------------------------------------\n");

        showMemInfo();

    }

    //=======================================================================================
    // LOAD CONFIG
    //=======================================================================================

    Config::load();
    Config::checkVersion();

    multi_heap_info_t psinfo;
    heap_caps_get_info(&psinfo, MALLOC_CAP_SPIRAM);
    Config::psram_size = (psinfo.total_free_bytes + psinfo.total_allocated_bytes) >> 10;

    //=======================================================================================
    // BOARD
    //=======================================================================================

    // Detection only with no board stored, that is a clean NVS (first boot after a full
    // flash). A firmware update keeps the stored board. Everything below is set up for the
    // detected board, which stays unsaved until the user confirms it or picks another
    // (confirmBoard, once there is a picture).
    bool boardDetected = false;
    if (Config::Board == BOARD_UNSET) {
        Config::Board = detectBoard();
        Config::boardDefaults(Config::Board);
        boardDetected = true;
        printf("Board detected: %s\n", Config::boardName(Config::Board));
    }

    // The board's own keyboard (ZX membrane on the ESPectrum, MCP23017 on the ESPectrum+):
    // none until bootKeyboard has read the boot keys and sets it
    ZXKeyb::Exists = 0;

    printf("Arch: %s\n",Config::arch.c_str());
    printf("pref Arch: %s\n",Config::pref_arch.c_str());

            if (Config::pref_arch != "Last") Config::arch = Config::pref_arch;

    //=======================================================================================
    // INIT PS/2 KEYBOARD
    //=======================================================================================

    // A second pass only when the fast reset lost a keyboard (below)
    for (int pass = 0; pass < 2; pass++) {

        if (Config::boardOnePS2()) {

            // ESPectrum and ESPectrum+: one PS/2 port (port 1's pins are the ZX keyboard's
            // shift register, and on the ESPectrum+ GPIO27 is the MCP23017's I2C), the
            // second device after their ZX keyboard, as ESPectrum's ps2_dev2. None: the
            // port is not started (no reset at boot), and the keyboard object only
            // takes the keys the ZX keyboard injects in the interface. Mouse: the same
            // keyboard object, and the port is the mouse's. Board just detected:
            // started as a keyboard, to answer the confirmation
            CPCESP::ps2kbd2 = false;
            CPCESP::ps2kbd = Config::ps2_dev2 == 1 || boardDetected;
            if (ps2kbd)
                PS2Controller.begin(PS2Preset::KeyboardPort0, KbdMode::CreateVirtualKeysQueue, Config::ps2reset, Config::ps2fastreset);
            else if (Config::ps2_dev2 == 2)
                startMouse(PS2Preset::MousePort0, PS2Preset::zxKeyb);
            else
                PS2Controller.begin(PS2Preset::zxKeyb, KbdMode::CreateVirtualKeysQueue);

        } else {

            // RobGo-RG Stereo: GPIO26 is the left audio output, port 1 clock goes to GPIO2
            if (Config::Board == BOARD_ROBGO_STEREO) PS2Controller.setPort1GPIOs(GPIO_NUM_2, GPIO_NUM_27);

            // Board just detected: a keyboard on either port has to be able to answer the
            // confirmation, so port 1 works as a keyboard too (this boot only, not saved).
            // Not on an Olimex guess: it may be a RobGo-RG Stereo, whose GPIO26 is the
            // left audio output: with port 1 there the ZX keyboard on port 0 did not
            // answer (Roberto, the RobGo's author), most likely the ULP, which serves
            // both ports in one loop, held up by that line. Port 0 answers for the Olimex,
            // whose port 1 is the mouse's; a Stereo found by its GPIO2 (robgoStereoPort2)
            // is no longer an Olimex guess, and gets port 1 on GPIO2
            CPCESP::ps2kbd = true;
            CPCESP::ps2kbd2 = (Config::ps2_dev2 == 1) || (boardDetected && Config::Board != BOARD_OLIMEX);
            if (Config::ps2_dev2 == 2)
                startMouse(PS2Preset::KeyboardPort0_MousePort1, PS2Preset::KeyboardPort0);
            else
                PS2Controller.begin(ps2kbd2 ? PS2Preset::KeyboardPort0_KeybJoystickPort1 : PS2Preset::KeyboardPort0, KbdMode::CreateVirtualKeysQueue, Config::ps2reset, Config::ps2fastreset);

        }

        // Fast reset and a keyboard that did not answer it (fabgl wants the ACK and the
        // self test's 0xAA, three tries): back to Normal for good, saved, and the ports
        // started again with the waits, before the boot keys are read. Otherwise a
        // keyboard lost to the option would leave no way to type 0 + Z on a board
        // without its own keyboard. A port reset with no keyboard on it (port 1 of a
        // board just detected) sends it back to Normal too: harmless, as it only adds
        // the waits. A keyboard that answers and then fails can not be told from here
        const uint8_t fast = Config::ps2fastreset & Config::ps2reset;
        auto kbd0 = PS2Controller.keyboard();
        auto kbd1 = PS2Controller.keybjoystick();
        const bool lost = ((fast & 0x1) && ps2kbd && kbd0 && !kbd0->isKeyboardAvailable())
                       || ((fast & 0x2) && ps2kbd2 && kbd1 && !kbd1->isKeyboardAvailable());
        if (!lost) break;
        printf("PS/2 fast reset: keyboard not answering, back to normal reset\n");
        Config::ps2fastreset = 0;
        Config::save("ps2fastreset");

    }

    // The PS/2 mouse, if one answered: its resolution and rate, and the CPC mouse it is
    CPCMouse::setup();

    if (Config::slog_on) {
        showMemInfo("Keyboard started");
    }

    rstButtonSetup();

    // Get chip information
    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);

    if (Config::slog_on) {

        printf("\n");
        printf("This is %s chip with %d CPU core(s), WiFi%s%s, ",
                CONFIG_IDF_TARGET,
                chip_info.cores,
                (chip_info.features & CHIP_FEATURE_BT) ? "/BT" : "",
                (chip_info.features & CHIP_FEATURE_BLE) ? "/BLE" : "");
        printf("silicon revision %d, ", chip_info.revision);
        printf("%dMB %s flash\n", spi_flash_get_chip_size() / (1024 * 1024),
                (chip_info.features & CHIP_FEATURE_EMB_FLASH) ? "embedded" : "external");
        printf("IDF Version: %s\n",esp_get_idf_version());
        printf("\n");

        if (Config::slog_on) printf("Executing on core: %u\n", xPortGetCoreID());

        showMemInfo();

    }

    //=======================================================================================
    // BOOTKEYS: Read keyboard for 200 ms. checking boot keys
    //=======================================================================================

    bootKeyboard();

    //=======================================================================================
    // MEMORY SETUP
    //=======================================================================================

    MemESP::Init();

    // Load romset
    Config::requestMachine(Config::arch, Config::romSet);

    printf("Model loaded from config: %d\n",CPCESP::model);

    if (Config::slog_on) showMemInfo("RAM Initialized");

    //=======================================================================================
    // VIDEO
    //=======================================================================================

    VIDEO::Init();
    VIDEO::Reset();

    if (Config::slog_on) showMemInfo("VGA started");

    CPCESP::gate_array_chip.precalculate_pen_index();

    printf("Video mode: %d\n",Config::videomode);

    //=======================================================================================
    // INIT UI
    //=======================================================================================
    OSD::osdInit();

    // The mouse chosen as the second device did not answer: the port runs as with None
    if (Config::ps2_dev2 == 2 && !ps2mouse) OSD::osdCenteredMsg(OSD_MOUSE_MISSING[LANG], LEVEL_WARN, 2000);

    if (boardDetected) confirmBoard();

    if (Config::StartMsg) {
        OSD::welcomeScreen(false, 20); // Show welcome message
        Config::StartMsg = false; // Disable StartMsg
        Config::save("StartMsg"); // Save the updated StartMsg setting
    }

    // The SD card is mounted when first needed (FileUtils::storageReady), as ESPectrum's:
    // nothing at boot reads it

    //=======================================================================================
    // AUDIO
    //=======================================================================================

    if (Config::videoHiRes()) {
        overSamplebuf = (uint32_t *) heap_caps_malloc(ESP_AUDIO_SAMPLES_48 << 2, MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
    } else {
        overSamplebuf = (uint32_t *) heap_caps_malloc(ESP_AUDIO_SAMPLES_48 << 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_32BIT);
    }

    if (overSamplebuf == NULL) printf("Can't allocate oversamplebuffer\n");

    // The output buffer, two bytes a sample on a stereo board; the PSG's right
    // channel only there
    if (Config::boardStereo()) {
        audioBuffer = (uint8_t *) heap_caps_calloc(ESP_AUDIO_SAMPLES_48 * 2, 1, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        SamplebufAY_R = (uint8_t *) heap_caps_calloc(ESP_AUDIO_SAMPLES_48, 1, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    } else
        audioBuffer = (uint8_t *) heap_caps_calloc(ESP_AUDIO_SAMPLES_48, 1, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);

    // Set samples per frame and AY_emu flag depending on arch
    samplesPerFrame=ESP_AUDIO_SAMPLES_48;
    audioSampleDivider = ESP_AUDIO_SAMPLES_DIV_48;
    Audio_freq = AUDIO_FREQS_CPC[ESP_delay];
    AY_emu = true;

    // } else
    CPCESP::aud_volume = Config::volume;

    ESPoffset = 0;

    // AY Sound (configured before the audio task, which takes its channels)
    ayConfigure();
    AY_chip.reset();

    // Create Audio task
    audioTaskQueue = xQueueCreate(1, sizeof(uint8_t *));
    // Latest parameter = Core. In ESPIF, main task runs on core 0 by default. In Arduino, loop() runs on core 1.
    xTaskCreatePinnedToCore(&CPCESP::audioTask, "audioTask", 4096 /* 2048  1024 1536 */, NULL, configMAX_PRIORITIES - 1, &audioTaskHandle, 1);

    // Init tape
    Tape::Init();

    // The uPD765 (../UPD765_REM) as the CPC has it: its drives give READY only with a disk
    // in, and the options of the interface
    upd765FDC.SetReadyNeedsDisk(true);
    upd765FDC.SetWriteMode(Config::diskWrite);
    upd765FDC.SetFast(Config::diskFast);
    DSKLoader::creator = "CPCESP";

    // CRTC reset
    crtc_jc.SetType(Config::crtcType);
    crtc_jc.Reset();

    CPCESP::gateArray=0;
    CPCESP::gaIntLine = 0;
    CPCESP::gaIntDelay = 0;
    CPCESP::gaInterrupt = 0;
    CPCESP::vsync = 0;

    // Init CPU
    Z80::create();

    // Reset cpu
    CPU::reset();
    initz80();
    loadroms2FlashModel();
    Cartridge::reset(); // The cartridge Config asks for, before resetz80: its RAM banking write puts it over the map
    resetz80();

    if (Config::slog_on) showMemInfo("CPCESP setup finished.");

    // The PS/2 keyboard to the CPC's (INPUT_REM)
    input_machine_t im;
    im.modA = CPC_KEY_SHIFT;
    im.modB = CPC_KEY_CONTROL;
    im.defPS2 = cpcDefPS2;
    im.defZX = ZXKeyb::Exists ? cpcDefZX : nullptr;
    im.defJOY = cpcDefJOY;
    im.defUI = cpcDefUI;
    im.defUIN = sizeof(cpcDefUI) / sizeof(cpcDefUI[0]);
    im.keyChange = cpcKeyChange;
    im.keyChar = cpcKeyChar;
    INPUT_REM::init(im);
    Config::loadKeymap();   // The user's changes (the joysticks' for now)

    // PS/2 Joystick emulation setup
    if (Config::CursorAsJoy) {
        if (ps2kbd)
            PS2Controller.keyboard()->toggleSCROLLLOCK();
        if(ps2kbd2)
            PS2Controller.keybjoystick()->toggleSCROLLLOCK();
    } else {
        if (ps2kbd)
            PS2Controller.keyboard()->setLEDs(false, false, false);
        if (ps2kbd2)
            PS2Controller.keybjoystick()->setLEDs(false, false, false);
    }
    setCursorAsJoyKbd(Config::CursorAsJoy);

    // Real audio in: its GPIO, sample rate and the CPC's frame (19968 us, 79872
    // T-states), audioInApply()
    audioin_config_t ai;
    AudioIn::Init(ai);
    audioInApply();

}

// The emulation speed (the turbo dialog, CTRL+F2), as ESPectrum's CycleTurboModes: the
// frame time, and the audio output as much faster (the AY made for its rate, the
// buffers empty); the real audio in only at 100%
void CPCESP::setSpeed(uint8_t speed) {

    if (speed >= ESP_SPEEDS) speed = 1;
    Tape::saveOutOK = speed == 1;  // A SAVE out to a recorder: at the CPC's own speed only
    ESP_delay = speed;
    target = MICROS_FRAME_CPC[speed];

    if (AUDIO_FREQS_CPC[speed] != Audio_freq) {
        Audio_freq = AUDIO_FREQS_CPC[speed];
        if (pwm_audio_set_sample_rate(Audio_freq) != ESP_OK) printf("Can't set sample rate\n");
        audioClear();
        lastaudioBit = 0;
        ESPoffset = 0;
        ayConfigure();
        vTaskDelay(20 / portTICK_PERIOD_MS); // The audio settling at its new rate
    }

    audioInApply();

}

void CPCESP::audioInApply() {

    static const uint32_t rates[4] = { 31250, 62500, 100000, 125000 };

    audioin_config_t ai = AudioIn::config();
    ai.gpio = Config::AudioInGPIO;
    ai.sampleRate = rates[Config::AudioInSR & 3];
    ai.usPerFrame = 19968.0;
    ai.tstatesPerFrame = 79872;
    // The CPC's frames keep time with the audio output, but a stop of the
    // machine that does not pause it (a toggle, a short message) leaves the
    // reading that much further behind: pulled back to half a ring, slowly
    ai.driftSync = true;
    ai.inverted = true;     // As ESPectrum's
    ai.core = 1;
    AudioIn::Configure(ai);

    const bool on = Config::AudioInMode && Config::AudioInGPIO && ESP_delay == 1;
    if (on && AudioIn::Status != AUDIOIN_PLAY) AudioIn::Play();
    else if (!on && AudioIn::Status != AUDIOIN_STOP) AudioIn::Stop();

}

// Cursor keys as joystick 0 (Config::CursorAsJoy), an INPUT_REM overlay
void CPCESP::setCursorAsJoyKbd(bool enable) {
    INPUT_REM::setOverlay(OVERLAY_CURSORJOY, enable ? cursorJoy : nullptr, sizeof(cursorJoy) / sizeof(cursorJoy[0]));
}

//=======================================================================================
// RESET
//=======================================================================================
void CPCESP::reset() {

    // A new session for F7's snapshots: the name of the snapshot loaded goes (a snapshot
    // load comes through here, and gives it again once loaded)
    OSD::quickSnapReset();

    // The OSD bar (stats, tape) stays on through a reset; a volume bar on its way out does not
    const uint8_t osdMode = VIDEO::OSD & 0x03;

    VIDEO::Reset();
    VIDEO::OSD = osdMode;

    SDLClear(/*0x0b*/ 0x14); // Clear to black (0x14) or white (0x0b) for tests

    // Empty audio buffers
    audioClear();
    lastaudioBit=0;

    // Set samples per frame and AY_emu flag depending on arch
    int prevAudio_freq = Audio_freq;

    samplesPerFrame=ESP_AUDIO_SAMPLES_48;
    audioSampleDivider = ESP_AUDIO_SAMPLES_DIV_48;
    Audio_freq = AUDIO_FREQS_CPC[ESP_delay];
    AY_emu = true;

    ESPoffset = 0;

    // Readjust output pwmaudio frequency if needed
    if (prevAudio_freq != Audio_freq) {

        esp_err_t res;
        res = pwm_audio_set_sample_rate(Audio_freq);
        if (res != ESP_OK) {
            printf("Can't set sample rate\n");
        }

    }

    // Reset AY emulation
    ayConfigure();
    AY_chip.reset();

    // Reset FDC controller & drives (if not on 464 model)
    if (model) upd765FDC.reset();

    CPU::reset();
    MemESP::ramExpApply(); // Config::ramExp's blocks, before the memory is cleared
    initz80();
    loadroms2FlashModel();
    Cartridge::reset();
    resetz80();

    // The PPI is reset with the CPC: the tape motor stops
    Tape::machineReset();

    // CRTC reset
    crtc_jc.Reset();

    // The CRTC starts with the lines of the screen without the bar: with it on, the
    // ones OSD_switch gives it, and the bar drawn again on the cleared screen
    if (VIDEO::OSD) {
        VIDEO::crtcWindow(true);
        OSD::drawStats();
    }

    // Reinitialize lookup tables for video mode
    if (OSD::scrW >= 720)
        gate_array_chip.remakelookup_640();
    else
        gate_array_chip.remakelookup_320();

    CPCESP::gateArray=0;
    CPCESP::gaIntLine = 0;
    CPCESP::gaIntDelay = 0;
    CPCESP::gaInterrupt = 0;
    CPCESP::vsync = 0;

}

//=======================================================================================
// KEYBOARD
//=======================================================================================
IRAM_ATTR bool CPCESP::readKbd(fabgl::VirtualKeyItem *Nextkey) {

    bool r = PS2Controller.keyboard()->getNextVirtualKey(Nextkey);

    // The actions that work everywhere, in the interface too: the BMP capture
    // (thx @dcrespo3d!) and cursor keys as joystick, on the keys INPUT_REM has
    // for them
    if (r && Nextkey->down) {
        const int action = INPUT_REM::ps2Action(*Nextkey);
        if (action == SC_BMP_CAPTURE || action == SC_CURSORJOY) {
            OSD::runAction(action);
            r = false;
        }
    }

    return r;
}

//
// Read second ps/2 port and inject on first queue
//
IRAM_ATTR void CPCESP::readKbdJoy() {

    if (ps2kbd2) {

        fabgl::VirtualKeyItem NextKey;
        auto KbdJoy = PS2Controller.keybjoystick();

        while (KbdJoy->virtualKeyAvailable()) {
            PS2Controller.keybjoystick()->getNextVirtualKey(&NextKey);
            if (NextKey.down) port2Used = true;
            // The whole event, its scancode too (INPUT_REM maps by physical key)
            CPCESP::PS2Controller.keyboard()->injectVirtualKey(NextKey, false);
        }

    }

}

// After the interface has had the machine: the emulated keys are released, the
// border and the OSD bar are invalidated so the renderer repaints over whatever
// was drawn, and the time it took is kept out of the frame's budget. Every path
// that calls into the OSD needs this, not just the keyboard's.
void CPCESP::afterOSD(int64_t osd_start) {

    auto Kbd = PS2Controller.keyboard();

    Kbd->emptyVirtualKeyQueue();
    if (ps2kbd2) PS2Controller.keybjoystick()->emptyVirtualKeyQueue();
    if (__builtin_expect(CPCMouse::on, 0)) CPCMouse::flush();

    // Reset keys
    INPUT_REM::releaseAll();
    for (int i = 0; i <= 0x10; i++) CPCESP::cpckeys[i] = 0xff;

    CPCESP::crtc_jc.brdChange = 2; // Force border redraw

    // Redraw the OSD bar (drawStats clears its band first)
    if (VIDEO::OSD) OSD::drawStats();

    CPCESP::ts_start += esp_timer_get_time() - osd_start;

}

// Held now, read active low. For a dialog the button has to be able to leave
// as well as enter, like the pause
bool CPCESP::rstButtonDown() {

    const uint8_t pin = Config::rstButtonPin();
    return pin && gpio_get_level((gpio_num_t)pin) == 0;

}

// The button's GPIO as an input, read active low. Called again when the user
// picks another one, so it has to leave the pin usable either way.
void CPCESP::rstButtonSetup() {

    const uint8_t pin = Config::rstButtonPin();
    if (!pin) return;

    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << pin;
    io.mode = GPIO_MODE_INPUT;
    // GPIO34-39 are input only and carry no internal pull resistors, so a
    // button on one of those needs an external pull-up: the ESPectrum+ (GPI34)
    // and the RobGo (GPI36) have it on theirs, and anyone wiring a button to
    // GPI34 or GPI39 on a Lilygo has to add one. The rest use the internal one.
    io.pull_up_en = pin < 34 ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    io.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&io);

}

// The board's button (GPI34 on the ESPectrum+, GPI36 on the RobGo), polled once
// a frame and read active low. A short press runs Config::rst_btn_action on the
// release, after 5 frames of debounce; holding it for 100 frames, about two
// seconds, resets the ESP32 without waiting for the release, which is the way
// back from a machine that stopped answering. The actions redraw what they need
// through UI_REM's screenDirty, so there is nothing to force here.
void CPCESP::processRstButton() {

    static bool up = true;
    static int frames = 0;

    if (gpio_get_level((gpio_num_t)Config::rstButtonPin()) == 0) {

        frames = up ? 0 : frames + 1;
        if (frames == 100) OSD::doAction(SC_ESP32_RESET);
        up = false;

    } else {

        if (!up && frames >= 5) {

            const int64_t osd_start = esp_timer_get_time();

            switch (Config::rst_btn_action) {
            case RST_ACTION_PAUSE: OSD::doAction(SC_PAUSE);       break;
            case RST_ACTION_OSD:   OSD::doAction(SC_OSD_TOGGLE);  break;
            case RST_ACTION_MENU:  OSD::doAction(SC_MAINMENU);    break;
            default:               OSD::doAction(SC_HARD_RESET);  break;
            }

            // Same cleanup the keyboard gets: without it a menu opened from the
            // button leaves its border behind and the OSD bar is not repainted
            afterOSD(osd_start);

        }
        up = true;

    }

}

IRAM_ATTR void CPCESP::processKeyboard() {

    // The board's ZX keyboard, scanned by the audio task
    if (ZXKeyb::Exists) zxKeyboard();

    // The PS/2 mouse, when it is a CPC mouse
    if (__builtin_expect(CPCMouse::on, 0)) CPCMouse::frame();

    auto Kbd = PS2Controller.keyboard();
    fabgl::VirtualKeyItem NextKey;
    fabgl::VirtualKey KeytoESP;
    bool Kdown;
    bool r = false;

    readKbdJoy();

    while (Kbd->virtualKeyAvailable()) {

        r = readKbd(&NextKey);

        if (r) {

            KeytoESP = NextKey.vk;
            Kdown = NextKey.down;

            // External joystick through DB9 to PS/2 adapter (INPUT_REM)
            const bool joy = INPUT_REM::joyId(NextKey) != INPUT_NONE;

            // Reset keys (CTRL+ALT+DEL -> ESP32 reset, CTRL+ALT+BACKSPACE -> emulation reset):
            // fixed, the way out whatever the bindings are
            if (Kdown && NextKey.LALT) {
                if (NextKey.CTRL) {
                    if (KeytoESP == fabgl::VK_DELETE) {
                        OSD::esp_hard_reset();
                    } else if (KeytoESP == fabgl::VK_BACKSPACE) {
                        CPCESP::reset();
                        return;
                    }
                }
            }

            // A key or a joystick input bound to an action of the interface
            // (INPUT_REM, bindActions)
            const int action = !Kdown ? INPUT_NO_ACTION
                             : joy ? INPUT_REM::joyAction(NextKey) : INPUT_REM::ps2Action(NextKey);
            if (action != INPUT_NO_ACTION) {

                int64_t osd_start = esp_timer_get_time();

                // (the real audio in is paused around the actions that stop the
                // machine: UI_REM's audioPause, OSDMain.cpp)
                OSD::doAction(action);

                // The modifiers the user is still holding survive the interface:
                // read before afterOSD empties the queue, put back after
                bool LCRTL  = Kbd->isVKDown(fabgl::VK_LCTRL);
                bool RCRTL  = Kbd->isVKDown(fabgl::VK_RCTRL);
                bool LSHIFT = Kbd->isVKDown(fabgl::VK_LSHIFT);
                bool RSHIFT = Kbd->isVKDown(fabgl::VK_RSHIFT);

                afterOSD(osd_start);

                Kbd->injectVirtualKey(fabgl::VK_LCTRL, LCRTL, false);
                Kbd->injectVirtualKey(fabgl::VK_RCTRL, RCRTL, false);
                Kbd->injectVirtualKey(fabgl::VK_LSHIFT, LSHIFT, false);
                Kbd->injectVirtualKey(fabgl::VK_RSHIFT, RSHIFT, false);

                return;

            }

            if (joy) INPUT_REM::joyEvent(NextKey);
            else INPUT_REM::ps2Event(NextKey);

        }

    }

}

//=======================================================================================
// AUDIO
//=======================================================================================

// Load monitor of the real audio in: where the frame just run read its samples
// from (AudioIn::readPos(), before PrepareFrame moves it on), for audioTask
static volatile double audioInMonPos = 0.0;

// A load monitor's pulse on an output sample, on its every channel
static inline __attribute__((always_inline)) void monitorPulse(uint8_t* out, int ch) {
    do {
        const int m = *out + TAPE_SND_LEVEL;
        *out++ = (uint8_t)(m > 255 ? 255 : m);
    } while (--ch);
}

IRAM_ATTR void CPCESP::audioTask(void *unused) {

    size_t written;

    // PWM audio Init
    pwm_audio_config_t pac;
    pac.duty_resolution    = LEDC_TIMER_8_BIT;
    pac.ledc_channel_left  = LEDC_CHANNEL_0;
    pac.ledc_channel_right = LEDC_CHANNEL_1;
    pac.ledc_timer_sel     = LEDC_TIMER_0;
    pac.tg_num             = TIMER_GROUP_0;
    pac.timer_num          = TIMER_0;

    // Two outputs on a stereo board (ESPectrum+, RobGo stereo), as ESPectrum's;
    // with one channel the ISR puts it on both
    if (Config::boardStereo()) {
        pac.gpio_num_left      = SPEAKER_PIN_L;
        pac.gpio_num_right     = SPEAKER_PIN_R;
        pac.ringbuf_len        = 6144; /* 8192; */
    } else {
        pac.gpio_num_left      = SPEAKER_PIN;
        pac.gpio_num_right     = -1;
        pac.ringbuf_len        = 3072; /* 4096; */
    }

    // The sample interrupt stays at level 1 (pwm_audio_set_isr_level): at level 2 the
    // audio runs at the timer's real 31262 Hz (50.10 fps) and the sync below,
    // aiming at 128 bytes in the buffer, hunts between 50.08 and 50.25 with
    // short gaps in the sound.
    pwm_audio_init(&pac);
    pwm_audio_set_param(Audio_freq/*[ESP_delay]*/, LEDC_TIMER_8_BIT, audioChannels);
    pwm_audio_start();
    pwm_audio_set_volume(aud_volume);

    for (;;) {

        xQueueReceive(audioTaskQueue, &param, portMAX_DELAY);

        // In samples: with two channels pwm_audio takes two bytes of each
        pwm_audio_write(audioBuffer, samplesPerFrame, &written, 5 / portTICK_PERIOD_MS);

        // Swap buffers to mix into the other one while this one is playing/DMA'ing
        uint8_t* const mixBuffer = audioBuffer;

        // The board's ZX keyboard (the ESPectrum's membrane, the ESPectrum+'s
        // MCP23017), scanned here as in ESPectrum: the MCP23017's I2C is slow for
        // the main loop. The main loop takes it to the CPC (zxKeyboard).
        if (ZXKeyb::Exists) {
            if (ZXKeyb::Exists == 1) ZXKeyb::process(); else MCPKeyb::process();
        }

        xQueueReceive(audioTaskQueue, &param, portMAX_DELAY);

            if (faudbufcntAY < samplesPerFrame)
                AY_chip.gen_sound(samplesPerFrame - faudbufcntAY , faudbufcntAY);

            // The PSG: one channel, or both, interleaved L,R (a stereo board, ABC or ACB)
            const int ch = audioChannels;

            if (ch == 2) {

                uint8_t* out = mixBuffer;
                for (int i = 0; i < samplesPerFrame; i++) {
                    *out++ = SamplebufAY_L[i];
                    *out++ = SamplebufAY_R[i];
                }

            } else {

                for (int i = 0; i < samplesPerFrame; i++) {
                    int monochannel = SamplebufAY_L[i];
                    mixBuffer[i] = (uint8_t)(monochannel > 255 ? 255 : monochannel); // Clamp
                }

            }

            // Load monitor: the tape, as the CPU heard it in the frame just run
            const int8_t tapeFrame = Tape::sndFrame;
            const bool saveOut = tapeFrame >= 0 && Tape::sndOut;
            if (saveOut) {
                // A SAVE with no tape to take it, out for a cassette recorder,
                // boosted as ESPectrum's MicBoost: the cassette output alone, at
                // full scale (no AY), and the volume at its top (below)
                const uint8_t* tb = Tape::sndBuf[tapeFrame];
                uint8_t* out = mixBuffer;
                for (int i = 0; i < samplesPerFrame; i++) {
                    const uint8_t v = (tb[i >> 3] & (1 << (i & 7))) ? 255 : 0;
                    *out++ = v;
                    if (ch == 2) *out++ = v;
                }
            } else if (tapeFrame >= 0) {
                const uint8_t* tb = Tape::sndBuf[tapeFrame];
                for (int i = 0; i < samplesPerFrame; i++)
                    if (tb[i >> 3] & (1 << (i & 7))) monitorPulse(mixBuffer + i * ch, ch);
            }

            // The volume at its top for a SAVE going out, and back after it: this
            // frame is written with it (pwm_audio scales on the write, next pass)
            static bool saveBoost = false;
            if (saveOut != saveBoost) {
                saveBoost = saveOut;
                pwm_audio_set_volume(saveBoost ? ESP_VOLUME_MAX : aud_volume);
            }

            // Load monitor: the real audio in, the samples the frame just run read
            if ((Config::loadMonitor & 1) && AudioIn::Status == AUDIOIN_PLAY) {
                const double step = (double) AudioIn::sampleRate() / (double) ESP_AUDIO_FREQ_48;
                double pos = audioInMonPos;
                for (int i = 0; i < samplesPerFrame; i++, pos += step)
                    if (AudioIn::sample((int) pos)) monitorPulse(mixBuffer + i * ch, ch);
            }

    }
}

// While the machine is away (the credits' music): a frame of sound through audioTask as
// the loop sends it, the write first and then the mix. ay: the AY's whole frame, as its
// registers are now; otherwise the samples already in SamplebufAY_L/R (a MOD), which the
// AY does not touch. The loop's sends are in pairs, so audioTask stays in step
void CPCESP::audioFrameAway(bool ay) {
    xQueueSend(audioTaskQueue, &param, portMAX_DELAY);
    faudbufcntAY = ay ? 0 : samplesPerFrame;
    xQueueSend(audioTaskQueue, &param, portMAX_DELAY);
}

//=======================================================================================
// AY audiobuffer generation (oversample)
//=======================================================================================
IRAM_ATTR void CPCESP::AYGetSample() {
    uint32_t audbufpos = (CPU::tstates /** audioSampleRecip*/) >> 7;
    if (audbufpos > audbufcntAY) {
        AY_chip.gen_sound(audbufpos - audbufcntAY, audbufcntAY);
        audbufcntAY = audbufpos;
    }
}

//=======================================================================================
// MAIN LOOP
//=======================================================================================

// Frames go at the emulation speed (100% 50 Hz, 125%, 150%), with sound; not at
// "Max." (CTRL+F2), nor while the tape plays with fast load on (Tape::turbo)
static inline bool frameWaits() { return CPCESP::ESP_delay && !Tape::turbo(); }

IRAM_ATTR void CPCESP::loop() {

for(;;) {

    ts_start = esp_timer_get_time();

    // Decided once for the whole frame: the audio task takes two sends a
    // frame (write, then mix), and a frame that sent one of them only would
    // leave it a send out of step, for good (the motor stops a turbo load in
    // the middle of a frame)
    const bool waits = frameWaits();

    // Send audioBuffer to pwmaudio
    if (waits) xQueueSend(audioTaskQueue, &param, portMAX_DELAY);

    audbufcnt = 0;
    audbufcntover = 0;
    audbufcntAY = 0;

    // Fast load: while the frames do not wait, 4 in 5 are not shown, and they
    // run blind (CRTC::blindStart): nothing drawn, the CRTC moved only where
    // the Z80 can notice it. The machine runs exactly as ever.
    static uint8_t blindCount = 0;
    const bool blindFrame = !waits && Tape::turbo() && ++blindCount % 5;
    if (blindFrame) crtc_jc.blindStart();

    Z80::execute();

    if (blindFrame) crtc_jc.blindEnd();

    // Frame phase lock (CRTC::phaseLockStep), in the modes paced by the VGA vsync:
    // the next frame starts some T-states in, so it is that much shorter. Every
    // clock moves with tstates (the tape's, global_tstates + tstates, stays put).
    // Not while real audio in samples: it reads a fixed stretch of signal a frame,
    // and a shorter frame would skip the start of it (a pulse could be lost)
    if (waits && Config::videomode > 2 && !Config::tape_player && ESP_delay == 1 && AudioIn::Status != AUDIOIN_PLAY) {
        const uint32_t d = crtc_jc.phaseLockStep();
        if (d) {
            CPU::tstates += d;
            CPU::prev_tstates += d;
            CPU::global_tstates -= d;
            gaIntTS += d;
        }
    } else crtc_jc.monTops = 0;

    // Process audio buffer
    faudbufcnt = audbufcnt;
    faudioBit = lastaudioBit;
    faudbufcntAY = audbufcntAY;

    // Real audio in: where the frame just run read it, for the load monitor,
    // before audioTask mixes it
    audioInMonPos = AudioIn::readPos();

    if (waits) xQueueSend(audioTaskQueue, &param, portMAX_DELAY);

    // Real audio in: the reading a frame on
    AudioIn::PrepareFrame();

    processKeyboard();

    if (__builtin_expect(Config::rstButtonPin() != 0, 0)) processRstButton();

    if (__builtin_expect(autoTyping, 0)) autoTypeFrame();

    VIDEO::framecnt++;

    // Tape: REC shown for a while after a SAVE (its state on the OSD bar is
    // drawn with the stats, once a second; only its name moves faster)
    if (__builtin_expect(Tape::tape != NULL, 0)) {
        if (__builtin_expect(Tape::lateModel >= 0, 0)) Tape::lateTrap(); // Fast load once PLAY comes
        Tape::soundFrameEnd();
        if (Tape::savedFrames) Tape::savedFrames--;
        if ((VIDEO::OSD & 0x07) == 2 && VIDEO::framecnt % 10 == 5) OSD::scrollTapeName();
    } else if (__builtin_expect(Tape::motorOn || Tape::sndFrame >= 0, 0))
        Tape::soundFrameEnd(); // No tape: a SAVE goes out to the audio (and stops)

    // The drives' lights on the OSD bar: every frame, drawn only when they change
    if (__builtin_expect((VIDEO::OSD & 0x07) == 2, 0)) {
        OSD::drawDiskLeds();
        OSD::drawZxMode();
    }

    // Update stats every 50 frames
    if (VIDEO::OSD && VIDEO::framecnt >= 50) {

        if (VIDEO::OSD & 0x04) {

            if (VIDEO::framecnt >= 100) {

                // Save selected volume if not in tape player mode
                    Config::volume = aud_volume;
                    Config::save("volume");

                VIDEO::OSD &= 0xfb;

                if (VIDEO::OSD == 0) {

                    VIDEO::crtcWindow(false);

                    CPCESP::crtc_jc.brdChange = 2; // Force border redraw

                }

            }

        }

        if ((VIDEO::OSD & 0x04) == 0) {

            if (VIDEO::OSD == 2) {

                snprintf(OSD::stats_lin1, sizeof(OSD::stats_lin1), "CPU\t%d\tIDL\t%d", (int)(CPCESP::elapsed), (int)(CPCESP::idle));
                snprintf(OSD::stats_lin2, sizeof(OSD::stats_lin2), "FPS\t%.2f\tFND\t%.2f", VIDEO::framecnt / (CPCESP::totalseconds / 1000000), VIDEO::framecnt / (CPCESP::totalsecondsnodelay / 1000000));

                OSD::drawStats();

            }

            totalseconds = 0;
            totalsecondsnodelay = 0;
            VIDEO::framecnt = 0;

        }

    }

    elapsed = esp_timer_get_time() - ts_start;
    idle = target - elapsed - ESPoffset;

    totalsecondsnodelay += elapsed;

    // Auto write mode: once the drives have gone half a second without a write, what the
    // CPC wrote goes to the card, a track a frame, in the time this frame leaves over (see
    // UPD765_REM upd765Controller.h). The wait below counts from the start of the frame, so
    // the sync takes from it and not from the next one. Five seconds on it happens anyway,
    // for the speeds that do not wait. Here, between frames, the FDC never writes a track
    // while it is being saved
    if (!Config::diskWrite) {
        if (upd765FDC.TakeWrites()) upd765FDC.syncQuiet = 0;
        else if (upd765FDC.SyncPending() && ++upd765FDC.syncQuiet >= UPD765_SYNC_QUIET_FRAMES &&
                 (idle > UPD765_SYNC_MARGIN_US || upd765FDC.syncQuiet >= UPD765_SYNC_FORCE_FRAMES))
            upd765FDC.SyncStep();
    }

    if (!waits) {
        totalseconds += elapsed;
        continue;
    }

    // The monitor's VSYNC paces the frames at 100% in the modes that run at 50 Hz;
    // the other speeds go by time
    if(Config::videomode > 2 && !Config::tape_player && ESP_delay == 1) {

            // Wait for vertical sync
            for (;;)
                if (VID_vsync) {
                    VID_vsync = false;
                    break;
                }

    } else {

        if (idle > 0)
            delayMicroseconds(idle);

        // Audio sync
        if (++sync_cnt & 0x10) {
            ESPoffset = 128 - pwm_audio_rbstats();
            sync_cnt = 0;
        }

    }

    totalseconds += esp_timer_get_time() - ts_start;

 }

}
