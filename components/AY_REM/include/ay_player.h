/*

AY_REM - shared AY-3-8910 components for the RETROESPMachine emulators

AY music player: turns a music module into the stream of AY register writes a
50 Hz player routine would produce. It knows nothing about any sound chip
emulation, audio driver or screen: each emulator feeds the frames to its own AY
emulation and draws its own interface.

Supported formats:
  PT3  Pro Tracker 3.x / Vortex Tracker II, including Turbosound modules
       (two PT3 modules plus the Vortex Tracker "02TS" footer, one per chip).
  PSG  Register dumps ("PSG\x1A" header).
  VGM  Register writes with their timing ("Vgm " header, AY8910 part), one or two
       chips. Unlike PSG, VGM keeps where in the frame each write happens, so sampled
       drums and other effects that write the chip many times per frame survive. The
       caller unpacks .vgz files first.
  MOD  ProTracker modules (and their 4 to 8 channel kin), from memory. Not AY music:
       sampled sound, which the player mixes itself into the emulator's sound buffers
       (pcm(), render()) instead of giving AY frames.

The PT3 player follows Sergey Bulba's Ay_Emul and Vortex Tracker II, the
reference players of the format. Validated frame by frame against register
dumps produced by Ay_Emul.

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

#ifndef AY_PLAYER_H
#define AY_PLAYER_H

#include <stdint.h>

#define AYPLAYER_MAX_CHIPS 2
#define AYPLAYER_MAX_WRITES 1024    // timed writes kept per tick (VGM)
#define AYPLAYER_CHIP_CLOCK 1773400 // clock of the chip the frames are for, by default

// Register frame for one chip, produced once per 50 Hz tick. R14/R15 (I/O ports)
// are not part of the music and are left out.
struct ay_frame_t {
    uint8_t regs[14];   // R0..R13
    bool    env_write;  // R13 must be written this tick: writing it restarts the envelope,
                        // so it is only written when the module asks for it
};

// A register write at its time within the tick, for formats that keep it (VGM)
struct ay_write_t {
    uint16_t at;        // position in the tick, in 1/65536 of it
    uint8_t  chip;
    uint8_t  reg;
    uint8_t  val;
};

// One PT3 module, for one chip. Internal to AYPlayer, exposed only so AYPlayer can
// hold two of them by value.
// A row of a pattern for one channel, as a tracker shows it: what the line sets, if the
// channel reads one on that row
#define AYCELL_NONE 0xFF    // note, sample: not set
#define AYCELL_OFF  0xFE    // note: sound off
struct ay_cell_t {
    uint8_t note;           // 0-95 (C-1 to B-8), AYCELL_NONE or AYCELL_OFF
    uint8_t sample;         // 0-31 or AYCELL_NONE
    uint8_t volume;         // 1-15, 0 when not set
    uint8_t pad;
};

class PT3Song {

public:

    bool init(const uint8_t* data, uint32_t len);
    void tick(ay_frame_t& f);

    uint8_t position() const { return curPos; }
    uint8_t positions() const { return numPos; }
    uint8_t nextPosition() const { return curPos + 1 >= numPos ? loopPos : curPos + 1; }

    // True when the next tick moves the song on to its next position: channel A is at
    // the end of its pattern and due to read a new line
    bool positionEndsNextTick() const { return delayCounter == 1 && ch[0].skipCounter <= 1 && rd(ch[0].addr) == 0; }

    // Tracker view: the position and the row of its pattern playing, and that pattern's
    // rows, decoded as the player reads them (with the rows per note each channel
    // brought into it); the number of rows. When the next tick starts a position, as
    // after a seek, that one, at its first row.
    uint8_t viewPosition() const { return positionEndsNextTick() ? nextPosition() : curPos; }
    int     viewRow() const { return positionEndsNextTick() || curRow < 0 ? 0 : curRow; }
    int     viewRows(ay_cell_t (*cells)[3], int maxRows) const;
    uint8_t patternAt(uint8_t pos) const;

private:

    struct Chan {
        uint16_t addr;              // position in the pattern data
        uint16_t ornPtr, smpPtr;    // first item of the current ornament / sample
        uint8_t  ornLoop, ornLen, ornPos;
        uint8_t  smpLoop, smpLen, smpPos;
        uint8_t  volume;
        uint8_t  note, slideToNote;
        uint8_t  skip, skipCounter; // rows per note (B1 command) and rows left
        uint8_t  amplitude;
        bool     enabled, envEnabled, simpleGliss;
        int8_t   ampSliding, noiseSliding, envSliding;
        int8_t   tonSlideDelay, tonSlideCount;
        int8_t   onOffDelay, offOnDelay, curOnOff;
        int16_t  tonSlideStep, tonDelta, tonSliding;
        uint16_t ton, tonAcc;
    };

    uint8_t  rd(uint32_t a) const { return a < len ? data[a] : 0; }
    uint16_t rd16(uint32_t a) const { return rd(a) | (rd(a + 1) << 8); }

    void setOrnament(Chan& c, uint8_t n);
    void setSample(Chan& c, uint8_t n);
    void setPosition(uint8_t pos);
    void interpret(Chan& c);
    void channelRegs(Chan& c);
    uint16_t decodeLine(uint16_t addr, uint8_t& skip, ay_cell_t& cell) const;

    int16_t  curRow;                        // row of the current pattern last read
    uint8_t  patSkip[3], patSkipCounter[3]; // each channel's rows per note, as it began

    const uint8_t* data;
    uint32_t len;

    uint8_t  version;           // 3.x minor version, 6 when the header has none
    uint8_t  numPos, loopPos, curPos;
    uint16_t patternsPtr;

    Chan     ch[3];

    uint8_t  delay, delayCounter;
    uint8_t  noiseBase, addToNoise;
    int8_t   addToEnv;
    uint8_t  mixer;
    uint16_t envBase;
    int16_t  curEnvSlide, envSlideAdd;
    int8_t   curEnvDelay, envDelay;
    uint8_t  envType;
    bool     envWrite;

    uint16_t noteTable[96];
    uint8_t  volTable[16][16];

};

// A MOD module (ProTracker and compatibles: M.K., M!K!, FLT4, 4CHN to 8CHN). Not AY
// music: four to eight channels of 8 bit samples, which the player mixes itself
// (AYPlayer::render). Internal to AYPlayer, as PT3Song.
#define MOD_MAX_CHANNELS 8

class MODSong {

public:

    bool init(const uint8_t* data, uint32_t len);
    void setSampleRate(uint32_t hz);

    // Mixes n samples into l and r, adding to what they hold, the song moving on as
    // it goes: each channel +-8192 (its sample times its volume), times 3 on its own
    // side and 1 on the other; r nullptr: mono, times 1, into l
    void mix(int32_t* l, int32_t* r, int n);

    // One tick of the song, no sound: for seeking
    void tick();

    uint8_t position() const { return order; }
    uint8_t positions() const { return songLen; }
    // The next tick is the first of position pos
    bool startsPosition(uint8_t pos) const { return order == pos && row == 0 && tickN == 0; }
    bool rowStarts() const { return tickN == 0; }
    uint8_t channels() const { return nch; }
    uint32_t tickSamples() const { return tickLen16 >> 16; }
    const uint8_t* titleText() const { return data; }

private:

    struct Sample {
        uint32_t off;               // In the module
        uint32_t len, loopStart, loopLen;
        uint8_t  volume;
        int8_t   finetune;
    };

    struct Chan {
        // The sample as it plays: position in 16.16 from its start, the step a sample
        const int8_t* data;
        uint32_t pos, frac, step;
        uint32_t end, loopStart, loopLen;   // loopLen 0: plays once
        bool     on;
        // The replay
        uint8_t  sample;            // 1-31, 0 none yet
        int8_t   finetune;
        int16_t  period, outPeriod;
        int16_t  portaTarget, delayPeriod;
        uint8_t  volume, outVolume;
        uint8_t  effect, param;
        uint8_t  portaSpeed, vibSpeed, vibDepth, vibPos, vibWave;
        uint8_t  tremSpeed, tremDepth, tremPos, tremWave;
        uint8_t  offsetMem, loopRow, loopCount;
    };

    void processRow();
    void tickEffects(Chan& c);
    void trigger(Chan& c, int period, uint32_t offset);
    void updateStep(Chan& c);
    void nextRow();
    int  noteIndex(int period, int finetune) const;
    int  tablePeriod(int note, int finetune) const;
    void setTempo(uint8_t bpm);

    const uint8_t* data;
    uint32_t len;
    uint8_t  nch;
    uint8_t  songLen, restartPos, npat;
    uint32_t patOff;                // Where the patterns start
    Sample   smp[31];
    Chan     ch[MOD_MAX_CHANNELS];

    uint32_t rate;
    uint8_t  speed, bpm;
    uint8_t  order, row, tickN;
    uint8_t  patDelay;              // EEx: times the current row is held
    bool     breakPending, jumpPending, loopPending;
    uint8_t  breakRow, jumpOrder, loopTo;
    uint32_t tickLen16, tickLeft16; // Samples a tick, and left in this one (16.16)

};

// Where a file played in chunks comes from (PSG, VGM): read() copies up to len bytes
// from pos into buf and returns how many it copied. The player keeps a small window of
// the file, so read() is called in chunks as it plays; on an SD card each call is a
// seek and a read.
struct ay_source_t {
    uint32_t (*read)(void* ctx, uint32_t pos, uint8_t* buf, uint32_t len);
    void*    ctx;
    uint32_t len;
};

#define AYPLAYER_WINDOW 4096        // bytes of a streamed file kept at a time
#define AYPLAYER_CHECKPOINTS 64     // resume points for seeking back in streamed files

class AYPlayer {

public:

    enum Format : uint8_t { FMT_NONE = 0, FMT_PT3, FMT_PSG, FMT_VGM, FMT_MOD };

    // A module already in memory (PT3; PSG and VGM too). The player does not copy it:
    // data must stay valid while the player is in use. Returns false if the format is
    // not recognized.
    bool load(const uint8_t* data, uint32_t len);

    // A file read in chunks, as it plays (PSG, VGM: they can be long). The source must
    // stay valid while the player is in use. Returns false if it is not PSG or VGM.
    bool open(const ay_source_t& source);

    // Clock of the chip the frames will be played on. VGM files for another clock (MSX,
    // CPC, Atari ST...) get their tone, noise and envelope periods rescaled so they
    // play at their pitch. Set it before load() or open().
    void setChipClock(uint32_t hz) { chipClock = hz; }

    // Sampled formats (MOD): there are no AY frames (chips() is 0, tick() does nothing);
    // the player mixes the song into the emulator's buffers, as many samples as it asks
    // for, a frame's worth at a time, the song moving on with them. 8 bit unsigned, as
    // the AY's buffers: 0 is silence, so the song's centre (128) rises from 0 over its
    // first 60 ms, and volume (0-256) scales it all, the centre too: a fade out ends in
    // the AY's silence, without a click; it glides from one call's to the next, sample by
    // sample. r nullptr: mono, into l. Set the output's rate
    // before load().
    bool pcm() const { return fmt == FMT_MOD; }
    void setSampleRate(uint32_t hz);
    void render(uint8_t* l, uint8_t* r, int samples, uint16_t volume = 256);

    // Advances one 50 Hz tick and fills one frame per chip (out[0..chips()-1]).
    // Modules loop forever: PT3 at its loop position, PSG and VGM from their loop
    // point or the start.
    void tick(ay_frame_t out[AYPLAYER_MAX_CHIPS]);

    // Timed formats (VGM): the writes of the last tick, in order, each with its time in
    // the tick. The chip is to be fed these, rendering up to each one before writing it;
    // the frames from tick() hold the state at the end of the tick, for meters and
    // visuals, and are not to be written. After a seek the first writes restore every
    // register. Untimed formats return no writes: feed the frames.
    bool timed() const { return fmt == FMT_VGM; }
    int  writes(const ay_write_t*& w) const { w = writeBuf; return nwrites; }

    // Transport. Seeking plays the module silently, from where it is, from the start
    // or, in PSG and VGM, from the nearest resume point before the target (one is kept
    // every 10 s or so, as the file plays), so speed changes, slides and envelopes are
    // all where they would be. After a seek the next frame rewrites R13, so the chip
    // picks up the envelope in use.
    void restart();     // back to the start
    void forward();     // PT3: to the start of the next position. PSG, VGM: 10 s ahead.
    void back();        // PT3: to the start of this position, or of the previous one if
                        // this one began less than 2 s ago. PSG, VGM: 10 s back.

    Format      format() const { return fmt; }
    uint8_t     chips() const { return nchips; }
    const char* title() const { return titleStr; }
    const char* author() const { return authorStr; }

    // Pattern position (PT3) or percentage played (PSG, VGM), for display
    uint8_t     position() const;
    uint8_t     positions() const;

    // Tracker view, PT3 only: for each chip, the position and the row playing, its
    // pattern's number and rows (see PT3Song)
    bool        hasPatterns() const { return fmt == FMT_PT3; }
    uint8_t     patternPosition(int chip) const { return pt3[chip].viewPosition(); }
    uint8_t     patternNumber(int chip) const { return pt3[chip].patternAt(pt3[chip].viewPosition()); }
    int         patternRow(int chip) const { return pt3[chip].viewRow(); }
    int         patternRows(int chip, ay_cell_t (*cells)[3], int maxRows) const { return pt3[chip].viewRows(cells, maxRows); }

    uint32_t    ticks() const { return tickCount; }

private:

    // Resume point in a streamed file: where it was and what the chips had
    struct Checkpoint {
        uint32_t tick, pos, wait;
        uint8_t  regs[AYPLAYER_MAX_CHIPS][14];
        uint8_t  src[AYPLAYER_MAX_CHIPS][14];   // VGM, before rescaling
    };

    bool loadPT3(const uint8_t* d, uint32_t l);
    bool loadPSG();
    void tickPSG(ay_frame_t& f);
    bool loadVGM();
    void tickVGM(ay_frame_t out[AYPLAYER_MAX_CHIPS]);
    void vgmWrite(uint16_t at, uint8_t chip, uint8_t reg, uint8_t val);
    void pushWrite(uint16_t at, uint8_t chip, uint8_t reg, uint8_t val);
    void readGD3(uint32_t pos);
    void copyText(char* dst, const uint8_t* src, int len = 32);
    bool loadMOD(const uint8_t* d, uint32_t l);
    void modSilentTick();
    void reset();
    void tickSilent();
    void seekPosition(uint8_t pos);
    void seekTick(uint32_t tick);
    uint8_t currentPosition() const;
    bool streamed() const { return fmt == FMT_PSG || fmt == FMT_VGM; }
    void saveCheckpoint();
    void restoreCheckpoint(int i);

    // The streamed file, through its window
    uint8_t  in(uint32_t pos) {
        if (pos - winBase >= winFill) fillWindow(pos);
        return pos - winBase < winFill ? window[pos - winBase] : 0;
    }
    uint32_t in16(uint32_t pos) { return in(pos) | in(pos + 1) << 8; }
    uint32_t in32(uint32_t pos) { return in16(pos) | in16(pos + 2) << 16; }
    void     fillWindow(uint32_t pos);

    Format   fmt = FMT_NONE;
    uint8_t  nchips = 0;
    uint32_t tickCount = 0;
    uint32_t blockStart = 0;        // tick at which the current PT3 position began
    bool     envResync = false;

    const uint8_t* srcData = nullptr;   // PT3, in memory
    uint32_t srcLen = 0;

    ay_source_t source;             // PSG, VGM
    static uint32_t readMemory(void* ctx, uint32_t pos, uint8_t* buf, uint32_t len);
    uint8_t  window[AYPLAYER_WINDOW];
    uint32_t winBase = 0, winFill = 0;

    Checkpoint cps[AYPLAYER_CHECKPOINTS];
    int      ncps = 0;
    uint32_t cpEvery = 0;           // ticks between resume points; doubles when full

    char     titleStr[65];
    char     authorStr[65];

    PT3Song  pt3[AYPLAYER_MAX_CHIPS];

    // MOD
    MODSong  mod;
    uint32_t pcmRate = 31250;
    uint64_t pcmSamples = 0;        // Played, for ticks()
    uint16_t pcmRamp = 0;           // The centre rising at the start, 0-256
    uint32_t pcmVol16 = 256 << 16;  // render's volume where the last call left it, x 65536

    // PSG state
    uint32_t psgPos;
    uint32_t psgWait;
    uint8_t  psgRegs[14];

    // VGM state
    uint32_t chipClock = AYPLAYER_CHIP_CLOCK;
    uint32_t vgmClock;              // the file's chip clock
    bool     vgmRescale;            // periods rescaled from vgmClock to chipClock
    uint32_t vgmStart, vgmEnd, vgmLoop, vgmPos;
    uint32_t vgmWait;               // samples (1/44100 s) before the next command
    uint8_t  vgmRegs[AYPLAYER_MAX_CHIPS][14];   // state as the chip gets it
    uint8_t  vgmSrc[AYPLAYER_MAX_CHIPS][14];    // as the file wrote it, before rescaling
    bool     vgmEnv[AYPLAYER_MAX_CHIPS];

    ay_write_t writeBuf[AYPLAYER_MAX_WRITES];
    int      nwrites = 0;

};

// Writes a stream of AY register writes as a VGM file (version 1.71, AY8910 part, one
// or two chips). The bytes go out through a sink, so the caller decides where they
// land. The header can only be complete at the end: begin() sends a blank one, and
// end() returns the real one, to be written over it.
class VGMWriter {

public:

    typedef void (*Sink)(const uint8_t* data, uint32_t len, void* ctx);

    void begin(uint32_t chipClock, Sink sink, void* ctx);

    // A write at `sample` (1/44100 s since the start, never going back)
    void write(uint64_t sample, uint8_t chip, uint8_t reg, uint8_t val);

    // Ends the stream at `sample`, sends the GD3 tag (plain ASCII strings, any may be
    // empty) and fills the 256 byte header
    void end(uint64_t sample, const char* title, const char* game, const char* system,
             const char* author, const char* notes, uint8_t header[256]);

    uint64_t samples() const { return now; }
    uint32_t size() const { return bytes; }

private:

    void out(const uint8_t* data, uint32_t len);
    void waitUntil(uint64_t sample);
    void gd3String(const char* s);

    Sink     sink;
    void*    ctx;
    uint32_t clock;
    uint64_t now;
    uint32_t bytes;
    bool     dual;

};

#endif // AY_PLAYER_H
