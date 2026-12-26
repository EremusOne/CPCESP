/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

The tape of the CPC, on the shared player of components/TAPE_REM: the cassette
input (PPI port B bit 7), the motor (PPI port C bit 4), the firmware traps
for fast loading and SAVE, and what a CDT block means to the CPC.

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

#ifndef Tape_h
#define Tape_h

#include "tape_rem.h"

// A firmware record as it sits in a CDT data block: the sync byte, 256 byte
// segments each followed by its CRC, and a trailer of ones
#define CPC_SYNC_HEADER 0x2C
#define CPC_SYNC_DATA   0x16
#define CPC_SEGMENT     256

// Load monitor: the tape as the CPU hears it, one bit per audio sample of the
// frame (CPU::tstates >> 7: 624 of them at 31250 Hz), mixed over the AY
#define TAPE_SND_SAMPLES 624
#define TAPE_SND_LEVEL 34  // As ESPectrum's EAR bit (Ports::speaker_values)

// The 64 bytes of a file header record
struct cpc_header_t {
    char name[17];       // Padded with zeros, made a C string
    uint8_t block;       // Block number, from 1
    uint8_t last;        // Not 0 in the last block
    uint8_t type;        // Bits 1-3: 0 BASIC, 1 binary, 2 screen, 3 ASCII; bit 0: protected
    uint16_t length;     // Bytes in this block
    uint16_t address;    // Where this block goes
    uint8_t first;       // Not 0 in the first block
    uint16_t total;      // Bytes in the file
    uint16_t entry;      // Execution address
};

class Tape : public TAPE_REM {

public:

    static void Init();

    // Insert a tape: PLAY is pressed with it, and it runs when the motor does
    static bool Insert(const string& name, const string& path);
    static void EjectTape();
    static void PlayStop();          // The PLAY key of the deck (F6)
    static void Rewind(int block);   // Head to a block, PLAY as it was
    static void machineReset();      // The CPC was reset: the motor is off

    // PPI port C bits 4 (motor) and 5, every write that sets bit 4 or changes
    // it. Returns the value to write: the firmware traps leave the motor alone.
    static uint8_t motorWrite(uint8_t v);
    static bool motorOn;
    // The firmware started the motor to save ("Press REC and PLAY"): the deck
    // records, it does not play, until the motor stops
    static bool recording;

    // PPI port B bit 7 while the tape plays
    static uint8_t earBit();

    // With fast load on, the tape playing: frames as fast as they can go, not
    // at 50 Hz (CPCESP::loop). Not while the program plays sound and does not
    // read the tape: a game that left the motor on with tape still to play
    static bool turbo();

    // What tells a program from a loader (CPCEC's tape_song, and the reads): a
    // write of a tone, noise or volume register that is not 0, with the motor
    // on, lasts TAPE_SONG_FRAMES; a loader reads port B by the thousand a frame,
    // a game a hundred at most (MAME's tapes: 0-131 and 472-2197)
    #define TAPE_SONG_FRAMES 240
    #define TAPE_SONG_READS 300
    static uint8_t songFrames;
    static uint16_t tapeReads;      // Port B reads in the frame, with the tape playing
    static bool programRuns;        // The frame just run: sound, and few reads
    static inline void psgWrite(uint8_t reg, uint8_t v) {
        if (reg < 11 && v && reg != 7) songFrames = TAPE_SONG_FRAMES;
    }

    // Fast load of turbo loaders built on the Spectrum's LD-BYTES (ldBytesTrap).
    // Tests: ldTrapOn off loads them in real time, and ldObserve is told of
    // every call the trap would take (where the routine goes on, the bytes)
    static bool ldTrapOn;
    static void (*ldObserve)(uint16_t exit, uint16_t dest, uint16_t len, bool down);
    static void (*ldReject)(const char* why, uint16_t dest, uint16_t len); // Tests: why a call was left to real time

    // Fast load of turbo loaders that build each byte bit by bit (Speedlock:
    // bitLoopTrap). Tests: bitTrapOn off loads them in real time; bytes
    // stored at once, and bytes whose first 7 bits were given
    static bool bitTrapOn;
    static uint32_t bitTrapBytes;
    static uint32_t bitTrapFeeds;
    static void (*bitObserve)(uint16_t ret, uint32_t stored, bool fed); // Tests: each time it acts

    // Fast load for a CAS READ that started the motor before PLAY was down:
    // lateModel >= 0 while one waits; lateTrap() (once a frame) takes it
    // when PLAY comes and the firmware is waiting for the record
    static int8_t lateModel;
    static void lateTrap();

    // Load monitor (Config::loadMonitor bit 1): the frame just run, for the
    // audio task, or -1 for silence. soundFrameEnd() closes each frame (and
    // ends a recording once the motor has stopped for good).
    static uint8_t sndBuf[2][(TAPE_SND_SAMPLES + 7) / 8];
    static int8_t sndFrame;
    static bool sndOut;              // It is a SAVE going out (audioTask: boosted, as ESPectrum's MicBoost)
    // A SAVE with no tape to take it (none, a CSW, read only) goes out to the
    // audio as the CPC's cassette output (PPI port C bit 5), for a recorder
    // plugged to it: only at 100 % (CPCESP::setSpeed), as the tape would come
    // out faster otherwise
    static bool saveOutOK;
    static void soundFrameEnd();

    // What the browser and the OSD show
    static bool recordInfo(int block, uint8_t& sync, cpc_header_t* hdr);
    static bool recordInfo(const tape_block_info_t& info, uint8_t& sync, cpc_header_t* hdr);
    static string blockRow(int block);
    static bool editable();          // Writable, and no block that points at others
    static string lastSaved;         // File saved last (OSD), "" for none
    static uint32_t savedFrames;     // Frames to keep showing REC after a CAS WRITE with the motor off

    // Editing: on whole CPC files, a CPC file being its header and data
    // records (every 2K block of it)
    static void expandToFiles(std::vector<int>& blocks);
    static bool deleteBlocks(std::vector<int> blocks);
    static bool moveBlocks(std::vector<int> blocks, int target);
    static bool renameFile(int block, const string& name);

private:

    static bool trap(uint8_t model);
    static void ldBytesTrap();
    static void bitLoopTrap();
    static void edgeTiming(uint8_t bit, uint32_t now);
    static int headBlock();
    static bool skipSpinUp(uint8_t model);
    static bool recordStart(uint8_t model);
    static bool trapRead(uint8_t model);
    static bool loadRecord(uint8_t model, uint16_t addr, uint32_t len);
    static void noteLateRead(uint8_t model);
    static bool trapWrite(uint8_t model);
    static bool readRecord(int block, uint8_t sync, uint16_t addr, uint32_t len, bool& isRecord);
    static void rearm(bool armed, bool leadIn = true, uint16_t leadMs = 0);
    static void soundTo(uint32_t pos, uint8_t level);
    static void saveWaitSkip();

};

#endif
