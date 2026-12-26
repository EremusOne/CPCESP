/*

AY_REM - shared AY-3-8910 components for the RETROESPMachine emulators

PT3 (Pro Tracker 3.x / Vortex Tracker II) player.

Follows the playing routine of Sergey Bulba's Ay_Emul and Vortex Tracker II, the
reference players of the format, including their version dependent quirks. The
note and volume tables are generated at load time the way the Z80 players build
them, as in Vince Weaver's pt3_lib.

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

// Module header offsets
#define PT3_VERSION     0x0D
#define PT3_TONETABLE   0x63
#define PT3_DELAY       0x64
#define PT3_LOOPPOS     0x66
#define PT3_PATTERNS    0x67
#define PT3_SAMPLES     0x69
#define PT3_ORNAMENTS   0xA9
#define PT3_POSLIST     0xC9

// A pattern line never gets near this many bytes. It only bounds the interpreter
// on a corrupt module, which would otherwise walk the whole address space.
#define PT3_MAX_LINE_BYTES 64

////////////////////////////////////////////////////////////////////////////////////////
// Tables
////////////////////////////////////////////////////////////////////////////////////////

// Note tables: the first octave, halved for the next seven, plus per note correction
// bits (bit n of the adjust byte adds 1 to that note in octave n).

static const uint16_t base0_v3[12] = { 0xC21,0xB73,0xACE,0xA33,0x9A0,0x916,0x893,0x818,0x7A4,0x736,0x6CE,0x66D };
static const uint16_t base0_v4[12] = { 0xC22,0xB73,0xACF,0xA33,0x9A1,0x917,0x894,0x819,0x7A4,0x737,0x6CF,0x66D };
static const uint16_t base1[12]    = { 0xEF8,0xE10,0xD60,0xC80,0xBD8,0xB28,0xA88,0x9F0,0x960,0x8E0,0x858,0x7E0 };
static const uint16_t base2_v3[12] = { 0xD3E,0xC80,0xBCC,0xB22,0xA82,0x9EC,0x95C,0x8D6,0x858,0x7E0,0x76E,0x704 };
static const uint16_t base2_v4[12] = { 0xD10,0xC55,0xBA4,0xAFC,0xA5F,0x9CA,0x93D,0x8B8,0x83B,0x7C5,0x755,0x6EC };
static const uint16_t base3[12]    = { 0xCDA,0xC22,0xB73,0xACF,0xA33,0x9A1,0x917,0x894,0x819,0x7A4,0x737,0x6CF };

static const uint8_t adjust0_v4[12] = { 0x40,0xE6,0x9C,0x66,0x40,0x2C,0x20,0x30,0x48,0x6C,0x1C,0x5A };
static const uint8_t adjust2_v3[12] = { 0xF8,0x80,0x90,0xC0,0x04,0xF0,0xF8,0xEC,0xE0,0xC0,0xFC,0x40 };
static const uint8_t adjust2_v4[12] = { 0x20,0xA8,0x40,0xF8,0xBC,0x90,0x78,0x70,0x74,0x08,0x2A,0x50 };
static const uint8_t adjust3[12]    = { 0xB4,0x40,0xE6,0x9C,0x66,0x40,0x2C,0x20,0x30,0x48,0x6C,0x1C };

static void makeNoteTable(uint16_t* t, const uint16_t* base, const uint8_t* adjust) {

    for (int i = 0; i < 12; i++) t[i] = base[i];
    for (int i = 0; i < 84; i++) t[i + 12] = t[i] >> 1;

    if (adjust)
        for (int n = 0; n < 12; n++)
            for (int oct = 0; oct < 8; oct++)
                t[n + oct * 12] += (adjust[n] >> oct) & 1;

}

// Tables 0, 2 and 3 changed in Pro Tracker 3.4; table 1 is the same in every version.
static void makeNoteTable(uint16_t* t, uint8_t table, uint8_t version) {

    switch (table) {
        case 0:
            if (version <= 3) makeNoteTable(t, base0_v3, nullptr);
            else makeNoteTable(t, base0_v4, adjust0_v4);
            break;
        case 1:
            makeNoteTable(t, base1, nullptr);
            t[23] += 13;
            t[46] -= 1;
            break;
        case 2:
            if (version <= 3) {
                makeNoteTable(t, base2_v3, adjust2_v3);
                t[86]++;
                t[87]++;
            } else makeNoteTable(t, base2_v4, adjust2_v4);
            break;
        default:
            makeNoteTable(t, base3, adjust3);
            if (version <= 3) t[43]++;
            break;
    }

}

// Volume table (volume x amplitude), as built by Ivan Roshin's VolTableCreator in the
// Z80 player. From 3.5 on the product is rounded instead of truncated.
static void makeVolumeTable(uint8_t t[16][16], uint8_t version) {

    const bool rounded = version >= 5;

    uint16_t step = rounded ? 0 : 0x10;

    memset(t[0], 0, 16);

    for (int vol = 1; vol < 16; vol++) {
        step += rounded ? 0x11 : 0x10;
        uint16_t acc = 0;
        for (int amp = 0; amp < 16; amp++) {
            t[vol][amp] = (acc >> 8) + (rounded && (acc & 0x80) ? 1 : 0);
            acc += step;
        }
        if ((step & 0xff) == 0x77) step++;
    }

}

////////////////////////////////////////////////////////////////////////////////////////
// Loading
////////////////////////////////////////////////////////////////////////////////////////

void PT3Song::setOrnament(Chan& c, uint8_t n) {
    uint16_t p = rd16(PT3_ORNAMENTS + n * 2);
    c.ornLoop = rd(p);
    c.ornLen = rd(p + 1);
    c.ornPtr = p + 2;
}

// Not masked to 31: like the Z80 player, a larger number reads its pointer from past
// the sample table.
void PT3Song::setSample(Chan& c, uint8_t n) {
    uint16_t p = rd16(PT3_SAMPLES + n * 2);
    c.smpLoop = rd(p);
    c.smpLen = rd(p + 1);
    c.smpPtr = p + 2;
}

void PT3Song::setPosition(uint8_t pos) {
    curPos = pos;
    uint16_t pat = patternsPtr + patternAt(pos) * 6;
    for (int i = 0; i < 3; i++) {
        ch[i].addr = rd16(pat + i * 2);
        // For the tracker view: how each channel comes into the pattern
        patSkip[i] = ch[i].skip;
        patSkipCounter[i] = ch[i].skipCounter;
    }
    curRow = -1;
}

uint8_t PT3Song::patternAt(uint8_t pos) const {
    return rd(PT3_POSLIST + pos) / 3;
}

bool PT3Song::init(const uint8_t* d, uint32_t l) {

    data = d;
    len = l;

    if (len < PT3_POSLIST + 2) return false;

    if (memcmp(data, "ProTracker 3.", 13) && memcmp(data, "Vortex Tracker II", 17)) return false;

    version = (data[PT3_VERSION] >= '0' && data[PT3_VERSION] <= '9') ? data[PT3_VERSION] - '0' : 6;

    // The position list is ended by 0xFF
    numPos = 0;
    while (numPos < 255 && rd(PT3_POSLIST + numPos) != 0xff) {
        if (PT3_POSLIST + numPos >= (int) len) return false;
        numPos++;
    }
    if (numPos == 0) return false;

    loopPos = rd(PT3_LOOPPOS);
    if (loopPos >= numPos) loopPos = 0;

    patternsPtr = rd16(PT3_PATTERNS);
    if (patternsPtr >= len) return false;

    makeNoteTable(noteTable, rd(PT3_TONETABLE), version);
    makeVolumeTable(volTable, version);

    memset(ch, 0, sizeof(ch));
    for (Chan& c : ch) {
        setOrnament(c, 0);
        setSample(c, 1);
        c.volume = 15;
        c.skip = 1;
        c.skipCounter = 1;
    }

    setPosition(0);

    delay = rd(PT3_DELAY);
    delayCounter = 1;
    noiseBase = addToNoise = 0;
    addToEnv = 0;
    mixer = 0;
    envBase = 0;
    curEnvSlide = envSlideAdd = 0;
    curEnvDelay = envDelay = 0;
    envType = 0;
    envWrite = false;

    return true;

}

////////////////////////////////////////////////////////////////////////////////////////
// Pattern interpreter: decodes one line of one channel
////////////////////////////////////////////////////////////////////////////////////////

void PT3Song::interpret(Chan& c) {

    const uint8_t prNote = c.note;
    const int16_t prSliding = c.tonSliding;

    // Effects are listed before the note and their parameters follow it, last listed
    // first: the Z80 player pushes each handler and pops them once the note is done.
    uint8_t fx[PT3_MAX_LINE_BYTES];
    int nfx = 0;

    for (int guard = 0; guard < PT3_MAX_LINE_BYTES; guard++) {

        const uint8_t v = rd(c.addr);
        bool quit = false;

        if (v >= 0xf0) {                        // ornament + sample, envelope off
            setOrnament(c, v - 0xf0);
            setSample(c, rd(++c.addr) >> 1);
            c.envEnabled = false;
            c.ornPos = 0;
        } else if (v >= 0xd1) {                 // sample
            setSample(c, v - 0xd0);
        } else if (v == 0xd0) {                 // end of line
            quit = true;
        } else if (v >= 0xc1) {                 // volume
            c.volume = v - 0xc0;
        } else if (v == 0xc0) {                 // note off
            c.smpPos = 0;
            c.ampSliding = c.noiseSliding = c.envSliding = 0;
            c.ornPos = 0;
            c.tonSlideCount = 0;
            c.tonSliding = 0;
            c.tonAcc = 0;
            c.curOnOff = 0;
            c.enabled = false;
            quit = true;
        } else if (v >= 0xb2) {                 // envelope
            c.envEnabled = true;
            envType = v - 0xb1;
            envWrite = true;
            envBase = rd(++c.addr) << 8;
            envBase |= rd(++c.addr);
            c.ornPos = 0;
            curEnvSlide = 0;
            curEnvDelay = 0;
        } else if (v == 0xb1) {                 // rows per note
            c.skip = rd(++c.addr);
        } else if (v == 0xb0) {                 // envelope off
            c.envEnabled = false;
            c.ornPos = 0;
        } else if (v >= 0x50) {                 // note
            c.note = v - 0x50;
            c.smpPos = 0;
            c.ampSliding = c.noiseSliding = c.envSliding = 0;
            c.ornPos = 0;
            c.tonSlideCount = 0;
            c.tonSliding = 0;
            c.tonAcc = 0;
            c.curOnOff = 0;
            c.enabled = true;
            quit = true;
        } else if (v >= 0x40) {                 // ornament
            setOrnament(c, v - 0x40);
            c.ornPos = 0;
        } else if (v >= 0x20) {                 // noise
            noiseBase = v - 0x20;
        } else if (v >= 0x10) {                 // envelope (or off) + sample
            if (v == 0x10) c.envEnabled = false;
            else {
                envType = v - 0x10;
                envWrite = true;
                envBase = rd(++c.addr) << 8;
                envBase |= rd(++c.addr);
                c.envEnabled = true;
                curEnvSlide = 0;
                curEnvDelay = 0;
            }
            setSample(c, rd(++c.addr) >> 1);
            c.ornPos = 0;
        } else if (v >= 0x01 && v <= 0x09) {    // effect, parameters after the note
            fx[nfx++] = v;
        }

        c.addr++;

        if (quit) break;

    }

    while (nfx > 0) {

        switch (fx[--nfx]) {

            case 1:     // glissando
                c.tonSlideDelay = rd(c.addr);
                c.tonSlideCount = c.tonSlideDelay;
                c.tonSlideStep = rd16(c.addr + 1);
                c.addr += 3;
                c.simpleGliss = true;
                c.curOnOff = 0;
                if (c.tonSlideCount == 0 && version >= 7) c.tonSlideCount++;
                break;

            case 2: {   // tone portamento
                c.simpleGliss = false;
                c.curOnOff = 0;
                c.tonSlideDelay = rd(c.addr);
                c.tonSlideCount = c.tonSlideDelay;
                c.addr += 3;
                int16_t step = rd16(c.addr);
                c.tonSlideStep = step < 0 ? -step : step;
                c.addr += 2;
                c.tonDelta = noteTable[c.note] - noteTable[prNote];
                c.slideToNote = c.note;
                c.note = prNote;
                if (version >= 6) c.tonSliding = prSliding;
                if (c.tonDelta - c.tonSliding < 0) c.tonSlideStep = -c.tonSlideStep;
                break;
            }

            case 3:     // sample position
                c.smpPos = rd(c.addr++);
                break;

            case 4:     // ornament position
                c.ornPos = rd(c.addr++);
                break;

            case 5:     // on/off
                c.onOffDelay = rd(c.addr);
                c.offOnDelay = rd(c.addr + 1);
                c.curOnOff = c.onOffDelay;
                c.addr += 2;
                c.tonSlideCount = 0;
                c.tonSliding = 0;
                break;

            case 8:     // envelope slide
                envDelay = rd(c.addr);
                curEnvDelay = envDelay;
                envSlideAdd = rd16(c.addr + 1);
                c.addr += 3;
                break;

            case 9:     // speed
                delay = rd(c.addr++);
                break;

        }

    }

    c.skipCounter = c.skip;

}

////////////////////////////////////////////////////////////////////////////////////////
// Tracker view: pattern lines decoded for display, as interpret() reads them but
// without touching the song
////////////////////////////////////////////////////////////////////////////////////////

// One channel's line at addr into cell: its note (or sound off), sample and volume. The
// rows per note (B1) go into skip. Returns where the next line starts.
uint16_t PT3Song::decodeLine(uint16_t addr, uint8_t& skip, ay_cell_t& cell) const {

    uint8_t fx[PT3_MAX_LINE_BYTES];
    int nfx = 0;

    for (int guard = 0; guard < PT3_MAX_LINE_BYTES; guard++) {

        const uint8_t v = rd(addr);
        bool quit = false;

        if (v >= 0xf0) cell.sample = rd(++addr) >> 1;
        else if (v >= 0xd1) cell.sample = v - 0xd0;
        else if (v == 0xd0) quit = true;
        else if (v >= 0xc1) cell.volume = v - 0xc0;
        else if (v == 0xc0) { cell.note = AYCELL_OFF; quit = true; }
        else if (v >= 0xb2) addr += 2;
        else if (v == 0xb1) skip = rd(++addr);
        else if (v >= 0x50 && v < 0xb0) { cell.note = v - 0x50; quit = true; }
        else if (v >= 0x11 && v < 0x20) { addr += 2; cell.sample = rd(++addr) >> 1; }
        else if (v == 0x10) cell.sample = rd(++addr) >> 1;
        else if (v >= 0x01 && v <= 0x09) fx[nfx++] = v;

        addr++;
        if (quit) break;

    }

    // The effects' parameters, after the note
    static const uint8_t fxBytes[10] = { 0, 3, 5, 1, 1, 2, 0, 0, 3, 1 };
    while (nfx > 0) addr += fxBytes[fx[--nfx]];

    return addr;

}

int PT3Song::viewRows(ay_cell_t (*cells)[3], int maxRows) const {

    // The pattern playing, or the one the next tick starts, with each channel coming
    // into it as it does
    const bool next = positionEndsNextTick();
    const uint16_t pat = patternsPtr + patternAt(viewPosition()) * 6;
    uint16_t addr[3];
    uint8_t skip[3], left[3];
    for (int i = 0; i < 3; i++) {
        addr[i] = rd16(pat + i * 2);
        skip[i] = next ? ch[i].skip : patSkip[i];
        left[i] = next ? ch[i].skipCounter : patSkipCounter[i];
    }

    // Row by row as tick() goes: a channel reads a line when its note's rows are over,
    // and the pattern ends where channel A reads its end
    int rows = 0;
    for (; rows < maxRows; rows++) {
        if (left[0] <= 1 && rd(addr[0]) == 0) break;
        for (int i = 0; i < 3; i++) {
            ay_cell_t& cell = cells[rows][i];
            cell = { AYCELL_NONE, AYCELL_NONE, 0, 0 };
            if (left[i] > 1) {
                left[i]--;
                continue;
            }
            addr[i] = decodeLine(addr[i], skip[i], cell);
            left[i] = skip[i];
        }
    }

    return rows;

}

////////////////////////////////////////////////////////////////////////////////////////
// Per tick channel processing: sample, ornament and slides into tone and amplitude
////////////////////////////////////////////////////////////////////////////////////////

void PT3Song::channelRegs(Chan& c) {

    if (c.enabled) {

        const uint32_t s = c.smpPtr + c.smpPos * 4;
        const uint8_t b0 = rd(s);
        const uint8_t b1 = rd(s + 1);

        c.ton = rd16(s + 2) + c.tonAcc;
        if (b1 & 0x40) c.tonAcc = c.ton;

        // Byte arithmetic, as the reference player: a sum past 127 reads as negative
        uint8_t j = c.note + rd(c.ornPtr + c.ornPos);
        if ((int8_t)j < 0) j = 0;
        else if (j > 95) j = 95;

        c.ton = (c.ton + c.tonSliding + noteTable[j]) & 0xfff;

        if (c.tonSlideCount > 0) {
            if (--c.tonSlideCount == 0) {
                c.tonSliding += c.tonSlideStep;
                c.tonSlideCount = c.tonSlideDelay;
                if (!c.simpleGliss) {
                    if ((c.tonSlideStep < 0 && c.tonSliding <= c.tonDelta) ||
                        (c.tonSlideStep >= 0 && c.tonSliding >= c.tonDelta)) {
                        c.note = c.slideToNote;
                        c.tonSlideCount = 0;
                        c.tonSliding = 0;
                    }
                }
            }
        }

        int amp = b1 & 0x0f;
        if (b0 & 0x80) {
            if (b0 & 0x40) {
                if (c.ampSliding < 15) c.ampSliding++;
            } else if (c.ampSliding > -15) c.ampSliding--;
        }
        amp += c.ampSliding;
        if (amp < 0) amp = 0;
        else if (amp > 15) amp = 15;
        c.amplitude = volTable[c.volume][amp];

        if (!(b0 & 1) && c.envEnabled) c.amplitude |= 0x10;

        if (b1 & 0x80) {    // noise masked: the offset goes to the envelope
            uint8_t e = ((b0 & 0x20) ? ((b0 >> 1) | 0xf0) : ((b0 >> 1) & 0x0f)) + c.envSliding;
            if (b1 & 0x20) c.envSliding = e;
            addToEnv += (int8_t)e;
        } else {
            addToNoise = (b0 >> 1) + c.noiseSliding;
            if (b1 & 0x20) c.noiseSliding = addToNoise;
        }

        mixer |= (b1 >> 1) & 0x48;

        if (++c.smpPos >= c.smpLen) c.smpPos = c.smpLoop;
        if (++c.ornPos >= c.ornLen) c.ornPos = c.ornLoop;

    } else c.amplitude = 0;

    mixer >>= 1;

    if (c.curOnOff > 0) {
        if (--c.curOnOff == 0) {
            c.enabled = !c.enabled;
            c.curOnOff = c.enabled ? c.onOffDelay : c.offOnDelay;
        }
    }

}

////////////////////////////////////////////////////////////////////////////////////////
// One 50 Hz tick
////////////////////////////////////////////////////////////////////////////////////////

void PT3Song::tick(ay_frame_t& f) {

    envWrite = false;

    if (--delayCounter == 0) {

        // Channel A drives the song: its end of pattern moves every channel on
        Chan& a = ch[0];
        if (a.skipCounter <= 1) {
            if (rd(a.addr) == 0) {
                uint8_t next = curPos + 1;
                setPosition(next >= numPos ? loopPos : next);
                noiseBase = 0;
            }
            interpret(a);
        } else a.skipCounter--;

        for (int i = 1; i < 3; i++) {
            if (ch[i].skipCounter <= 1) interpret(ch[i]);
            else ch[i].skipCounter--;
        }

        curRow++;
        delayCounter = delay;

    }

    addToEnv = 0;
    mixer = 0;

    for (Chan& c : ch) channelRegs(c);

    f.regs[0] = ch[0].ton & 0xff;
    f.regs[1] = ch[0].ton >> 8;
    f.regs[2] = ch[1].ton & 0xff;
    f.regs[3] = ch[1].ton >> 8;
    f.regs[4] = ch[2].ton & 0xff;
    f.regs[5] = ch[2].ton >> 8;
    f.regs[6] = (noiseBase + addToNoise) & 0x1f;
    f.regs[7] = mixer;
    f.regs[8] = ch[0].amplitude;
    f.regs[9] = ch[1].amplitude;
    f.regs[10] = ch[2].amplitude;

    const uint16_t env = envBase + addToEnv + curEnvSlide;
    f.regs[11] = env & 0xff;
    f.regs[12] = env >> 8;
    f.regs[13] = envType;
    f.env_write = envWrite;

    if (curEnvDelay > 0) {
        if (--curEnvDelay == 0) {
            curEnvDelay = envDelay;
            curEnvSlide += envSlideAdd;
        }
    }

}
