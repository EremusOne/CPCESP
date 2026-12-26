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

Joystick dialog (see ui_joy_t in ui_rem.h): from ESPectrum's joyDialog, made
independent of the machine, in the menus' look: their title (the emulator's
drawTitle hook), background, text and focus colours. The emulator gives the codes of the 12 inputs and
their meaning: the menus to pick from, what a pick does, the label of a code.
The layout was drawn for a 6x8 font with boxes of 58 pixels: x scales with
the box, 8 characters of the font in use and its frame (a dialog of about 360
pixels with an 8 pixel font, which fits 384), y with the font's height.

*/

#include "ui_rem.h"

// Inputs (in fabgl's order: left, right, up, down, start, mode, A, B, C, X, Y, Z),
// then Ok and Test: position (6x8 font) and the item left, right, up and down
static const int16_t joyItem[UI_JOY_INPUTS + 2][6] = {
    {   7,  65, -1,  1,  2,  3 },  // Left
    {  67,  65,  0, -1,  2,  3 },  // Right
    {  37,  17, -1,  9, -1,  0 },  // Up
    {  37,  89, -1,  6,  0,  4 },  // Down
    {  37, 121, -1,  5,  3, -1 },  // Start
    { 121, 121,  4, 12,  6, -1 },  // Mode
    { 121,  89,  3,  7,  9,  5 },  // A
    { 181,  89,  6,  8, 10, 12 },  // B
    { 241,  89,  7, -1, 11, 13 },  // C
    { 121,  17,  2, 10, -1,  6 },  // X
    { 181,  17,  9, 11, -1,  7 },  // Y
    { 241,  17, 10, -1, -1,  8 },  // Z
    { 181, 121,  5, 13,  7, -1 },  // Ok
    { 241, 121, 12, -1,  8, -1 },  // Test
};

// The drawn controls: arrows, START and MODE, the buttons' circles
static const int16_t joyControl[UI_JOY_INPUTS][2] = {
    {  34,  55 }, {  87,  55 }, {  63,  30 }, {  63,  78 },  // Left, right, up, down
    {  49, 109 }, { 136, 109 },                              // Start, mode
    { 145,  69 }, { 205,  69 }, { 265,  69 },                // A, B, C
    { 145,  37 }, { 205,  37 }, { 265,  37 },                // X, Y, Z
};

#define JOY_BOX_CHARS 8     // A box's text
#define JOY_BOX_W     58    // Its frame in the layout's units

static int boxW() { return JOY_BOX_CHARS * UI_REM::osd_font_w + 4; }
static int jx(int x) { return x * boxW() / JOY_BOX_W; }
static int jy(int y) { return y * UI_REM::osd_font_h / 8; }

// A label centred in a box, in the interface's font: the box cleared first
static void boxText(int x, int y, const string& s) {
    string t = s.substr(0, JOY_BOX_CHARS);
    while (t.length() > 1 && UI_REM::textWidth(t) > boxW() - 4) t.pop_back();
    UI_REM::vga->fillRect(x, y, boxW() - 4, UI_REM::osd_font_h, UI_REM::vga->backColor);
    UI_REM::drawText(x + ((boxW() - 4 - UI_REM::textWidth(t)) >> 1), y, t);
}

static void drawControls(int x, int y, const bool lit[UI_JOY_INPUTS]) {

    VGA6Bit* vga = UI_REM::vga;
    const ui_element_colors_t& c = UI_REM::colors;
    auto ink = [&](int n) { return lit[n] ? c.dialog_lit : c.menu_item_fg; };
    auto cx = [&](int n) { return x + jx(joyControl[n][0]); };
    auto cy = [&](int n) { return y + jy(joyControl[n][1]); };

    for (int i = 0; i <= 5; i++) vga->line(cx(0) + i, cy(0) - i, cx(0) + i, cy(0) + i, ink(0));             // Left
    for (int i = 0; i <= 5; i++) vga->line(cx(1) + i, cy(1) - (5 - i), cx(1) + i, cy(1) + (5 - i), ink(1)); // Right
    for (int i = 0; i <= 6; i++) vga->line(cx(2) - i, cy(2) + i, cx(2) + i, cy(2) + i, ink(2));             // Up
    for (int i = 0; i <= 6; i++) vga->line(cx(3) - (6 - i), cy(3) + i, cx(3) + (6 - i), cy(3) + i, ink(3)); // Down

    // In the fixed width font: a letter centred in its circle
    static const char* const names[UI_JOY_INPUTS] = { "", "", "", "", "START", "MODE", "A", "B", "C", "X", "Y", "Z" };
    for (int n = 4; n < UI_JOY_INPUTS; n++) {
        vga->setTextColor(ink(n), c.menu_item_bg);
        if (n >= 6) vga->circle(cx(n) + (UI_REM::osd_font_w >> 1), cy(n) + (UI_REM::osd_font_h >> 1) - 1, 6, ink(n));
        UI_REM::drawText(cx(n), cy(n), names[n], false, -1, true);
    }

}

