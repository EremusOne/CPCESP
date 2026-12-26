/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

Copyright (c) 2024-25 Víctor Iborra [Eremus]

CPC Dandanator mini, from Dandare's DevDoc v1.0 and CPCDandanator.vhd (public domain),
checked against the RVM2 implementation.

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

#include "Cartridge.h"
#include "CPCESP.h"
#include "MemESP.h"
#include "Config.h"
#include "gate_array.hpp"
#include "Z80_JLS/z80.h"
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"

using namespace std;

bool Cartridge::on = false;
Cartridge::Result Cartridge::lastResult = Cartridge::OK;

static const size_t IMAGE_SIZE = 512 * 1024;   // SST39SF040: 32 slots of 16K

static uint8_t *image = NULL;
static string   imagePath;

// The CPLD's state. Zone 0 is at 0x0000 (a15 0) or 0x8000 (a15 1), zone 1 at 0x4000 or 0xC000
static uint8_t slot[2];       // The slot each zone shows
static uint8_t off[2];        // 1: the zone is disabled (the CPC's own memory shows)
static uint8_t a15[2];
static bool    followRom;     // FollowRomEnable: 0x0000 and 0xC000 show only where the CPC has its ROM
static uint8_t frZone;        // The slots 28 to 31 the zone 0 takes with it (bits 4-3 of the configuration)
static bool    locked;        // No more commands until the next reset
static bool    waitRet;       // Actions waiting for a C9
static uint8_t dlyOff, dlyA15; // Bits 1-0 and 3-2 of the configuration that waits
static bool    dlyLock, dlyFollow;

Cartridge::Result Cartridge::load(const string& path) {

    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return ERR_FILE;

    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0 || size > (long) IMAGE_SIZE) { fclose(f); return ERR_SIZE; }

    if (!image) image = (uint8_t *) heap_caps_malloc(IMAGE_SIZE, MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
    if (!image) { fclose(f); return ERR_MEM; }

    memset(image, 0xFF, IMAGE_SIZE); // What a flash has when it is erased
    const size_t n = fread(image, 1, size, f);
    fclose(f);
    if (n != (size_t) size) { unload(); return ERR_FILE; }

    imagePath = path;
    return OK;
}

// The CPU sees the cartridge over the Gate Array's map
void Cartridge::remap() {

    if (!image) return;

    for (int z = 0; z < 2; z++) {
        if (off[z]) continue;
        const int seg = z ? (a15[1] ? 3 : 1) : (a15[0] ? 2 : 0);
        // FollowRomEnable: no cartridge at 0x0000 and 0xC000 where the CPC does not have its ROM
        if (followRom && ((seg == 0 && !MemESP::loromena) || (seg == 3 && !MemESP::hiromena))) continue;
        MemESP::read_ram[seg] = image + ((size_t) slot[z] << 14);
    }

}

// The Gate Array's map from its own state, and the cartridge over it
static void __attribute__((noinline)) rebuild() {

    GateArray &ga = CPCESP::gate_array_chip;

    ga.ramconfigBefore = 255; // Forces the pages to be made again
    MemESP::curhromBefore = 255;
    if (MemESP::ramExpBlocks) ga.updaterambankingExp(); else ga.updaterambanking();

    Cartridge::remap();

}

// A command of the CPLD (Z80::cartCommand): op is the second byte of FD 70/71/77 and value what
// the instruction writes, B, C or A
static void command(uint8_t op, uint8_t value) {

    if (locked) return;

    if (waitRet) { // Any command in between ends the wait
        waitRet = false;
        Z80::cartArmRet(false);
    }

    switch (op) {

    case 0x70: // LD (IY+d),B: zone 0
        off[0] = (value >> 5) & 1;
        slot[0] = value & 0x1F;
        break;

    case 0x71: // LD (IY+d),C: zone 1
        off[1] = (value >> 5) & 1;
        slot[1] = value & 0x1F;
        break;

    case 0x77: // LD (IY+d),A: configuration
        if (!(value & 0x80)) { // Serial port, flash writes (not emulated) and the FollowRomEnable slot
            frZone = (value >> 3) & 3;
            return;
        }
        if (value & 0x40) {    // To be done at the next C9
            waitRet = true;
            dlyLock = (value >> 5) & 1;
            dlyFollow = (value >> 4) & 1;
            dlyA15 = (value >> 2) & 3;
            dlyOff = value & 3;
            Z80::cartArmRet(true);
            return;
        }
        locked = (value >> 5) & 1;
        a15[0] = (value >> 2) & 1;
        a15[1] = (value >> 3) & 1;
        off[0] = value & 1;
        off[1] = (value >> 1) & 1;
        break;

    default:
        return;
    }

    rebuild();

}

// The C9 a delayed action waits for (Z80::cartRet)
static void retFetched() {

    if (!waitRet) return;

    waitRet = false;
    Z80::cartArmRet(false);

    off[0] = dlyOff & 1;
    off[1] = (dlyOff >> 1) & 1;
    a15[0] = dlyA15 & 1;
    a15[1] = (dlyA15 >> 1) & 1;
    locked = dlyLock;
    followRom = dlyFollow;
    if (followRom) slot[0] = 28 + frZone;

    rebuild();

}

void Cartridge::unload() {

    on = false;
    Z80::cartCommand = NULL;
    Z80::cartRet = NULL;
    Z80::cartArmRet(false);

    if (image) { heap_caps_free(image); image = NULL; }
    imagePath.clear();

}

// What the CPLD has after a reset, with the buttons Config::cartMode stands for: the left
// one (boot in slot 31) and the middle one (no boot: the CPC's own memory)
void Cartridge::reset() {

    const uint8_t mode = Config::cartMode > MODE_NO_BOOT ? MODE_NONE : Config::cartMode;

    lastResult = OK;

    if (mode == MODE_NONE || Config::cartFile.empty()) {
        if (image) unload();
        return;
    }

    if (!image || imagePath != Config::cartFile) {
        if (image) unload();
        const Result r = load(Config::cartFile);
        if (r != OK) {
            lastResult = r;
            if (Config::slog_on) printf("Cartridge: can't load %s (%d)\n", Config::cartFile.c_str(), (int) r);
            return;
        }
    }

    slot[0] = mode == MODE_BOOT_HIGH ? 31 : 0;
    slot[1] = 0;
    off[0] = mode == MODE_NO_BOOT;
    off[1] = 1;
    a15[0] = a15[1] = 0;
    followRom = false;
    frZone = 0;
    locked = false;
    waitRet = false;

    Z80::cartCommand = command;
    Z80::cartRet = retFetched;
    Z80::cartArmRet(false);
    on = true;

}

void Cartridge::snapshotLoaded() {

    if (!on) return;

    off[0] = off[1] = 1;
    followRom = false;
    locked = false;
    waitRet = false;
    Z80::cartArmRet(false);
    rebuild();

}
