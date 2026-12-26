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

#include "ZXKeyb.h"
#include "input_rem.h"
#include "CPCESP.h"
#include "Config.h"
#include "MCPKeyb.h"

uint8_t ZXKeyb::ZXcols[8] = { 0xbf, 0xbf, 0xbf, 0xbf, 0xbf, 0xbf, 0xbf, 0xbf };
uint8_t ZXKeyb::Exists = 0;
bool ZXKeyb::holdOff = false;

void ZXKeyb::setup()
{
    // setup shift register pins as outputs
    gpio_set_direction((gpio_num_t)SR_CLK, (gpio_mode_t)GPIO_MODE_OUTPUT);
    gpio_set_direction((gpio_num_t)SR_LOAD, (gpio_mode_t)GPIO_MODE_OUTPUT);
    gpio_set_direction((gpio_num_t)SR_DATA, (gpio_mode_t)GPIO_MODE_OUTPUT);

    // setup columns as inputs
    gpio_set_direction((gpio_num_t)KM_COL_0, (gpio_mode_t)GPIO_MODE_INPUT);
    gpio_set_direction((gpio_num_t)KM_COL_1, (gpio_mode_t)GPIO_MODE_INPUT);
    gpio_set_direction((gpio_num_t)KM_COL_2, (gpio_mode_t)GPIO_MODE_INPUT);
    gpio_set_direction((gpio_num_t)KM_COL_3, (gpio_mode_t)GPIO_MODE_INPUT);
    gpio_set_direction((gpio_num_t)KM_COL_4, (gpio_mode_t)GPIO_MODE_INPUT);

}

void ZXKeyb::check() {

    setup();

    // With no row selected every column sits high on its pull-up. GPI34-39 have
    // no internal pulls, so on other boards they float or carry something else
    // (audio input on 34 or 39, SD MISO on 35, a button on 36): all four have to
    // stay high for ~100 ms, which an audio signal or a floating pin rarely does
    // (ESPectrum)
    putRows(0xFF);
    bool gpi34 = true, gpi35 = true, gpi36 = true, gpi39 = true;
    for (int i = 0; i < 100; i++) {
        if (!gpio_get_level((gpio_num_t)KM_COL_1)) gpi34 = false;
        if (!gpio_get_level((gpio_num_t)KM_COL_2)) gpi35 = false;
        if (!gpio_get_level((gpio_num_t)KM_COL_3)) gpi36 = false;
        if (!gpio_get_level((gpio_num_t)KM_COL_4)) gpi39 = false;
        delayMicroseconds(1000);
    }

    printf("ZXKeyb check -> GPI34: %d, GPI35: %d, GPI36: %d, GPI39: %d\n", gpi34, gpi35, gpi36, gpi39);

    if (gpi34 && gpi35 && gpi36 && gpi39) Exists = 1;

}

void ZXKeyb::process() {

    // Put row pattern to 8-tap membrane connector (using shift register)
    // and read column pattern from 5-tap membrane connector.
    // row order depends on actual row association with address lines, see
    // https://www.1000bit.it/support/manuali/sinclair/zxspectrum/sm/matrix.gif
    putRows(0b11011111); ZXcols[0] = getCols();
    putRows(0b11111011); ZXcols[1] = getCols();
    putRows(0b11111101); ZXcols[2] = getCols();
    putRows(0b11111110); ZXcols[3] = getCols();
    putRows(0b11110111); ZXcols[4] = getCols();
    putRows(0b11101111); ZXcols[5] = getCols();
    putRows(0b10111111); ZXcols[6] = getCols();
    putRows(0b01111111); ZXcols[7] = getCols();

}

// This function puts a row pattern into the membrane keyboard, for selecting a given row.
// Selection logic is active low, a 0 bit will select the row.
// A shift register is used for this task, so we'll need 3 output pins instead of 8.
void ZXKeyb::putRows(uint8_t row_pattern) {

    // NOTICE: many delays have been commented out.
    // If keyboard readings are erratic, maybe they should be recovered.

    gpio_set_level((gpio_num_t)SR_LOAD, 0); // disable load pin, keep previous output

    for (uint8_t i = 0; i < 8; i++) {   // traverse bits in byte

        gpio_set_level((gpio_num_t)SR_CLK, 0);  // clock falling edge

        gpio_set_level((gpio_num_t)SR_DATA, row_pattern & 0x80);    // put row bit to shift register serial input

        delayMicroseconds(1);   // just to be safe, wait just before rising edge

        gpio_set_level((gpio_num_t)SR_CLK, 1);  // rising edge occurs here

        row_pattern <<= 1;  // shift row bit pattern

    }

    gpio_set_level((gpio_num_t)SR_LOAD, 1); // enable load pin, update output

    // this sleep is MANDATORY, do NOT remove it
    // or else (first column bits read will be wrong)
    delayMicroseconds(1);

}

