/*

INPUT_REM, the input mapping shared by the RETROESPMachine emulators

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

#include "input_rem.h"
#include <string.h>

input_machine_t INPUT_REM::machine;
uint8_t INPUT_REM::emuPS2[256];
uint8_t INPUT_REM::ps2Down[32];
uint8_t INPUT_REM::emuJOY[INPUT_JOY_INPUTS];
uint32_t INPUT_REM::joyDown = 0;
fabgl::VirtualKey INPUT_REM::modVK[2][INPUT_MOD_KEYS];
uint8_t INPUT_REM::held[INPUT_KEYS];
const input_entry_t* INPUT_REM::overlay[INPUT_OVERLAYS] = { nullptr };
uint8_t INPUT_REM::overlayN[INPUT_OVERLAYS] = { 0 };
input_bind_t INPUT_REM::binds[INPUT_BINDS];
uint8_t INPUT_REM::bindsN = 0;
uint8_t INPUT_REM::ps2Bound[32] = { 0 };
uint8_t INPUT_REM::zxActPrev[8] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
input_user_t INPUT_REM::user[INPUT_USER_MAX];
uint8_t INPUT_REM::userN = 0;
input_ui_t INPUT_REM::uiExc[INPUT_UI_EXCEPTIONS];
uint8_t INPUT_REM::uiExcN = 0;
uint8_t INPUT_REM::uiBound[32] = { 0 };

// The ZX keyboard in the interface, for every emulator unless it gives its own:
// ESPectrum's ZXKbdRead in menus and browsers. 7 6 5 8 move, ENTER and 0
// accept, SPACE (BREAK) and 9 go back, B is the BMP capture; with CS, 0 deletes,
// ENTER selects and letters are the browsers' commands; with SS, characters.
#define VK(k) fabgl::VK_##k
static const uint16_t zxUIDefault[4 * INPUT_ZX_KEYS] = {
    // none: navigation
    VK(NONE), VK(NONE), VK(NONE), VK(NONE), VK(NONE),   // CS Z X C V
    VK(NONE), VK(NONE), VK(NONE), VK(NONE), VK(NONE),   // A S D F G
    VK(NONE), VK(NONE), VK(NONE), VK(NONE), VK(NONE),   // Q W E R T
    VK(NONE), VK(NONE), VK(NONE), VK(NONE), VK(LEFT),   // 1 2 3 4 5
    VK(RETURN), VK(ESCAPE), VK(RIGHT), VK(UP), VK(DOWN),   // 0 9 8 7 6
    VK(NONE), VK(NONE), VK(NONE), VK(NONE), VK(NONE),   // P O I U Y
    VK(RETURN), VK(NONE), VK(NONE), VK(NONE), VK(NONE),   // ENTER L K J H
    VK(ESCAPE), VK(NONE), VK(NONE), VK(NONE), VK(PRINTSCREEN),   // SPACE SS M N B
    // CS: navigation and the browsers' commands
    VK(NONE), VK(NONE), VK(NONE), VK(NONE), VK(NONE),   // CS Z X C V
    VK(NONE), VK(NONE), VK(D), VK(F), VK(NONE),   // A S D F G
    VK(NONE), VK(NONE), VK(NONE), VK(R), VK(T),   // Q W E R T
    VK(NONE), VK(NONE), VK(NONE), VK(NONE), VK(LEFT),   // 1 2 3 4 5
    VK(BACKSPACE), VK(NONE), VK(RIGHT), VK(UP), VK(DOWN),   // 0 9 8 7 6
    VK(P), VK(NONE), VK(NONE), VK(U), VK(NONE),   // P O I U Y
    VK(JOY1C), VK(NONE), VK(NONE), VK(NONE), VK(NONE),   // ENTER L K J H
    VK(ESCAPE), VK(NONE), VK(M), VK(N), VK(B),   // SPACE SS M N B
    // SS: characters
    VK(NONE), VK(z), VK(x), VK(c), VK(v),   // CS Z X C V
    VK(a), VK(s), VK(d), VK(f), VK(g),   // A S D F G
    VK(q), VK(w), VK(e), VK(r), VK(t),   // Q W E R T
    VK(1), VK(2), VK(3), VK(4), VK(5),   // 1 2 3 4 5
    VK(0), VK(9), VK(8), VK(7), VK(6),   // 0 9 8 7 6
    VK(p), VK(o), VK(i), VK(u), VK(y),   // P O I U Y
    VK(NONE), VK(l), VK(k), VK(j), VK(h),   // ENTER L K J H
    VK(SPACE), VK(NONE), VK(m), VK(n), VK(b),   // SPACE SS M N B
    // CS + SS: characters, capitals
    VK(NONE), VK(Z), VK(X), VK(C), VK(V),   // CS Z X C V
    VK(A), VK(S), VK(D), VK(F), VK(G),   // A S D F G
    VK(Q), VK(W), VK(E), VK(R), VK(T),   // Q W E R T
    VK(1), VK(2), VK(3), VK(4), VK(5),   // 1 2 3 4 5
    VK(0), VK(9), VK(8), VK(7), VK(6),   // 0 9 8 7 6
    VK(P), VK(O), VK(I), VK(U), VK(Y),   // P O I U Y
    VK(NONE), VK(L), VK(K), VK(J), VK(H),   // ENTER L K J H
    VK(SPACE), VK(NONE), VK(M), VK(N), VK(B),   // SPACE SS M N B
};
#undef VK
uint8_t INPUT_REM::zxPrev[8] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
uint8_t INPUT_REM::zxIgnore[5] = { 0 };
uint8_t INPUT_REM::zxHeld[INPUT_ZX_HOLD];
uint8_t INPUT_REM::zxHeldN = 0;
bool INPUT_REM::zxReleased = false;
bool INPUT_REM::zxTapArmed = false;
bool INPUT_REM::zxEMode = false;
bool INPUT_REM::zxESticky = false;
uint8_t INPUT_REM::zxEKey = INPUT_NONE;
uint8_t INPUT_REM::zxEHeld[5] = { 0 };
uint8_t INPUT_REM::zxModWait = 0;
uint8_t INPUT_REM::zxKeyWait = 0;

void INPUT_REM::init(const input_machine_t& m) {
    machine = m;
    memset(held, 0, sizeof(held));
    memset(ps2Down, 0, sizeof(ps2Down));
    build();

    uiExcN = 0;
    memset(uiBound, 0, sizeof(uiBound));
    for (int i = 0; i < m.defUIN && uiExcN < INPUT_UI_EXCEPTIONS; i++) {
        uiExc[uiExcN++] = m.defUI[i];
        if (m.defUI[i].src == INPUT_SRC_PS2) uiBound[m.defUI[i].id >> 3] |= 1 << (m.defUI[i].id & 7);
    }
}

// The table in use: the defaults, then the overlays switched on, in slot order.
// Keys held go up first, as they might not be where the new table puts them.
void INPUT_REM::build() {
    releaseAll();
    if (machine.defPS2) memcpy(emuPS2, machine.defPS2, sizeof(emuPS2));
    else memset(emuPS2, INPUT_NONE, sizeof(emuPS2));
    for (int s = 0; s < INPUT_OVERLAYS; s++)
        for (int i = 0; i < overlayN[s]; i++)
            emuPS2[overlay[s][i].id] = overlay[s][i].value;

    if (machine.defJOY) memcpy(emuJOY, machine.defJOY, sizeof(emuJOY));
    else memset(emuJOY, INPUT_NONE, sizeof(emuJOY));

    // The user's changes: a machine key, or none where an input runs an action
    for (int i = 0; i < userN; i++)
        if (user[i].src == INPUT_SRC_JOY && user[i].id < INPUT_JOY_INPUTS)
            emuJOY[user[i].id] = user[i].dest == INPUT_DEST_EMU ? user[i].value : INPUT_NONE;

    // The PS/2 keys on the machine's modifiers, by virtual key: what is held
    // while typing in the interface, where the machine does not run
    int n[2] = { 0, 0 };
    for (int s = 0; s < 2; s++)
        for (int i = 0; i < INPUT_MOD_KEYS; i++) modVK[s][i] = fabgl::VK_NONE;
    for (int id = 0; id < 256; id++) {
        const int s = emuPS2[id] == machine.modA ? 0 : emuPS2[id] == machine.modB ? 1 : -1;
        if (s < 0 || emuPS2[id] == INPUT_NONE || n[s] == INPUT_MOD_KEYS) continue;
        const fabgl::VirtualKey vk = vkFromId(id);
        if (vk != fabgl::VK_NONE) modVK[s][n[s]++] = vk;
    }
}

void INPUT_REM::setOverlay(uint8_t slot, const input_entry_t* entries, uint8_t n) {
    if (slot >= INPUT_OVERLAYS) return;
    overlay[slot] = entries;
    overlayN[slot] = entries ? n : 0;
    build();
}

void INPUT_REM::setBinds(const input_bind_t* b, int n) {
    if (n > INPUT_BINDS) n = INPUT_BINDS;
    memcpy(binds, b, n * sizeof(input_bind_t));
    bindsN = n;
    memset(ps2Bound, 0, sizeof(ps2Bound));
    for (int i = 0; i < n; i++)
        if (binds[i].src == INPUT_SRC_PS2) ps2Bound[binds[i].id >> 3] |= 1 << (binds[i].id & 7);
}

int INPUT_REM::ps2Action(const fabgl::VirtualKeyItem& item) {

    const uint8_t id = ps2Id(item);
    if (id == INPUT_NONE || !(ps2Bound[id >> 3] & (1 << (id & 7)))) return INPUT_NO_ACTION;

    const uint8_t mod = (item.SHIFT ? INPUT_MOD_SHIFT : 0) | (item.CTRL ? INPUT_MOD_CTRL : 0);
    for (int i = 0; i < bindsN; i++)
        if (binds[i].src == INPUT_SRC_PS2 && binds[i].id == id && binds[i].mod == mod) return binds[i].action;

    return INPUT_NO_ACTION;

}

fabgl::VirtualKey INPUT_REM::uiKey(const fabgl::VirtualKeyItem& item) {

    const uint8_t id = ps2Id(item);
    if (id == INPUT_NONE || !(uiBound[id >> 3] & (1 << (id & 7)))) return item.vk;

    for (int i = 0; i < uiExcN; i++)
        if (uiExc[i].src == INPUT_SRC_PS2 && uiExc[i].id == id) return (fabgl::VirtualKey) uiExc[i].vk;

    return item.vk;

}

uint8_t INPUT_REM::ps2Id(const fabgl::VirtualKeyItem& item) {

    const uint8_t* s = item.scancode;
    uint8_t c;

    switch (s[0]) {
        case 0x00: return idFromVK(item.vk);            // Injected: no scancode
        case 0xE0: c = s[1] == 0xF0 ? s[2] : s[1];      // Extended, down or up
                   return c < 0x80 ? 0x80 | c : INPUT_NONE;
        case 0xE1: return INPUT_ID_PAUSE;
        case 0xE2: return INPUT_NONE;                   // A joystick adapter's button
        case 0xF0: c = s[1]; break;                     // One byte, up
        default:   c = s[0];                            // One byte, down
    }

    return (c < 0x80 || c == 0x83 || c == 0x84) ? c : INPUT_NONE;

}

// The key of a virtual key injected without its scancode (the
// modifiers put back after the interface, a second keyboard's events before
// they came with theirs): back from what fabgl's US layout makes of each key.
// Rare, so a search of the layout's tables in flash.
uint8_t INPUT_REM::idFromVK(fabgl::VirtualKey vk) {

    using namespace fabgl;

    if (vk == VK_NONE) return INPUT_NONE;
    if (vk == VK_PAUSE) return INPUT_ID_PAUSE;

    // Capitals: the CAPSLOCK inverted letter
    if (vk >= VK_A && vk <= VK_Z) vk = (VirtualKey) (vk - VK_A + VK_a);

    // Keypad with NUMLOCK on: the key's own virtual key is the other one
    static const VirtualKey keypad[][2] = {
        { VK_KP_PERIOD, VK_KP_DELETE }, { VK_KP_0, VK_KP_INSERT }, { VK_KP_1, VK_KP_END },
        { VK_KP_2, VK_KP_DOWN }, { VK_KP_3, VK_KP_PAGEDOWN }, { VK_KP_4, VK_KP_LEFT },
        { VK_KP_5, VK_KP_CENTER }, { VK_KP_6, VK_KP_RIGHT }, { VK_KP_7, VK_KP_HOME },
        { VK_KP_8, VK_KP_UP }, { VK_KP_9, VK_KP_PAGEUP },
    };
    for (auto& k : keypad) if (vk == k[0]) { vk = k[1]; break; }

    const KeyboardLayout& l = USLayout;

    // The key that gives it with no modifier
    auto key = [&l](VirtualKey v) -> uint8_t {
        const int nOne = sizeof(l.scancodeToVK) / sizeof(l.scancodeToVK[0]);
        for (int i = 0; i < nOne && l.scancodeToVK[i].scancode; i++)
            if (l.scancodeToVK[i].virtualKey == v) return l.scancodeToVK[i].scancode;
        const int nEx = sizeof(l.exScancodeToVK) / sizeof(l.exScancodeToVK[0]);
        for (int i = 0; i < nEx && l.exScancodeToVK[i].scancode; i++)
            if (l.exScancodeToVK[i].virtualKey == v) return 0x80 | l.exScancodeToVK[i].scancode;
        return INPUT_NONE;
    };

    const uint8_t id = key(vk);
    if (id != INPUT_NONE) return id;

    // None: a virtual key made with SHIFT (or another modifier), from the key's
    // own. Only then: the table also makes the plain letters (VK_A with SHIFT
    // and CAPSLOCK gives VK_a), and a letter taken back through it was lost
    const int nAlt = sizeof(l.alternateVK) / sizeof(l.alternateVK[0]);
    for (int i = 0; i < nAlt && l.alternateVK[i].reqVirtualKey != VK_NONE; i++)
        if (l.alternateVK[i].virtualKey == vk) return key(l.alternateVK[i].reqVirtualKey);

    return INPUT_NONE;

}

// The virtual key fabgl's US layout gives a PS/2 key id (without SHIFT or NUMLOCK)
fabgl::VirtualKey INPUT_REM::vkFromId(uint8_t id) {

    using namespace fabgl;

    if (id == INPUT_ID_PAUSE) return VK_PAUSE;

    const KeyboardLayout& l = USLayout;
    const bool ex = (id & 0x80) && id != 0x83 && id != 0x84;
    const uint8_t code = ex ? id & 0x7F : id;

    if (ex) {
        const int nEx = sizeof(l.exScancodeToVK) / sizeof(l.exScancodeToVK[0]);
        for (int i = 0; i < nEx && l.exScancodeToVK[i].scancode; i++)
            if (l.exScancodeToVK[i].scancode == code) return l.exScancodeToVK[i].virtualKey;
    } else {
        const int nOne = sizeof(l.scancodeToVK) / sizeof(l.scancodeToVK[0]);
        for (int i = 0; i < nOne && l.scancodeToVK[i].scancode; i++)
            if (l.scancodeToVK[i].scancode == code) return l.scancodeToVK[i].virtualKey;
    }

    return VK_NONE;

}

// The character of a table entry (a machine key, maybe with a modifier), with
// the modifiers held besides
int INPUT_REM::machineChar(uint8_t value, bool a, bool b) {

    if (!machine.keyChar || value >= INPUT_RESERVED) return 0;
    if (value >= INPUT_WITH_B) { value -= INPUT_WITH_B; b = true; }
    else if (value >= INPUT_WITH_A) { value -= INPUT_WITH_A; a = true; }
    if (value == machine.modA || value == machine.modB) return 0;

    return machine.keyChar(value, a, b);

}

int INPUT_REM::uiChar(const fabgl::VirtualKeyItem& item, fabgl::Keyboard* kbd) {

    if (!item.down) return 0;

    const uint8_t id = ps2Id(item);
    if (id == INPUT_NONE) return 0;

    bool held[2] = { false, false };
    if (kbd)
        for (int s = 0; s < 2; s++)
            for (int i = 0; i < INPUT_MOD_KEYS && modVK[s][i] != fabgl::VK_NONE; i++)
                if (kbd->isVKDown(modVK[s][i])) held[s] = true;

    int c = machineChar(emuPS2[id], held[0], held[1]);

    if (item.CAPSLOCK && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) c ^= 0x20;

    return c;

}

uint8_t INPUT_REM::joyId(const fabgl::VirtualKeyItem& item) {
    return item.vk >= fabgl::VK_JOY1LEFT && item.vk <= fabgl::VK_JOY2Z ? item.vk - fabgl::VK_JOY1LEFT : INPUT_NONE;
}

int INPUT_REM::joyAction(const fabgl::VirtualKeyItem& item) {

    const uint8_t id = joyId(item);
    if (!item.down || id == INPUT_NONE) return INPUT_NO_ACTION;

    // A change of the user's comes before the defaults
    const int u = findUser(INPUT_SRC_JOY, 0, id);
    if (u >= 0) return user[u].dest == INPUT_DEST_ACTION ? user[u].value : INPUT_NO_ACTION;

    for (int i = 0; i < bindsN; i++)
        if (binds[i].src == INPUT_SRC_JOY && binds[i].id == id) return binds[i].action;

    return INPUT_NO_ACTION;

}

void INPUT_REM::joyEvent(const fabgl::VirtualKeyItem& item) {

    const uint8_t id = joyId(item);
    if (id == INPUT_NONE) return;

    const uint32_t mask = 1u << id;
    if (item.down) {
        if (joyDown & mask) return;     // Repeat
        joyDown |= mask;
    } else {
        if (!(joyDown & mask)) return;  // Not pressed here
        joyDown &= ~mask;
    }

    press(emuJOY[id], item.down);

}

int INPUT_REM::findUser(uint8_t src, uint8_t mod, uint8_t id) {
    for (int i = 0; i < userN; i++)
        if (user[i].src == src && user[i].mod == mod && user[i].id == id) return i;
    return -1;
}

uint16_t INPUT_REM::joyDefault(uint8_t id) {
    if (id >= INPUT_JOY_INPUTS) return INPUT_CODE(INPUT_DEST_EMU, INPUT_NONE);
    for (int i = 0; i < bindsN; i++)
        if (binds[i].src == INPUT_SRC_JOY && binds[i].id == id) return INPUT_CODE(INPUT_DEST_ACTION, binds[i].action);
    return INPUT_CODE(INPUT_DEST_EMU, machine.defJOY ? machine.defJOY[id] : INPUT_NONE);
}

uint16_t INPUT_REM::joyGet(uint8_t id) {
    const int u = findUser(INPUT_SRC_JOY, 0, id);
    return u >= 0 ? INPUT_CODE(user[u].dest, user[u].value) : joyDefault(id);
}

void INPUT_REM::joySet(uint8_t id, uint16_t code) {

    if (id >= INPUT_JOY_INPUTS) return;

    int u = findUser(INPUT_SRC_JOY, 0, id);
    if (code == joyDefault(id)) {
        if (u >= 0) user[u] = user[--userN];
    } else {
        if (u < 0) {
            if (userN == INPUT_USER_MAX) return;
            u = userN++;
        }
        user[u] = { INPUT_SRC_JOY, (uint8_t) (code >> 8), 0, id, (uint16_t) (code & 0xFF) };
    }

    build();

}

void INPUT_REM::userLoad(const uint8_t* b, size_t len) {

    userN = 0;
    if (b && len >= 3 && b[0] == INPUT_BLOB_VERSION) {
        const size_t n = b[1] | b[2] << 8;
        if (len >= 3 + 4 * n)
            for (size_t i = 0; i < n && userN < INPUT_USER_MAX; i++) {
                const uint8_t* r = b + 3 + 4 * i;
                user[userN++] = { (uint8_t) (r[0] >> 6), (uint8_t) ((r[0] >> 4) & 3), (uint8_t) ((r[0] >> 2) & 3),
                                  r[1], (uint16_t) (r[2] | r[3] << 8) };
            }
    }

    build();

}

size_t INPUT_REM::userSave(uint8_t* b, size_t max) {

    if (max < 3) return 0;
    size_t n = 0;
    while (n < userN && 3 + 4 * (n + 1) <= max) {
        uint8_t* r = b + 3 + 4 * n;
        const input_user_t& u = user[n];
        r[0] = u.src << 6 | u.dest << 4 | u.mod << 2;
        r[1] = u.id;
        r[2] = u.value & 0xFF;
        r[3] = u.value >> 8;
        n++;
    }
    b[0] = INPUT_BLOB_VERSION;
    b[1] = n & 0xFF;
    b[2] = n >> 8;
    return 3 + 4 * n;

}

void INPUT_REM::ps2Event(const fabgl::VirtualKeyItem& item) {

    const uint8_t id = ps2Id(item);
    if (id == INPUT_NONE) return;

    uint8_t& byte = ps2Down[id >> 3];
    const uint8_t mask = 1 << (id & 7);

    if (item.down) {
        if (byte & mask) return;    // Auto repeat
        byte |= mask;
    } else {
        if (!(byte & mask)) return; // Not pressed here: taken by the interface, or before a rebuild
        byte &= ~mask;
    }

    press(emuPS2[id], item.down);

}

void INPUT_REM::press(uint8_t key, bool down) {

    if (key >= INPUT_RESERVED) return;

    uint8_t mod = INPUT_NONE;
    if (key >= INPUT_WITH_B) { key -= INPUT_WITH_B; mod = machine.modB; }
    else if (key >= INPUT_WITH_A) { key -= INPUT_WITH_A; mod = machine.modA; }

    // The modifier first going down and last going up, as fingers do
    if (down) {
        if (mod != INPUT_NONE) count(mod, true);
        count(key, true);
    } else {
        count(key, false);
        if (mod != INPUT_NONE) count(mod, false);
    }

}

void INPUT_REM::count(uint8_t key, bool down) {

    if (key >= INPUT_KEYS) return;

    if (down) {
        if (held[key] == 0xFF) return;
        if (held[key]++ == 0 && machine.keyChange) machine.keyChange(key, true);
    } else {
        if (held[key] == 0) return;     // Released already (releaseAll)
        if (--held[key] == 0 && machine.keyChange) machine.keyChange(key, false);
    }

}

void INPUT_REM::releaseAll() {

    for (int k = 0; k < INPUT_KEYS; k++)
        if (held[k]) {
            held[k] = 0;
            if (machine.keyChange) machine.keyChange(k, false);
        }

    memset(ps2Down, 0, sizeof(ps2Down));
    joyDown = 0;

    zxHeldN = 0;
    zxReleased = true;
    zxTapArmed = false;
    zxEMode = false;
    zxESticky = false;
    zxEKey = INPUT_NONE;
    memset(zxEHeld, 0, sizeof(zxEHeld));
    zxModWait = 0;
    zxKeyWait = 0;

}

static inline bool zxIsDown(const uint8_t cols[8], int k) {
    return !(cols[k / 5] & (1 << (k % 5)));
}

int INPUT_REM::zxAction(const uint8_t cols[8]) {

    if (memcmp(cols, zxActPrev, sizeof(zxActPrev)) == 0) return INPUT_NO_ACTION;

    const uint8_t layer = (zxIsDown(cols, INPUT_ZX_CS) ? INPUT_ZX_LAYER_CS : 0)
                        | (zxIsDown(cols, INPUT_ZX_SS) ? INPUT_ZX_LAYER_SS : 0);

    // The first binding in the list whose key went down, as the old table did
    int action = INPUT_NO_ACTION;
    for (int i = 0; i < bindsN; i++) {
        const input_bind_t& b = binds[i];
        if (b.src == INPUT_SRC_ZX && b.mod == layer && zxIsDown(cols, b.id) && !zxIsDown(zxActPrev, b.id)) {
            action = b.action;
            break;
        }
    }

    memcpy(zxActPrev, cols, sizeof(zxActPrev));
    return action;

}

fabgl::VirtualKey INPUT_REM::zxUIKey(const uint8_t cols[8], bool& shift) {

    const uint8_t layer = (zxIsDown(cols, INPUT_ZX_CS) ? INPUT_ZX_LAYER_CS : 0)
                        | (zxIsDown(cols, INPUT_ZX_SS) ? INPUT_ZX_LAYER_SS : 0);
    const uint16_t* t = (machine.defZXUI ? machine.defZXUI : zxUIDefault) + layer * INPUT_ZX_KEYS;

    shift = layer == INPUT_ZX_LAYER_CS;
    for (int k = 0; k < INPUT_ZX_KEYS; k++)
        if (k != INPUT_ZX_CS && k != INPUT_ZX_SS && t[k] != fabgl::VK_NONE && zxIsDown(cols, k))
            return (fabgl::VirtualKey) t[k];

    return fabgl::VK_NONE;

}

int INPUT_REM::zxChar(const uint8_t cols[8]) {

    if (!machine.defZX) return 0;

    const bool cs = zxIsDown(cols, INPUT_ZX_CS), ss = zxIsDown(cols, INPUT_ZX_SS);
    const uint8_t layer = (cs ? INPUT_ZX_LAYER_CS : 0) | (ss ? INPUT_ZX_LAYER_SS : 0);
    const uint8_t* t = machine.defZX + layer * INPUT_ZX_KEYS;

    // CS and SS, where the layer follows the base one: the machine keys they are
    auto modsOf = [&](uint8_t k, bool& a, bool& b) {
        const uint8_t v = machine.defZX[k];
        if (v == machine.modA) a = true;
        if (v == machine.modB) b = true;
    };

    for (int k = 0; k < INPUT_ZX_KEYS; k++) {
        if (k == INPUT_ZX_CS || k == INPUT_ZX_SS || !zxIsDown(cols, k)) continue;
        uint8_t v = t[k];
        bool a = false, b = false;
        if (v == INPUT_FOLLOW) {
            v = machine.defZX[k];
            if (cs) modsOf(INPUT_ZX_CS, a, b);
            if (ss) modsOf(INPUT_ZX_SS, a, b);
        }
        const int c = machineChar(v, a, b);
        if (c) return c;
    }

    return 0;

}

void INPUT_REM::zxScan(const uint8_t cols[8]) {

    if (!machine.defZX) return;

    // Keys held through a releaseAll stay out until they go up, as the PS/2's:
    // those down in the first scan after it (the matrix before it may not have
    // the key that opened the interface, read after the last scan)
    if (zxReleased) {
        zxReleased = false;
        memset(zxIgnore, 0, sizeof(zxIgnore));
        for (int k = 0; k < INPUT_ZX_KEYS; k++)
            if (zxIsDown(cols, k)) zxIgnore[k >> 3] |= 1 << (k & 7);
    } else if (!zxModWait && !zxKeyWait && memcmp(cols, zxPrev, sizeof(zxPrev)) == 0) return;
    if (zxModWait) zxModWait--;
    if (zxKeyWait) zxKeyWait--;

    uint8_t before[8];
    memcpy(before, zxPrev, sizeof(before));
    memcpy(zxPrev, cols, sizeof(zxPrev));

    bool down[INPUT_ZX_KEYS];
    for (int k = 0; k < INPUT_ZX_KEYS; k++) {
        const uint8_t bit = 1 << (k & 7);
        down[k] = zxIsDown(cols, k);
        if (!down[k]) zxIgnore[k >> 3] &= ~bit;
        else if (zxIgnore[k >> 3] & bit) down[k] = false;
    }

    // Extended mode: CS and SS down together with no other key, then both up,
    // switch it. A key pressed while it is on: alone and with an entry in the E
    // layer, it gives that and keeps the mode on; otherwise it ends the mode,
    // with modifier B while it is held unless E layer keys were used
    const uint8_t* eLayer = machine.defZX + 4 * INPUT_ZX_KEYS;
    bool other = false;
    for (int k = 0; k < INPUT_ZX_KEYS; k++)
        if (down[k] && k != INPUT_ZX_CS && k != INPUT_ZX_SS) { other = true; break; }
    if (other) zxTapArmed = false;
    else if (down[INPUT_ZX_CS] && down[INPUT_ZX_SS]) zxTapArmed = true;
    else if (zxTapArmed && !down[INPUT_ZX_CS] && !down[INPUT_ZX_SS]) {
        zxTapArmed = false;
        zxEMode = !zxEMode;
        zxESticky = false;
    }
    if (zxEKey != INPUT_NONE && !down[zxEKey]) zxEKey = INPUT_NONE;
    for (int k = 0; k < INPUT_ZX_KEYS; k++)
        if (!down[k]) zxEHeld[k >> 3] &= ~(1 << (k & 7));
    if (zxEMode)
        for (int k = 0; k < INPUT_ZX_KEYS; k++) {
            if (!down[k] || k == INPUT_ZX_CS || k == INPUT_ZX_SS || zxIsDown(before, k)) continue;
            if (!down[INPUT_ZX_CS] && !down[INPUT_ZX_SS] && eLayer[k] != INPUT_FOLLOW) {
                zxEHeld[k >> 3] |= 1 << (k & 7);
                zxESticky = true;
            } else {
                if (!zxESticky) zxEKey = k;
                zxEMode = false;
                break;
            }
        }

    // What the ZX keyboard holds now, from scratch: each key in the layer CS
    // and SS select, and CS and SS themselves unless a key took them in. A key
    // with a modifier (INPUT_WITH_A/B) goes in as two, the modifier and the key.
    uint8_t want[INPUT_ZX_HOLD];
    uint8_t n = 0;
    auto add1 = [&](uint8_t key) {
        if (key >= INPUT_KEYS || n == INPUT_ZX_HOLD) return;
        for (int i = 0; i < n; i++) if (want[i] == key) return;
        want[n++] = key;
    };
    auto add = [&](uint8_t key) {
        if (key >= INPUT_RESERVED) return;
        if (key >= INPUT_WITH_B) { add1(machine.modB); key -= INPUT_WITH_B; }
        else if (key >= INPUT_WITH_A) { add1(machine.modA); key -= INPUT_WITH_A; }
        add1(key);
    };

    const int layer = (down[INPUT_ZX_CS] ? 1 : 0) | (down[INPUT_ZX_SS] ? 2 : 0);
    bool takenIn = false;
    for (int k = 0; k < INPUT_ZX_KEYS; k++) {
        if (!down[k] || k == INPUT_ZX_CS || k == INPUT_ZX_SS) continue;
        if (zxEHeld[k >> 3] & (1 << (k & 7))) { add(eLayer[k]); continue; }
        uint8_t key = layer ? machine.defZX[layer * INPUT_ZX_KEYS + k] : INPUT_FOLLOW;
        if (key == INPUT_FOLLOW) key = machine.defZX[k];
        else takenIn = true;
        add(key);
    }
    if (!takenIn) {
        if (down[INPUT_ZX_CS]) add(machine.defZX[INPUT_ZX_CS]);
        if (down[INPUT_ZX_SS]) add(machine.defZX[INPUT_ZX_SS]);
    }
    if (zxEKey != INPUT_NONE) add(machine.modB);

    // From what is held to what is wanted, keeping modifiers and keys apart: a
    // key going up or down holds off modifier changes for INPUT_ZX_LEAD scans,
    // and a modifier change holds off keys going down as long (the firmware's
    // two-scan key state, see the header). So a cursor with CS: SHIFT up, then
    // the cursor; tapping 5 with CS held: SHIFT does not come back between
    // taps; in extended mode: CONTROL down, then the key. What has to wait is
    // done by a later scan (zxScan runs while a wait lasts).
    auto isMod = [&](uint8_t key) { return key == machine.modA || key == machine.modB; };
    auto isWanted = [&](uint8_t key) {
        for (int j = 0; j < n; j++) if (want[j] == key) return true;
        return false;
    };
    auto isHeld = [&](uint8_t key) {
        for (int i = 0; i < zxHeldN; i++) if (zxHeld[i] == key) return true;
        return false;
    };
    auto drop = [&](int i) { press(zxHeld[i], false); zxHeld[i] = zxHeld[--zxHeldN]; };

    // 1. Keys up: never held off
    bool keyChange = false;
    for (int i = 0; i < zxHeldN; ) {
        if (isMod(zxHeld[i]) || isWanted(zxHeld[i])) { i++; continue; }
        drop(i);
        keyChange = true;
    }
    if (keyChange) zxModWait = INPUT_ZX_LEAD;

    // 2. Modifiers, up or down, unless a key changed lately
    bool modChange = false;
    if (!zxModWait) {
        for (int i = 0; i < zxHeldN; ) {
            if (!isMod(zxHeld[i]) || isWanted(zxHeld[i])) { i++; continue; }
            drop(i);
            modChange = true;
        }
        for (int j = 0; j < n; j++) {
            if (!isMod(want[j]) || isHeld(want[j])) continue;
            press(want[j], true);
            zxHeld[zxHeldN++] = want[j];
            modChange = true;
        }
    } else {
        // Held off: keys that need a modifier still to change wait for it
        for (int j = 0; j < n; j++) if (isMod(want[j]) && !isHeld(want[j])) zxKeyWait = INPUT_ZX_LEAD;
        for (int i = 0; i < zxHeldN; i++) if (isMod(zxHeld[i]) && !isWanted(zxHeld[i])) zxKeyWait = INPUT_ZX_LEAD;
    }
    if (modChange) zxKeyWait = INPUT_ZX_LEAD;

    // 3. Keys down, unless a modifier changed lately (or still has to)
    if (!zxKeyWait) {
        bool pressed = false;
        for (int j = 0; j < n; j++) {
            if (isMod(want[j]) || isHeld(want[j])) continue;
            press(want[j], true);
            zxHeld[zxHeldN++] = want[j];
            pressed = true;
        }
        if (pressed) zxModWait = INPUT_ZX_LEAD;
    }

}
