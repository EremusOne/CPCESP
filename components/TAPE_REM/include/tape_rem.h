/*

TAPE_REM, the tape player shared by the RETROESPMachine emulators

Rebuilt from ESPectrum's Tape.cpp / Tape_TZX.cpp:

Copyright (c) 2023-2025 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]
https://github.com/EremusOne/ESPectrum

Based on ZX-ESPectrum-Wiimote
Copyright (c) 2020-2022 David Crespo [dcrespo3d]
https://github.com/dcrespo3d/ZX-ESPectrum-Wiimote

Based on previous work by Ramón Martinez and Jorge Fuertes
https://github.com/rampa069/ZX-ESPectrum

Original project by Pete Todd
https://github.com/retrogubbins/paseVGA

This file includes some contributions from J. Ponteprino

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

// What is here is the tape: files, pulses and blocks. What the machine does
// with it (where the input bit is read, the motor, the ROM traps, what a
// block means) stays in each emulator, which declares
// class Tape : public TAPE_REM and adds its own.

#ifndef TAPE_REM_H
#define TAPE_REM_H

#include <stdio.h>
#include <inttypes.h>
#include <string>
#include <vector>

using namespace std;

// The code that runs on every read of the input bit (Read, and ReadTo at each
// edge), hundreds of times a frame: an emulator defines TAPE_REM_IRAM (ESP32)
// to keep it in IRAM, out of reach of the flash cache misses, which otherwise
// cost more than the code itself. TAPE_REM_HOT marks the emulator's own too.
#if defined(TAPE_REM_IRAM) && defined(ESP_PLATFORM)
#include "esp_attr.h"
#define TAPE_REM_HOT IRAM_ATTR
#else
#define TAPE_REM_HOT
#endif

// Tape file types
#define TAPE_FTYPE_EMPTY 0
#define TAPE_FTYPE_TAP 1
#define TAPE_FTYPE_TZX 2   // TZX and CDT
#define TAPE_FTYPE_CSW 3
#define TAPE_FTYPE_CAS 4   // MSX CAS: data blocks behind 8 byte headers, played as KCS (0x4B)

// Tape status definitions
#define TAPE_STOPPED 0
#define TAPE_LOADING 1

// Tape phases
#define TAPE_PHASE_STOPPED 0
#define TAPE_PHASE_SYNC 1
#define TAPE_PHASE_SYNC1 2
#define TAPE_PHASE_SYNC2 3
#define TAPE_PHASE_DRB 4
#define TAPE_PHASE_PAUSE 5
#define TAPE_PHASE_TAIL 6
#define TAPE_PHASE_DATA1 7
#define TAPE_PHASE_DATA2 8
#define TAPE_PHASE_PURETONE 9
#define TAPE_PHASE_PULSESEQ 10
#define TAPE_PHASE_CSW 11
#define TAPE_PHASE_GDB_PILOTSYNC 12
#define TAPE_PHASE_GDB_DATA 13
#define TAPE_PHASE_TAIL_GDB 14
#define TAPE_PHASE_PAUSE_GDB 15
#define TAPE_PHASE_END 16
#define TAPE_PHASE_LEADIN 17  // Silence before the first block played (Play(true))
#define TAPE_PHASE_KCS_PILOT 18 // Kansas City Standard block (TZX 0x4B, TSX): pilot tone
#define TAPE_PHASE_KCS_DATA 19  // ... and its bits, each made of a number of pulses

#define TAPE_PHASE_TAIL_LEN_GDB 945

// Every length below, and every length in a TZX file, is in T-states of a
// 3.5 MHz Z80: the TZX specification says so whatever the machine. The
// player scales them to the machine's clock (tape_config_t::clkNum/clkDen).

// Standard ROM timings of the Spectrum (TAP files, TZX block 0x10)
#define TAPE_SYNC_LEN 2168 // 620 microseconds for 2168 tStates (48K)
#define TAPE_SYNC1_LEN 667 // 190 microseconds for 667 tStates (48K)
#define TAPE_SYNC2_LEN 735 // 210 microseconds for 735 tStates (48K)

#define TAPE_HDR_LONG 8063   // Header sync lenght in pulses
#define TAPE_HDR_SHORT 3223  // Data sync lenght in pulses

#define TAPE_BIT0_PULSELEN 855 // tstates = 244 ms, lenght of pulse for bit 0
#define TAPE_BIT1_PULSELEN 1710 // tstates = 488 ms, lenght of pulse for bit 1

#define TAPE_PHASE_TAIL_LEN 7000 // 7000 -> 2 ms. (It seems more solid with some loader than 1 ms.)

#define TAPE_BLK_PAUSELEN 3500000UL // 1000 ms. of pause between blocks

// Tape sync phases lenght in microseconds for Rodolfo Guerra ROMs
#define TAPE_SYNC_LEN_RG 1408 // 620 microseconds for 2168 tStates (48K)
#define TAPE_SYNC1_LEN_RG 397 // 190 microseconds for 667 tStates (48K)
#define TAPE_SYNC2_LEN_RG 317 // 210 microseconds for 735 tStates (48K)

#define TAPE_HDR_LONG_RG 4835   // Header sync lenght in pulses
#define TAPE_HDR_SHORT_RG 1930  // Data sync lenght in pulses

#define TAPE_BIT0_PULSELEN_RG 325 // tstates = 244 ms, lenght of pulse for bit 0
#define TAPE_BIT1_PULSELEN_RG 649 // tstates = 488 ms, lenght of pulse for bit 1

#define TAPE_BLK_PAUSELEN_RG 1113000UL // 318 ms.

// The MSX BIOS at 1200 baud (TZX 0x4B, CAS files): a bit 0 is a cycle of
// 1200 Hz (2 pulses), a bit 1 two cycles of 2400 Hz (4 pulses); a byte goes
// as a 0 start bit, 8 data bits from the lowest, and two 1 stop bits. A file
// header block goes after a long header (16000 cycles of 2400 Hz) and the rest
// after a short one (4000), as the BIOS writes them (TAPOON).
#define TAPE_MSX_ZERO 1458        // 3.5 MHz T-states: 1 / 2400 s
#define TAPE_MSX_ONE 729          // 1 / 4800 s
#define TAPE_MSX_LONG_PILOT 32000 // Pulses
#define TAPE_MSX_SHORT_PILOT 8000
#define TAPE_MSX_BITCFG 0x24      // 2 pulses a bit 0, 4 a bit 1
#define TAPE_MSX_BYTECFG 0x54     // A 0 start bit, two 1 stop bits, lowest bit first
#define TAPE_MSX_LONG_SILENCE 2000  // ms of silence before a long header (as openMSX's CAS player)
#define TAPE_MSX_SHORT_SILENCE 1000 // ... before a short one

#define TAPE_LISTING_DIV 16

#define TAPEHIGH 0
#define TAPELOW 1

// Errors reported through tape_config_t::onError
#define TAPE_ERR_OPEN 1     // The file cannot be opened or read
#define TAPE_ERR_FORMAT 2   // Not a TAP, TZX/CDT or CSW file
#define TAPE_ERR_BLOCK 3    // A TZX block the player does not know
#define TAPE_ERR_WRITE 4    // The file cannot be written

struct TZXBlock {
    uint8_t BlockType;
    char FileName[11];
    uint16_t PauseLenght;
    uint32_t BlockLenght;
};

struct Symdef {
    uint8_t SymbolFlags;
    uint16_t* PulseLenghts;
};

struct Prle {
    uint8_t Symbol;
    uint16_t Repetitions;
};

class TapeBlock {
public:
    uint32_t StartPosition; // File offset of every tape_config_t::listingEvery-th block
};

// A block as it sits in the file
struct tape_block_info_t {
    uint8_t id;           // TZX block id; TAP blocks and the CSW file come as 0x10 and 0x18
    uint32_t pos;         // Offset of the block in the file (TZX: its id byte)
    uint32_t len;         // Bytes the block takes in the file
    uint32_t dataPos;     // Data bytes of blocks 0x10, 0x11 and 0x14 and of TAP blocks
    uint32_t dataLen;     // (0 for the rest)
    uint16_t pause;       // Pause after the block, in ms
};

// Kansas City Standard block (0x4B, from TSX), in T-states of 3.5 MHz
struct tape_kcs_t {
    uint16_t pause;       // ms
    uint16_t pilot;       // Pilot pulse
    uint16_t pilotPulses;
    uint16_t zero;        // Pulse of a bit 0
    uint16_t one;         // Pulse of a bit 1
    uint8_t bitCfg;       // Bits 7-4: pulses of a bit 0, 3-0: of a bit 1 (0: 16)
    uint8_t byteCfg;      // Bits 7-6: leading bits, 5: their value, 4-3: trailing
                          // bits, 2: their value, 0: highest bit first
};

// Turbo speed data block (0x11), in T-states of 3.5 MHz
struct tape_turbo_t {
    uint16_t pilot;       // Pilot pulse
    uint16_t sync1;
    uint16_t sync2;
    uint16_t zero;        // Bit 0 pulse
    uint16_t one;         // Bit 1 pulse
    uint16_t pilotPulses;
    uint8_t usedBits;     // Bits used in the last byte
    uint16_t pause;       // ms
};

struct tape_config_t {
    // Machine T-states since power on, never going back: the time base
    uint64_t (*clock)() = nullptr;
    // Machine T-states per 3.5 MHz T-state, as a fraction: 1/1 on the
    // Spectrum, 8/7 on the CPC (4 MHz)
    uint32_t clkNum = 1;
    uint32_t clkDen = 1;
    // Absolute path of a scratch folder, created if needed; "" if it cannot be
    std::string (*tmpDir)() = nullptr;
    // Inflate len bytes of a zlib stream from src (at its current position)
    // into dst, for CSW Z-RLE data, checked against the stream's Adler-32,
    // which goes to adler: the copy written is read back and checked with it.
    // Without it, Z-RLE is refused.
    bool (*inflate)(FILE* src, long len, FILE* dst, uint32_t* adler) = nullptr;
    // Silence before the block a tape starts playing from with Play(true), in
    // ms. A CDT made from files starts right with a leader, and the CPC's
    // firmware does not listen until the motor is up to speed: CPCEC adds
    // 2000 ms when a tape is opened, rewound or moved through. 0: none.
    uint16_t leadInMs = 0;
    // Pauses before a TZX/CDT's first block with signal, when it plays from
    // the start: passed by, and the lead-in (at least leadInMs) stands for
    // them. Most CDTs open with seconds of the cassette's blank leader (12 s
    // in half of MAME's CPC set, up to 65); nothing on the tape is loaded yet
    // to time it, and the CPC's firmware only waits for the leader. Silences
    // further on are kept: a loader may be timing those.
    bool skipLeadPauses = false;
    // TZX block 0x20 with no length, "stop the tape": PLAY pops up. It stands
    // for the tape inlay's "stop the tape" on machines with no motor control
    // (the Spectrum). Where the machine runs the motor (the CPC), the program
    // has already stopped it there, and the block would only stop the next
    // load: false passes it by, as an information block.
    bool stopBlocks = true;
    // The deck's motor (Motor()): a real tape does not stop dead when the
    // relay cuts the motor, nor run at speed the moment it closes. In ms:
    // motorStopMs, the tape goes on after the motor stops (and a cut shorter
    // than that does not stop it at all); motorStartMs, it stays still after
    // the motor starts; motorDeafMs, after a start the input reads nothing
    // while the tape already runs (CPCEC's "deaf" tape, which it says Opera
    // Soft tapes need). 0: none, the tape follows the motor at once.
    uint16_t motorStartMs = 0;
    uint16_t motorStopMs = 0;
    uint16_t motorDeafMs = 0;
    // The relay moves only for what lasts this long, in ms, either way: a
    // program whose keyboard scan writes port C with the motor bit set, and a
    // mode write clears it microseconds later (Nightbreed, Predator, Run the
    // Gauntlet...), neither starts the tape nor keeps it running; nor does
    // such a cut stop it. What lasts counts from when it began, so a load runs
    // as without it; and a start a read of the tape hears counts at once.
    // 0: none, every change of the motor counts.
    uint16_t motorGlitchMs = 0;
    // Where a block starts is kept for one block in so many, 4 bytes each; to
    // find the others, the headers after it are read from the card. 1 keeps
    // them all: a block browser that lists any block in one seek.
    uint8_t listingEvery = TAPE_LISTING_DIV;
    // Something went wrong (TAPE_ERR_*): the emulator says it its own way
    void (*onError)(int err) = nullptr;
};

class TAPE_REM {

public:

    static void init(const tape_config_t& config);

    // Tape
    static FILE *tape;
    static FILE *cswBlock;
    static string tapeFileName;
    static string tapeFilePath;
    static int tapeFileType;
    static uint8_t tapeEarBit;
    static uint8_t tapeStatus;
    static bool tapePaused;       // Clock frozen: the motor is off
    static int tapeCurBlock;
    static int tapeNumBlocks;
    static uint32_t tapebufByteCount;
    static uint32_t tapePlayOffset;
    static size_t tapeFileSize;
    static bool tapeIsReadOnly;
    static uint8_t tapePhase;

    static std::vector<TapeBlock> TapeListing;

    // Spectrum only: ROM set timings, and the 48K for block 0x2A
    static bool timingRG;
    static bool is48K;
    static double tapeCompensation;

    // Open a tape (TAP, TZX/CDT/TSX, CSW or CAS: told by its content, not by
    // its extension). Writable files are opened for update. False on error.
    static bool Open(const string& name, const string& path);
    static void Eject();
    static bool rescan(); // The file changed under the player: read its blocks again
    static bool reopen(long pos); // The file opened anew, at pos: after a read error

    // leadIn: silence first, leadMs or else tape_config_t::leadInMs
    static void Play(bool leadIn = false, uint16_t leadMs = 0);
    static void Stop();
    // The tape's clock stops and goes on where it was, at once
    static void Pause();
    static void Resume();
    // The deck's motor: Pause / Resume with the motor's inertia (tape_config_t)
    static void Motor(bool on);
    // Once a frame: what the motor did, taken now even with no read of the
    // tape (a program that stops the motor may never read it again, and till
    // then the tape would go on playing: fast load, the load monitor, the
    // counter). Each change at the time it was due, as a read would
    static void motorPoll();
    // The motor off and the tape still at once, the relay with it (the machine
    // was reset)
    static void motorOff() { motorWanted = motorEff = motorUnsure = false; Pause(); }
    static bool deaf();       // Just started: the input reads nothing yet
    static void setMotorInertia(uint16_t startMs, uint16_t stopMs, uint16_t deafMs);

    // Bring the signal up to the machine's clock. Cheap when no edge is due.
    static void Read();
    // The same at machine T-state t (cfg.clock()), for an emulator that has
    // the clock at hand, and the test of its shortcut, inline: true when a
    // read at t changes nothing (no edge due, nothing else changed since a read
    // worked it out), so that the call can be spared. Most reads are such.
    static void ReadAt(uint64_t t);
    static inline bool readIdle(uint64_t t) {
        return t < dueAt && t >= dueFrom && tapeStart == dueStart && tapeNext == dueNext && !motorPend && !motorUnsure && !tapePaused;
    }

    // Blocks
    static uint32_t CalcBlockPos(int block);
    static uint32_t CalcTapBlockPos(int block);
    static uint32_t CalcTZXBlockPos(int block);
    static bool blockInfo(int block, tape_block_info_t& info);
    // How the bytes of a KCS block (0x4B, or a CAS block) are sent
    static bool kcsInfo(const tape_block_info_t& info, tape_kcs_t& kcs);
    // The pilot a CAS block plays with: long before a file header (its first
    // 10 bytes all 0xD0, 0xD3 or 0xEA), short before anything else
    static bool casLongHeader(const tape_block_info_t& info);
    static bool readBlockData(const tape_block_info_t& info, uint32_t offset, uint8_t* buf, uint32_t len);
    // T-states of 3.5 MHz the data of a block (0x10, 0x11, 0x14, TAP) takes
    // to play from byte `from` to its end: what is still to come when a loader
    // stops reading there. 0 if there is nothing left or it cannot be read.
    static uint32_t dataTime(const tape_block_info_t& info, uint32_t from);

    // Fast load of loaders that build each byte bit by bit (the CPC's
    // Speedlock): the bits come from the block's data, not timed. With the
    // head in the first pulse of a data bit (dataBitStart(): dataBitIndex()
    // of the byte at the head, 0 its first; dataBitsAfter() more bits in the
    // block), peekBytes reads up to n bytes of the block, from the one `from`
    // after the head's, without moving it, and skipDataBits moves it n bits
    // on (across bytes), to the first pulse of the bit it lands at: an even
    // number of edges, the level as it is. The time into that pulse is for
    // the caller to set (setPulseElapsed: false, the pulse is shorter), from
    // where the edges are: the time the head has been in its pulse
    // (pulseElapsed, clockNow() units), the place in its byte (0-15) of the
    // edge that began that pulse (dataEdgePlace, -1 out of a block's bits),
    // and a bit's pulse (bitPulse).
    static bool dataBitStart() {
        return tapeStatus == TAPE_LOADING && !tapePaused && tapePhase == TAPE_PHASE_DATA1 && tapeBitMask;
    }
    static uint8_t dataBitIndex() { return __builtin_clz((unsigned) tapeBitMask) - (8 * sizeof(unsigned) - 8); }
    static uint32_t dataBitsAfter();
    static uint32_t peekBytes(uint8_t* buf, uint32_t from, uint32_t n);
    static bool skipDataBits(uint32_t n);
    static uint64_t pulseElapsed() { return clockNow() - tapeStart; }
    static int8_t dataEdgePlace();
    static uint64_t bitPulse(bool one) { return (uint64_t) (one ? tapeBit1PulseLen : tapeBit0PulseLen) * cfg.clkNum; }
    static bool setPulseElapsed(uint64_t e);

    // Where the head is, in bytes of the file: while playing, how far it has
    // got; stopped, the start of the block PLAY would start from. Progress
    // for the OSD: one measure whatever the state, and it never moves the file.
    static uint32_t position();

    // Writing and editing. These close and reopen the tape where needed.
    static bool createEmpty(const string& fname);           // An empty TZX
    static bool appendTurboBlock(const tape_turbo_t& t, const uint8_t* data, uint32_t len);
    static bool appendPause(uint16_t ms);                   // A pause block (0x20), ms > 0
    static bool appendKCSBlock(const tape_kcs_t& k, const uint8_t* data, uint32_t len); // 0x4B
    static bool appendCASBlock(const uint8_t* data, uint32_t len); // CAS: header (aligned to 8) and data
    static bool rewriteBlocks(const std::vector<int>& order); // Keep only these blocks, in this order
    static bool writeAt(uint32_t pos, const uint8_t* data, uint32_t len);

protected:

    static tape_config_t cfg;

    static uint64_t clockNow() { return cfg.clock ? cfg.clock() * cfg.clkDen : 0; }
    // ms in clockNow() units: 3500 T-states of 3.5 MHz, x clkNum
    static uint64_t msToClock(uint16_t ms) { return (uint64_t) ms * 3500 * cfg.clkNum; }
    static int listEvery() { return cfg.listingEvery ? cfg.listingEvery : 1; }
    static void error(int err) { if (cfg.onError) cfg.onError(err); }
    static void endOfTape();
    static int firstSignalBlock(); // skipLeadPauses: where a TZX's signal starts

    static void (*GetBlock)();

    static void TAP_setBlockTimings();
    static void TAP_Open();
    static void TAP_GetBlock();
    static bool TZX_Open();
    static void TZX_GetBlock();
    static void TZX_BlockLen(TZXBlock &blockdata);
    static bool CSW_Open();
    static void CSW_GetBlock();
    static bool CAS_Open();
    static void CAS_GetBlock();
    static uint32_t CalcCASBlockEnd(int block);

    static int inflateCSW(int blocknumber, long startPos, long data_length);
    static string cswTmpName(int blocknumber);
    static void deleteCswTmp();

    // Cold helpers of Read()
    static void applySymbolFlags();
    static void nextBlockOrTail();
    static void updateEndBitMask();
    static void readGDBSymbolFromStream();
    static void freeSymDefTableEntries(uint16_t count);
    static void Read_CSW();
    static void Read_GDB_PilotSync();
    static void Read_GDB_Data();
    static void Read_KCS_Pilot();
    static void Read_KCS();
    static void kcsSetup(const tape_kcs_t& k);
    static void kcsBitStart();

    // Tape timing values
    static uint16_t tapeSyncLen;
    static uint16_t tapeSync1Len;
    static uint16_t tapeSync2Len;
    static uint16_t tapeBit0PulseLen; // lenght of pulse for bit 0
    static uint16_t tapeBit1PulseLen; // lenght of pulse for bit 1
    static uint16_t tapeHdrLong;  // Header sync lenght in pulses
    static uint16_t tapeHdrShort; // Data sync lenght in pulses
    static uint32_t tapeBlkPauseLen;
    static uint8_t tapeLastByteUsedBits;
    static uint8_t tapeEndBitMask;
    static uint32_t tapeNext;

    static uint8_t tapeCurByte;
    static uint64_t tapeStart;    // Machine T-states x clkDen
    // Read()'s shortcut: the machine's T-state the next edge is due at, and
    // the tapeStart and tapeNext it was worked out from (it holds while they
    // stay and the clock is between dueFrom and dueAt)
    static uint64_t dueAt, dueFrom, dueStart;
    static uint32_t dueNext;
    static uint64_t tapePausedAt; // Same units

    // Motor inertia: a stop (motorDueOn false) or a start due at motorDue
    static bool motorPend;
    static bool motorDueOn;
    static uint64_t motorDue;
    // The relay (motorGlitchMs): the motor as the machine set it last, since
    // motorRawAt; as the relay has it; and whether they differ, not settled yet
    static bool motorWanted;
    static bool motorEff;
    static bool motorUnsure;
    static uint64_t motorRawAt;
    static void relay(bool on, uint64_t at, uint64_t now);
    static void relaySettle(uint64_t now, bool heard);
    static uint64_t deafUntil;
    static void motorSettle(uint64_t now);
    static void ReadTo(uint64_t now);
    static uint16_t tapeHdrPulses;
    static uint32_t tapeBlockLen;
    static uint8_t tapeBitMask;

    static uint16_t nLoops;
    static uint16_t loopStart;
    static uint32_t loop_tapeBlockLen;
    static uint32_t loop_tapebufByteCount;
    static bool loop_first;

    static uint16_t callSeq;
    static int callBlock;

    static int CSW_SampleRate;
    static int CSW_PulseLenght;
    static uint8_t CSW_CompressionType;
    static uint32_t CSW_StoredPulses;
    static uint32_t CSW_DataPos;      // CSW file: first byte of the pulses
    static uint8_t CSW_Polarity;      // CSW file: level of the first pulse
    // Z-RLE: the pulses come from an inflated copy (cswBlock). Where its
    // compressed data sits, from tapePlayOffset, and the copy's size, so that
    // position() moves through the tape as the copy is read.
    static uint32_t cswZStart, cswZLen, cswZSize;
    static FILE* openCswCopy(int block, uint32_t start, uint32_t len);
    static uint32_t fileAdler32(const string& fname);

    // The block's own start, kept during the lead-in silence
    static int posBlock;          // position(): block whose start is cached, -1 none
    static uint32_t posStart;

    static uint8_t leadPhase;
    static uint32_t leadNext;
    static uint8_t leadEar;

    // KCS vars: pulses of a bit 0 and of a bit 1, the framing of a byte, and
    // where the player is: the bit of the byte's frame and its pulses to go
    static uint8_t kcsZeroPulses;
    static uint8_t kcsOnePulses;
    static uint8_t kcsLead;
    static uint8_t kcsTrail;
    static uint8_t kcsFrameBits;
    static bool kcsLeadVal;
    static bool kcsTrailVal;
    static bool kcsMsb;
    static uint8_t kcsBit;
    static uint8_t kcsPulses;

    // GDB vars
    static uint32_t totp;
    static uint8_t npp;
    static uint16_t asp;
    static uint32_t totd;
    static uint8_t npd;
    static uint16_t asd;
    static uint32_t curGDBSymbol;
    static uint8_t curGDBPulse;
    static uint8_t GDBsymbol;
    static uint8_t nb;
    static uint8_t curBit;
    static bool GDBEnd;
    static Symdef* SymDefTable;

};

// A read that failed: logged and, on the tape, tried again on the file opened
// anew. The byte, or 0xFF.
uint8_t tapeReadFailed(FILE *f);

static inline uint8_t tapeReadByte(FILE *f)
{
    uint8_t result;
    if (__builtin_expect(fread(&result, 1, 1, f) != 1, 0)) return tapeReadFailed(f);
    return result;
}

#endif
