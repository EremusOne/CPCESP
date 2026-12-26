/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

The tape of the CPC, on the shared player of components/TAPE_REM. See Tape.h.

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

#include <stdio.h>
#include <string.h>
#include <algorithm>
#include "esp_heap_caps.h"
#include "miniz/miniz.h"

#include "Tape.h"
#include "cpuESP.h"
#include "MemESP.h"
#include "Z80_JLS/z80.h"
#include "Config.h"
#include "OSDMain.h"
#include "messages.h"

bool Tape::motorOn = false;
uint8_t Tape::songFrames = 0;
uint16_t Tape::tapeReads = 0;
bool Tape::programRuns = false;
bool Tape::recording = false;
uint8_t Tape::sndBuf[2][(TAPE_SND_SAMPLES + 7) / 8];
int8_t Tape::sndFrame = -1;
bool Tape::sndOut = false;
bool Tape::saveOutOK = true;
static uint32_t sndPos = 0;   // Next sample to fill in this frame
static uint8_t sndLevel = 0;  // Level since the last read
static uint8_t sndIdx = 0;    // Buffer of this frame
static uint64_t motorOnAt = 0;      // When the motor last started (machine T-states)
static uint64_t motorOffAt = 0;     // When it last stopped
static bool wroteSinceMotor = true; // A record was saved since then
static bool recWarned = false;      // "Press REC" with no tape to take the SAVE: said then, not again at the header
// The file header the firmware is writing: its "first block" byte (464; 664, 6128).
// The motor starts again for every 2K block, the message only for the first
static const uint16_t recFirstFlag[2] = { 0xB863, 0xB17B };

// A tape that takes a SAVE (trapWrite)
static inline bool saveTarget() {
    return Tape::tape != NULL && Tape::tapeFileType == TAPE_FTYPE_TZX && !Tape::tapeIsReadOnly;
}

// A SAVE no tape takes, said: with a tape in that cannot take it (a CSW, read
// only), or with none and no audio out either (not at 100 %). With no tape at
// 100 % it goes out to the audio (saveOutOK), and that is where it was meant to go
static inline bool saveWarn() {
    return Tape::tape != NULL || !Tape::saveOutOK;
}
string Tape::lastSaved = "";
uint32_t Tape::savedFrames = 0;

// The firmware's cassette routines, in each lower ROM. The addresses come from
// the jumpblock table JUMP RESTORE copies to &BB00;
// the 664 and the 6128 have the same cassette code.
struct cpc_fw_t {
    uint16_t setup;            // Record setup, called first by CAS READ, CAS WRITE and CAS CHECK:
    uint8_t setupBytes[16];    // stores the sync byte, and starts the motor
    uint16_t motor;            // CAS START MOTOR
    uint16_t outPC;            // PC right after its OUT
    uint16_t retMotor;         // Where CAS START MOTOR returns to, in the setup
    uint16_t retRead;          // Where the setup returns to, in CAS READ
    uint16_t retWrite;         // ... in CAS WRITE
    uint16_t syncVar;          // Sync byte asked for
    uint16_t speedVar;         // CAS SET SPEED: precompensation / 4, then half a zero bit / 4 (us)
    uint16_t dirVar;           // Way the deck goes, written before the motor starts: 1 read, 2 write
    uint16_t retRecord;        // [SP+2] when the motor starts for a write: the 464 jumps to
                               // CAS START MOTOR from its "Press REC" routine (&2673), so it is that
                               // routine's caller (&2614); the 664/6128 call it (&27E5)
    // CAS READ after the setup: PUSH AF (the motor as it was), LD HL,readSeg,
    // PUSH HL, CALL the record search, which waits for a leader and the sync
    // byte (retSearch is its return), then the segments, then the end (tail):
    // POP DE, PUSH AF, the PPI back, EI, the motor back, POP AF, RET
    uint16_t retSearch;
    uint16_t readSeg;
    uint16_t tail;
};

static const cpc_fw_t fw[2] = {
    // 464
    { 0x2873, { 0x32, 0xCD, 0xB8, 0x1B, 0x1C, 0xE5, 0xD5, 0xCD, 0x68, 0x1E, 0xD1, 0xDD, 0xE1, 0xCD, 0x4B, 0x2A },
      0x2A4B, 0x2A60, 0x2883, 0x2839, 0x2842, 0xB8CD, 0xB8D1, 0xB8CC, 0x261A, 0x285C, 0x28B8, 0x2860 },
    // 664, 6128
    { 0x29E3, { 0x32, 0xE5, 0xB1, 0x1B, 0x1C, 0xE5, 0xD5, 0xCD, 0xE9, 0x1F, 0xD1, 0xDD, 0xE1, 0xCD, 0xBB, 0x2B },
      0x2BBB, 0x2BD0, 0x29F3, 0x29A9, 0x29B2, 0xB1E5, 0xB1E9, 0xB1E4, 0x27F8, 0x29CC, 0x2A28, 0x29D0 },
};

// The firmware's timed wait (the motor's spin-up, 200 x 10.8 ms; the gaps
// before a file's first block and after its last, 300 x 10.8 ms) and the CPU
// loop in it, which has no I/O: PUSH BC, PUSH HL, CALL inner, LD A,&42 (ESC),
// CALL KM TEST KEY, POP HL, POP BC, JR NZ, DEC BC, LD A,B, OR C, JR NZ, SCF, RET
struct cpc_wait_t { uint16_t wait, inner; };
static const cpc_wait_t fwWait[2] = { { 0x2A72, 0x2A89 }, { 0x2BE2, 0x2BF9 } }; // 464; 664, 6128
static const uint8_t waitTail[] = { 0xE1, 0xC1, 0x20, 0x07, 0x0B, 0x78, 0xB1, 0x20, 0xED, 0x37, 0xC9 };
static const uint8_t innerBytes[] = { 0x01, 0x82, 0x06, 0x0B, 0x78, 0xB1, 0x20, 0xFB, 0xC9 };

// A CAS READ the fast load could not take when it started the motor, because
// PLAY was not down (or there was no tape): PLAY may come while the firmware
// waits for the record (lateTrap)
int8_t Tape::lateModel = -1;    // -1: none
static uint16_t lateSP;        // SP at the motor's OUT: the slot of the setup's BC
static uint16_t lateAddr;
static uint32_t lateLen;

// CAS START MOTOR, the same in every ROM up to the CALL of its spin-up wait:
// with the motor off it waits 200 x 10.8 ms (&2A72 on the 464) for it to
// get up to speed, a CPU loop with no I/O in it
static const uint8_t motorBytes[] = {
    0x3E, 0x10, 0x18, 0x02, 0x3E, 0xEF, 0xC5, 0x06, 0xF6, 0xED, 0x48, 0x04, 0xE6, 0x10, 0x3E, 0x08,
    0x28, 0x01, 0x3C, 0xED, 0x79, 0x37, 0x28, 0x0C, 0x79, 0xE6, 0x10, 0xC5, 0x01, 0xC8, 0x00, 0x37, 0xCC };

// RAM as the CPU writes it: ROMs never get in the way of a write, and the
// firmware reads what it saves with them off
static inline uint8_t ramRead(uint16_t a) { return MemESP::write_ram[a >> 14][a & 0x3fff]; }
static inline void ramWrite(uint16_t a, uint8_t v) { MemESP::write_ram[a >> 14][a & 0x3fff] = v; }
static inline uint16_t ramWord(uint16_t a) { return ramRead(a) | (ramRead(a + 1) << 8); }

// CRC-16 CCITT of a firmware segment: initial value &FFFF, most significant
// bit first. The tape keeps it complemented, high byte first.
static uint16_t crc16(const uint8_t* p, int n) {
    uint16_t crc = 0xffff;
    while (n--) {
        crc ^= *p++ << 8;
        for (int i = 0; i < 8; i++) crc = crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1;
    }
    return crc;
}

// One segment and its CRC: the traps and the renaming never run at once
static uint8_t segBuf[CPC_SEGMENT + 2];

