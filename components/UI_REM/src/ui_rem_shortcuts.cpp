/*

UI_REM, the interface shared by the RETROESPMachine emulators, from ESPectrum's OSD

Copyright (c) 2023-2026 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]
https://github.com/EremusOne/ESPectrum

Based on ZX-ESPectrum-Wiimote
Copyright (c) 2020-2022 David Crespo [dcrespo3d]
https://github.com/dcrespo3d/ZX-ESPectrum-Wiimote

Based on previous work by Ramón Martinez and Jorge Fuertes
https://github.com/rampa069/ZX-ESPectrum

Inspired by Pete Todd's Awful Spectrum Emulator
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

*/

/*

UI_REM, the user interface shared by the RETROESPMachine emulators

Shortcuts (see ui_shortcut_t in ui_rem.h): from ESPectrum's OSD_ShortCut table,
its SetOSDShortCuts and execAction. The decision to pause the real-time audio
is the action's (stopsEmulation), not the key's: an action keeps it on any key.

*/

#include "ui_rem.h"

vector<ui_shortcut_t>* UI_REM::shortcuts = nullptr;

void UI_REM::setShortCuts(vector<ui_shortcut_t>& table, const uint8_t slots[UI_SC_SLOTS]) {

    shortcuts = &table;

    // The actions given to slots take their key from them: none until then
    for (auto& sc : table)
        if (sc.description.empty() || sc.description[0] != ' ') sc.key = fabgl::VK_NONE;

    static const uint8_t mods[3] = { SC_NO_MOD, SC_SHIFT, SC_CONTROL };
    for (int i = 0; i < UI_SC_SLOTS; i++) {
        const uint8_t a = slots[i];
        if (a >= table.size()) continue;   // SC_NOACTION, or an action the table no longer has
        table[a].key = (fabgl::VirtualKey) (fabgl::VK_F1 + i % 12);
        table[a].modifier = mods[i / 12];
    }

}

const ui_shortcut_t* UI_REM::shortCut(fabgl::VirtualKey key, bool ctrl, bool shift) {

    if (!shortcuts || key == fabgl::VK_NONE) return nullptr;
    const uint8_t modifier = (ctrl ? SC_CONTROL : 0) | (shift ? SC_SHIFT : 0);
    for (const auto& sc : *shortcuts)
        if (sc.key == key && sc.modifier == modifier) return &sc;
    return nullptr;

}

uint8_t UI_REM::runShortCut(fabgl::VirtualKey key, bool ctrl, bool shift) {

    const ui_shortcut_t* sc = shortCut(key, ctrl, shift);
    if (!sc) return 0;

    const bool paused = sc->stopsEmulation && cfg_audioPause ? cfg_audioPause() : false;
    const uint8_t result = sc->action();
    if (paused && cfg_audioResume) cfg_audioResume();
    return result;

}

// Same, by index: an action reached without a key, so it does not matter which
// slot (if any) the user gave it. The audio pause is still the action's.
uint8_t UI_REM::runAction(uint8_t index) {

    if (!shortcuts || index >= shortcuts->size()) return 0;

    const ui_shortcut_t& sc = (*shortcuts)[index];

    const bool paused = sc.stopsEmulation && cfg_audioPause ? cfg_audioPause() : false;
    const uint8_t result = sc.action();
    if (paused && cfg_audioResume) cfg_audioResume();
    return result;

}
