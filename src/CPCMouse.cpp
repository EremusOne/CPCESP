/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

Copyright (c) 2024-2026 Víctor Iborra [Eremus]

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

// The PS/2 mouse as a CPC mouse. See CPCMouse.h.

#include "CPCMouse.h"
#include "Config.h"
#include "CPCESP.h"
#include "fabgl.h"
#include "esp_timer.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

bool CPCMouse::on = false;
int16_t CPCMouse::dx = 0;
int16_t CPCMouse::dy = 0;
int16_t CPCMouse::wheel = 0;
uint8_t CPCMouse::buttons = 0;
bool CPCMouse::amx = false;
uint16_t CPCMouse::amxReads = 0;
bool CPCMouse::sf2 = false;
uint8_t CPCMouse::sf2Buttons = 0;
static uint8_t sf2Next = 0;     // The status sf2Read tries first: 0 x, 1 y, 2 wheel, 3 buttons
uint8_t CPCMouse::amxDir = 0xFF;


static void rtcInit();

static inline int16_t capped(int v) {
    return v > MOUSE_CAP ? MOUSE_CAP : v < -MOUSE_CAP ? -MOUSE_CAP : v;
}

// Counts per millimetre, as ESPectrum's: Config::mousedpi 0..3 is 25, 50, 100, 200 dpi
void CPCMouse::setResolution() {
    if (CPCESP::ps2mouse) CPCESP::PS2Controller.mouse()->setResolution(Config::mousedpi);
}

// The mouse's own scaling: 2:1 (its acceleration) for the CPC's mice, as the SF2Maus firmware
// sets it for the SYMBiFACE II (Víctor chose it for the AMX too); 1:1 with none, as ESPectrum
static void setScaling() {
    if (CPCESP::ps2mouse) CPCESP::PS2Controller.mouse()->setScaling(Config::mouse != MOUSE_NONE ? 2 : 1);
}

void CPCMouse::setup() {

    if (CPCESP::ps2mouse) {
        fabgl::Mouse* m = CPCESP::PS2Controller.mouse();
        m->setResolution(Config::mousedpi);
        m->setSampleRate(100);
    }

    setScaling();
    rtcInit();

    refresh(); // (the PSG is configured later in the boot: ayConfigure sees the flags)

}

void CPCMouse::refresh() {

    const bool was = on;

    on = Config::mouse != MOUSE_NONE && CPCESP::ps2mouse;
    amx = on && Config::mouse == MOUSE_AMX;
    sf2 = on && Config::mouse == MOUSE_SF2;

    // What the mouse did while nobody read it is not for the machine
    if (on && !was) flush();

}

// From the menu: the PSG's port A hook follows the AMX flag, the scaling the device
void CPCMouse::apply() {

    const bool was = amx;

    refresh();
    setScaling();

    if (amx != was) CPCESP::ayConfigure();

}

// Line 9 deselected: a mickey of each axis for the next time it is selected. PS/2's y is
// positive up
void __attribute__((noinline)) CPCMouse::amxDeselect() {

    uint8_t d = 0xFF;

    amxReads++;

    if (dx > 0) { d &= ~8; dx--; } else if (dx < 0) { d &= ~4; dx++; }
    if (dy > 0) { d &= ~1; dy--; } else if (dy < 0) { d &= ~2; dy++; }

    amxDir = d;

}

// A piece of an axis's sum under the mode in bits 7-6: at most 30 either way, as the SF2Maus
// firmware cuts it (6 bit signed would allow -32..31)
static inline uint8_t sf2Axis(int16_t& sum, uint8_t mode) {
    const int c = sum > 30 ? 30 : sum < -30 ? -30 : sum;
    sum -= c;
    return mode | (c & 0x3F);
}

