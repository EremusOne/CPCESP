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

#ifndef Ports_h
#define Ports_h

#include <inttypes.h>
#include "CPCESP.h"

class Ports {

public:

    static uint8_t input(uint16_t address);
    static void output(uint16_t address, uint8_t data);
    static uint8_t port[128];

    static uint8_t keyboardLine;
    static uint8_t ppiA,ppiB,ppiC;
    static uint8_t ppiControl;
    static uint8_t psgmode;     // The PSG's function (BDIR, BC1): PPI port C bits 7-6

private:


};

#endif // Ports_h