bool UI_REM::joyDialog(ui_joy_t& joy) {

    // The menus' state, which the pickers' simpleMenuRun change: put back on
    // leaving, or the menu this was opened from is laid out at another level
    const uint8_t saved_level = menu_level;
    const bool saved_saverect = menu_saverect;
    const unsigned short saved_curopt = menu_curopt;
    const unsigned short saved_prevopt = menu_prevopt;

    const uint16_t original[UI_JOY_INPUTS] = {
        joy.code[0], joy.code[1], joy.code[2], joy.code[3], joy.code[4], joy.code[5],
        joy.code[6], joy.code[7], joy.code[8], joy.code[9], joy.code[10], joy.code[11] };
    auto changed = [&]() {
        for (int n = 0; n < UI_JOY_INPUTS; n++) if (joy.code[n] != original[n]) return true;
        return false;
    };

    const unsigned short h = (osd_font_h * 18) + 2;
    const unsigned short w = jx(241 + JOY_BOX_W + 7) + 2;  // The last box and a margin as the first's
    const unsigned short y = scrAlignCenterY(h) - jy(8);
    const unsigned short x = scrAlignCenterX(w) - 3;

    if (font) vga->setFont(*font);
    saveBackbufferData(x, y, w, h, true);

    // Frame and title, as a menu's (WindowDraw, PrintRow): the emulator's title
    // if it draws them, a bar of the title colours otherwise
    vga->rect(x, y, w, h, colors.menu_border);
    vga->fillRect(x + 1, y + 1, w - 2, h - 2, colors.menu_item_bg);
    if (!cfg_drawTitle || !cfg_drawTitle(joy.title, x, y, w)) {
        vga->fillRect(x + 1, y + 1, w - 2, osd_font_h, colors.menu_title_bg);
        vga->setTextColor(colors.menu_title_fg, colors.menu_title_bg);
        drawText(x + osd_font_w + 1, y + 1, joy.title);
    }
    drawTitleDecor(x, y, w);

    int cur = 2;            // Up
    bool test = false;      // Test mode: the inputs light while held
    bool blink = false;     // Its button's phase: the menu's colours and their inverse by turns
    int blinkTicks = 0;

    auto drawItem = [&](int n) {
        const bool focused = n == cur;
        const string s = n < UI_JOY_INPUTS ? joy.label(joy.code[n])
                       : n == UI_JOY_INPUTS ? string("Ok")
                       : string(texts.joy_test ? texts.joy_test[curLang()] : "Test");
        if (n < UI_JOY_INPUTS) vga->rect(x + jx(joyItem[n][0]) - 2, y + jy(joyItem[n][1]) - 2, boxW(), osd_font_h + 4, colors.menu_item_fg);
        if (n == UI_JOY_INPUTS + 1 && test) vga->setTextColor(blink ? colors.menu_item_bg : colors.menu_item_fg,
                                                              blink ? colors.menu_item_fg : colors.menu_item_bg);
        else if (focused) vga->setTextColor(colors.menu_item_focused_fg, colors.menu_item_focused_bg);
        else vga->setTextColor(colors.menu_item_fg, colors.menu_item_bg);
        boxText(x + jx(joyItem[n][0]), y + jy(joyItem[n][1]), s);
    };
    for (int n = 0; n < UI_JOY_INPUTS + 2; n++) drawItem(n);

    bool lit[UI_JOY_INPUTS] = { false };
    drawControls(x, y, lit);

    fabgl::Keyboard* kbd = cfg_keyboard ? cfg_keyboard() : nullptr;
    int holdA = 0;          // In test mode, A held a while leaves it, as ESC does
    bool accepted = false;
    fabgl::VirtualKeyItem key;

    auto move = [&](int dir) {
        const int next = joyItem[cur][2 + dir];
        if (test || next < 0) return;
        const int prev = cur;
        cur = next;
        drawItem(prev);
        drawItem(cur);
        click();
    };

    auto leaveTest = [&]() {
        test = false;
        holdA = 0;
        for (int n = 0; n < UI_JOY_INPUTS; n++) lit[n] = false;
        drawControls(x, y, lit);
        drawItem(UI_JOY_INPUTS + 1);
        click();
    };

    while (1) {

        if (readKbd(&key) && key.down) {

            const fabgl::VirtualKey vk = key.vk;

            if (test) {
                // Joystick inputs only light; ESC leaves
                if (vk == fabgl::VK_ESCAPE) leaveTest();
            } else
            if (vk == fabgl::VK_LEFT || vk == fabgl::VK_JOY1LEFT || vk == fabgl::VK_JOY2LEFT) move(0); else
            if (vk == fabgl::VK_RIGHT || vk == fabgl::VK_JOY1RIGHT || vk == fabgl::VK_JOY2RIGHT) move(1); else
            if (vk == fabgl::VK_UP || vk == fabgl::VK_JOY1UP || vk == fabgl::VK_JOY2UP) move(2); else
            if (vk == fabgl::VK_DOWN || vk == fabgl::VK_JOY1DOWN || vk == fabgl::VK_JOY2DOWN) move(3); else
            if (vk == fabgl::VK_RETURN || vk == fabgl::VK_JOY1B || vk == fabgl::VK_JOY2B) {

                if (cur < UI_JOY_INPUTS) {

                    // The group, then its item; back from the items to the groups
                    click();
                    menu_curopt = 1;
                    while (1) {
                        menu_level = 0;
                        menu_saverect = true;
                        const uint8_t group = simpleMenuRun(joy.groups, x + jx(joyItem[cur][0]), y + jy(joyItem[cur][1]), 8, JOY_BOX_CHARS + 2);
                        if (!group) break;
                        menu_level = 0;
                        menu_saverect = true;
                        menu_curopt = 1;
                        const uint8_t item = simpleMenuRun(joy.items(group), x + jx(joyItem[cur][0]), y + jy(joyItem[cur][1]), 8, JOY_BOX_CHARS + 2);
                        if (item) {
                            joy.pick(group, item, joy.code, cur);
                            for (int n = 0; n < UI_JOY_INPUTS; n++) drawItem(n);
                            break;
                        }
                        menu_curopt = group;
                    }

                } else
                if (cur == UI_JOY_INPUTS) {

                    // Ok: changes kept or not
                    if (!changed()) { click(); break; }
                    const uint8_t res = msgDialog(joy.title, texts.joy_save ? texts.joy_save[curLang()] : "Save changes?", MSGDIALOG_YESNO);
                    if (res == DLG_YES) { accepted = true; click(); break; }
                    if (res == DLG_NO) { click(); break; }

                } else {

                    test = true;
                    holdA = 0;
                    blink = true;
                    blinkTicks = 0;
                    drawItem(UI_JOY_INPUTS + 1);
                    click();

                }

            } else
            if (vk == fabgl::VK_ESCAPE || vk == fabgl::VK_JOY1A || vk == fabgl::VK_JOY2A) {

                if (!changed()) { click(); break; }
                if (msgDialog(joy.title, texts.joy_discard ? texts.joy_discard[curLang()] : "Discard changes?", MSGDIALOG_YESNO) == DLG_YES) {
                    click();
                    break;
                }

            }

        }

        // Test mode: the joystick's inputs lit while held; its A held 1.5 s leaves
        if (test && kbd) {
            bool redraw = false;
            for (int n = 0; n < UI_JOY_INPUTS; n++) {
                const bool down = kbd->isVKDown((fabgl::VirtualKey) (joy.firstVK + n));
                if (down != lit[n]) { lit[n] = down; redraw = true; }
            }
            if (redraw) drawControls(x, y, lit);
            if (lit[6]) {
                if (++holdA == 300) leaveTest();
            } else holdA = 0;
            if (test && ++blinkTicks == 50) {   // A quarter of a second each
                blinkTicks = 0;
                blink = !blink;
                drawItem(UI_JOY_INPUTS + 1);
            }
        }

        vTaskDelay(5 / portTICK_PERIOD_MS);

    }

    restoreBackbufferData(true);
    menu_level = saved_level;
    menu_saverect = saved_saverect;
    menu_curopt = saved_curopt;
    menu_prevopt = saved_prevopt;
    if (!accepted)
        for (int n = 0; n < UI_JOY_INPUTS; n++) joy.code[n] = original[n];
    return accepted;

}