//=======================================================================================
// The SYMBiFACE II's clock (a DS12885, MC146818 compatible): index on &FD15, data on &FD14.
// SymbOS tells the card is there by it (writes &07 to register B, &7B to a RAM byte, and
// reads B back), and only then uses the mouse. Registers 0-9 the time, kept as seconds
// since the firmware was built, running with the ESP32's timer; A and B as written (A's UIP
// always 0), C no interrupt flags, D the time valid; 14-127 RAM, lost at power off.
//=======================================================================================
static uint8_t rtcIndex = 0;
static uint8_t rtcRegs[128] = { 0 };
static time_t rtcBase = 0;      // The time at rtcRef
static int64_t rtcRef = 0;      // esp_timer_get_time() then

static time_t rtcNow() {
    return rtcBase + (time_t) ((esp_timer_get_time() - rtcRef) / 1000000);
}

static void rtcSet(time_t t) {
    rtcBase = t;
    rtcRef = esp_timer_get_time();
}

// The build's date and time (__DATE__ "Oct 18 2026", __TIME__ "12:34:56") as the clock's
// start, with register B as after a power on of the chip: 24 hours, BCD
static void rtcInit() {
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char mon[4] = { 0 };
    struct tm t = {};
    sscanf(__DATE__, "%3s %d %d", mon, &t.tm_mday, &t.tm_year);
    sscanf(__TIME__, "%d:%d:%d", &t.tm_hour, &t.tm_min, &t.tm_sec);
    const char* m = strstr(months, mon);
    t.tm_mon = m ? (m - months) / 3 : 0;
    t.tm_year -= 1900;
    rtcSet(mktime(&t));
    rtcRegs[0x0A] = 0x26;
    rtcRegs[0x0B] = 0x02;
}

static inline bool rtcBinary() { return rtcRegs[0x0B] & 0x04; }
static inline bool rtc24h() { return rtcRegs[0x0B] & 0x02; }
static inline uint8_t rtcEnc(int v) { return rtcBinary() ? v : ((v / 10) << 4) | (v % 10); }
static inline int rtcDec(uint8_t v) { return rtcBinary() ? v : (v >> 4) * 10 + (v & 15); }

static uint8_t rtcRead() {
    const uint8_t i = rtcIndex;
    if (i <= 9 && i != 1 && i != 3 && i != 5) {   // The time; 1, 3 and 5 are the alarm, kept as written
        const time_t now = rtcNow();
        struct tm t;
        gmtime_r(&now, &t);
        switch (i) {
            case 0: return rtcEnc(t.tm_sec);
            case 2: return rtcEnc(t.tm_min);
            case 4:
                if (rtc24h()) return rtcEnc(t.tm_hour);
                return rtcEnc(t.tm_hour % 12 ? t.tm_hour % 12 : 12) | (t.tm_hour >= 12 ? 0x80 : 0);
            case 6: return t.tm_wday + 1;
            case 7: return rtcEnc(t.tm_mday);
            case 8: return rtcEnc(t.tm_mon + 1);
            case 9: return rtcEnc(t.tm_year % 100);
        }
    }
    if (i == 0x0A) return rtcRegs[0x0A] & 0x7F;    // No update in progress
    if (i == 0x0C) return 0;                       // No interrupt flags
    if (i == 0x0D) return 0x80;                    // The time is valid (the battery is good)
    return rtcRegs[i];
}

static void rtcWrite(uint8_t v) {
    const uint8_t i = rtcIndex;
    if (i <= 9 && i != 1 && i != 3 && i != 5) {   // A field of the time: the clock goes on from it
        const time_t now = rtcNow();
        struct tm t;
        gmtime_r(&now, &t);
        switch (i) {
            case 0: t.tm_sec = rtcDec(v); break;
            case 2: t.tm_min = rtcDec(v); break;
            case 4:
                if (rtc24h()) t.tm_hour = rtcDec(v);
                else t.tm_hour = rtcDec(v & 0x7F) % 12 + ((v & 0x80) ? 12 : 0);
                break;
            case 6: return;                        // The day of the week follows the date
            case 7: t.tm_mday = rtcDec(v); break;
            case 8: t.tm_mon = rtcDec(v) - 1; break;
            case 9: t.tm_year = 100 + rtcDec(v); break; // 2000-2099
        }
        rtcSet(mktime(&t));
        return;
    }
    if (i == 0x0C || i == 0x0D) return;            // Read only
    rtcRegs[i] = v;
}