static bool segmentOK(const uint8_t* seg) {
    const uint16_t crc = ~crc16(seg, CPC_SEGMENT);
    return seg[CPC_SEGMENT] == (crc >> 8) && seg[CPC_SEGMENT + 1] == (crc & 0xff);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// TAPE_REM hooks
////////////////////////////////////////////////////////////////////////////////////////////////////

TAPE_REM_HOT static uint64_t tapeClock() { return CPU::global_tstates + CPU::tstates; }

static string tapeTmpDir() { return OSD::createTmpDir(); }

// An inflate buffer: in internal RAM when there is room, PSRAM if not
static uint8_t* inflateBuf(size_t size) {
    uint8_t* p = (uint8_t*) heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p ? p : (uint8_t*) heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
}

// CSW Z-RLE: a zlib stream, through CPCESP's miniz, which checks the
// stream's Adler-32; TAPE_REM checks the copy written with it. Only when a
// tape opens. The 32K window is in PSRAM, the buffers in and out are not:
// with the output buffer in PSRAM too, miniz's copy from the window to it
// zeroed a few words on an ESP32 rev1 (the PSRAM cache errata; the
// workaround is off), always the same ones, and never on a rev3.
static bool tapeInflate(FILE* src, long len, FILE* dst, uint32_t* adler) {

    const size_t bufSize = 1024;
    uint8_t* dict = (uint8_t*) heap_caps_malloc(TINFL_LZ_DICT_SIZE, MALLOC_CAP_SPIRAM);
    uint8_t* inbuf = inflateBuf(bufSize);
    uint8_t* outbuf = inflateBuf(bufSize);

    bool ok = dict && inbuf && outbuf;

    z_stream stream;
    memset(&stream, 0, sizeof(stream));
    if (ok) ok = inflateInit(&stream, dict) == Z_OK;

    if (ok) {

        stream.avail_in = 0;
        stream.next_out = outbuf;
        stream.avail_out = bufSize;

        for (;;) {
            if (!stream.avail_in) {
                size_t n = len < (long) bufSize ? len : bufSize;
                if (n && fread(inbuf, 1, n, src) != n) { ok = false; break; }
                stream.next_in = inbuf;
                stream.avail_in = n;
                len -= n;
            }
            int status = inflate(&stream, Z_SYNC_FLUSH);
            if (status == Z_STREAM_END || !stream.avail_out) {
                size_t n = bufSize - stream.avail_out;
                if (fwrite(outbuf, 1, n, dst) != n) { ok = false; break; }
                stream.next_out = outbuf;
                stream.avail_out = bufSize;
            }
            if (status == Z_STREAM_END) { *adler = stream.adler; break; }
            if (status != Z_OK) { ok = false; break; }
        }

        inflateEnd(&stream);

    }

    free(dict);
    free(inbuf);
    free(outbuf);

    return ok;

}

static void tapeError(int err) {
    switch (err) {
        case TAPE_ERR_BLOCK: OSD::osdCenteredMsg(OSD_TAPE_BLOCK_ERR[LANG], LEVEL_ERROR); break;
        case TAPE_ERR_WRITE: OSD::osdCenteredMsg(OSD_TAPE_SAVE_ERR, LEVEL_ERROR); break;
        default:             OSD::osdCenteredMsg(OSD_TAPE_LOAD_ERR, LEVEL_ERROR);
    }
}

void Tape::Init() {

    tape_config_t cfg;
    cfg.clock = tapeClock;
    // 4 MHz against the 3.5 MHz of the TZX T-states. At exactly that speed:
    // CDTs whose timings leave a loader at its limits (Arkanoid: Revenge of
    // Doh's Speedlock, Dizzy II) load only from some start phases, and are
    // taken as badly built; a slower deck only moves the loss to other tapes
    cfg.clkNum = 8;
    cfg.clkDen = 7;
    cfg.tmpDir = tapeTmpDir;
    cfg.inflate = tapeInflate;
    cfg.onError = tapeError;
    cfg.leadInMs = 2000; // As CPCEC: opening, rewinding or moving through a tape
    cfg.skipLeadPauses = true; // The CDT's blank leader: the lead-in instead
    cfg.stopBlocks = false; // The CPC runs the motor: "stop the tape" blocks are passed by
    // Motor inertia: the tape runs on 100 ms after the motor stops. Opera
    // Soft's Goody and Livingstone Supongo need it in real time (Retro
    // Virtual Machine emulates it too): the firmware stops the motor in the
    // trailer of its last record, and on a real deck the tape slides past it
    // into silence; stopped dead, Opera's loader hears the rest of the trailer.
    // 50 ms is enough; 100 changes nothing else in the tests (149 CDTs both
    // ways). CPCEC's 3 frame "deaf" tape also fixes them, as a patch.
    cfg.motorStartMs = 0;
    cfg.motorStopMs = 100;
    cfg.motorDeafMs = 0;
    // Games that write port C with the motor bit set in their keyboard scan,
    // a mode write clearing it microseconds later (Nightbreed, Predator, Run
    // the Gauntlet, Kenny Dalglish): the relay does not move for that, and the
    // tape stays still, not in fast load with the game running
    cfg.motorGlitchMs = 2;
    // Every block's start kept (4 bytes a block; a Speedlock tape has some
    // 270 blocks): the F7 browser finds each row's block in one seek, instead
    // of reading up to 15 headers from the card for it
    cfg.listingEvery = 1;
    TAPE_REM::init(cfg);

    motorOn = false;

}

////////////////////////////////////////////////////////////////////////////////////////////////////
// The deck
////////////////////////////////////////////////////////////////////////////////////////////////////

// PLAY is pressed with the tape in: the motor decides when it runs
bool Tape::Insert(const string& name, const string& path) {

    if (!Open(name, path)) return false;

    tapePaused = !motorOn || recording;
    Play(true);

    OSD::quickSnapInserted(QSNAP_TAPE); // F7 names its snapshots after it, without a snapshot loaded

    return true;

}

void Tape::EjectTape() {
    Eject();
    sndFrame = -1;
}

void Tape::PlayStop() {

    if (tape == NULL) {
        OSD::osdCenteredMsg(OSD_TAPE_SELECT_ERR[LANG], LEVEL_WARN);
        return;
    }

    if (tapeStatus == TAPE_LOADING) {
        Stop();
    } else {
        tapePaused = !motorOn || recording;
        Play(true);
    }

}

// PLAY again where the head is, if it was pressed. leadIn: the head was
// moved (rewound, the tape edited), not just going on
void Tape::rearm(bool armed, bool leadIn, uint16_t leadMs) {
    if (armed && tape != NULL && tapeNumBlocks) {
        tapePaused = !motorOn || recording;
        Play(leadIn, leadMs);
    }
}

void Tape::Rewind(int block) {

    const bool armed = tapeStatus == TAPE_LOADING;

    Stop();
    tapeCurBlock = block >= 0 && block < tapeNumBlocks ? block : 0;
    rearm(armed);

}

void Tape::machineReset() {
    motorOn = false;
    recording = false;
    lateModel = -1;
    motorOff();
}

#define TP_MARK(f)

TAPE_REM_HOT uint8_t Tape::earBit() {
    // The clock at hand, and no call while no edge is due (most reads): in
    // the Z80 loop every call level here costs a register window spill
    const uint64_t t = CPU::global_tstates + CPU::tstates;   // tapeClock()
    if (!readIdle(t)) ReadAt(t);
    TP_MARK(read)
    if (__builtin_expect(deafUntil != 0, 0) && deaf()) return 0; // Just started (motorDeafMs)
    // (only when there is a sample to fill in or the level changed: most reads
    // fall within a sample, at the same level)
    if (Config::loadMonitor & 2) {
        const uint32_t pos = CPU::tstates >> 7;
        if (pos > sndPos || tapeEarBit != sndLevel) soundTo(pos, tapeEarBit);
    }
    TP_MARK(monitor)
    // A turbo loader built on LD-BYTES waiting for a block: the head is
    // between blocks then, which rules out every read in the middle of one
    // A loader that builds bytes bit by bit (Speedlock) starting one: the head
    // is at the start of a bit then
    if (Config::flashload) {
        edgeTiming(tapeEarBit ? 0x80 : 0, (uint32_t) t);
        TP_MARK(timing)
        if (headBlock() >= 0) ldBytesTrap();
        // (a byte's first bit by its loader's mark: L = 1, E = 1 or E = 8, or
        // L' = 1 (the loader's L, read in the other set), interrupts off;
        // looked at here, as most reads are no such thing)
        else if (dataBitStart() && (Z80::getRegL() == 1 || Z80::getRegE() == 1 || Z80::getRegE() == 8 ||
                 (Z80::getRegHLx() & 0xFF) == 1) && !Z80::isIFF1()) bitLoopTrap();
        TP_MARK(traps)
    }
    return tapeEarBit ? 0x80 : 0;
}

// Fast load, for a load the firmware trap does not take (a turbo loader, or
// the firmware reading in real time): while the tape plays, the frames go as
// fast as they can instead of at 50 Hz, and silent (CPCESP::loop). Only the
// pace changes: the loader hears the tape as it is, at the T-states it would.
// As CPCEC's tape_skipload, which is on by default there.
bool Tape::turbo() {
    return Config::flashload && tape != NULL && tapeStatus == TAPE_LOADING && !tapePaused && !programRuns;
}

// Load monitor: the level heard last holds up to this sample, and changes here
TAPE_REM_HOT void Tape::soundTo(uint32_t pos, uint8_t level) {
    if (pos > TAPE_SND_SAMPLES) pos = TAPE_SND_SAMPLES;
    uint8_t* b = sndBuf[sndIdx];
    for (; sndPos < pos; sndPos++) {
        if (sndLevel) b[sndPos >> 3] |= 1 << (sndPos & 7);
        else b[sndPos >> 3] &= ~(1 << (sndPos & 7));
    }
    sndLevel = level;
}

// End of a frame with a tape in: what was heard goes to the audio task, if
// the tape ran; the other buffer takes the next frame
void Tape::soundFrameEnd() {
    // The recording ends when the motor stays off: 20 ms
    if (recording && !motorOn && tapeClock() - motorOffAt > 80000) recording = false;

    // A motor stop that came due with no read since: the tape stops now
    motorPoll();

    // Saving: no waiting for the firmware's waits
    if (recording && motorOn) saveWaitSkip();

    // The program's at work with the tape still playing: no fast load (turbo())
    programRuns = songFrames && tapeReads < TAPE_SONG_READS;
    if (songFrames) songFrames--;
    tapeReads = 0;

    // A SAVE out (the motor running, no tape to take it), or the load monitor
    const bool saveOut = motorOn && saveOutOK && !saveTarget();
    if (saveOut || ((Config::loadMonitor & 2) && tapeStatus == TAPE_LOADING && !tapePaused)) {
        soundTo(TAPE_SND_SAMPLES, sndLevel);
        sndOut = saveOut;
        sndFrame = sndIdx;
        sndIdx ^= 1;
    } else
        sndFrame = -1;
    sndPos = 0;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Motor and firmware traps
////////////////////////////////////////////////////////////////////////////////////////////////////

// Every PPI port C write that turns the motor on, keeps it on, or turns it off.
// CAS READ and CAS WRITE start the motor through CAS START MOTOR, which always
// writes the "set bit 4" control word: that write is where they are caught,
// on the I/O path, so the opcode dispatch does not change at all.
uint8_t Tape::motorWrite(uint8_t v) {

    const bool on = v & 0x10;

    if (on) {
        const uint16_t pc = Z80::getRegPC();
        if (pc == fw[0].outPC || pc == fw[1].outPC) {
            const uint8_t model = pc == fw[0].outPC ? 0 : 1;
            lateModel = -1;
            if (trap(model)) {   // With no tape too: a SAVE says so
                // The routine is over: the motor stays as it was before it
                return (v & ~0x10) | (motorOn ? 0x10 : 0);
            }
            if (tape == NULL || tapeStatus != TAPE_LOADING) noteLateRead(model);
            if (!motorOn && recordStart(model)) {
                // "Press REC and PLAY": with no tape to take it, said now, not
                // after the firmware's waits, at the file's header (trapWrite)
                recWarned = !saveTarget();
                if (recWarned && saveWarn() && ramRead(recFirstFlag[model])) OSD::osdCenteredMsg(OSD_TAPE_SAVE_NOTAPE[LANG], LEVEL_WARN);
                if (tape != NULL) recording = true; // REC: the silence before the leader is recorded too
            } else if (tape != NULL && !motorOn)
                skipSpinUp(model);                  // The motor starts, without the wait
        }
    }

    // The cassette output while the motor runs, with no tape to take it: to the
    // audio out, in the load monitor's buffer (soundFrameEnd)
    if ((on || motorOn) && saveOutOK && !saveTarget())
        soundTo(CPU::tstates >> 7, on ? v & 0x20 : 0);

    if (on != motorOn) {
        motorOn = on;
        if (on) {
            motorOnAt = tapeClock();
            wroteSinceMotor = false;
            if (!recording) Motor(true);
        } else {
            // Not the end of a recording yet: the firmware's keyboard scan sets
            // the PPI mode every frame, which drops port C, the motor too, for
            // some microseconds. A relay does not move for that (soundFrameEnd).
            motorOffAt = tapeClock();
            Motor(false);
        }
    }

    return v;

}

// Is this the firmware's record setup, called from CAS READ or CAS WRITE?
bool Tape::trap(uint8_t model) {

    const cpc_fw_t& f = fw[model];

    if (MemESP::read_ram[0] != MemESP::lorom) return false; // Lower ROM paged in
    if (memcmp(MemESP::lorom + f.setup, f.setupBytes, sizeof(f.setupBytes)) != 0) return false; // That ROM

    const uint16_t sp = Z80::getRegSP();
    if (ramWord(sp + 2) != f.retMotor) return false; // Called from the setup...
    const uint16_t ret = ramWord(sp + 4);
    if (ret == f.retRead) return tape != NULL && Config::flashload && trapRead(model); // ...from CAS READ
    if (ret == f.retWrite) return trapWrite(model);                    // ...from CAS WRITE

    return false;

}

// Where the head is, if it is between blocks or at the start of one: the block
// it is at. -1 in the middle of one.
TAPE_REM_HOT int Tape::headBlock() {
    switch (tapePhase) {
        case TAPE_PHASE_LEADIN:
        case TAPE_PHASE_SYNC:
        case TAPE_PHASE_PURETONE:
        case TAPE_PHASE_PULSESEQ:
            return tapeCurBlock;
        case TAPE_PHASE_TAIL:
        case TAPE_PHASE_PAUSE:
            return tapeCurBlock + 1;
    }
    return -1;
}

// Blocks that only carry information, or silence, which the firmware passes by.
// "Stop the tape" (0x20 with no length) too: on the CPC the motor stops it.
static bool passedBy(const tape_block_info_t& info) {
    if (info.id == 0x20) return true;
    return info.id == 0x21 || info.id == 0x22 || (info.id >= 0x30 && info.id <= 0x35) || info.id == 0x5a;
}

// The motor starting for a save: from the firmware's "Press REC and PLAY"
// routine, which has just set the deck's way to write
bool Tape::recordStart(uint8_t model) {

    const cpc_fw_t& f = fw[model];
    if (MemESP::read_ram[0] != MemESP::lorom) return false;
    if (memcmp(MemESP::lorom + f.motor, motorBytes, sizeof(motorBytes)) != 0) return false;

    return ramWord(Z80::getRegSP() + 2) == f.retRecord && ramRead(f.dirVar) == 2;

}

// CAS START MOTOR with the motor off, about to wait for it to get up to speed.
// With fast load on and a firmware record coming, the wait is skipped: what
// the routine leaves behind is put in place and it returns to its caller.
// The motor does start. Not when saving: the silence it leaves on the tape is
// what lets the tape load again in real time.
bool Tape::skipSpinUp(uint8_t model) {

    if (!Config::flashload || tapeStatus != TAPE_LOADING || tapeFileType != TAPE_FTYPE_TZX) return false;

    const cpc_fw_t& f = fw[model];
    if (MemESP::read_ram[0] != MemESP::lorom) return false;
    if (memcmp(MemESP::lorom + f.motor, motorBytes, sizeof(motorBytes)) != 0) return false;

    const uint16_t sp = Z80::getRegSP();
    if (ramWord(sp + 2) == f.retMotor && ramWord(sp + 4) == f.retWrite) return false; // CAS WRITE

    int block = headBlock();
    if (block < 0) return false;
    for (; block < tapeNumBlocks; block++) {
        tape_block_info_t info;
        if (!blockInfo(block, info)) return false;
        if (!passedBy(info)) break;
    }
    uint8_t sync;
    if (block >= tapeNumBlocks || !recordInfo(block, sync, NULL)) return false;

    // The end of the routine: A = port C as it was, carry and Z set (the wait
    // ran out with no ESC), BC back from the stack, return
    const uint8_t oldC = Z80::getRegC();
    Z80::setRegBC(ramWord(sp));
    Z80::setRegPC(ramWord(sp + 2));
    Z80::setRegSP(sp + 4);
    Z80::setRegA(oldC);
    Z80::setFlags(0x41);

    return true;

}

// What a successful CAS READ / CAS WRITE leaves behind (the end of the routine,
// &285E on the 464): back to its caller with carry set, interrupts enabled
static void returnFromRoutine(uint16_t addr, uint32_t len) {

    const uint16_t sp = Z80::getRegSP();

    Z80::setRegPC(ramWord(sp + 6));
    Z80::setRegSP(sp + 8);          // BC of CAS START MOTOR, and the two returns
    Z80::setRegA(0);
    Z80::setFlags(0x41);            // Z and C: done, no error
    Z80::setRegIX(addr + len);
    Z80::setIFF1(true);
    Z80::setIFF2(true);

}

// The tape still to come, in ms, once a routine has read the first `used`
// bytes of a block: the rest of its data (the firmware's trailer of ones),
// then its pause. A trap leaves the head there, as the tape is when the real
// routine is done with it: the motor's inertia runs on from there, not into
// the next block (Victory Road's loader then hears too little of its leader)
static uint16_t tailMs(const tape_block_info_t& info, uint32_t used) {
    const uint32_t ms = info.pause + (Tape::dataTime(info, used) + 3499) / 3500;
    return ms < 0xffff ? ms : 0xffff;
}

// A firmware record in a data block: true when it is the record asked for,
// now in memory. isRecord tells a good record with another sync byte, which
// the firmware passes by, from anything else.

bool Tape::readRecord(int block, uint8_t sync, uint16_t addr, uint32_t len, bool& isRecord) {

    isRecord = false;

    tape_block_info_t info;
    if (!blockInfo(block, info)) return false;
    if (info.id != 0x10 && info.id != 0x11 && info.id != 0x14) return false;
    if (info.dataLen < 1 + CPC_SEGMENT + 2) return false;

    const uint32_t nseg = (info.dataLen - 1) / (CPC_SEGMENT + 2);
    if ((info.dataLen - 1) % (CPC_SEGMENT + 2) > 8) return false; // Only the trailer may follow

    uint8_t s;
    if (!readBlockData(info, 0, &s, 1)) return false;
    if (s != CPC_SYNC_HEADER && s != CPC_SYNC_DATA) return false;

    uint8_t* seg = segBuf;

    if (s != sync) {
        // The firmware does not read past the sync byte of another record,
        // but this has to be one before it is passed by. A header is one
        // segment: more in the block is another record after it, which the
        // firmware hears (Exolon has its header and BASIC in one block).
        if (s == CPC_SYNC_HEADER && nseg != 1) return false;
        if (!readBlockData(info, 1, seg, sizeof(segBuf)) || !segmentOK(seg)) return false;
        isRecord = true;
        return false;
    }

    // The firmware reads the segments it needs, each checked before the next.
    // The record has to be all of the block, or the rest (another record in
    // the same stream of bits) would be skipped with it: real time then.
    const uint32_t need = (len + CPC_SEGMENT - 1) / CPC_SEGMENT;
    if (nseg != need) return false;

    for (uint32_t i = 0; i < need; i++) {
        if (!readBlockData(info, 1 + i * (CPC_SEGMENT + 2), seg, sizeof(segBuf)) || !segmentOK(seg)) return false;
        uint32_t n = len - i * CPC_SEGMENT;
        if (n > CPC_SEGMENT) n = CPC_SEGMENT;
        const uint16_t a = addr + i * CPC_SEGMENT;
        for (uint32_t j = 0; j < n; j++) ramWrite(a + j, seg[j]);
    }

    return true;

}

// CAS READ: A = sync byte, HL = address, DE = length, already turned by the
// setup into D = full segments, E = bytes of the last one (0 = 256)
bool Tape::trapRead(uint8_t model) {

    const uint8_t e = Z80::getRegE();
    const uint16_t addr = Z80::getRegIX();
    const uint32_t len = (Z80::getRegD() << 8) + (e ? e : 256);

    if (!loadRecord(model, addr, len)) return false;

    returnFromRoutine(addr, len);

    return true;

}

// A CAS READ with no PLAY down when it started the motor: what it asked for,
// to be taken when PLAY comes
void Tape::noteLateRead(uint8_t model) {

    if (!Config::flashload) return;

    const cpc_fw_t& f = fw[model];
    if (MemESP::read_ram[0] != MemESP::lorom) return;
    if (memcmp(MemESP::lorom + f.setup, f.setupBytes, sizeof(f.setupBytes)) != 0) return;

    const uint16_t sp = Z80::getRegSP();
    if (ramWord(sp + 2) != f.retMotor || ramWord(sp + 4) != f.retRead) return;

    const uint8_t e = Z80::getRegE();
    lateModel = model;
    lateSP = sp;
    lateAddr = Z80::getRegIX();
    lateLen = (Z80::getRegD() << 8) + (e ? e : 256);

}

// Once a frame while a CAS READ waits (lateModel): with PLAY down, the motor
// on and the firmware in its record search, the record is loaded and the
// firmware goes to the end of CAS READ, which puts the motor and the PPI back.
// The search keeps IX and pushes DE, so the address and the length are still
// the ones it was called with. In the spin-up wait, or once the firmware is
// reading the record itself, it is left to go on.
void Tape::lateTrap() {

    if (!motorOn) { // Stopped for good: the CAS READ is over
        lateModel = -1;
        return;
    }

    if (tape == NULL || tapeStatus != TAPE_LOADING || !Config::flashload) return;

    const cpc_fw_t& f = fw[lateModel];
    if (MemESP::read_ram[0] != MemESP::lorom) return;

    // In the search: its return and CAS READ's HL right above where the
    // setup's stack was, and the CPU in the cassette code below it
    const uint16_t pc = Z80::getRegPC(), sp = Z80::getRegSP();
    if (ramWord(lateSP) != f.retSearch || ramWord(lateSP + 2) != f.readSeg) return;
    if (sp > lateSP || sp < lateSP - 32) return;
    if (pc < f.retRead - 3 || pc >= f.motor) return;

    if (!loadRecord(lateModel, lateAddr, lateLen)) return;

    // The end of CAS READ, as after the last segment: A = 0, Z and C set,
    // IX past the data, the motor's old state at the top of the stack
    Z80::setRegSP(lateSP + 4);
    Z80::setRegPC(f.tail);
    Z80::setRegA(0);
    Z80::setFlags(0x41);
    Z80::setRegIX(lateAddr + lateLen);

    lateModel = -1;

}

// The record asked for, from the head on, into memory; the head goes past it
bool Tape::loadRecord(uint8_t model, uint16_t addr, uint32_t len) {

    if (tapeStatus != TAPE_LOADING || tapeFileType != TAPE_FTYPE_TZX) return false; // PLAY not pressed

    // The head must be between records, or at the start of one
    int block = headBlock();
    if (block < 0) return false;

    const cpc_fw_t& f = fw[model];
    const uint8_t sync = ramRead(f.syncVar);

    uint16_t gap = 0; // Tape after the record loaded, in ms

    // Down the tape as the firmware would go: records with another sync byte
    // and blocks that only carry information are passed by. Anything else
    // (a turbo loader's block, a pulse sequence, a stop) goes in real time.
    for (; block < tapeNumBlocks; block++) {

        tape_block_info_t info;
        if (!blockInfo(block, info)) return false;

        if (info.id == 0x10 || info.id == 0x11 || info.id == 0x14) {
            bool isRecord;
            if (readRecord(block, sync, addr, len, isRecord)) {
                // The firmware stops after the CRC of the last segment it needs
                gap = tailMs(info, 1 + (len + CPC_SEGMENT - 1) / CPC_SEGMENT * (CPC_SEGMENT + 2));
                break;
            }
            if (isRecord) continue;
            return false;
        }

        if (passedBy(info)) continue;

        return false;

    }

    if (block >= tapeNumBlocks) return false;

    // The head, past the record
    Stop();
    if (block + 1 < tapeNumBlocks) {
        tapeCurBlock = block + 1;
        // The head goes on from where the real tape would be: right after the
        // record, in its trailer. Straight into the next block's leader instead,
        // the motor's inertia would eat that leader (Spaceman Kerl)
        rearm(true, gap != 0, gap);
    } else
        tapeCurBlock = 0; // The end of the tape: PLAY pops up, and it is rewound

    return true;

}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Turbo loaders built on the ZX Spectrum ROM's LD-BYTES
////////////////////////////////////////////////////////////////////////////////////////////////////

// 500 of the 1617 turbo tapes in MAME's cpc_cass set (Dinamic, Topo, Erbe,
// Elite, Mastertronic...) load with a port of the Spectrum ROM's LD-BYTES:
// IX = where, DE = how many, A' = the flag byte and F' carry = load (not
// verify), as the routine leaves them after INC D / EX AF,AF' / DEC D. A
// block on tape is the flag byte, the data and an XOR checksum. The ports
// differ in timing, border colours, the edge routine, the way they exit, and
// whether they load upwards or downwards (the tests list their
// shapes); what they do with the bytes is the same.
//
// Caught at a read of the tape while the routine looks for the leader (its
// first call to the edge routine, with nothing stored yet) and the head is
// between blocks: the block comes from the CDT at once, checked as the
// routine would check it, and the CPU goes on right after the routine's block
// loop with what that loop leaves (IX moved on, DE = 0, H = 0, L = the
// checksum byte, carry clear): what the routine does from there (border,
// return) it does itself. Anything that does not fit loads in real time.

static inline uint8_t cpuByte(uint16_t a) { return MemESP::read_ram[a >> 14][a & 0x3fff]; }

// Where a sequence of bytes is, as the CPU sees memory, in [from, from + len); -1 if not there
static int cpuFind(uint16_t from, int len, const uint8_t* pat, int n) {
    for (int i = 0; i + n <= len; i++) {
        int k = 0;
        while (k < n && cpuByte(from + i + k) == pat[k]) k++;
        if (k == n) return (uint16_t) (from + i);
    }
    return -1;
}

struct ld_bytes_t {
    uint16_t start;  // INC D / EX AF,AF' / DEC D (or EXX)
    uint16_t store;  // LD (IX+0),L: the first byte stored is past it
    uint16_t exit;   // Past the block loop's JR NZ / JP NZ
    bool down;       // DEC IX instead of INC IX
    bool verify;     // It can verify (JR NC before the store): F' carry says load; without, it always loads
};

// The LD-BYTES port a return address at the top of the stack is in, if the
// return is into its leader search (before it stores anything), from a CALL
// to the edge routine the CPU is reading the tape in (pc), out of the body
static bool ldBytesAt(uint16_t ret, uint16_t pc, ld_bytes_t& r) {

    if (cpuByte(ret - 3) != 0xCD) return false; // A return from a CALL

    static const uint8_t pStore[] = { 0xDD, 0x75, 0x00 };       // LD (IX+0),L
    static const uint8_t pCheck[] = { 0x7C, 0xAD, 0x67 };       // LD A,H / XOR L / LD H,A
    static const uint8_t pBits[] = { 0xCB, 0x15 };              // RL L
    static const uint8_t pCount[] = { 0x7A, 0xB3 };             // LD A,D / OR E
    static const uint8_t pUp[] = { 0xDD, 0x23 }, pDown[] = { 0xDD, 0x2B };

    // INC D / EX AF,AF' / DEC D, or EXX for DEC D: the port in the other set
    // and D left one up, so DE counts from the length + 256 (Agent Orange,
    // Count Duckula, Kick Off 2: 50 tapes)
    int start = -1;
    for (int back = 3; back < 0x48 && start < 0; back++)
        if (cpuByte(ret - back) == 0x14 && cpuByte(ret - back + 1) == 0x08 &&
            (cpuByte(ret - back + 2) == 0x15 || cpuByte(ret - back + 2) == 0xD9))
            start = (uint16_t) (ret - back);
    if (start < 0) return false;

    const int store = cpuFind(start, 0x100, pStore, sizeof(pStore));
    if (store < 0 || (uint16_t) (ret - start) >= (uint16_t) (store - start)) return false; // Not before the store
    // The byte read is stored as it is: right after the JR NZ (flag) or JR NC
    // (verify) of the original, with nothing in between (Fly Spy XORs it)
    const uint8_t before = cpuByte(store - 2);
    if (before != 0x20 && before != 0x30) return false;
    // Nothing between the leader search and the store loads IX or DE again
    static const uint8_t pLdIX[] = { 0xDD, 0x21 }, pLdIXm[] = { 0xDD, 0x2A }, pPopIX[] = { 0xDD, 0xE1 }, pLdDEm[] = { 0xED, 0x5B };
    const int span = (uint16_t) (store - ret);
    if (cpuFind(ret, span, pLdIX, 2) >= 0 || cpuFind(ret, span, pLdIXm, 2) >= 0 ||
        cpuFind(ret, span, pPopIX, 2) >= 0 || cpuFind(ret, span, pLdDEm, 2) >= 0) return false;
    const int count = cpuFind(store, 0x60, pCount, sizeof(pCount));
    if (count < 0) return false;
    const uint8_t jump = cpuByte(count + 2);
    if (jump != 0x20 && jump != 0xC2) return false;
    if (cpuFind(store, count - store, pCheck, sizeof(pCheck)) < 0) return false;
    if (cpuFind(store, count - store, pBits, sizeof(pBits)) < 0) return false;
    const bool up = cpuFind(store, count - store, pUp, sizeof(pUp)) >= 0;
    const bool down = cpuFind(store, count - store, pDown, sizeof(pDown)) >= 0;
    if (up == down) return false;

    r.start = start;
    r.store = store;
    r.exit = count + 2 + (jump == 0x20 ? 2 : 3);
    r.down = down;
    r.verify = before == 0x30;

    // The tape is read in the edge routine called, not in the routine itself
    // (Tour 91 reads it in LD-BYTES first: the stack is then one call up)
    if ((uint16_t) (pc - r.start) < (uint16_t) (r.exit - r.start)) return false;

    return true;

}

bool Tape::ldTrapOn = true;
void (*Tape::ldReject)(const char* why, uint16_t dest, uint16_t len) = nullptr;
void (*Tape::ldObserve)(uint16_t exit, uint16_t dest, uint16_t len, bool down) = nullptr;

void Tape::ldBytesTrap() {

    if (tapeStatus != TAPE_LOADING || tapeFileType != TAPE_FTYPE_TZX) return;

    // Every read in a pause comes here, and while a loader waits for a leader
    // that is every read for seconds: what was looked at is not looked at
    // again. Return addresses that are no LD-BYTES (a few: the leader search
    // calls the edge routine both directly and through another), while their
    // code is the same; and the call last looked at, by its stack, its return
    // and where the head is.
    static uint16_t noRet[4] = { 0xffff, 0xffff, 0xffff, 0xffff };
    static uint8_t noCode[4], noNext = 0;
    static uint16_t seenSP = 0xffff, seenRet = 0xffff;
    static int seenBlock = -1;
    const uint16_t sp = Z80::getRegSP();
    const uint16_t ret = ramWord(sp);
    for (int i = 0; i < 4; i++)
        if (ret == noRet[i] && cpuByte(ret) == noCode[i]) return;
    const int head = headBlock();
    if (sp == seenSP && ret == seenRet && head == seenBlock) return;

    ld_bytes_t r;
    if (!ldBytesAt(ret, Z80::getRegPC(), r)) {
        noRet[noNext] = ret;
        noCode[noNext] = cpuByte(ret);
        noNext = (noNext + 1) & 3;
        return;
    }
    seenSP = sp;
    seenRet = ret;
    seenBlock = head;

    // The routine's registers. At the IN of an edge routine that reads the
    // port with the other set (EXX / IN A,(C) / EXX), DE is in the other set.
    const bool swapped = cpuByte(Z80::getRegPC()) == 0xD9;
    const uint16_t dest = Z80::getRegIX();
    const uint16_t len = swapped ? Z80::getRegDEx() : Z80::getRegDE();
    const uint16_t afx = Z80::getRegAFx();
    if ((r.verify && !(afx & 1)) || len == 0) { // Verify, or nothing to load
        if (ldReject) ldReject("verify or no bytes", dest, len);
        return;
    }

    if (ldObserve) ldObserve(r.exit, dest, len, r.down);
    if (!ldTrapOn) return;

    // The block: past what the tape passes by, and a leader (0x12) or pulses
    // (0x13) given apart, a data block with the flag, the bytes and their checksum
    int block = headBlock();
    tape_block_info_t info;
    for (; block < tapeNumBlocks; block++) {
        if (!blockInfo(block, info)) return;
        if (passedBy(info) || info.id == 0x12 || info.id == 0x13) continue;
        break;
    }
    if (block >= tapeNumBlocks || (info.id != 0x10 && info.id != 0x11 && info.id != 0x14)) {
        if (ldReject) ldReject("no data block next", dest, len);
        return;
    }
    // The routine reads the flag, the bytes and the checksum; a block may
    // carry a few more (the tail, some bits of it as data), never read
    const uint32_t total = (uint32_t) len + 2;
    if (info.dataLen < total) {
        if (ldReject) ldReject("block too short", dest, len);
        return;
    }

    // The routine's calls push return addresses just below SP as it loads:
    // where they land in the bytes loaded (Razas de Noche, with SP at &0003,
    // loads up to &FFFF), what is left there is theirs, not the tape's
    const uint16_t lo = r.down ? dest - (len - 1) : dest;
    for (int k = -8; k < 2; k++)
        if ((uint16_t) (sp + k - lo) < len) {
            if (ldReject) ldReject("stack in the bytes", dest, len);
            return;
        }

    // Checked first, as the routine checks it: the flag, then the XOR of all
    uint8_t x = 0, flag = 0, last = 0;
    for (uint32_t off = 0; off < total; off += sizeof(segBuf)) {
        const uint32_t n = total - off < sizeof(segBuf) ? total - off : sizeof(segBuf);
        if (!readBlockData(info, off, segBuf, n)) return;
        if (off == 0) flag = segBuf[0];
        for (uint32_t i = 0; i < n; i++) x ^= segBuf[i];
        last = segBuf[n - 1];
    }
    if (flag != (afx >> 8) || x != 0) {
        if (ldReject) ldReject(flag != (afx >> 8) ? "flag" : "checksum", dest, len);
        return;
    }

    // The bytes, past the flag
    uint16_t a = dest;
    for (uint32_t off = 1; off <= len; off += sizeof(segBuf)) {
        const uint32_t n = len + 1 - off < sizeof(segBuf) ? len + 1 - off : sizeof(segBuf);
        if (!readBlockData(info, off, segBuf, n)) return;
        for (uint32_t i = 0; i < n; i++) {
            ramWrite(a, segBuf[i]);
            a = r.down ? a - 1 : a + 1;
        }
    }

    // The CPU, as the block loop leaves it: the other set back where the
    // routine has it, IX past the bytes, DE = 0, H = the XOR (0), L = the
    // checksum byte, A = D | E with its flags (Z, P, no carry)
    if (swapped) {
        const uint16_t bc = Z80::getRegBC(), de = Z80::getRegDE(), hl = Z80::getRegHL();
        Z80::setRegBC(Z80::getRegBCx()); Z80::setRegBCx(bc);
        Z80::setRegDE(Z80::getRegDEx()); Z80::setRegDEx(de);
        Z80::setRegHL(Z80::getRegHLx()); Z80::setRegHLx(hl);
    }
    Z80::setRegIX(a);
    Z80::setRegDE(0);
    Z80::setRegHL(last);
    Z80::setRegA(0);
    Z80::setFlags(0x44);
    Z80::setRegSP(sp + 2);
    Z80::setRegPC(r.exit);

    // The head, past the bytes the routine reads (what follows them plays on)
    Stop();
    if (block + 1 < tapeNumBlocks) {
        tapeCurBlock = block + 1;
        const uint16_t gap = tailMs(info, total);
        rearm(true, gap != 0, gap);
    } else
        tapeCurBlock = 0;

}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Turbo loaders that build each byte bit by bit (Speedlock)
////////////////////////////////////////////////////////////////////////////////////////////////////

// Speedlock (393 of the 1617 turbo tapes in MAME's cpc_cass set, Ricochet
// among them) times each bit in H with an edge routine called once or twice
// a bit, and shifts it into L, where a 1 put there at the byte's start ends
// the byte when it comes out:
//
//     LD H,n / LD L,1 / ...                          a byte
//     CALL edge / (LD A,n / CALL edge) / (POP HL) / RET NC
//     LD A,t / CP H / RL L / LD H,n / JP NC,bit      (JR NC)
//
// With fast load and interrupts off, caught at a read of the tape in the
// edge routine, at the bit's first CALL, with L = 1 (a byte's first bit) and
// the head at the start of a bit, past the block's first byte: the bits come
// from the CDT, the loader's bytes from wherever its first bit is (in many
// CDTs not where the CDT's bytes start: Donkey Kong, Dizzy, Ace of Aces).
// Where the loop that stores the bytes has the known shape,
//
//     (EX AF,AF' / XOR L / EX AF,AF' or NOPs) / LD A,D / OR E / JR NZ,store
//     store: LD (IX+0),L (or LD A,n / XOR L / ADD A,m / LD (IX+0),A)
//            INC IX (DEC IX) / DEC DE / ... LD L,1 ... the CALL
//
// the bytes up to the last the routine reads go to memory as that loop
// stores them (IX, DE, the XOR in A'), and the head to the start of the
// last. Then L takes the first 7 bits of the byte the head is at, and the
// head goes to its 8th.
//
// Ocean's level loader (Untouchables, Operation Thunderbolt, Dragon Ninja,
// Adidas Tie Break, Lemmings, Captain Planet) is the same with D and E for
// H and L, its edge routine called once a bit (it waits for both edges),
// and no checksum: each byte stored as it is complete, the count in DE',
//
//     LD A,n / CALL edge / JR NC (RET NC)
//     LD A,t / CP D / RL E / LD D,n / JR NC,bit
//     LD (HL),E / INC HL (DEC HL) / LD E,1 / EXX / DEC DE / LD A,D / OR E /
//     EXX / (LD A,n) / JR NZ,the CALL
//
// so the bytes it still reads but the last go to (HL) at once.
//
// And the firmware's byte reader, its edge routine copied to RAM (C counts
// the wait, R times the code between edges, L keeps the level), the byte
// built in D, E the bits left (8 at a byte's start): E = 1, D the first 7
// bits, C and R as the 8th bit's wait would have them (learnt as they are,
// the loader setting them at every edge). Each byte goes back to its caller,
// a loop of its own: only the bits are given. So too Alkatraz's (the byte in
// L, the count in B set before the CALL, each byte deciphered with a key of
// its own as it is stored).
//
// And the Spectrum's LD-BYTES itself, bit by bit, where the trap of whole
// blocks (ldBytesTrap) does not take it: Agent Orange, Count Duckula, Kick
// Off 2 (50 tapes) leave D one up (EXX for its DEC D), so they ask for 256
// bytes more than the block has, store what it has and give up in the
// silence after it. The count in B, set after RL L (LD B,n / JP NC,the
// CALL) and for a byte's first bit by the byte loop, the XOR in H, and an
// edge routine that reads the port in the other set (EXX / LD B,D /
// IN A,(C) / EXX): the trap takes the loader's registers there.
//
// The routine goes on in the same wait, for the edge that ends that bit's
// first pulse: the 8th bit, the end of the block, are its own. And it goes
// on as in real time, to the cycle: on the block's first byte, which it
// reads itself, the trap learns its timing (edgeTiming: the code between
// one read that sees an edge and the next read, by the edge's place in its
// byte, and a turn of each wait, in T-states and in R), and works out read
// by read where it would see each edge skipped. The head goes so far into
// its pulse, the count (H, D) as the 8th bit's wait starts it, and R on as
// those reads would have taken it. Only machine time is saved: a loader
// that times the tape with interrupts on afterwards may see them elsewhere.

struct bit_loop_t {
    uint16_t call;    // The CALL the edge routine returns from
    uint16_t exit;    // Past the bit loop's JP NC / JR NC
    uint16_t store;   // Where the byte loop stores; 0 if it is not known
    bool down;        // DEC IX (DEC HL)
    bool xorA;        // XOR L into A'
    uint8_t xorK;     // What it stores: (byte ^ xorK) + addK
    uint8_t addK;
    bool byteE;       // The byte built in E, timed in D (Ocean's levels); else in L, timed in H
    bool hlStore;     // LD (HL),E right after the byte, the count in DE'
    uint8_t reload;   // The count (H, D) the bit loop starts a bit with
    uint8_t storeReload; // And the byte loop a byte
    bool fwByte;      // The firmware's way: the byte in D, its bits left in E, timed in C
    bool countB;      // Alkatraz: the byte in L, timed in B, B set before the CALL (LD-BYTES: after RL L)
    bool xorH;        // LD-BYTES: the XOR of the bytes in H
    uint16_t crc;     // The firmware's way with a CRC a bit: the CRC's variable; 0 none
    bool alt;         // The edge routine reads the tape in the other set (EXX / IN A,(C) / EXX)
};

// The byte loop of the Spectrum's LD-BYTES, after its bit loop (Agent Orange,
// Count Duckula, Kick Off 2: the edge routine reading in the other set):
//
//     LD A,H / XOR L / LD H,A / LD A,D / OR E / JR NZ,byte
//     byte: EX AF,AF' / JR NZ,flag / LD (IX+0),L / JR next
//     ... next: INC IX (DEC IX) / DEC DE / EX AF,AF' / LD B,n / LD L,1 / the CALL
//
// No verify (JR NC before the store): in the original it compares instead
static void ldBytesLoop(bit_loop_t& b) {

    const uint16_t q = b.exit;
    if (cpuByte(q) != 0x7C || cpuByte(q + 1) != 0xAD || cpuByte(q + 2) != 0x67 ||
        cpuByte(q + 3) != 0x7A || cpuByte(q + 4) != 0xB3) return;
    uint16_t loop;
    if (cpuByte(q + 5) == 0x20) loop = q + 7 + (int8_t) cpuByte(q + 6);
    else if (cpuByte(q + 5) == 0xC2) loop = cpuByte(q + 6) | (cpuByte(q + 7) << 8);
    else return;
    if (cpuByte(loop) != 0x08 || cpuByte(loop + 1) != 0x20) return;
    const uint16_t s = loop + 3;
    if (cpuByte(s) != 0xDD || cpuByte(s + 1) != 0x75 || cpuByte(s + 2) != 0x00 || cpuByte(s + 3) != 0x18) return;
    const uint16_t t = s + 5 + (int8_t) cpuByte(s + 4);
    if (cpuByte(t) != 0xDD || (cpuByte(t + 1) != 0x23 && cpuByte(t + 1) != 0x2B) || cpuByte(t + 2) != 0x1B ||
        cpuByte(t + 3) != 0x08 || cpuByte(t + 4) != 0x06 || cpuByte(t + 6) != 0x2E || cpuByte(t + 7) != 0x01 ||
        (uint16_t) (t + 8) != b.call) return;
    b.store = s;
    b.down = cpuByte(t + 1) == 0x2B;
    b.storeReload = cpuByte(t + 5);
    b.xorH = true;
    b.xorA = false;
    b.xorK = b.addK = 0;

}

// The byte loop after a bit loop, if it has the known shape
static void storeLoop(bit_loop_t& b) {

    b.store = 0;
    b.hlStore = false;
    uint16_t q = b.exit;
    if (b.byteE) {
        // LD (HL),E / INC HL (DEC HL) / LD E,1 / EXX / DEC DE / LD A,D / OR E / EXX / (LD A,n) / JR NZ,the CALL
        if (cpuByte(q) != 0x73 || (cpuByte(q + 1) != 0x23 && cpuByte(q + 1) != 0x2B) || cpuByte(q + 2) != 0x1E ||
            cpuByte(q + 3) != 0x01 || cpuByte(q + 4) != 0xD9 || cpuByte(q + 5) != 0x1B || cpuByte(q + 6) != 0x7A ||
            cpuByte(q + 7) != 0xB3 || cpuByte(q + 8) != 0xD9) return;
        uint16_t j = q + 9;
        if (cpuByte(j) == 0x3E) j += 2;
        if (cpuByte(j) != 0x20 || (uint16_t) (j + 2 + (int8_t) cpuByte(j + 1)) != b.call) return;
        b.store = q;
        b.down = cpuByte(q + 1) == 0x2B;
        b.hlStore = true;
        b.xorA = false;
        b.xorK = b.addK = 0;
        return;
    }
    b.xorA = cpuByte(q) == 0x08 && cpuByte(q + 1) == 0xAD && cpuByte(q + 2) == 0x08;
    if (b.xorA) q += 3;
    for (int i = 0; i < 4 && cpuByte(q) == 0x00; i++) q++;
    if (cpuByte(q) != 0x7A || cpuByte(q + 1) != 0xB3) return; // LD A,D / OR E
    uint16_t s;
    if (cpuByte(q + 2) == 0x20) s = q + 4 + (int8_t) cpuByte(q + 3);
    else if (cpuByte(q + 2) == 0xC2) s = cpuByte(q + 3) | (cpuByte(q + 4) << 8);
    else return;
    const uint16_t first = s;
    for (int i = 0; i < 4 && cpuByte(s) == 0x00; i++) s++;
    // The byte as it is (LD (IX+0),L), or LD A,n / XOR L / (ADD A,m) / LD (IX+0),A (Platoon)
    b.xorK = 0;
    b.addK = 0;
    uint8_t st = 0x75;
    if (cpuByte(s) == 0x3E && cpuByte(s + 2) == 0xAD) {
        b.xorK = cpuByte(s + 1);
        s += 3;
        if (cpuByte(s) == 0xC6) {
            b.addK = cpuByte(s + 1);
            s += 2;
        }
        st = 0x77;
    }
    if (cpuByte(s) != 0xDD || cpuByte(s + 1) != st || cpuByte(s + 2) != 0x00 || cpuByte(s + 3) != 0xDD ||
        (cpuByte(s + 4) != 0x23 && cpuByte(s + 4) != 0x2B) || cpuByte(s + 5) != 0x1B) return;

    // From the store to the bit loop's CALL: loads of H, L (L = 1 the last)
    // and A, NOPs and JRs, nothing else
    uint16_t r = s + 6;
    uint8_t l = 0;
    for (int i = 0; i < 16; i++) {
        if (r == b.call) {
            if (l == 1) {
                b.store = first;
                b.down = cpuByte(s + 4) == 0x2B;
            }
            return;
        }
        const uint8_t op = cpuByte(r);
        if (op == 0x2E) { l = cpuByte(r + 1); r += 2; }
        else if (op == 0x26 || op == 0x3E) {
            if (op == 0x26) b.storeReload = cpuByte(r + 1);
            r += 2;
        }
        else if (op == 0x00) r++;
        else if (op == 0x18) r = r + 2 + (int8_t) cpuByte(r + 1);
        else return;
    }

}

// The bit loop a return address is in: the edge routine's, or the one
// above it (an edge routine that waits for both edges, calling another)
static bool bitLoopAt(uint16_t ret, bit_loop_t& b) {

    if (cpuByte(ret - 3) != 0xCD) return false;
    b = bit_loop_t();

    // The firmware's byte reader, its edge routine copied to RAM and the rest
    // its own (148 of MAME's turbo tapes: Assault Course, Back to the
    // Future...), without a CRC a bit, or with the firmware's CRC routine
    // called after RL D (Ball Breaker, Bobsleigh, 2112 AD):
    //     LD E,8 / bit: LD HL,(n) / CALL edge / CALL C,edge / JR NC /
    //     LD A,H / SUB C / SBC A,A / RL D / (CALL crc) / DEC E / JR NZ,bit
    static const uint8_t fwBit[] = { 0x7C, 0x91, 0x9F, 0xCB, 0x12 };
    if (cpuByte(ret - 6) == 0x2A && cpuByte(ret) == 0xDC && cpuByte(ret + 3) == 0x30 &&
        cpuFind(ret + 5, sizeof(fwBit), fwBit, sizeof(fwBit)) == (uint16_t) (ret + 5)) {
        uint16_t j = ret + 10;
        uint16_t crc = 0;
        if (cpuByte(j) == 0xCD) {
            // The CRC routine: LD HL,(crc) / XOR H / JP P,on / LD A,H / XOR 8 /
            // LD H,A / LD A,L / XOR 16 / LD L,A / SCF / on: ADC HL,HL / LD (crc),HL / RET
            static const uint8_t pCrc[] = { 0x7C, 0xEE, 0x08, 0x67, 0x7D, 0xEE, 0x10, 0x6F, 0x37, 0xED, 0x6A, 0x22 };
            const uint16_t f = cpuByte(j + 1) | (cpuByte(j + 2) << 8);
            crc = cpuByte(f + 1) | (cpuByte(f + 2) << 8);
            if (cpuByte(f) != 0x2A || cpuByte(f + 3) != 0xAC || cpuByte(f + 4) != 0xF2 ||
                (cpuByte(f + 5) | (cpuByte(f + 6) << 8)) != (uint16_t) (f + 16) ||
                cpuFind(f + 7, sizeof(pCrc), pCrc, sizeof(pCrc)) != (uint16_t) (f + 7) ||
                (cpuByte(f + 19) | (cpuByte(f + 20) << 8)) != crc || cpuByte(f + 21) != 0xC9 || crc < 2) return false;
            j += 3;
        }
        // And the firmware's edge routine from its start, nothing else on the way
        // to the read: LD A,R / ADD A,n / RRCA / RRCA / AND 31 / LD C,A /
        // (the second CALL:) LD B,&F5 / LD A,C / ADD A,2 / LD C,A / JR C / IN A,(C).
        // Zynaps' does a step of its own between edges (the countdown on screen)
        static const uint8_t pEdge[] = { 0x0F, 0x0F, 0xE6, 0x1F, 0x4F, 0x06, 0xF5, 0x79, 0xC6, 0x02, 0x4F, 0x38 };
        const uint16_t e = cpuByte(ret - 2) | (cpuByte(ret - 1) << 8);
        const uint16_t e2 = cpuByte(ret + 1) | (cpuByte(ret + 2) << 8);
        if (cpuByte(e) != 0xED || cpuByte(e + 1) != 0x5F || cpuByte(e + 2) != 0xC6 ||
            cpuFind(e + 4, sizeof(pEdge), pEdge, sizeof(pEdge)) != (uint16_t) (e + 4) ||
            cpuByte(e + 17) != 0xED || cpuByte(e + 18) != 0x78 || e2 != (uint16_t) (e + 9)) return false;
        if (cpuByte(j) == 0x1D && cpuByte(j + 1) == 0x20 && (uint16_t) (j + 3 + (int8_t) cpuByte(j + 2)) == (uint16_t) (ret - 6)) {
            b.fwByte = true;
            b.call = ret - 3;
            b.exit = j + 3;
            b.crc = crc;
            return true;
        }
    }

    uint16_t p = ret;
    if (cpuByte(p) == 0x3E && cpuByte(p + 2) == 0xCD) p += 5; // LD A,n / CALL: the bit's second edge
    if (cpuByte(p) == 0xE1) p++;                              // POP HL
    if (cpuByte(p) == 0x30) p++;                              // JR NC (Ocean's levels)
    else if (cpuByte(p) == 0xD2) p += 2;                      // JP NC (Alkatraz)
    else if (cpuByte(p) != 0xD0) return false;                // RET NC

    for (uint16_t k = p + 1; k != (uint16_t) (p + 24); k++) {
        // LD A,t / CP H / RL L / LD H,n / JP NC (JR NC) back to the bit's CALL,
        // or CP D / RL E / LD D,n (Ocean's levels)
        if (cpuByte(k) != 0x3E || cpuByte(k + 3) != 0xCB) continue;
        // Alkatraz (139 of MAME's turbo tapes: 1943, 720, E-Motion...): the
        // count in B, set before the CALL, an edge routine waiting for both
        // edges; LD B,n / CALL / JP NC / LD A,t / CP B / RL L / ... / JP NC,the LD B
        if (cpuByte(k + 2) == 0xB8 && cpuByte(k + 4) == 0x15) {
            // The Spectrum's LD-BYTES: LD B,n after RL L, JP NC (JR NC) back
            // to the CALL itself, B set for a byte's first bit by the byte loop
            if (cpuByte(k + 5) == 0x06) {
                const uint16_t j = k + 7;
                uint16_t to = 0, past = 0;
                if (cpuByte(j) == 0xD2) { to = cpuByte(j + 1) | (cpuByte(j + 2) << 8); past = j + 3; }
                else if (cpuByte(j) == 0x30) { to = j + 2 + (int8_t) cpuByte(j + 1); past = j + 2; }
                if (past && to == (uint16_t) (ret - 3)) {
                    b.countB = true;
                    b.call = ret - 3;
                    b.exit = past;
                    b.reload = cpuByte(k + 6);
                    ldBytesLoop(b);
                    return b.store != 0; // The count a byte starts with is the byte loop's
                }
            }
            if (cpuByte(ret - 5) != 0x06) return false;
            for (uint16_t j = k + 5; j != (uint16_t) (k + 14); j++) {
                uint16_t to, past;
                if (cpuByte(j) == 0xD2) {
                    to = cpuByte(j + 1) | (cpuByte(j + 2) << 8);
                    past = j + 3;
                } else if (cpuByte(j) == 0x30) {
                    to = j + 2 + (int8_t) cpuByte(j + 1);
                    past = j + 2;
                } else continue;
                if (to != (uint16_t) (ret - 5)) continue;
                b.countB = true;
                b.call = ret - 3;
                b.exit = past;
                b.reload = b.storeReload = cpuByte(ret - 4);
                return true;
            }
            return false;
        }
        if (cpuByte(k + 2) == 0xBC && cpuByte(k + 4) == 0x15 && cpuByte(k + 5) == 0x26) b.byteE = false;
        else if (cpuByte(k + 2) == 0xBA && cpuByte(k + 4) == 0x13 && cpuByte(k + 5) == 0x16) b.byteE = true;
        else continue;
        const uint16_t j = k + 7;
        uint16_t to;
        if (cpuByte(j) == 0xD2) {
            to = cpuByte(j + 1) | (cpuByte(j + 2) << 8);
            b.exit = j + 3;
        } else if (cpuByte(j) == 0x30) {
            to = j + 2 + (int8_t) cpuByte(j + 1);
            b.exit = j + 2;
        } else return false;
        if ((uint16_t) (ret - 3 - to) > 16) return false;
        // The bit's first CALL, the one waiting for its first edge: from the
        // loop's start only LD A,n and NOPs before it
        for (uint16_t q = to; q != (uint16_t) (ret - 3);) {
            if (cpuByte(q) == 0x3E) q += 2;
            else if (cpuByte(q) == 0x00) q++;
            else return false;
            if ((uint16_t) (ret - 3 - q) > 16) return false;
        }
        b.call = ret - 3;
        b.reload = cpuByte(k + 6);
        b.storeReload = b.reload; // Ocean's levels: the count as the bit loop left it
        storeLoop(b);
        return true;
    }

    return false;

}

// The flags XOR leaves for a result
static uint8_t xorFlags(uint8_t a) {
    return (a & 0xA8) | (a ? 0 : 0x40) | (__builtin_parity(a) ? 0 : 0x04);
}

// The edge routine from the tape's read (pc, past the IN) to its RET does
// nothing an edge skipped would leave otherwise: its own waits (INC of the
// count, the delay, IN, XOR C, AND, JR back), the border, C turned over,
// flags. Anything else (a store, another register: Ocean's leader counts
// its edges in L') and the trap keeps out. EXX only around the port: in the
// other set (other: the walk starts in it), the port in B (LD B,D / LD B,E),
// IN A,(C), OUT (C),C and OUT (C),A, nothing else.
static bool edgeBodyClean(uint16_t pc, bool fw, bool other) {
    uint16_t q = pc;
    for (int i = 0; i < 48; i++) {
        const uint8_t op = cpuByte(q);
        if (op == 0xD9) { other = !other; q++; continue; }   // EXX
        if (other) {
            if (op == 0x42 || op == 0x43) { q++; continue; }
            if (op == 0xED && (cpuByte(q + 1) == 0x78 || cpuByte(q + 1) == 0x79 || cpuByte(q + 1) == 0x49)) { q += 2; continue; }
            // A and the flags are not in the set: the rest as below, but what
            // reads or writes B, C (or leaves: RET)
            if (op == 0x04 || op == 0x14 || op == 0x24 || op == 0x06 || op == 0x4F || op == 0x79 || op == 0xA9 || op == 0x78 ||
                op == 0xC9 || op == 0xC0 || op == 0xC8 || op == 0xD0 || op == 0xD8) return false;
        }
        // The firmware's edge routine: XOR L (the level kept in L), then XOR A /
        // LD R,A (R times the code between edges) / RRC L; L is loaded again
        // every bit, two edges, so the edges skipped leave it as it was
        if (fw && (op == 0xAD || op == 0xAF)) { q++; continue; }
        if (fw && ((op == 0xED && cpuByte(q + 1) == 0x4F) || (op == 0xCB && cpuByte(q + 1) == 0x0D))) { q += 2; continue; }
        switch (op) {
            case 0xC9: return true;                                    // RET
            case 0x00: case 0x07: case 0x0F: case 0x17: case 0x1F:     // NOP, rotations of A
            case 0x2F: case 0x37: case 0x3F: case 0x4F: case 0x79:     // CPL, SCF, CCF, LD C,A, LD A,C
            case 0xA7: case 0xB7: case 0xA9: case 0x3D: case 0x3C:     // AND A, OR A, XOR C, DEC A, INC A
            case 0x24: case 0x14: case 0x04:                           // INC H, INC D, INC B: the count
            case 0x78: case 0x7A: case 0x7B: case 0x7C: case 0x7D:     // LD A,r: read only
            case 0xC0: case 0xC8: case 0xD0: case 0xD8:                // RET cc
                q++;
                break;
            case 0x06: case 0x3E: case 0xE6: case 0xF6: case 0xEE: case 0xFE: // LD B/A,n, AND/OR/XOR/CP n
            case 0xDB: case 0xD3:                                      // IN A,(n), OUT (n),A
                q += 2;
                break;
            case 0xED:
                // IN A,(C), OUT (C),A; LD A,R (a border colour drawn from R: British
                // Super League's LD-BYTES; the colour left in the GA is the one of
                // the last real edge, until the next one sets it again)
                if (cpuByte(q + 1) != 0x78 && cpuByte(q + 1) != 0x79 && cpuByte(q + 1) != 0x5F) return false;
                q += 2;
                break;
            // JR cc / JP cc: back, a wait's loop (Ocean's levels: JP P); on, the
            // code up to where it goes is walked too (Alkatraz: JP Z)
            case 0x20: case 0x28: case 0x30: case 0x38:
                q += 2;
                break;
            case 0xC2: case 0xCA: case 0xD2: case 0xDA:
            case 0xE2: case 0xEA: case 0xF2: case 0xFA:
                q += 3;
                break;
            case 0x18:                                                 // JR on
                if (cpuByte(q + 1) & 0x80) return false;
                q += 2 + cpuByte(q + 1);
                break;
            case 0xC3: {                                               // JP on (Alkatraz)
                const uint16_t to = cpuByte(q + 1) | (cpuByte(q + 2) << 8);
                if (to <= q || to - q > 0x400) return false;
                q = to;
                break;
            }
            default:
                return false;
        }
    }
    return false;
}

// The loader's own timing, learnt as it reads a block's first byte in real
// time (the trap leaves it to it): from a read of the tape that sees an
// edge to its next read (the code in between, by the edge's place in its
// byte, 0-15), and a turn of the wait for each edge (two reads, the first
// seeing none). With them the trap works out where the loader would be
// after the edges it skips, read by read, and the head goes there.
// The same in opcode fetches (R), so that R comes out as the loader's too.
// A gap is known when two bytes running gave it the same: a load's first
// byte may go another way (Speed King's: 572 T where the rest take 520-688).
// An edge is seen by the read the level has changed at (the loader reads
// every turn of its wait). R after an edge goes on from where it was, or
// from a value of its own where the loader sets it (the firmware's way:
// LD R,A, R timing the code between edges); C at the next read is kept too
// (the firmware's way times the wait in C).
static int timingBlock = -1;
static uint32_t readAt = 0;     // The machine's T-state at the last read (low 32 bits: gaps are short)
static uint8_t readR = 0;       // R then
static uint8_t readEar = 0;     // The level then
static int8_t readSaw = -1;     // Place of the edge it saw; -1 none
static int8_t waitFor = -1;     // Place of the edge being waited for
static uint32_t edgeGap[24], turnGap[16], anyTurn = 0;
static uint8_t edgeR[24], edgeRat[24], edgeC[24], turnR[16], anyTurnR = 0;
static uint32_t edgeSeen = 0, edgeKnown = 0, edgeRset = 0, edgeCKnown = 0;
static uint16_t turnKnown = 0;
static int8_t lastSaw = -1;     // What the read before this one saw (the trap: is this the first after it?)

// The firmware's byte reader with the CRC worked out a bit at a time (CALL
// to the firmware's CRC routine after RL D: Ball Breaker, Bobsleigh, 2112
// AD): the CRC's variable, 0 for none. The routine takes 9 us (and 7 R)
// more when it applies the polynomial, which depends on the data: the code
// after a bit's second edge is learnt apart for each way (places 16-23 the
// way with the polynomial), told by the CRC's bit 0 at the next read
static uint16_t crcVar = 0;
static inline int edgeIdx(int place, bool poly) { return poly && (place & 1) ? 16 + (place >> 1) : place; }

// Every read of the tape with fast load on, at now (the machine's clock, low
// 32 bits): kept cheap (inside earBit, the place of an edge looked up only for
// a read that sees one)
inline __attribute__((always_inline)) void Tape::edgeTiming(uint8_t bit, uint32_t now) {
    const uint8_t r = Z80::getRegR(), c = Z80::getRegC();
    const int8_t saw = bit != readEar ? dataEdgePlace() : -1;
    readEar = bit;
    if (tapeCurBlock != timingBlock) {
        timingBlock = tapeCurBlock;
        edgeSeen = edgeKnown = edgeRset = edgeCKnown = turnKnown = 0;
        readSaw = waitFor = -1;
        crcVar = 0;
    } else if (readSaw >= 0) {
        const uint32_t gap = now - readAt;
        const uint8_t gapR = (r - readR) & 0x7F, atR = r & 0x7F; // R counts in 7 bits
        const int i = edgeIdx(readSaw, crcVar && (ramRead(crcVar) & 1));
        const uint32_t m = 1u << i;
        const bool seen = edgeSeen & m;
        const bool sameGap = seen && edgeGap[i] == gap;
        const bool sameR = seen && edgeR[i] == gapR, sameAt = seen && edgeRat[i] == atR;
        if (sameGap && (sameR || sameAt)) edgeKnown |= m;
        else edgeKnown &= ~m;
        if (sameAt && !sameR) edgeRset |= m;
        else edgeRset &= ~m;
        if (seen && edgeC[i] == c) edgeCKnown |= m;
        else edgeCKnown &= ~m;
        edgeGap[i] = gap;
        edgeR[i] = gapR;
        edgeRat[i] = atR;
        edgeC[i] = c;
        edgeSeen |= m;
    } else if (waitFor >= 0) {
        turnGap[waitFor] = anyTurn = now - readAt;
        turnR[waitFor] = anyTurnR = (r - readR) & 0x7F;
        turnKnown |= 1 << waitFor;
    }
    lastSaw = readSaw;
    if (saw >= 0) waitFor = (saw + 1) & 15;
    readSaw = saw;
    readAt = now;
    readR = r;
}

bool Tape::bitTrapOn = true;
uint32_t Tape::bitTrapBytes = 0;
uint32_t Tape::bitTrapFeeds = 0;
void (*Tape::bitObserve)(uint16_t ret, uint32_t stored, bool fed) = nullptr;

// The other set for the main one (EXX)
static void exx() {
    const uint16_t bc = Z80::getRegBC(), de = Z80::getRegDE(), hl = Z80::getRegHL();
    Z80::setRegBC(Z80::getRegBCx()); Z80::setRegBCx(bc);
    Z80::setRegDE(Z80::getRegDEx()); Z80::setRegDEx(de);
    Z80::setRegHL(Z80::getRegHLx()); Z80::setRegHLx(hl);
}

void Tape::bitLoopTrap() {

    // An edge routine that reads the tape in the other set (EXX / IN A,(C) /
    // EXX: the LD-BYTES of Agent Orange and others): the loader's registers
    // are in the other set at this read, so the trap works on them there and
    // puts them back however it leaves
    const bool alt = cpuByte(Z80::getRegPC()) == 0xD9;
    struct Swap { bool on; Swap(bool o) : on(o) { if (on) exx(); } ~Swap() { if (on) exx(); } } swap(alt);

    // A byte's first bit: L = 1 (Speedlock), E = 1 (Ocean's levels), E = 8 (the firmware's way)
    if ((Z80::getRegL() != 1 && Z80::getRegE() != 1 && Z80::getRegE() != 8) || Z80::isIFF1()) return;

    // A wait that is no bit loop's is read on and on: looked at once (while
    // its code is the same)
    static uint16_t noSP = 0xffff, noRet = 0xffff, noPC = 0xffff;
    static uint8_t noCode = 0;
    const uint16_t sp = Z80::getRegSP(), pc = Z80::getRegPC();
    const uint16_t ret = ramWord(sp);
    if (sp == noSP && ret == noRet && pc == noPC && cpuByte(ret) == noCode) return;

    // The bit loop the edge routine returns to, or the one above it (an edge
    // routine that calls another for its first edge), with nothing on the
    // way back to it that the edges skipped would change
    bit_loop_t b;
    const bool up = !bitLoopAt(ret, b);
    if ((up && !bitLoopAt(ramWord(sp + 2), b)) || !edgeBodyClean(pc, b.fwByte, alt) || (up && !edgeBodyClean(ret, b.fwByte, false))) {
        noSP = sp; noRet = ret; noPC = pc; noCode = cpuByte(ret);
        return;
    }
    crcVar = b.crc; // (what the timing learns by, from now)
    if (b.fwByte ? Z80::getRegE() != 8 : (b.byteE ? Z80::getRegE() : Z80::getRegL()) != 1) return;
    if (!bitTrapOn) return;

    // Where the loader would be: its timing learnt on two whole bytes it read
    // itself in this block, the same both times (so never in the block's first: right after the
    // block before, its timing is where a CDT and the loader may part;
    // Stormlord reads 0 a first bit that is a 1 in the CDT), and this read
    // the first after the edge that began this pulse (its count just
    // started again: once up from the byte loop's start)
    if (lastSaw < 0 || lastSaw != dataEdgePlace() || !turnKnown) return;
    // (the firmware's way: C as it was at this read the times before)
    if (b.fwByte) {
        const int p = edgeIdx(dataEdgePlace(), b.crc && (ramRead(b.crc) & 1));
        if (!(edgeCKnown & (1u << p)) || Z80::getRegC() != edgeC[p]) return;
    } else if (b.countB) {
        if (Z80::getRegB() != (uint8_t) (b.storeReload + 1)) return;
    } else {
        const uint8_t count = b.byteE ? Z80::getRegD() : Z80::getRegH();
        if (b.store && count != (uint8_t) (b.storeReload + 1)) return;
    }

    // The loader's bytes from the head's bit on: not always where the CDT's
    // start (Donkey Kong, Ace of Aces), the bits of one byte and the next
    const uint8_t shift = dataBitIndex();
    const uint32_t bits = dataBitsAfter() + 1;
    if (bits < 8) return;
    auto loaderBytes = [shift](uint32_t from, uint32_t m, uint8_t* out) -> bool {
        uint8_t raw[sizeof(segBuf) + 1];
        const uint32_t need = shift ? m + 1 : m;
        if (peekBytes(raw, from, need) != need) return false;
        for (uint32_t i = 0; i < m; i++)
            out[i] = shift ? (uint8_t) ((raw[i] << shift) | (raw[i + 1] >> (8 - shift))) : raw[i];
        return true;
    };

    // The bytes the routine stores, all but the last it reads. Not where the
    // routine's own calls push (below SP) or its code is: what it would
    // leave there loading them one by one is another matter.
    uint32_t n = 0;
    uint16_t ix = 0, de = 0;
    if (b.store) {
        // IX and DE the bytes it stores; with hlStore, HL and DE', the bytes
        // it still reads, this one too
        ix = b.hlStore ? Z80::getRegHL() : Z80::getRegIX();
        de = b.hlStore ? Z80::getRegDEx() - 1 : Z80::getRegDE();
        if (b.hlStore && !Z80::getRegDEx()) de = 0;
        // The last two it reads the routine reads itself: the way to the last
        // (DE down to 0) may be another than between the others (Speed King's
        // is 12 T longer), and only a byte between two others is timed. And a
        // whole byte left in the block for it.
        const uint32_t most = bits / 8 - 1;
        n = de ? de - 1 : 0;
        if (n > most) n = most;
        // Up to the routine's code or stack, or the end of memory, if the
        // bytes get there: the routine reads those itself, and the trap takes
        // the rest past them next time (Agent Orange loads over its own loader,
        // and from &C000 on round to &0000)
        const int codeLo = std::min<int>(std::min<int>(b.store, b.call), pc) - 32;
        const int codeHi = std::max<int>(b.exit, pc) + 32;
        auto room = [&](int a, int z) -> uint32_t {   // Bytes before [a, z]
            if (b.down) return a > ix ? n : (z >= ix ? 0 : ix - z - 1);
            return z < ix ? n : (a <= ix ? 0 : a - ix);
        };
        n = std::min<uint32_t>(n, b.down ? (uint32_t) ix + 1 : 0x10000u - ix);
        n = std::min<uint32_t>(n, room(sp - 8, sp + 3));
        n = std::min<uint32_t>(n, room(codeLo, codeHi));
    }

    // The timing of every edge skipped known: a whole byte's when bytes are
    // taken, those of its first 7 bits else (the way into a byte is not
    // needed: the loader is at this read now; Alkatraz's changes byte to byte)
    uint32_t need = 0xFFFF;
    if (!n) {
        need = 0;
        for (int k = 0; k < 7; k++) need |= 3 << (2 * ((shift + k) & 7));
    }
    // (with a CRC a bit, a second edge's way depends on the data: looked at
    // as they are worked out below)
    if (b.crc) need &= 0x5555;
    if ((edgeKnown & need) != need) return;

    // The loader's reads through the edges skipped: each edge seen at the
    // first read of its wait after it, a wait starting where the code after
    // the edge before gets to; from this read, where the loader is now. The
    // edges go by their place in the CDT's bytes, as learnt. R as it counts,
    // 7 bits kept at the end: on from the read that saw an edge, or from the
    // loader's own value after it (edgeRset)
    const uint64_t now = clockNow();
    int last = dataEdgePlace(), lastIdx = last;
    uint64_t edgeAt = now - pulseElapsed(), from = now;
    uint32_t fromR = Z80::getRegR();
    auto rAfter = [](int p, uint32_t r) -> uint32_t { return edgeRset & (1u << p) ? edgeRat[p] : r + edgeR[p]; };
    uint32_t at = shift;                           // The CDT bit the next edges end
    bool guess = false;                            // A wait that turns, its turn never seen
    bool unknown = false;                          // An edge's way not learnt (with a CRC a bit)
    uint16_t crc = b.crc ? ramWord(b.crc) : 0;     // The CRC as the routine works it out
    auto edge = [&](int place, int idx, uint64_t len) {
        edgeAt += len;
        if (!(edgeKnown & (1u << idx))) unknown = true;
        const bool known = turnKnown & (1 << place);
        const uint64_t t = (uint64_t) (known ? turnGap[place] : anyTurn) * cfg.clkDen; // Learnt in machine T-states
        const uint64_t turns = edgeAt <= from ? 0 : (edgeAt - from + t - 1) / t;
        if (turns && !known) guess = true;
        const uint64_t seenAt = from + turns * t;
        const uint32_t seenR = fromR + turns * (known ? turnR[place] : anyTurnR);
        from = seenAt + (uint64_t) edgeGap[idx] * cfg.clkDen;
        fromR = rAfter(idx, seenR);
        last = place;
        lastIdx = idx;
    };
    auto bitsOf = [&](uint8_t v, int nb) {
        for (int k = 0; k < nb; k++, at++) {
            const bool one = (v << k) & 0x80;
            const uint64_t len = bitPulse(one);
            // The CRC routine: the polynomial when the bit and the CRC's top differ
            const bool poly = b.crc && (one != (bool) (crc & 0x8000));
            if (b.crc) crc = (crc << 1) ^ (poly ? 0x1021 : 0);
            edge(2 * (at & 7), 2 * (at & 7), len);
            edge(2 * (at & 7) + 1, edgeIdx(2 * (at & 7) + 1, poly), len);
        }
    };
    for (uint32_t off = 0; off < n; off += sizeof(segBuf)) {
        const uint32_t m = n - off < sizeof(segBuf) ? n - off : sizeof(segBuf);
        if (!loaderBytes(off, m, segBuf)) return;
        for (uint32_t i = 0; i < m; i++) bitsOf(segBuf[i], 8);
    }
    uint8_t land;
    if (!loaderBytes(n, 1, &land)) return;
    bitsOf(land, 7);
    // At the read that starts the wait the loader is in now (the 8th bit's):
    // so far into the pulse the head lands in
    const uint64_t readAtNow = from;
    if (guess || unknown) return; // Another wait's turn may take as long and fetch otherwise (R)
    if (readAtNow < edgeAt || readAtNow - edgeAt >= bitPulse(land & 1)) return;
    if (b.fwByte && !(edgeCKnown & (1u << lastIdx))) return; // C as that read would find it

    const uint32_t storedBefore = bitTrapBytes;
    if (n) {
        uint8_t a = Z80::getRegAFx() >> 8, x = 0;
        for (uint32_t off = 0; off < n; off += sizeof(segBuf)) {
            const uint32_t m = n - off < sizeof(segBuf) ? n - off : sizeof(segBuf);
            if (!loaderBytes(off, m, segBuf)) return; // Not to happen: read above
            for (uint32_t i = 0; i < m; i++) {
                a ^= segBuf[i];
                x ^= segBuf[i];
                ramWrite(ix, (segBuf[i] ^ b.xorK) + b.addK);
                ix = b.down ? ix - 1 : ix + 1;
            }
            bitTrapBytes += m;
        }
        de -= n;
        if (b.hlStore) {
            Z80::setRegHL(ix);
            Z80::setRegDEx(de + 1);
        } else {
            Z80::setRegIX(ix);
            Z80::setRegDE(de);
        }
        if (b.xorA) Z80::setRegAFx((a << 8) | xorFlags(a));
        if (b.xorH) Z80::setRegH(Z80::getRegH() ^ x);
    }

    // The first 7 bits of the byte after, and the count as the bit loop
    // starts the 8th; the head at that bit, as far into it as worked out, R
    // on as those reads would have taken it
    skipDataBits(8 * n + 7);
    if (b.fwByte) {
        // RL D: the byte's first 7 bits, under what D had; E the bits left
        Z80::setRegD(((Z80::getRegD() & 1) << 7) | (land >> 1));
        Z80::setRegE(1);
        Z80::setRegC(edgeC[lastIdx]);
        if (b.crc) { ramWrite(b.crc, crc & 0xFF); ramWrite(b.crc + 1, crc >> 8); }
    } else if (b.byteE) {
        Z80::setRegE(0x80 | (land >> 1));
        Z80::setRegD(b.reload + 1);
    } else {
        Z80::setRegL(0x80 | (land >> 1));
        if (b.countB) Z80::setRegB(b.reload + 1);
        else Z80::setRegH(b.reload + 1);
    }
    bitTrapFeeds++;
    setPulseElapsed(readAtNow - edgeAt);
    const uint8_t r = Z80::getRegR();
    Z80::setRegR((r & 0x80) | (fromR & 0x7F));
    // What is being learnt goes on from here: this read, at the R it has now,
    // waiting for the edge after the last skipped (else the next read takes
    // the jump of R for a turn of the wait, and keeps it)
    readR = Z80::getRegR();
    readSaw = -1;
    waitFor = (last + 1) & 15;
    // The next time, a whole byte read again first: the timing is that of
    // the loader's code now, not of what it was loading before (Speed King's
    // header and data share a block and a bit routine, not their way between bytes)
    // (Only after bytes taken: 7 bits a byte leave the way between bytes to
    // be seen again every byte)
    if (n) edgeSeen = edgeKnown = edgeRset = edgeCKnown = turnKnown = 0;
    if (bitObserve) bitObserve(b.call + 3, bitTrapBytes - storedBefore, true);

}

// SAVE to a tape that takes it (trapWrite): the firmware's waits while the deck
// records, the motor's spin-up and the gaps before the first block and after
// the last (8.6 s on a 464), end at a frame end, as if they had run out with no
// ESC: the routine returns to its caller with BC 0, A 0, carry and Z, HL as it
// was. The CPU is in the wait's inner loop nearly all the time, so it ends in a
// frame or two, and SAVE is as quick as ESPectrum's. The tape gets its silence
// before the first record all the same (trapWrite's pause), and what comes after
// the last is the end of the tape. Checked at frame end, not hooked: the opcode
// dispatch does not change.
void Tape::saveWaitSkip() {

    if (tape == NULL || tapeFileType != TAPE_FTYPE_TZX || tapeIsReadOnly) return; // Saving to nowhere: real time
    if (MemESP::read_ram[0] != MemESP::lorom) return;

    const uint16_t pc = Z80::getRegPC();

    for (int m = 0; m < 2; m++) {
        const cpc_wait_t& w = fwWait[m];
        if (pc < w.inner || pc >= w.inner + sizeof(innerBytes)) continue;
        // That ROM's wait
        const uint8_t* rom = MemESP::lorom;
        if (memcmp(rom + w.inner, innerBytes, sizeof(innerBytes)) != 0) return;
        if (rom[w.wait] != 0xC5 || rom[w.wait + 1] != 0xE5 || rom[w.wait + 2] != 0xCD ||
            rom[w.wait + 3] != (w.inner & 0xff) || rom[w.wait + 4] != (w.inner >> 8) ||
            rom[w.wait + 5] != 0x3E || rom[w.wait + 6] != 0x42 || rom[w.wait + 7] != 0xCD ||
            memcmp(rom + w.wait + 10, waitTail, sizeof(waitTail)) != 0) return;
        // Called from the wait, as it always is: its return, HL, BC, its caller
        const uint16_t sp = Z80::getRegSP();
        if (ramWord(sp) != w.wait + 5) return;
        Z80::setRegHL(ramWord(sp + 2));
        Z80::setRegBC(0);
        Z80::setRegA(0);
        Z80::setFlags(0x45);    // OR C with 0, then SCF: Z, P/V, carry
        Z80::setRegPC(ramWord(sp + 6));
        Z80::setRegSP(sp + 8);
        return;
    }

}

// CAS WRITE: the record goes to the end of the tape as a turbo data block,
// with the timings the firmware would write it with
bool Tape::trapWrite(uint8_t model) {

    const cpc_fw_t& f = fw[model];
    const uint8_t sync = ramRead(f.syncVar);

    if (!saveTarget()) {
        // A file's first header, unless "Press REC" already said it
        if (sync == CPC_SYNC_HEADER && ramRead(Z80::getRegIX() + 23)) {
            if (!recWarned && saveWarn()) OSD::osdCenteredMsg(OSD_TAPE_SAVE_NOTAPE[LANG], LEVEL_WARN);
            recWarned = false;
        }
        return false; // Saved to nowhere, as on a CPC with no tape
    }

    const uint16_t addr = Z80::getRegIX();
    const uint8_t e = Z80::getRegE();
    const uint32_t len = (Z80::getRegD() << 8) + (e ? e : 256);
    const uint32_t nseg = (len + CPC_SEGMENT - 1) / CPC_SEGMENT;

    // Sync byte, segments with their CRC, and the 33 one bits of the trailer
    const uint32_t size = 1 + nseg * (CPC_SEGMENT + 2) + 5;
    uint8_t* data = (uint8_t*) heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
    if (!data) data = (uint8_t*) malloc(size);
    if (!data) {
        OSD::osdCenteredMsg(OSD_TAPE_SAVE_ERR, LEVEL_ERROR);
        return false;
    }

    uint8_t* p = data;
    *p++ = sync;
    for (uint32_t i = 0; i < nseg; i++, p += CPC_SEGMENT + 2) {
        for (uint32_t j = 0; j < CPC_SEGMENT; j++) {
            const uint32_t k = i * CPC_SEGMENT + j;
            p[j] = k < len ? ramRead(addr + k) : 0; // The last segment is padded with zeros
        }
        const uint16_t crc = ~crc16(p, CPC_SEGMENT);
        p[CPC_SEGMENT] = crc >> 8;
        p[CPC_SEGMENT + 1] = crc & 0xff;
    }
    *p++ = 0xff; *p++ = 0xff; *p++ = 0xff; *p++ = 0xff; *p++ = 0x80;

    // Half a zero bit, as SPEED WRITE left it (in 4 us units): 333 us at 1000
    // baud. In T-states of 3.5 MHz, 3.5 per us.
    uint8_t half = ramRead(f.speedVar + 1);
    if (!half) half = 83;
    const uint16_t zero = half * 14;

    tape_turbo_t t;
    t.pilot = zero * 2;          // The leader: 2049 one bits
    t.pilotPulses = 4098;
    t.sync1 = zero;              // A zero bit
    t.sync2 = zero;
    t.zero = zero;
    t.one = zero * 2;
    t.usedBits = 1;              // The 33rd bit of the trailer
    t.pause = 100;

    const bool armed = tapeStatus == TAPE_LOADING || tapeNumBlocks == 0;

    // The tape ran from the motor start to the first record, and on a real
    // one that is silence before the leader: the firmware waits for the motor
    // to get up to speed (CAS START MOTOR, 2.2 s) on save and on load alike.
    // Without it the leader would be almost over when the firmware starts
    // listening. At least 2.5 s, whatever the program saving did.
    bool ok = true;
    if (!wroteSinceMotor || !motorOn) {
        uint64_t ms = motorOn ? (tapeClock() - motorOnAt) / 4000 : 0;
        ok = appendPause(ms < 2500 ? 2500 : (ms > 3000 ? 3000 : ms));
        wroteSinceMotor = true;
    }
    if (ok) ok = appendTurboBlock(t, data, size);

    free(data);

    if (!ok) return false; // appendTurboBlock already said why

    if (sync == CPC_SYNC_HEADER) {
        char name[17];
        for (int i = 0; i < 16; i++) {
            uint8_t c = ramRead(addr + i);
            name[i] = c >= 32 && c < 127 ? c : ' ';
        }
        name[16] = 0;
        lastSaved = name;
        rtrim(lastSaved);
    }
    if (!recording) savedFrames = 100; // A CAS WRITE with no REC before it: shown for a while

    // Rewound after a SAVE, as ESPectrum does, ready to load what was saved
    Stop();
    tapeCurBlock = 0;
    rearm(armed);

    returnFromRoutine(addr, len);

    return true;

}

////////////////////////////////////////////////////////////////////////////////////////////////////
// What the blocks are
////////////////////////////////////////////////////////////////////////////////////////////////////

// A firmware record: its sync byte, and the file header if it is one
bool Tape::recordInfo(int block, uint8_t& sync, cpc_header_t* hdr) {
    tape_block_info_t info;
    return blockInfo(block, info) && recordInfo(info, sync, hdr);
}

// The same, for a block already looked up
bool Tape::recordInfo(const tape_block_info_t& info, uint8_t& sync, cpc_header_t* hdr) {

    if (info.id != 0x10 && info.id != 0x11 && info.id != 0x14) return false;
    if (info.dataLen < 1 + CPC_SEGMENT + 2 || (info.dataLen - 1) % (CPC_SEGMENT + 2) > 8) return false;

    uint8_t b[65];
    if (!readBlockData(info, 0, b, sizeof(b))) return false;
    if (b[0] != CPC_SYNC_HEADER && b[0] != CPC_SYNC_DATA) return false;

    sync = b[0];

    if (hdr && sync == CPC_SYNC_HEADER) {
        const uint8_t* h = b + 1;
        for (int i = 0; i < 16; i++) hdr->name[i] = h[i] >= 32 && h[i] < 127 ? h[i] : (h[i] ? '?' : 0);
        hdr->name[16] = 0;
        hdr->block = h[16];
        hdr->last = h[17];
        hdr->type = h[18];
        hdr->length = h[19] | (h[20] << 8);
        hdr->address = h[21] | (h[22] << 8);
        hdr->first = h[23];
        hdr->total = h[24] | (h[25] << 8);
        hdr->entry = h[26] | (h[27] << 8);
    }

    return true;

}

static const char* tzxBlockName(uint8_t id) {
    switch (id) {
        case 0x10: return "Standard";
        case 0x11: return "Turbo";
        case 0x12: return "Pure tone";
        case 0x13: return "Pulses";
        case 0x14: return "Pure data";
        case 0x15: return "Direct rec.";
        case 0x18: return "CSW";
        case 0x19: return "Generalized";
        case 0x20: return "Pause";
        case 0x21: return "Group";
        case 0x22: return "Group end";
        case 0x23: return "Jump";
        case 0x24: return "Loop";
        case 0x25: return "Loop end";
        case 0x26: return "Call";
        case 0x27: return "Return";
        case 0x28: return "Select";
        case 0x2a: return "Stop if 48K";
        case 0x2b: return "Level";
        case 0x30: return "Text";
        case 0x31: return "Message";
        case 0x32: return "Archive info";
        case 0x33: return "Hardware";
        case 0x35: return "Custom info";
        case 0x5a: return "Glue";
    }
    return "Unknown";
}

// A row of the block browser: CPC files by name, the rest by what they are
string Tape::blockRow(int block) {

    char buf[64];
    uint8_t sync;
    cpc_header_t hdr;

    // The block looked up once: with the card, that is what a row costs
    tape_block_info_t info;
    if (!blockInfo(block, info)) return "";

    if (recordInfo(info, sync, &hdr)) {
        if (sync == CPC_SYNC_HEADER) {
            static const char* types[8] = { "BAS", "BIN", "SCR", "ASC", "T4 ", "T5 ", "T6 ", "T7 " };
            snprintf(buf, sizeof(buf), "%03d %-16s %s%c%3d\t&%04X", block + 1, hdr.name, types[(hdr.type >> 1) & 7],
                     hdr.type & 1 ? '*' : ' ', hdr.block, hdr.address);
        } else {
            // Its length is in the header before it; without one, what the
            // segments hold
            unsigned len = ((info.dataLen - 1) / (CPC_SEGMENT + 2)) * CPC_SEGMENT;
            for (int i = block - 1; i >= 0; i--) {
                uint8_t s;
                cpc_header_t h;
                if (!recordInfo(i, s, &h)) continue;
                if (s == CPC_SYNC_HEADER && h.length <= len) len = h.length;
                break;
            }
            snprintf(buf, sizeof(buf), "%03d \xC0\x10%s\t%5u", block + 1, OSD_TAPE_DATA[LANG], len);
        }
        return buf;
    }

    if (info.id == 0x20 && info.pause)
        snprintf(buf, sizeof(buf), "%03d %s\t%u ms", block + 1, tzxBlockName(0x20), info.pause);
    else if (info.id == 0x20)
        snprintf(buf, sizeof(buf), "%03d %s", block + 1, OSD_TAPE_STOP[LANG]);
    else if (info.dataLen)
        snprintf(buf, sizeof(buf), "%03d %s\t%5u", block + 1, tzxBlockName(info.id), (unsigned) info.dataLen);
    else
        snprintf(buf, sizeof(buf), "%03d %s", block + 1, tzxBlockName(info.id));

    return buf;

}

// Edits are allowed on a writable CDT with no block that points at others by
// position (jumps, loops, calls), which moving blocks would break
bool Tape::editable() {

    if (tape == NULL || tapeIsReadOnly || tapeFileType != TAPE_FTYPE_TZX) return false;

    for (int i = 0; i < tapeNumBlocks; i++) {
        tape_block_info_t info;
        if (!blockInfo(i, info)) return false;
        if (info.id >= 0x23 && info.id <= 0x28) return false;
    }

    return true;

}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Editing
////////////////////////////////////////////////////////////////////////////////////////////////////

// The blocks of the CPC file a block belongs to: from its first header to the
// data record after its last one, with whatever lies between
static void fileRange(int block, int& first, int& last) {

    first = last = block;

    uint8_t sync;
    cpc_header_t hdr;
    if (!Tape::recordInfo(block, sync, &hdr)) return;

    // The header of this block of the file
    int h = block;
    if (sync == CPC_SYNC_DATA) {
        h = -1;
        for (int i = block - 1; i >= 0; i--) {
            uint8_t s;
            if (!Tape::recordInfo(i, s, &hdr)) continue;
            if (s == CPC_SYNC_HEADER) h = i;
            break;
        }
        if (h < 0) return; // A data record alone
        Tape::recordInfo(h, sync, &hdr);
    }

    const string name = hdr.name;

    // Back to the first block of the file
    first = h;
    cpc_header_t cur = hdr;
    while (!cur.first && cur.block > 1) {
        int prev = -1;
        for (int i = first - 1; i >= 0; i--) {
            uint8_t s;
            cpc_header_t ph;
            if (!Tape::recordInfo(i, s, &ph)) continue;
            if (s != CPC_SYNC_HEADER) continue;
            if (name == ph.name && ph.block == cur.block - 1) prev = i;
            break;
        }
        if (prev < 0) break;
        first = prev;
        Tape::recordInfo(first, sync, &cur);
    }

    // On to its last block, and the data record after it
    last = h;
    cur = hdr;
    while (!cur.last) {
        int next = -1;
        for (int i = last + 1; i < Tape::tapeNumBlocks; i++) {
            uint8_t s;
            cpc_header_t nh;
            if (!Tape::recordInfo(i, s, &nh)) continue;
            if (s != CPC_SYNC_HEADER) continue;
            if (name == nh.name && nh.block == cur.block + 1) next = i;
            break;
        }
        if (next < 0) break;
        last = next;
        Tape::recordInfo(last, sync, &cur);
    }

    if (last + 1 < Tape::tapeNumBlocks) {
        uint8_t s;
        if (Tape::recordInfo(last + 1, s, NULL) && s == CPC_SYNC_DATA) last++;
    }

    if (last < block) last = block;

    // The silence a SAVE leaves before the first record goes with the file
    if (first > 0) {
        tape_block_info_t info;
        if (Tape::blockInfo(first - 1, info) && info.id == 0x20 && info.pause) first--;
    }

}

void Tape::expandToFiles(std::vector<int>& blocks) {

    std::vector<int> out;
    for (int b : blocks) {
        int first, last;
        fileRange(b, first, last);
        for (int i = first; i <= last; i++)
            if (std::find(out.begin(), out.end(), i) == out.end()) out.push_back(i);
    }
    std::sort(out.begin(), out.end());
    blocks = out;

}

bool Tape::deleteBlocks(std::vector<int> blocks) {

    expandToFiles(blocks);

    std::vector<int> order;
    for (int i = 0; i < tapeNumBlocks; i++)
        if (std::find(blocks.begin(), blocks.end(), i) == blocks.end()) order.push_back(i);

    const bool armed = tapeStatus == TAPE_LOADING;
    bool ok = rewriteBlocks(order);
    if (ok) rearm(armed);

    return ok;

}

// Move the blocks before target (tapeNumBlocks: to the end)
bool Tape::moveBlocks(std::vector<int> blocks, int target) {

    expandToFiles(blocks);

    // Not into the middle of a CPC file: before the whole of it
    if (target < tapeNumBlocks) {
        int first, last;
        fileRange(target, first, last);
        target = first;
    }

    std::vector<int> order;
    for (int i = 0; i < target && i < tapeNumBlocks; i++)
        if (std::find(blocks.begin(), blocks.end(), i) == blocks.end()) order.push_back(i);
    for (int b : blocks) order.push_back(b);
    for (int i = target; i < tapeNumBlocks; i++)
        if (std::find(blocks.begin(), blocks.end(), i) == blocks.end()) order.push_back(i);

    const bool armed = tapeStatus == TAPE_LOADING;
    bool ok = rewriteBlocks(order);
    if (ok) rearm(armed);

    return ok;

}

// The name is in the header of every block of the file: each one is
// rewritten, with its first segment's CRC
bool Tape::renameFile(int block, const string& name) {

    int first, last;
    fileRange(block, first, last);

    uint8_t* seg = segBuf;
    bool any = false;

    for (int i = first; i <= last; i++) {

        uint8_t sync;
        if (!recordInfo(i, sync, NULL) || sync != CPC_SYNC_HEADER) continue;

        tape_block_info_t info;
        if (!blockInfo(i, info) || !readBlockData(info, 1, seg, sizeof(segBuf))) return false;

        for (int j = 0; j < 16; j++) seg[j] = j < (int) name.length() ? name[j] : 0;
        const uint16_t crc = ~crc16(seg, CPC_SEGMENT);
        seg[CPC_SEGMENT] = crc >> 8;
        seg[CPC_SEGMENT + 1] = crc & 0xff;

        if (!writeAt(info.dataPos + 1, seg, sizeof(segBuf))) return false;
        any = true;

    }

    return any;

}
