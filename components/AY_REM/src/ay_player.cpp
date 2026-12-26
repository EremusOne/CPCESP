/*

AY_REM - shared AY-3-8910 components for the RETROESPMachine emulators

AY music player: format detection, Turbosound PT3, PSG register dumps, streaming and
the transport.

PT3 modules are small and are played from memory. PSG and VGM files can be long, so
they are read in chunks through a window of AYPLAYER_WINDOW bytes, from wherever the
caller's ay_source_t reads them (an SD card, or memory). To seek back without reading
the file again from the start, a resume point (file position and chip state) is kept
every CHECKPOINT_EVERY ticks as the file plays.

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

#define PSG_HEADER_LEN 16
#define CHECKPOINT_EVERY (50 * 10)

void AYPlayer::copyText(char* dst, const uint8_t* src, int len) {

    // Printable ASCII only, without the padding the tracker leaves on both sides
    int n = 0;
    for (int i = 0; i < len; i++) {
        uint8_t c = src[i];
        if (c < 32 || c > 126) c = ' ';
        if (c == ' ' && n == 0) continue;
        dst[n++] = c;
    }
    while (n > 0 && dst[n - 1] == ' ') n--;
    dst[n] = 0;

}

void AYPlayer::reset() {
    fmt = FMT_NONE;
    nchips = 0;
    tickCount = 0;
    blockStart = 0;
    envResync = false;
    nwrites = 0;
    ncps = 0;
    cpEvery = CHECKPOINT_EVERY;
    winBase = winFill = 0;
    titleStr[0] = authorStr[0] = 0;
}

bool AYPlayer::load(const uint8_t* data, uint32_t len) {

    reset();
    srcData = data;
    srcLen = len;

    if (loadMOD(data, len)) {
        fmt = FMT_MOD;
        pcmRamp = 0;
        pcmVol16 = 256 << 16;
        return true;
    }

    if (loadPT3(data, len)) {
        fmt = FMT_PT3;
        return true;
    }

    // PSG and VGM in memory go through the same window as from a file
    return open({ readMemory, (void*) data, len });

}

uint32_t AYPlayer::readMemory(void* ctx, uint32_t pos, uint8_t* buf, uint32_t len) {
    memcpy(buf, (const uint8_t*) ctx + pos, len);
    return len;
}

bool AYPlayer::open(const ay_source_t& src) {

    reset();
    source = src;

    if (loadPSG()) fmt = FMT_PSG;
    else if (loadVGM()) fmt = FMT_VGM;
    else return false;

    saveCheckpoint();   // the start, where restart() comes back to
    return true;

}

void AYPlayer::fillWindow(uint32_t pos) {
    winBase = pos;
    winFill = 0;
    if (pos < source.len) {
        const uint32_t want = source.len - pos < AYPLAYER_WINDOW ? source.len - pos : AYPLAYER_WINDOW;
        winFill = source.read(source.ctx, pos, window, want);
    }
}

// Turbosound modules, as Vortex Tracker II saves them: both modules back to back and a
// 16 byte footer "PT3!" size1 "PT3!" size2 "02TS". The second module plays on chip 2.
bool AYPlayer::loadPT3(const uint8_t* data, uint32_t len) {

    uint32_t len1 = len;

    if (len > 16 && !memcmp(data + len - 4, "02TS", 4) &&
        !memcmp(data + len - 16, "PT3!", 4) && !memcmp(data + len - 10, "PT3!", 4)) {

        const uint32_t size1 = data[len - 12] | (data[len - 11] << 8);
        const uint32_t size2 = data[len - 6] | (data[len - 5] << 8);

        if (size1 + size2 <= len - 16 && pt3[1].init(data + size1, size2)) {
            len1 = size1;
            nchips = 2;
        }

    }

    if (!pt3[0].init(data, len1)) return false;

    if (nchips == 0) nchips = 1;

    copyText(titleStr, data + 0x1e);
    copyText(authorStr, data + 0x42);

    return true;

}

bool AYPlayer::loadPSG() {

    if (source.len < PSG_HEADER_LEN || in(0) != 'P' || in(1) != 'S' || in(2) != 'G' || in(3) != 0x1a) return false;

    psgPos = PSG_HEADER_LEN;
    psgWait = 0;
    memset(psgRegs, 0, sizeof(psgRegs));
    psgRegs[7] = 0xff;

    nchips = 1;

    return true;

}

// PSG stream: 0xFF ends an interrupt, 0xFE n waits n*4 interrupts, 0xFD ends the
// music, and 0x00-0x0F r v writes register r.
void AYPlayer::tickPSG(ay_frame_t& f) {

    f.env_write = false;

    const uint32_t len = source.len;

    if (psgWait) psgWait--;
    else {

        bool restarted = false;

        while (true) {

            if (psgPos >= len || in(psgPos) == 0xfd) {
                // End of music: start over, unless the stream has nothing in it
                if (restarted) break;
                restarted = true;
                psgPos = PSG_HEADER_LEN;
                continue;
            }

            const uint8_t b = in(psgPos++);

            if (b == 0xff) break;

            if (b == 0xfe) {
                if (psgPos < len) {
                    const uint32_t n = in(psgPos++) * 4;
                    if (n) psgWait = n - 1;
                }
                break;
            }

            if (psgPos >= len) break;
            const uint8_t v = in(psgPos++);

            if (b < 14) {
                psgRegs[b] = v;
                if (b == 13) f.env_write = true;
            }

        }

    }

    memcpy(f.regs, psgRegs, sizeof(psgRegs));

}

void AYPlayer::tick(ay_frame_t out[AYPLAYER_MAX_CHIPS]) {

    if (streamed() && tickCount >= cps[ncps - 1].tick + cpEvery) saveCheckpoint();

    if (fmt == FMT_PT3) {
        const uint8_t before = pt3[0].position();
        for (int i = 0; i < nchips; i++) pt3[i].tick(out[i]);
        if (pt3[0].position() != before) blockStart = tickCount;
    } else if (fmt == FMT_PSG) {
        tickPSG(out[0]);
    } else if (fmt == FMT_VGM) {
        tickVGM(out);   // restores every register itself after a seek
    } else return;

    if (envResync) {
        for (int i = 0; i < nchips; i++) out[i].env_write = true;
        envResync = false;
    }

    tickCount++;

}

////////////////////////////////////////////////////////////////////////////////////////
// Resume points (PSG, VGM)
////////////////////////////////////////////////////////////////////////////////////////

void AYPlayer::saveCheckpoint() {

    // Full: keep every other one, twice as far apart
    if (ncps == AYPLAYER_CHECKPOINTS) {
        for (int i = 0; i < ncps / 2; i++) cps[i] = cps[i * 2];
        ncps /= 2;
        cpEvery *= 2;
        if (tickCount < cps[ncps - 1].tick + cpEvery) return;
    }

    Checkpoint& c = cps[ncps++];
    c.tick = tickCount;
    if (fmt == FMT_PSG) {
        c.pos = psgPos;
        c.wait = psgWait;
        memcpy(c.regs[0], psgRegs, sizeof(psgRegs));
    } else {
        c.pos = vgmPos;
        c.wait = vgmWait;
        memcpy(c.regs, vgmRegs, sizeof(vgmRegs));
        memcpy(c.src, vgmSrc, sizeof(vgmSrc));
    }

}

void AYPlayer::restoreCheckpoint(int i) {

    const Checkpoint& c = cps[i];
    tickCount = c.tick;
    nwrites = 0;
    if (fmt == FMT_PSG) {
        psgPos = c.pos;
        psgWait = c.wait;
        memcpy(psgRegs, c.regs[0], sizeof(psgRegs));
    } else {
        vgmPos = c.pos;
        vgmWait = c.wait;
        memcpy(vgmRegs, c.regs, sizeof(vgmRegs));
        memcpy(vgmSrc, c.src, sizeof(vgmSrc));
    }

}

////////////////////////////////////////////////////////////////////////////////////////
// Transport
////////////////////////////////////////////////////////////////////////////////////////

// No song runs for this long; this only stops a seek on a module that never gets there
#define SEEK_MAX_TICKS (50 * 60 * 30)
#define PSG_SKIP_TICKS (50 * 10)
#define BACK_RESTART_TICKS (50 * 2)

// MOD: a tick of the song with no sound, and the samples it would have taken
void AYPlayer::modSilentTick() {
    mod.tick();
    pcmSamples += mod.tickSamples();
    tickCount = (uint32_t) (pcmSamples * 50 / pcmRate);
}

void AYPlayer::tickSilent() {
    ay_frame_t f[AYPLAYER_MAX_CHIPS];
    tick(f);
}

void AYPlayer::restart() {
    if (fmt == FMT_MOD) {
        loadMOD(srcData, srcLen);   // The centre stays where it is: no click
        return;
    }
    if (fmt == FMT_PT3) load(srcData, srcLen);
    else if (streamed()) restoreCheckpoint(0);
    envResync = true;
}

// From the start, to just before the first tick of position pos (its first time
// through). Position 0 is where the song starts.
void AYPlayer::seekPosition(uint8_t pos) {
    restart();
    if (fmt == FMT_MOD) {
        for (uint32_t n = 0; n < SEEK_MAX_TICKS && !mod.startsPosition(pos); n++) modSilentTick();
        blockStart = tickCount;
        return;
    }
    if (pos != 0)
        for (uint32_t n = 0; n < SEEK_MAX_TICKS; n++) {
            if (pt3[0].positionEndsNextTick() && pt3[0].nextPosition() == pos) break;
            tickSilent();
        }
    blockStart = tickCount;
    envResync = true;
}

// Streamed files seek back from the nearest resume point, and forward from where they
// are
void AYPlayer::seekTick(uint32_t target) {
    if (target < tickCount) {
        int i = ncps - 1;
        while (i > 0 && cps[i].tick > target) i--;
        restoreCheckpoint(i);
    }
    while (tickCount < target) tickSilent();
    envResync = true;
}

// The position being played. Right after a seek to the start of a position, the
// player has not ticked into it yet and still reports the one before.
uint8_t AYPlayer::currentPosition() const {
    if (fmt == FMT_MOD) return mod.position();
    return pt3[0].positionEndsNextTick() ? pt3[0].nextPosition() : pt3[0].position();
}

void AYPlayer::forward() {
    if (fmt == FMT_MOD) {
        // To the first tick of whatever position comes next (a jump may skip some)
        const uint8_t cur = mod.position();
        uint32_t n = 0;
        do modSilentTick(); while (!(mod.position() != cur && mod.rowStarts()) && ++n < SEEK_MAX_TICKS);
        blockStart = tickCount;
    } else if (fmt == FMT_PT3) {
        // At least one tick, so a forward from the start of a position goes past it
        uint32_t n = 0;
        do tickSilent(); while (!pt3[0].positionEndsNextTick() && ++n < SEEK_MAX_TICKS);
        blockStart = tickCount;
        envResync = true;
    } else if (streamed()) seekTick(tickCount + PSG_SKIP_TICKS);
}

void AYPlayer::back() {
    if (fmt == FMT_PT3 || fmt == FMT_MOD) {
        const uint8_t cur = currentPosition();
        const bool justStarted = tickCount - blockStart < BACK_RESTART_TICKS;
        seekPosition(justStarted && cur > 0 ? cur - 1 : cur);
    } else if (streamed()) seekTick(tickCount > PSG_SKIP_TICKS ? tickCount - PSG_SKIP_TICKS : 0);
}

uint8_t AYPlayer::position() const {
    if (fmt == FMT_PT3 || fmt == FMT_MOD) return currentPosition();
    if (fmt == FMT_PSG) return (uint8_t) ((uint64_t) psgPos * 100 / source.len);
    if (fmt == FMT_VGM) return (uint8_t) ((uint64_t) (vgmPos - vgmStart) * 100 / (vgmEnd - vgmStart));
    return 0;
}

uint8_t AYPlayer::positions() const {
    if (fmt == FMT_PT3) return pt3[0].positions();
    if (fmt == FMT_MOD) return mod.positions();
    if (streamed()) return 100;
    return 0;
}

////////////////////////////////////////////////////////////////////////////////////////
// MOD: sampled sound, mixed here
////////////////////////////////////////////////////////////////////////////////////////

bool AYPlayer::loadMOD(const uint8_t* d, uint32_t l) {
    mod.setSampleRate(pcmRate);
    if (!mod.init(d, l)) return false;
    nchips = 0;
    pcmSamples = 0;
    tickCount = 0;
    blockStart = 0;
    copyText(titleStr, d, 20);
    authorStr[0] = 0;
    return true;
}

void AYPlayer::setSampleRate(uint32_t hz) {
    pcmRate = hz ? hz : 31250;
    if (fmt == FMT_MOD) mod.setSampleRate(pcmRate);
}

#define MOD_RENDER_CHUNK 128    // Samples mixed at a time (the stack holds two of these)

void AYPlayer::render(uint8_t* l, uint8_t* r, int samples, uint16_t volume) {

    if (samples <= 0) return;

    if (fmt != FMT_MOD) {
        memset(l, 0, samples);
        if (r) memset(r, 0, samples);
        return;
    }

    // Full scale: 4 channels at full volume, +-128 around the centre (8 channels: half)
    const int shift = (r ? 9 : 8) + (mod.channels() > 4 ? 1 : 0);
    if (volume > 256) volume = 256;

    // The volume glides, sample by sample, from where the last call left it to this
    // one: it scales the centre too, so a step from one call to the next would jump the
    // output and click (a fade in steps a frame apart clicks 50 times a second)
    const int32_t target = (int32_t) volume << 16;
    const int32_t step = (target - (int32_t) pcmVol16) / samples;

    int32_t al[MOD_RENDER_CHUNK], ar[MOD_RENDER_CHUNK];
    while (samples > 0) {
        const int n = samples < MOD_RENDER_CHUNK ? samples : MOD_RENDER_CHUNK;
        memset(al, 0, n * sizeof(int32_t));
        if (r) memset(ar, 0, n * sizeof(int32_t));
        mod.mix(al, r ? ar : nullptr, n);
        for (int i = 0; i < n; i++) {
            if (pcmRamp < 256 && !(i & 7)) pcmRamp++;   // 2048 samples to the centre
            pcmVol16 += step;
            const uint32_t g = (pcmVol16 >> 8) * pcmRamp >> 8;     // 0-65536
            int v = 128 + (al[i] >> shift);
            v = v < 0 ? 0 : v > 255 ? 255 : v;
            *l++ = (uint8_t) ((v * g) >> 16);
            if (r) {
                int w = 128 + (ar[i] >> shift);
                w = w < 0 ? 0 : w > 255 ? 255 : w;
                *r++ = (uint8_t) ((w * g) >> 16);
            }
        }
        samples -= n;
        pcmSamples += n;
    }
    pcmVol16 = target;
    tickCount = (uint32_t) (pcmSamples * 50 / pcmRate);

}