// Ports::output while the SYMBiFACE II is on: the clock's index and data
void __attribute__((noinline)) CPCMouse::sf2Write(uint16_t address, uint8_t data) {
    if (address == 0xFD15) rtcIndex = data & 0x7F;
    else if (address == 0xFD14) rtcWrite(data);
}

uint8_t __attribute__((noinline)) CPCMouse::sf2Read(uint16_t address) {

    // The clock's data
    if (address == 0xFD14) {
        const uint8_t v = rtcRead();
        return v;
    }


    // &FD10, and &FD18 as the SYMBiFACE II's I/O map lists it too (MAME has only &FD10)
    const bool port = (address & 0xFFF7) == 0xFD10;


    if (!port) return 0xFF;

    // X, y, wheel and buttons in turn, from the one after the last given, as the SF2Maus
    // firmware queues them (its main loop goes round the four): a program that reads slower
    // than the mouse moves would otherwise only ever get x
    for (int i = 0; i < 4; i++) {
        const uint8_t k = (sf2Next + i) & 3;
        uint8_t r = 0;
        switch (k) {
            case 0: if (dx) r = sf2Axis(dx, 0x40); break;
            case 1: if (dy) r = sf2Axis(dy, 0x80); break;
            case 2:
                if (wheel) {
                    // PS/2's wheel is + down, the SYMBiFACE's + up (the SF2Maus firmware
                    // negates it): -c within the 5 bit signed range
                    const int c = wheel > 16 ? 16 : wheel < -15 ? -15 : wheel;
                    wheel -= c;
                    r = 0xE0 | (-c & 0x1F);
                }
                break;
            case 3: if (buttons != sf2Buttons) { sf2Buttons = buttons; r = 0xC0 | buttons; } break;
        }
        if (r) { sf2Next = (k + 1) & 3; return r; } // Never 0: the mode bits are set
    }

    sf2Next = 0;
    return 0;

}

void CPCMouse::flush() {

    dx = dy = wheel = 0;
    buttons = 0;
    amxDir = 0xFF;
    sf2Buttons = 0;
    sf2Next = 0;

    if (!CPCESP::ps2mouse) return;

    // The packets queued while the interface (or a snapshot, a reset) had the machine away
    fabgl::Mouse* m = CPCESP::PS2Controller.mouse();
    fabgl::MouseDelta d;
    while (m->deltaAvailable() && m->getNextDelta(&d)) buttons = (d.buttons.left ? 1 : 0) | (d.buttons.right ? 2 : 0) | (d.buttons.middle ? 4 : 0);

}

void CPCMouse::frame() {

    fabgl::Mouse* m = CPCESP::PS2Controller.mouse();
    fabgl::MouseDelta d;

    while (m->deltaAvailable() && m->getNextDelta(&d)) {
        dx = capped(dx + d.deltaX);
        dy = capped(dy + d.deltaY);
        wheel = capped(wheel + d.deltaZ);
        buttons = (d.buttons.left ? 1 : 0) | (d.buttons.right ? 2 : 0) | (d.buttons.middle ? 4 : 0);
    }

    // The AMX has no counters: the pulses the program did not take in time are lost, not
    // kept to be spent after the mouse stopped. A frame's worth of reads and a little more
    if (amx) {
        const int lim = 2 * amxReads + 2;
        dx = dx > lim ? lim : dx < -lim ? -lim : dx;
        dy = dy > lim ? lim : dy < -lim ? -lim : dy;
        amxReads = 0;
    }


}