// This function reads all 5 columns from the corresponding GPIO pins and concatenates them
// into the lowest 5 bits of a byte.
uint8_t ZXKeyb::getCols() {

    uint8_t cols = gpio_get_level((gpio_num_t)KM_COL_4) << 1;
    cols |= gpio_get_level((gpio_num_t)KM_COL_3); cols <<= 1;
    cols |= gpio_get_level((gpio_num_t)KM_COL_2); cols <<= 1;
    cols |= gpio_get_level((gpio_num_t)KM_COL_1); cols <<= 1;

    // The audio in on the EAR (GPIO3) shares the pin with column 0: not read
    // while it is on, as ESPectrum's (SS + L switches it, zxKeyboard)
    if (Config::AudioInMode && Config::AudioInGPIO == KM_COL_0)
        cols |= 1;
    else
        cols |= gpio_get_level((gpio_num_t)KM_COL_0);

    cols |= 0xa0;   // Keep bits 5,7 up

    return cols;

}

// The ZX keyboard in the interface, from ESPectrum's (2026): injected into the
// PS/2 keyboard's queue as its keys. ZXKDBREAD_MODEINTERACTIVE, menus and
// browsers: INPUT_REM's table of the ZX keyboard in the interface (7 6 5 8
// move, ENTER and 0 accept, BREAK and 9 go back, B captures, CS + letters are
// the browsers' commands). ZXKDBREAD_MODEINPUT, text entry: ENTER, CS + 0
// (delete), CS + SPACE (ESC) and CS + 5 / 8 (cursor), and the characters as
// the CPC's keyboard types them with its layers (INPUT_REM::zxChar), as
// VK_ASCII events.
void ZXKeyb::ZXKbdRead(uint8_t mode) {

    #define REPDEL 140 // As in real ZX Spectrum (700 ms.) if this function is called every 5 ms.
    #define REPPER 20 // As in real ZX Spectrum (100 ms.) if this function is called every 5 ms.

    static int zxDel = REPDEL;
    static int lastzxK = 0;     // The last key or character given (fabgl::VK_ASCII << 8 | character)
    bool capsshift = false;

    if (Exists == 1)
        process();
    else
        MCPKeyb::process();

    // Opened from the ZX keyboard: nothing until every key is up, or the keys
    // that opened it would act here too
    if (holdOff) {
        for (int r = 0; r < 8; r++) if ((ZXcols[r] & 0x1f) != 0x1f) return;
        holdOff = false;
    }

    fabgl::VirtualKey injectKey = fabgl::VK_NONE;
    int ch = 0;

    if (mode == ZXKDBREAD_MODEINTERACTIVE) {

        injectKey = INPUT_REM::zxUIKey(ZXcols, capsshift);

    } else {

        const bool cs = ZXKBD_CS, ss = ZXKBD_SS;
        if (!ss && ZXKBD_ENTER) injectKey = fabgl::VK_RETURN;
        else if (cs && ZXKBD_0) injectKey = fabgl::VK_BACKSPACE;
        else if (cs && !ss && ZXKBD_SPACE) injectKey = fabgl::VK_ESCAPE;
        else if (cs && !ss && ZXKBD_5) injectKey = fabgl::VK_LEFT;
        else if (cs && !ss && ZXKBD_8) injectKey = fabgl::VK_RIGHT;
        else if ((ch = INPUT_REM::zxChar(ZXcols))) injectKey = fabgl::VK_ASCII;

    }

    if (injectKey != fabgl::VK_NONE) {
        const int key = injectKey << 8 | ch;
        if (zxDel == 0) {
            auto kbd = CPCESP::PS2Controller.keyboard();
            if (ch) {
                fabgl::VirtualKeyItem item = {};
                item.vk = fabgl::VK_ASCII;
                item.ASCII = ch;
                item.down = true;
                kbd->injectVirtualKey(item);
                item.down = false;
                kbd->injectVirtualKey(item);
            } else {
                kbd->injectVirtualKey(injectKey,  true, false, false, false, false, capsshift);
                kbd->injectVirtualKey(injectKey, false, false, false, false, false, capsshift);
            }
            zxDel = lastzxK == key ? REPPER : REPDEL;
            lastzxK = key;
        }
    } else {
        zxDel = 0;
        lastzxK = 0;
    }

    if (zxDel > 0) zxDel--;

}
