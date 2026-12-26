/*

INPUT_REM, the input mapping shared by the RETROESPMachine emulators

PS/2 keyboard (and, in later phases, ZX keyboards and DB9 joysticks) to the
emulated machine's keys, through tables the user can customize.

Copyright (c) 2026 Víctor Iborra [Eremus]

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

#ifndef INPUT_REM_H
#define INPUT_REM_H

#include <inttypes.h>
#include "fabgl.h"

// A PS/2 key id: the scancode for one-byte keys (0x01-0x7F,
// and 0x83 F7, 0x84 SysRq), 0x80 | code for the E0 ones, 0xF7 for PAUSE
#define INPUT_ID_PAUSE  0xF7

// A machine key: 0x00-0x4F the key, 0x50-0x9F the key with
// the machine's modifier A, 0xA0-0xEF with its modifier B, 0xFF nothing.
// INPUT_NONE also means no id.
#define INPUT_NONE      0xFF
#define INPUT_KEYS      80
#define INPUT_WITH_A    0x50
#define INPUT_WITH_B    0xA0
#define INPUT_RESERVED  0xF0    // 0xF0-0xFE: not machine keys

// ZX keyboards: the 40 keys of the matrix, key = row * 5 + column
// as ZXKeyb::ZXcols has them (active low), in four layers of 40: none, CAPS
// SHIFT, SYMBOL SHIFT, both. A layer entry INPUT_FOLLOW takes the base layer's,
// with CS and SS going to the machine as keys; any other entry takes them in.
// Extended mode, as the Spectrum's: CS and SS pressed and released together,
// with no other key, switch it on (again, off). A fifth layer, E, has the keys
// that keep it on (CPCESP: the copy cursor and COPY); pressed alone, without CS
// or SS, they give their E entry. Any other key ends it: with the machine's
// modifier B (CTRL on the CPC) while it is held, or plain if keys of the E
// layer were used.
#define INPUT_ZX_KEYS   40
#define INPUT_ZX_CS     0       // Row 0, column 0
#define INPUT_ZX_SS     36      // Row 7, column 1
#define INPUT_FOLLOW    0xFE
#define INPUT_ZX_HOLD   12      // Machine keys the ZX keyboard can hold at once
#define INPUT_ZX_LAYERS 5       // None, CS, SS, CS + SS, E
#define INPUT_ZX_LEAD   1       // Scans between a modifier change and a key change (see zxScan)

// Machine keys that make modifier A or B in the PS/2 table, for typing in the
// interface (uiChar): their virtual keys, at most
#define INPUT_MOD_KEYS  4

// Joysticks: the DB9 joysticks through a PS/2 adapter, fabgl's
// VK_JOY1LEFT to VK_JOY2Z: two of 12 inputs (left, right, up, down, start,
// mode, A, B, C, X, Y, Z), id = joystick * 12 + input. One input does one
// thing: no combinations (D12).
#define INPUT_JOY_INPUTS 24

// Overlays: small lists over the default table that switch on and off with an
// option (CPCESP: cursor keys as joystick)
#define INPUT_OVERLAYS  4

// Actions: a source key, with its modifiers, bound to
// an action of the emulator's interface (an index in its table: UI_REM's
// shortcuts). The key runs the action and does not reach the machine. PS/2
// modifiers are SHIFT and CTRL, as UI_REM's SC_SHIFT and SC_CONTROL, matched
// exactly; a ZX key's are its layer (CS, SS, both).
#define INPUT_SRC_PS2       0
#define INPUT_SRC_ZX        1
#define INPUT_SRC_JOY       2
#define INPUT_MOD_SHIFT     1
#define INPUT_MOD_CTRL      2
#define INPUT_ZX_LAYER_CS   1
#define INPUT_ZX_LAYER_SS   2
#define INPUT_BINDS         64      // Bindings at most
#define INPUT_NO_ACTION     -1

struct input_bind_t {
    uint8_t src;        // INPUT_SRC_*
    uint8_t mod;        // INPUT_MOD_* (PS/2), INPUT_ZX_LAYER_* (ZX)
    uint8_t id;         // PS/2 key id, ZX key
    uint8_t action;     // Index in the emulator's table of actions
};

// The interface: what a source key gives its menus and browsers,
// a fabgl virtual key. A PS/2 key gives its own (fabgl's US layout) unless it
// has an exception; a ZX key, its entry in a table of four layers of 40 (none,
// CS, SS, both: INPUT_ZX_LAYER_*), VK_NONE nothing.
#define INPUT_UI_EXCEPTIONS 16      // Exceptions at most

struct input_ui_t {
    uint8_t src;        // INPUT_SRC_*
    uint8_t id;         // PS/2 key id
    uint16_t vk;        // The fabgl::VirtualKey the interface gets
};

// The user's changes: only what differs from the defaults, kept
// in RAM and saved by the emulator as one blob (NVS key "keymap"):
//   [version: 1 B][n: 2 B, little endian][record x n]
//   record (4 B): source << 6 | destination << 4 | modifier << 2, id, value (2 B, LE)
// A destination code, as joyGet and joySet give it: destination << 8 | value.
#define INPUT_DEST_EMU      0       // A machine key (INPUT_NONE: nothing)
#define INPUT_DEST_UI       1       // A virtual key for the interface
#define INPUT_DEST_ACTION   2       // An action of the interface
#define INPUT_DEST_MACRO    3       // Reserved
#define INPUT_CODE(dest, value) ((uint16_t) ((dest) << 8 | (value)))
#define INPUT_USER_MAX      64      // Changes at most
#define INPUT_BLOB_VERSION  1
#define INPUT_BLOB_MAX      (3 + 4 * INPUT_USER_MAX)

struct input_user_t {
    uint8_t src, dest, mod, id;
    uint16_t value;
};

// One entry of a table: a source id and what it gives
struct input_entry_t {
    uint8_t id;
    uint8_t value;
};

// What the emulator gives
struct input_machine_t {
    uint8_t modA = INPUT_NONE;          // The machine keys INPUT_WITH_A and INPUT_WITH_B add
    uint8_t modB = INPUT_NONE;
    const uint8_t* defPS2 = nullptr;    // [256]: PS/2 key id -> machine key, the defaults
    const uint8_t* defZX = nullptr;     // [200]: ZX key in its layer -> machine key, nullptr none
    const uint8_t* defJOY = nullptr;    // [24]: joystick input -> machine key, nullptr none
    const input_ui_t* defUI = nullptr;  // The interface's exceptions, the defaults
    uint8_t defUIN = 0;
    const uint16_t* defZXUI = nullptr;  // [160]: ZX key in its layer -> interface, nullptr INPUT_REM's
    // A machine key went down (the first source holding it) or up (the last
    // one releasing it): the machine applies it to its matrix
    void (*keyChange)(uint8_t key, bool down) = nullptr;
    // The character a machine key types with its modifiers A and B, 0 none:
    // typing in the interface goes through the machine's keyboard
    int (*keyChar)(uint8_t key, bool modA, bool modB) = nullptr;
};

class INPUT_REM {

public:

    static void init(const input_machine_t& machine);

    // The PS/2 key id of a keyboard event; for an injected one (no scancode),
    // from its virtual key. INPUT_NONE if it is not a keyboard key.
    static uint8_t ps2Id(const fabgl::VirtualKeyItem& item);

    // A PS/2 keyboard event to the machine. The keyboard's auto repeat is
    // dropped: a key down while it is down, or up while it is up, does nothing.
    static void ps2Event(const fabgl::VirtualKeyItem& item);

    // The ZX keyboard's matrix, as scanned (8 rows, keys in bits 0-4, active
    // low), once a frame from the task that owns the machine's keys: only what
    // changed reaches the machine. Keys held when releaseAll ran are left out
    // until they go up. Modifiers and keys never change in the same scan: the
    // CPC's firmware takes a key as down if it was in its last scan or in the
    // one before (6128 ROM &0883), and SHIFT and CONTROL for every key from that
    // too (&1D49), so a modifier and a key changing together get mixed up (CS +
    // 5 from CS alone gave SHIFT + cursor, and so did the cursor's repeat when 5
    // was released with CS held). One scan apart is the least that works.
    static void zxScan(const uint8_t cols[8]);

    // Extended mode on (for an indicator)
    static bool zxExtended() { return zxEMode; }

    // A machine key (with its modifier, if the value carries one) pressed or
    // released by any source. Counted: the machine sees the key up when the
    // last source holding it lets it go.
    static void press(uint8_t key, bool down);

    // Everything up: the machine's held keys and the keyboard's state. After
    // the interface, a snapshot, or a change of tables.
    static void releaseAll();

    // An overlay on or off (entries nullptr or n 0). The table is rebuilt and
    // every key released, so none is left down on its old target.
    static void setOverlay(uint8_t slot, const input_entry_t* entries, uint8_t n);

    // The actions' bindings, copied (again whenever they change). Kept apart
    // from init: the emulator's interface may give them before or after it.
    static void setBinds(const input_bind_t* binds, int n);

    // The PS/2 key id of a virtual key of fabgl's US layout, INPUT_NONE if none
    static uint8_t ps2IdOf(fabgl::VirtualKey vk) { return idFromVK(vk); }

    // The action a PS/2 key down runs with the modifiers it came with,
    // INPUT_NO_ACTION if none. Auto repeat is not dropped: an action repeats
    // while its key is held, as the volume's should.
    static int ps2Action(const fabgl::VirtualKeyItem& item);

    // The action of a ZX key just pressed in its layer, INPUT_NO_ACTION if none.
    // Once a frame with the scanned matrix, before zxScan: when it gives one the
    // emulator runs it and releaseAll keeps the keys held out of the machine.
    static int zxAction(const uint8_t cols[8]);

    // A joystick event's input (INPUT_NONE: not a joystick's)
    static uint8_t joyId(const fabgl::VirtualKeyItem& item);

    // The action a joystick input down runs, INPUT_NO_ACTION if none
    static int joyAction(const fabgl::VirtualKeyItem& item);

    // A joystick event to the machine, as ps2Event: repeats dropped, counted
    static void joyEvent(const fabgl::VirtualKeyItem& item);

    // What a joystick input does, as a destination code (INPUT_CODE): the
    // user's change or the default; and a new one, kept as a change only when
    // it differs from the default (the tables are rebuilt, keys released)
    static uint16_t joyGet(uint8_t id);
    static uint16_t joyDefault(uint8_t id);
    static void joySet(uint8_t id, uint16_t code);

    // The user's changes from a saved blob (a wrong one is ignored), and to one:
    // its length, 3 with no changes
    static void userLoad(const uint8_t* blob, size_t len);
    static size_t userSave(uint8_t* blob, size_t max);

    // The virtual key a PS/2 event gives the interface: its own, or its
    // exception's
    static fabgl::VirtualKey uiKey(const fabgl::VirtualKeyItem& item);

    // The virtual key the ZX keyboard gives the interface: the first key down
    // with an entry in its layer, VK_NONE none. shift: it came with CS alone
    // (the browsers' commands are CS + letter).
    static fabgl::VirtualKey zxUIKey(const uint8_t cols[8], bool& shift);

    // Typing in the interface: the character a PS/2 key down
    // types as the machine's keyboard would, with the table in use and the
    // machine's modifiers held on the PC's keyboard (kbd); 0 none. The PC's
    // CAPS LOCK still gives capitals.
    static int uiChar(const fabgl::VirtualKeyItem& item, fabgl::Keyboard* kbd);

    // The same for the ZX keyboard: the first key down in its layer that types
    // something, 0 none
    static int zxChar(const uint8_t cols[8]);

private:

    static void build();
    static int findUser(uint8_t src, uint8_t mod, uint8_t id);
    static void count(uint8_t key, bool down);
    static uint8_t idFromVK(fabgl::VirtualKey vk);
    static fabgl::VirtualKey vkFromId(uint8_t id);
    static int machineChar(uint8_t value, bool a, bool b);

    static input_machine_t machine;
    static uint8_t emuPS2[256];                         // The table in use: defaults and overlays
    static uint8_t ps2Down[32];                         // PS/2 keys down, by id
    static uint8_t emuJOY[INPUT_JOY_INPUTS];            // The joysticks' table in use
    static uint32_t joyDown;                            // Joystick inputs down, by id
    static fabgl::VirtualKey modVK[2][INPUT_MOD_KEYS];  // The virtual keys of the PS/2 keys on modifier A and B
    static uint8_t held[INPUT_KEYS];                    // Sources holding each machine key
    static const input_entry_t* overlay[INPUT_OVERLAYS];
    static uint8_t overlayN[INPUT_OVERLAYS];

    static input_bind_t binds[INPUT_BINDS];
    static uint8_t bindsN;
    static uint8_t ps2Bound[32];                        // PS/2 keys with a binding, by id
    static uint8_t zxActPrev[8];                        // The matrix zxAction last saw

    static input_user_t user[INPUT_USER_MAX];
    static uint8_t userN;

    static input_ui_t uiExc[INPUT_UI_EXCEPTIONS];
    static uint8_t uiExcN;
    static uint8_t uiBound[32];                         // PS/2 keys with an exception, by id

    static uint8_t zxPrev[8];                           // The matrix last scanned
    static uint8_t zxIgnore[5];                         // Keys held through a releaseAll, by key
    static uint8_t zxHeld[INPUT_ZX_HOLD];               // Machine keys the ZX keyboard holds
    static uint8_t zxHeldN;
    static bool zxReleased;                             // releaseAll ran since the last scan
    static bool zxTapArmed;                             // CS and SS down together, with no other key yet
    static bool zxEMode;                                // Extended mode on
    static bool zxESticky;                              // Keys of the E layer used: another key ends it plain
    static uint8_t zxEKey;                              // The key that ended it with modifier B, while held (INPUT_NONE none)
    static uint8_t zxEHeld[5];                          // Keys pressed in the E layer, while held, by key
    static uint8_t zxModWait;                           // Scans before a modifier may change (after a key did)
    static uint8_t zxKeyWait;                           // Scans before a key may go down (after a modifier changed)

};

#endif // INPUT_REM_H
