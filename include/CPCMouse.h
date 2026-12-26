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

#ifndef CPCMouse_h
#define CPCMouse_h

#include <inttypes.h>

// The PS/2 mouse as a CPC mouse: Config::mouse picks the device the machine sees
//. Once a frame the mouse's packets are summed here;
// the device (AMX Mouse, SYMBiFACE II) takes its share of them.
#define MOUSE_NONE  0
#define MOUSE_AMX   1   // Pulses on keyboard line 9, joystick 0
#define MOUSE_SF2   2   // SYMBiFACE II: status bytes on port &FD10

// The most movement kept for the machine on each axis. A fast sweep would otherwise
// go on moving the pointer for seconds after the mouse stopped
#define MOUSE_CAP   64

class CPCMouse {

public:

    static bool on;             // Config::mouse is a device and a PS/2 mouse answered at boot
    static int16_t dx, dy;      // Movement not yet taken by the device: +x right, +y up (PS/2's), within MOUSE_CAP
    static int16_t wheel;       // The same for the scroll wheel, +1 down (PS/2's)
    static uint8_t buttons;     // Bit 0 left, 1 right, 2 middle: as the last packet left them

    // The AMX Mouse: while keyboard line 9 stays selected its value does not
    // change; each time the program deselects it, the interface takes one mickey of each axis
    // and shows them as low pulses on the joystick 0 directions on the next selection
    static bool amx;            // on and the AMX Mouse: ayConfigure puts the PSG's port A hook, Ports.cpp watches line 9
    static uint16_t amxReads;   // Deselections of line 9 since the last frame: what the program could take
    static uint8_t amxDir;      // Line 9's bits 3-0 (right, left, down, up), low for a pulse: latched at the deselection
    static void amxDeselect();  // Line 9 was just deselected (Ports.cpp): the next mickeys
    static inline uint8_t amxRead() { return amxDir & ~(buttons << 4); } // Line 9 as the mouse drives it; bits 4-6 the buttons, live

    static void setup();        // Boot: the mouse's resolution, rate and scaling, then apply()
    static void setResolution();// Config::mousedpi to the mouse
    // The SYMBiFACE II mouse: port &FD10, read only. Each read gives one status
    // byte of what changed since the last one, mmDDDDDD: 01 x and 10 y (6 bit, signed, + right and
    // up), 11 the buttons (bit 0 left, 1 right, 2 middle) or with bit 5 set the wheel (5 bit
    // signed), 00 nothing more. The sums above are the queue
    static bool sf2;            // on and the SYMBiFACE II: Ports::input hands the port to sf2Read
    static uint8_t sf2Buttons;  // The buttons the program was last told
    static uint8_t sf2Read(uint16_t address); // Ports::input's port that nothing else answers: &FD10, the clock's &FD14 or 0xFF
    static void sf2Write(uint16_t address, uint8_t data); // Ports::output: the clock's &FD15 (index) and &FD14 (data)


    static void refresh();      // on and the device flags from Config::mouse and the PS/2 mouse
    static void apply();        // Config::mouse changed: refresh() and the device's hooks
    static void frame();        // Once a frame, while on: the mouse's packets, summed
    static void flush();        // The machine was away (interface, snapshot, reset): what was moved is dropped

};

#endif // CPCMouse_h
