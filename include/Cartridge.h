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

#ifndef Cartridge_h
#define Cartridge_h

#include <stdint.h>
#include <string>

// A cartridge in the CPC's expansion port. Today the CPC Dandanator mini (Dandare, public
// domain; CPC-Dandanator-mini DevDoc v1.0 and its CPCDandanator.vhd, which this follows):
// 512K of flash in 32 slots of 16K, and two zones of one slot each that show over the CPU's
// reads, wherever the CPC has ROM or RAM. Writes always reach the CPC's RAM. The commands
// one with "wait for RET" is applied at the next RET (Z80::cartRet).
//
// Written so a .cpr cartridge can come later behind the same entry points: reset() builds
// the state a reset leaves, remap() puts the cartridge over the CPU's memory map after
// anything of the Gate Array has rebuilt it.
//
// Not emulated: the USB serial port and the flash writes, and the C9 that ends a delayed
// action in an ED prefix (the core decodes ED with a switch, not a table).
namespace Cartridge {

    // Config::cartMode
    enum { MODE_NONE = 0, MODE_BOOT_LOW = 1, MODE_BOOT_HIGH = 2, MODE_NO_BOOT = 3 };

    enum Result { OK = 0, ERR_FILE, ERR_SIZE, ERR_MEM };

    // True while a cartridge is attached: the one test the Gate Array ports make
    extern bool on;

    // What the last reset() found when it tried to load the cartridge Config asks for
    extern Result lastResult;

    // Reads a .rom (up to 512K, the rest of the flash left erased: 0xFF) into the cartridge's
    // memory (PSRAM, held only while it is used)
    Result load(const std::string& path);

    // Frees the memory and detaches
    void unload();

    // The CPC resets: attaches (or detaches) what Config::cartMode and Config::cartFile say,
    // and leaves the cartridge as its buttons would at boot. The memory map is made by the
    // reset of the Gate Array that follows, through remap()
    void reset();

    // The Gate Array has rebuilt the CPU's memory map: the cartridge's zones go over it
    void remap();

    // A snapshot has set the memory: the cartridge stands aside, as it does not belong to it
    void snapshotLoaded();

    // The path of the image in memory ("" when none)
    const std::string& loadedPath();

}

#endif
