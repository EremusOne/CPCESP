/*

AY_REM - shared AY-3-8910 components for the RETROESPMachine emulators

VGM: reading (the AY8910 part of the format) for AYPlayer, and writing for recording
what an emulated machine plays.

VGM keeps every register write with its time, in samples at 44100 Hz. That is what
sets it apart from PSG, which only has frame boundaries: effects that write the chip
many times per frame, like sampled drums, survive. Reference: the VGM specification,
version 1.71.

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

#include "ay_player.h"
#include <string.h>

// Header, 32 bit little endian fields. Offsets marked relative count from the field.
#define VGM_EOF         0x04    // relative
#define VGM_VERSION     0x08
#define VGM_GD3         0x14    // relative
#define VGM_SAMPLES     0x18
#define VGM_LOOP        0x1C    // relative
#define VGM_RATE        0x24
#define VGM_DATA        0x34    // relative (1.50 on)
#define VGM_AYCLOCK     0x74    // 1.51 on
#define VGM_AYTYPE      0x78
#define VGM_AYFLAGS     0x79
#define VGM_HEADER_LEN  0x100

#define VGM_DUAL        0x40000000  // clock bit: two chips
#define VGM_TICK        882         // samples in a 50 Hz tick
#define VGM_MAX_CMDS    100000      // per tick: only stops a stream without waits

static void wr32(uint8_t* p, uint32_t v) {
    p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

////////////////////////////////////////////////////////////////////////////////////////
// Reading
////////////////////////////////////////////////////////////////////////////////////////

bool AYPlayer::loadVGM() {

    const uint32_t len = source.len;

    if (len < 0x40 || in(0) != 'V' || in(1) != 'g' || in(2) != 'm' || in(3) != ' ') return false;

    const uint32_t version = in32(VGM_VERSION);
    const uint32_t clock = version >= 0x151 && len >= VGM_AYCLOCK + 4 ? in32(VGM_AYCLOCK) : 0;
    vgmClock = clock & 0x3FFFFFFF;
    if (!vgmClock) return false;    // a VGM, but for other chips

    nchips = (clock & VGM_DUAL) ? 2 : 1;

    const uint32_t data = in32(VGM_DATA);
    vgmStart = version >= 0x150 && data ? VGM_DATA + data : 0x40;
    const uint32_t eof = in32(VGM_EOF);
    vgmEnd = eof ? VGM_EOF + eof : len;
    if (vgmEnd > len) vgmEnd = len;
    if (vgmStart >= vgmEnd) return false;

    const uint32_t loop = in32(VGM_LOOP);
    vgmLoop = loop ? VGM_LOOP + loop : 0;
    if (vgmLoop < vgmStart || vgmLoop >= vgmEnd) vgmLoop = 0;

    // Another machine's clock: its periods get rescaled, so the music keeps its pitch
    const uint32_t diff = vgmClock > chipClock ? vgmClock - chipClock : chipClock - vgmClock;
    vgmRescale = diff > chipClock / 1000;

    vgmPos = vgmStart;
    vgmWait = 0;
    memset(vgmRegs, 0, sizeof(vgmRegs));
    memset(vgmSrc, 0, sizeof(vgmSrc));
    for (int c = 0; c < AYPLAYER_MAX_CHIPS; c++) vgmRegs[c][7] = vgmSrc[c][7] = 0xff;

    const uint32_t gd3 = in32(VGM_GD3);
    if (gd3) readGD3(VGM_GD3 + gd3);

    return true;

}

// GD3 tag: UTF-16 strings, English and Japanese pairs. Takes the English track name
// (or the game's, without one) and author, as plain ASCII.
void AYPlayer::readGD3(uint32_t pos) {

    if (pos + 12 > source.len || in(pos) != 'G' || in(pos + 1) != 'd' || in(pos + 2) != '3' || in(pos + 3) != ' ') return;

    uint32_t p = pos + 12;
    uint32_t end = p + in32(pos + 8);
    if (end > source.len || end < p) end = source.len;

    auto next = [&](char* dst) {
        int n = 0;
        while (p + 1 < end) {
            const uint16_t c = in16(p);
            p += 2;
            if (!c) break;
            if (dst && n < 64) dst[n++] = c >= 32 && c < 127 ? c : '?';
        }
        if (dst) dst[n] = 0;
    };

    char game[65];
    next(titleStr);     // track, English
    next(nullptr);      // track, Japanese
    next(game);         // game, English
    next(nullptr);      // game, Japanese
    next(nullptr);      // system, English
    next(nullptr);      // system, Japanese
    next(authorStr);    // author, English

    if (!titleStr[0]) strcpy(titleStr, game);

}

void AYPlayer::pushWrite(uint16_t at, uint8_t chip, uint8_t reg, uint8_t val) {
    if (nwrites < AYPLAYER_MAX_WRITES) writeBuf[nwrites++] = { at, chip, reg, val };
}

// A write from the file, rescaled if the file is for another clock. A period's two
// registers are rewritten together, as rescaling moves both.
void AYPlayer::vgmWrite(uint16_t at, uint8_t chip, uint8_t reg, uint8_t val) {

    if (reg >= 14 || chip >= nchips) return;

    uint8_t* src = vgmSrc[chip];
    uint8_t* regs = vgmRegs[chip];

    auto set = [&](uint8_t r, uint8_t v) {
        regs[r] = v;
        pushWrite(at, chip, r, v);
    };

    auto scale = [&](uint32_t period, uint32_t max) {
        const uint64_t p = ((uint64_t) period * chipClock + vgmClock / 2) / vgmClock;
        return (uint32_t) (p > max ? max : p);
    };

    src[reg] = val;

    if (reg == 13) vgmEnv[chip] = true;

    if (!vgmRescale || reg == 7 || (reg >= 8 && reg <= 10) || reg == 13) {
        set(reg, val);
        return;
    }

    if (reg < 6) {
        const uint8_t lo = reg & ~1;
        const uint32_t period = scale(src[lo] | (src[lo + 1] & 0x0f) << 8, 0xfff);
        set(lo, period & 0xff);
        set(lo + 1, period >> 8);
    } else if (reg == 6) {
        set(6, scale(val & 0x1f, 0x1f));
    } else {    // 11, 12
        const uint32_t period = scale(src[11] | src[12] << 8, 0xffff);
        set(11, period & 0xff);
        set(12, period >> 8);
    }

}

void AYPlayer::tickVGM(ay_frame_t out[AYPLAYER_MAX_CHIPS]) {

    nwrites = 0;
    for (int c = 0; c < nchips; c++) vgmEnv[c] = false;

    // After a seek the chip does not have the state the file has reached
    if (envResync)
        for (int c = 0; c < nchips; c++)
            for (int r = 0; r < 14; r++) pushWrite(0, c, r, vgmRegs[c][r]);

    uint32_t pos = 0;   // samples into the tick

    for (int n = 0; pos < VGM_TICK && n < VGM_MAX_CMDS; n++) {

        if (vgmWait) {
            const uint32_t take = vgmWait < VGM_TICK - pos ? vgmWait : VGM_TICK - pos;
            vgmWait -= take;
            pos += take;
            continue;
        }

        // A tick with more writes than fit: the rest go into the next one
        if (nwrites > AYPLAYER_MAX_WRITES - 4) break;

        const uint32_t left = vgmEnd - vgmPos;
        const uint8_t cmd = vgmPos < vgmEnd ? in(vgmPos) : 0x66;
        uint32_t len = 1;

        if (cmd == 0x66) {
            // End of the data: to the loop point, or from the start
            vgmPos = vgmLoop ? vgmLoop : vgmStart;
            continue;
        }

        if (cmd == 0xa0) {
            len = 3;
            if (left >= 3) {
                const uint8_t aa = in(vgmPos + 1);
                vgmWrite((uint16_t) (pos * 65536 / VGM_TICK), (aa & 0x80) ? 1 : 0, aa & 0x7f, in(vgmPos + 2));
            }
        } else if (cmd == 0x61) {
            len = 3;
            if (left >= 3) vgmWait += in16(vgmPos + 1);
        } else if (cmd == 0x62) vgmWait += 735;
        else if (cmd == 0x63) vgmWait += 882;
        else if (cmd >= 0x70 && cmd <= 0x7f) vgmWait += (cmd & 0x0f) + 1;
        else if (cmd >= 0x80 && cmd <= 0x8f) vgmWait += cmd & 0x0f;    // YM2612 DAC write and wait
        else if (cmd == 0x67) {                                         // data block
            len = left >= 7 ? 7 + in32(vgmPos + 3) : left;
        } else if (cmd == 0x68) len = 12;                               // PCM RAM write
        else if (cmd >= 0x90 && cmd <= 0x95) {                          // DAC stream control
            static const uint8_t lens[6] = { 5, 5, 6, 11, 2, 5 };
            len = lens[cmd - 0x90];
        }
        // Other chips: skipped by the length the specification gives each range
        else if (cmd >= 0x30 && cmd <= 0x3f) len = 2;
        else if (cmd == 0x4f || cmd == 0x50) len = 2;
        else if (cmd >= 0x40 && cmd <= 0x5f) len = 3;
        else if (cmd >= 0xa1 && cmd <= 0xbf) len = 3;
        else if (cmd >= 0xc0 && cmd <= 0xdf) len = 4;
        else if (cmd >= 0xe0) len = 5;

        vgmPos = len < left ? vgmPos + len : vgmEnd;

    }

    for (int c = 0; c < nchips; c++) {
        memcpy(out[c].regs, vgmRegs[c], 14);
        out[c].env_write = vgmEnv[c];
    }

}

////////////////////////////////////////////////////////////////////////////////////////
// Writing
////////////////////////////////////////////////////////////////////////////////////////

void VGMWriter::out(const uint8_t* data, uint32_t len) {
    sink(data, len, ctx);
    bytes += len;
}

void VGMWriter::begin(uint32_t chipClock, Sink s, void* c) {
    sink = s;
    ctx = c;
    clock = chipClock;
    now = 0;
    bytes = 0;
    dual = false;
    const uint8_t blank[VGM_HEADER_LEN] = { 0 };
    out(blank, VGM_HEADER_LEN);
}

// Waits, in the shortest commands that add up to the gap
void VGMWriter::waitUntil(uint64_t sample) {
    while (now < sample) {
        const uint64_t gap = sample - now;
        uint8_t b[3];
        uint32_t n;
        if (gap <= 16) { n = gap; b[0] = 0x70 + n - 1; out(b, 1); }
        else if (gap == 735) { n = 735; b[0] = 0x62; out(b, 1); }
        else if (gap == 882) { n = 882; b[0] = 0x63; out(b, 1); }
        else {
            n = gap > 0xffff ? 0xffff : gap;
            b[0] = 0x61; b[1] = n; b[2] = n >> 8;
            out(b, 3);
        }
        now += n;
    }
}

void VGMWriter::write(uint64_t sample, uint8_t chip, uint8_t reg, uint8_t val) {
    if (reg >= 14) return;  // I/O ports: not music
    waitUntil(sample);
    if (chip) dual = true;
    const uint8_t b[3] = { 0xa0, (uint8_t) (reg | (chip ? 0x80 : 0)), val };
    out(b, 3);
}

void VGMWriter::gd3String(const char* s) {
    uint8_t b[2] = { 0, 0 };
    for (; s && *s; s++) {
        b[0] = (uint8_t) *s;
        out(b, 2);
    }
    b[0] = 0;
    out(b, 2);
}

void VGMWriter::end(uint64_t sample, const char* title, const char* game, const char* system,
                    const char* author, const char* notes, uint8_t header[VGM_HEADER_LEN]) {

    waitUntil(sample);
    const uint8_t endCmd = 0x66;
    out(&endCmd, 1);

    // GD3 tag: English and Japanese pairs (the Japanese ones empty), then date, who
    // made the file and notes
    const char* strs[11] = { title, "", game, "", system, "", author, "", "", "ESPectrum", notes };
    uint32_t len = 0;
    for (const char* s : strs) len += ((s ? strlen(s) : 0) + 1) * 2;

    const uint32_t gd3Pos = bytes;
    uint8_t tag[12] = { 'G', 'd', '3', ' ' };
    wr32(tag + 4, 0x100);
    wr32(tag + 8, len);
    out(tag, 12);
    for (const char* s : strs) gd3String(s);

    memset(header, 0, VGM_HEADER_LEN);
    memcpy(header, "Vgm ", 4);
    wr32(header + VGM_EOF, bytes - VGM_EOF);
    wr32(header + VGM_VERSION, 0x171);
    wr32(header + VGM_GD3, gd3Pos - VGM_GD3);
    wr32(header + VGM_SAMPLES, (uint32_t) now);
    wr32(header + VGM_RATE, 50);
    wr32(header + VGM_DATA, VGM_HEADER_LEN - VGM_DATA);
    wr32(header + VGM_AYCLOCK, clock | (dual ? VGM_DUAL : 0));
    header[VGM_AYTYPE] = 0x00;      // AY8910
    header[VGM_AYFLAGS] = 0x01;     // legacy output, the default

}
