/*

AY_REM - shared AY-3-8910 components for the RETROESPMachine emulators

MOD player: ProTracker modules (M.K., M!K!, FLT4, 4CHN-8CHN), played as ProTracker
2.3D plays them. Not AY music: the player mixes the samples itself, into the
emulator's sound buffers (AYPlayer::render).

The module stays where the caller has it (flash, PSRAM) and is never copied; every
read of it is bounded by its length. A tick lasts 2.5 / BPM seconds (50 Hz at the
default 125) and the sound between ticks is mixed with linear interpolation.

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

#define PAULA_CLOCK 3546895     // PAL Amiga: a sample plays at this / period Hz
#define PERIOD_MIN 113          // B-3, ProTracker's limits for the slides
#define PERIOD_MAX 856          // C-1

// ProTracker's periods at finetune 0, C-1 to B-3
static const uint16_t periods[36] = {
    856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453,
    428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,
    214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113 };

// The other finetunes, -8 to 7, an eighth of a semitone each: x / 65536
static const uint32_t fineMul[16] = {
    69433, 68933, 68438, 67945, 67456, 66971, 66489, 66011,
    65536, 65065, 64596, 64132, 63670, 63212, 62757, 62306 };

// Vibrato and tremolo, ProTracker's half sine
static const uint8_t sine[32] = {
    0, 24, 49, 74, 97, 120, 141, 161, 180, 197, 212, 224, 235, 244, 250, 253,
    255, 253, 250, 244, 235, 224, 212, 197, 180, 161, 141, 120, 97, 74, 49, 24 };

static inline uint16_t be16(const uint8_t* p) { return (p[0] << 8) | p[1]; }

bool MODSong::init(const uint8_t* d, uint32_t l) {

    if (l < 1084 + 256) return false;

    const uint8_t* tag = d + 1080;
    int n = 0;
    if (!memcmp(tag, "M.K.", 4) || !memcmp(tag, "M!K!", 4) || !memcmp(tag, "FLT4", 4)) n = 4;
    else if (tag[0] >= '4' && tag[0] <= '8' && !memcmp(tag + 1, "CHN", 3)) n = tag[0] - '0';
    if (!n) return false;

    data = d;
    len = l;
    nch = n;
    songLen = d[950];
    if (!songLen || songLen > 128) return false;
    restartPos = d[951];

    // Every entry of the order list counts, as in ProTracker, played or not
    npat = 0;
    for (int i = 0; i < 128; i++) if (d[952 + i] >= npat) npat = d[952 + i] + 1;
    patOff = 1084;

    uint32_t off = patOff + (uint32_t) npat * 64 * 4 * nch;
    if (off > l) return false;

    for (int i = 0; i < 31; i++) {
        const uint8_t* h = d + 20 + i * 30;
        Sample& s = smp[i];
        const uint32_t declared = be16(h + 22) * 2;
        s.off = off;
        s.len = off >= l ? 0 : (l - off < declared ? l - off : declared);   // A short file: what is there
        const uint8_t ft = h[24] & 0x0F;
        s.finetune = ft > 7 ? ft - 16 : ft;
        s.volume = h[25] > 64 ? 64 : h[25];
        s.loopStart = be16(h + 26) * 2;
        s.loopLen = be16(h + 28) * 2;
        if (s.loopLen <= 2 || s.loopStart >= s.len) s.loopLen = 0;     // One word: no loop
        else if (s.loopStart + s.loopLen > s.len) s.loopLen = s.len - s.loopStart;
        off += declared;
    }

    memset(ch, 0, sizeof(ch));
    speed = 6;
    order = row = tickN = 0;
    patDelay = 0;
    breakPending = jumpPending = loopPending = false;
    breakRow = jumpOrder = loopTo = 0;
    if (!rate) rate = 31250;
    setTempo(125);
    tickLeft16 = 0;
    return true;

}

void MODSong::setSampleRate(uint32_t hz) {
    rate = hz ? hz : 31250;
    setTempo(bpm ? bpm : 125);
    for (int i = 0; i < nch; i++) updateStep(ch[i]);
}

void MODSong::setTempo(uint8_t b) {
    bpm = b;
    tickLen16 = (uint32_t) (((uint64_t) rate * 65536 * 5) / (2 * (uint32_t) bpm));
}

// The period of note n (0-35) at a finetune
int MODSong::tablePeriod(int n, int finetune) const {
    if (n < 0) n = 0;
    if (n > 35) n = 35;
    return (periods[n] * fineMul[finetune + 8] + 32768) >> 16;
}

// The note nearest a period, at a finetune
int MODSong::noteIndex(int period, int finetune) const {
    int best = 0, bestd = 0x7FFF;
    for (int n = 0; n < 36; n++) {
        int dd = tablePeriod(n, finetune) - period;
        if (dd < 0) dd = -dd;
        if (dd < bestd) { bestd = dd; best = n; }
    }
    return best;
}

void MODSong::updateStep(Chan& c) {
    int p = c.outPeriod;
    if (p < 28) p = 28;     // Anything higher would skip most of the sample anyway
    c.step = p ? (uint32_t) (((uint64_t) PAULA_CLOCK << 16) / ((uint32_t) p * rate)) : 0;
}

void MODSong::trigger(Chan& c, int period, uint32_t offset) {
    c.period = c.outPeriod = period;
    if (!(c.vibWave & 4)) c.vibPos = 0;
    if (!(c.tremWave & 4)) c.tremPos = 0;
    if (!c.sample) { c.on = false; return; }
    const Sample& s = smp[c.sample - 1];
    c.data = (const int8_t*) (data + s.off);
    c.loopStart = s.loopStart;
    c.loopLen = s.loopLen;
    c.end = s.loopLen ? s.loopStart + s.loopLen : s.len;
    c.pos = offset;
    c.frac = 0;
    // An offset past the end: a looped sample goes on in its loop, the rest is silent
    if (c.pos >= c.end) c.pos = s.loopLen ? s.loopStart : c.end;
    c.on = s.len > 2 && c.pos < c.end;
}

////////////////////////////////////////////////////////////////////////////////////////
// The replay
////////////////////////////////////////////////////////////////////////////////////////

void MODSong::tick() {

    if (tickN == 0) processRow();
    else for (int i = 0; i < nch; i++) tickEffects(ch[i]);

    for (int i = 0; i < nch; i++) updateStep(ch[i]);

    // EEx holds the row x more times its ticks
    if (++tickN >= speed * (1 + patDelay)) {
        tickN = 0;
        patDelay = 0;
        nextRow();
    }

}

void MODSong::nextRow() {

    if (loopPending) {
        // E6x: back to the loop's row, in this pattern
        loopPending = false;
        jumpPending = breakPending = false;
        row = loopTo;
        return;
    }

    if (jumpPending || breakPending) {
        order = jumpPending ? jumpOrder : order + 1;
        row = breakPending ? breakRow : 0;
        jumpPending = breakPending = false;
    } else if (++row >= 64) {
        row = 0;
        order++;
    }

    // Past the end it starts again, at its restart position if it has a valid one
    if (order >= songLen) order = restartPos < songLen ? restartPos : 0;

}

void MODSong::processRow() {

    const uint32_t rowOff = patOff + ((uint32_t) data[952 + order] * 64 + row) * 4 * nch;
    if (rowOff + 4 * nch > len) return;
    const uint8_t* rp = data + rowOff;

    for (int i = 0; i < nch; i++) {

        Chan& c = ch[i];
        const uint8_t* e = rp + i * 4;
        const uint8_t s = (e[0] & 0xF0) | (e[2] >> 4);
        const int period = ((e[0] & 0x0F) << 8) | e[1];
        const uint8_t eff = e[2] & 0x0F, p = e[3], px = p >> 4, py = p & 0x0F;
        c.effect = eff;
        c.param = p;

        // An instrument number sets its volume and finetune, with or without a note
        if (s && s <= 31) {
            c.sample = s;
            c.volume = smp[s - 1].volume;
            c.finetune = smp[s - 1].finetune;
        }
        if (eff == 0xE && px == 0x5) c.finetune = py > 7 ? py - 16 : py;

        if (eff == 0x9 && p) c.offsetMem = p;

        if (period) {
            const int target = tablePeriod(noteIndex(period, 0), c.finetune);
            if (eff == 0x3 || eff == 0x5) c.portaTarget = target;     // Slides to it, no new note
            else if (eff == 0xE && px == 0xD && py) c.delayPeriod = target;   // On tick y
            else trigger(c, target, eff == 0x9 ? (uint32_t) c.offsetMem << 8 : 0);
        }

        switch (eff) {
            case 0x3:
                if (p) c.portaSpeed = p;
                break;
            case 0x4:
                if (px) c.vibSpeed = px;
                if (py) c.vibDepth = py;
                break;
            case 0x7:
                if (px) c.tremSpeed = px;
                if (py) c.tremDepth = py;
                break;
            case 0xB:
                jumpOrder = p;
                jumpPending = true;
                if (!breakPending) breakRow = 0;
                break;
            case 0xC:
                c.volume = p > 64 ? 64 : p;
                break;
            case 0xD: {
                const int r = px * 10 + py;
                breakRow = r > 63 ? 0 : r;
                breakPending = true;
                break;
            }
            case 0xE:
                switch (px) {
                    case 0x1:
                        c.period -= py;
                        if (c.period < PERIOD_MIN) c.period = PERIOD_MIN;
                        break;
                    case 0x2:
                        c.period += py;
                        if (c.period > PERIOD_MAX) c.period = PERIOD_MAX;
                        break;
                    case 0x4: c.vibWave = py; break;
                    case 0x6:
                        if (!py) c.loopRow = row;
                        else {
                            if (!c.loopCount) c.loopCount = py;
                            else c.loopCount--;
                            if (c.loopCount) { loopPending = true; loopTo = c.loopRow; }
                        }
                        break;
                    case 0x7: c.tremWave = py; break;
                    case 0xA: c.volume = c.volume + py > 64 ? 64 : c.volume + py; break;
                    case 0xB: c.volume = c.volume > py ? c.volume - py : 0; break;
                    case 0xC: if (!py) c.volume = 0; break;
                    case 0xE: if (!patDelay) patDelay = py; break;
                }
                break;
            case 0xF:
                if (p) {
                    if (p < 32) speed = p;
                    else setTempo(p);
                }
                break;
        }

        c.outPeriod = c.period;
        c.outVolume = c.volume;

    }

}

void MODSong::tickEffects(Chan& c) {

    const uint8_t p = c.param, px = p >> 4, py = p & 0x0F;
    int vibDelta = 0;
    bool trem = false;

    switch (c.effect) {

        case 0x0:   // Arpeggio: the note, +x, +y semitones
            if (p) {
                const int k = tickN % 3;
                if (k) {
                    const int n = noteIndex(c.period, c.finetune) + (k == 1 ? px : py);
                    c.outPeriod = tablePeriod(n, c.finetune);
                } else c.outPeriod = c.period;
                c.outVolume = c.volume;
                return;
            }
            break;

        case 0x1:
            c.period -= p;
            if (c.period < PERIOD_MIN) c.period = PERIOD_MIN;
            break;

        case 0x2:
            c.period += p;
            if (c.period > PERIOD_MAX) c.period = PERIOD_MAX;
            break;

        case 0x3: case 0x5:
            if (c.portaTarget) {
                if (c.period < c.portaTarget) {
                    c.period += c.portaSpeed;
                    if (c.period > c.portaTarget) c.period = c.portaTarget;
                } else if (c.period > c.portaTarget) {
                    c.period -= c.portaSpeed;
                    if (c.period < c.portaTarget) c.period = c.portaTarget;
                }
            }
            break;

        case 0x4: case 0x6: {
            const uint8_t pos = c.vibPos & 31;
            int v = (c.vibWave & 3) == 0 ? sine[pos] : (c.vibWave & 3) == 1 ? ((c.vibPos & 32) ? 255 - pos * 8 : pos * 8) : 255;
            v = v * c.vibDepth >> 7;
            vibDelta = (c.vibPos & 32) ? -v : v;
            c.vibPos = (c.vibPos + c.vibSpeed) & 63;
            break;
        }

        case 0x7: {
            const uint8_t pos = c.tremPos & 31;
            int v = (c.tremWave & 3) == 0 ? sine[pos] : (c.tremWave & 3) == 1 ? ((c.tremPos & 32) ? 255 - pos * 8 : pos * 8) : 255;
            v = v * c.tremDepth >> 6;
            int vol = c.volume + ((c.tremPos & 32) ? -v : v);
            c.outVolume = vol < 0 ? 0 : vol > 64 ? 64 : vol;
            c.tremPos = (c.tremPos + c.tremSpeed) & 63;
            trem = true;
            break;
        }

        case 0xE:
            if (px == 0x9 && py && tickN % py == 0) {
                // Retrigger: the sample again from its start
                if (c.sample) trigger(c, c.period, 0);
            } else if (px == 0xC && tickN == py) {
                c.volume = 0;
            } else if (px == 0xD && tickN == py && c.delayPeriod) {
                trigger(c, c.delayPeriod, 0);
                c.delayPeriod = 0;
            }
            break;
    }

    // Volume slides: 5, 6 and A
    if (c.effect == 0x5 || c.effect == 0x6 || c.effect == 0xA) {
        if (px) c.volume = c.volume + px > 64 ? 64 : c.volume + px;
        else c.volume = c.volume > py ? c.volume - py : 0;
    }

    c.outPeriod = c.period + vibDelta;
    if (!trem) c.outVolume = c.volume;

}

////////////////////////////////////////////////////////////////////////////////////////
// The sound
////////////////////////////////////////////////////////////////////////////////////////

// Into l (and r), added: each channel's sample times its volume (+-8192), the Amiga's
// channels 0 and 3 to the left and 1 and 2 to the right, with a quarter of each in the
// other side (hard left and right is tiring through headphones)
void MODSong::mix(int32_t* l, int32_t* r, int n) {

    int done = 0;
    while (done < n) {

        if (tickLeft16 < 0x10000) {
            tick();
            tickLeft16 += tickLen16;
        }
        int chunk = tickLeft16 >> 16;
        if (chunk > n - done) chunk = n - done;
        tickLeft16 -= (uint32_t) chunk << 16;

        for (int i = 0; i < nch; i++) {
            Chan& c = ch[i];
            if (!c.on) continue;
            const int8_t* d = c.data;
            uint32_t pos = c.pos, frac = c.frac;
            const uint32_t step = c.step, end = c.end, ls = c.loopStart, ll = c.loopLen;
            const int vol = c.outVolume;
            const bool left = (i & 3) == 0 || (i & 3) == 3;
            const int wl = r ? (left ? 3 : 1) : 1, wr = left ? 1 : 3;
            int32_t* ol = l + done;
            int32_t* orr = r ? r + done : nullptr;
            for (int k = 0; k < chunk; k++) {
                const int s0 = d[pos];
                const int s1 = pos + 1 < end ? d[pos + 1] : ll ? d[ls] : 0;
                const int s = s0 + (((s1 - s0) * (int) (frac >> 4)) >> 12);
                const int v = s * vol;
                ol[k] += v * wl;
                if (orr) orr[k] += v * wr;
                frac += step;
                pos += frac >> 16;
                frac &= 0xFFFF;
                if (pos >= end) {
                    if (!ll) { c.on = false; break; }
                    do pos -= ll; while (pos >= end);
                }
            }
            c.pos = pos;
            c.frac = frac;
        }

        done += chunk;
    }

}
