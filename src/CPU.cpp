/*

cpcESP, an Amstrad CPC emulator for Espressif ESP32 SoC

Copyright (c) 2024 Víctor Iborra [Eremus]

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
#include "cpuESP.h"
#include "CPCESP.h"
#include "MemESP.h"
#include "Ports.h"
#include "Config.h"
#include "Video.h"
#include "Z80_JLS/z80.h"

uint32_t CPU::tstates = 0;
uint64_t CPU::global_tstates = 0;

int32_t CPU::prev_tstates = 0;
uint32_t CPU::tstates_diff = 0;


bool Z80Ops::IntReq = false;

///////////////////////////////////////////////////////////////////////////////

void CPU::reset() {

    Z80::reset();


    CPCESP::target = MICROS_FRAME_CPC[CPCESP::ESP_delay]; // 312 scanlines of 64 microseconds, at the emulation speed


    tstates = 0;
    global_tstates = 0;

    prev_tstates = 0;
    tstates_diff = 0;
}

///////////////////////////////////////////////////////////////////////////////

