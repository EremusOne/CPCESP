/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

Copyright (c) 2024-25 Víctor Iborra [Eremus]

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

#include "MemESP.h"
#include "Config.h"
#include <stddef.h>
#include "esp_heap_caps.h"

using namespace std;

uint8_t* MemESP::rom[5];

uint8_t* MemESP::ram[8] = { NULL };

uint8_t MemESP::bankLatch = 0;
uint8_t MemESP::romInUse = 0;

// CPC RAM vars
uint8_t MemESP::loromena;
uint8_t MemESP::hiromena;
uint8_t MemESP::curhrom=0;
uint8_t MemESP::curhromBefore=255;

uint8_t* MemESP::lorom;
uint8_t* MemESP::hirom[16];

uint8_t* MemESP::ram_array[9] = { NULL };
uint8_t MemESP::ramBlocks = 0;
uint8_t MemESP::ramExpBlocks = 0;
bool MemESP::ramExpShort = false;

uint8_t* MemESP::read_ram[4];
uint8_t* MemESP::write_ram[4];

bool MemESP::Init() {

    // Use PSRAM for both banks if high res mode
    if (Config::videoHiRes()) {
        ram_array[0] = (unsigned char *) heap_caps_calloc(0x10000, sizeof(unsigned char), MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
    } else {
        ram_array[0] = (unsigned char *) heap_caps_calloc(0x10000, sizeof(unsigned char), MALLOC_CAP_8BIT);
    }
    ram_array[1] = (unsigned char *) heap_caps_calloc(0x10000, sizeof(unsigned char), MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);

    for (int i=0; i < 2; i++)
        if (MemESP::ram_array[i] == NULL) {
            if (Config::slog_on) printf("ERROR! Unable to allocate ram_array%d\n",i);
            return false;
        }

    ramBlocks = 2;

    ramExpApply();

    return true;

}

// The extra 64K blocks of each Config::ramExp (0 none, 1 128K, 2 320K, 3 576K)
static const uint8_t RAMEXP_BLOCKS[4] = { 0, 1, 4, 8 };

void MemESP::ramExpApply() {

    // The 6128 has its 128K already: the 128K option is no expansion there
    const uint8_t opt = Config::ramExp > 3 ? 0 : Config::ramExp;
    const uint8_t want = (opt == 1 && Config::arch == "6128") ? 0 : RAMEXP_BLOCKS[opt];

    // [1] is there already: the blocks to hold are [2..want], one by one, 64K each,
    // so no allocation asks for a big free chunk
    uint8_t n = ramBlocks; // Entries of ram_array held
    while (n < want + 1) {
        uint8_t *p = (uint8_t *) heap_caps_calloc(0x10000, sizeof(uint8_t), MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
        if (!p) break;
        ram_array[n++] = p;
    }

    // The largest size that fits: 8, 4, 1 or 0 blocks (a 3-bit bank number repeats over them)
    uint8_t fit = n - 1 < want ? n - 1 : want;
    fit = fit >= 8 ? 8 : fit >= 4 ? 4 : fit >= 1 ? 1 : 0;
    if (!want) fit = 0;

    // Free the surplus: what was held for a bigger size, or what a smaller fit leaves
    const uint8_t keep = fit + 1 > 2 ? fit + 1 : 2;
    while (n > keep) {
        heap_caps_free(ram_array[--n]);
        ram_array[n] = NULL;
    }

    ramBlocks = n;
    ramExpBlocks = fit;
    ramExpShort = fit < want;

    if (Config::slog_on) printf("RAM expansion: %u extra 64K blocks of %u asked\n", fit, want);

}