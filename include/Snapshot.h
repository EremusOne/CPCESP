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

#ifndef Snapshot_h
#define Snapshot_h

#include <stdio.h>
#include <inttypes.h>
#include <string>

using namespace std;

class FileSNA
{
public:
    static bool load(string sna_fn, string force_arch, string force_romset);
    static bool load(const uint8_t* data, size_t len, string sna_fn);  // A snapshot in memory
    static bool load(FILE* file, string sna_fn, string force_arch, string force_romset);  // Closes it
    static bool save(string sna_fn);
    static bool save(string sna_fn, bool blockMode);
};

#endif