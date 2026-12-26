/*

TAPE_REM, the tape player shared by the RETROESPMachine emulators

Rebuilt from ESPectrum's Tape.cpp:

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

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <dirent.h>
#include "tape_rem.h"

tape_config_t TAPE_REM::cfg;

FILE *TAPE_REM::tape = NULL;
FILE *TAPE_REM::cswBlock = NULL;
string TAPE_REM::tapeFileName = "none";
string TAPE_REM::tapeFilePath = "none";
int TAPE_REM::tapeFileType = TAPE_FTYPE_EMPTY;
uint8_t TAPE_REM::tapeStatus = TAPE_STOPPED;
bool TAPE_REM::tapePaused = false;
uint8_t TAPE_REM::tapeEarBit = TAPEHIGH;
std::vector<TapeBlock> TAPE_REM::TapeListing;
int TAPE_REM::tapeCurBlock = 0;
int TAPE_REM::tapeNumBlocks = 0;
uint32_t TAPE_REM::tapebufByteCount;
uint32_t TAPE_REM::tapePlayOffset;
size_t TAPE_REM::tapeFileSize;
bool TAPE_REM::tapeIsReadOnly = false;

bool TAPE_REM::timingRG = false;
bool TAPE_REM::is48K = false;
double TAPE_REM::tapeCompensation = 1;

// Tape timing values
uint16_t TAPE_REM::tapeSyncLen;
uint16_t TAPE_REM::tapeSync1Len;
uint16_t TAPE_REM::tapeSync2Len;
uint16_t TAPE_REM::tapeBit0PulseLen; // lenght of pulse for bit 0
uint16_t TAPE_REM::tapeBit1PulseLen; // lenght of pulse for bit 1
uint16_t TAPE_REM::tapeHdrLong;  // Header sync lenght in pulses
uint16_t TAPE_REM::tapeHdrShort; // Data sync lenght in pulses
uint32_t TAPE_REM::tapeBlkPauseLen;
uint32_t TAPE_REM::tapeNext;
uint8_t TAPE_REM::tapeLastByteUsedBits = 8;
uint8_t TAPE_REM::tapeEndBitMask;

uint8_t TAPE_REM::tapePhase = TAPE_PHASE_STOPPED;

uint8_t TAPE_REM::tapeCurByte;
uint64_t TAPE_REM::tapeStart;
uint64_t TAPE_REM::dueAt = 0, TAPE_REM::dueFrom = 1, TAPE_REM::dueStart = 0;
uint32_t TAPE_REM::dueNext = 0;
uint64_t TAPE_REM::tapePausedAt;
bool TAPE_REM::motorPend = false;
bool TAPE_REM::motorWanted = false;
bool TAPE_REM::motorEff = false;
bool TAPE_REM::motorUnsure = false;
uint64_t TAPE_REM::motorRawAt = 0;
bool TAPE_REM::motorDueOn = false;
uint64_t TAPE_REM::motorDue = 0;
uint64_t TAPE_REM::deafUntil = 0;
uint16_t TAPE_REM::tapeHdrPulses;
uint32_t TAPE_REM::tapeBlockLen;
uint8_t TAPE_REM::tapeBitMask;

uint16_t TAPE_REM::nLoops;
uint16_t TAPE_REM::loopStart;
uint32_t TAPE_REM::loop_tapeBlockLen;
uint32_t TAPE_REM::loop_tapebufByteCount;
bool TAPE_REM::loop_first = false;

uint16_t TAPE_REM::callSeq = 0;
int TAPE_REM::callBlock;

int TAPE_REM::CSW_SampleRate;
int TAPE_REM::CSW_PulseLenght;
uint8_t TAPE_REM::CSW_CompressionType;
uint32_t TAPE_REM::CSW_StoredPulses;
uint32_t TAPE_REM::CSW_DataPos;
uint8_t TAPE_REM::CSW_Polarity;
uint32_t TAPE_REM::cswZStart;
uint32_t TAPE_REM::cswZLen;
uint32_t TAPE_REM::cswZSize = 0;

int TAPE_REM::posBlock = -1;
uint32_t TAPE_REM::posStart;

uint8_t TAPE_REM::leadPhase;
uint32_t TAPE_REM::leadNext;
uint8_t TAPE_REM::leadEar;

// KCS vars
uint8_t TAPE_REM::kcsZeroPulses;
uint8_t TAPE_REM::kcsOnePulses;
uint8_t TAPE_REM::kcsLead;
uint8_t TAPE_REM::kcsTrail;
uint8_t TAPE_REM::kcsFrameBits;
bool TAPE_REM::kcsLeadVal;
bool TAPE_REM::kcsTrailVal;
bool TAPE_REM::kcsMsb;
uint8_t TAPE_REM::kcsBit;
uint8_t TAPE_REM::kcsPulses;

// The 8 bytes before every block of an MSX CAS file, at a multiple of 8
static const uint8_t CAS_HEADER[8] = { 0x1F, 0xA6, 0xDE, 0xBA, 0xCC, 0x13, 0x7D, 0x74 };

 // GDB vars
uint32_t TAPE_REM::totp;
uint8_t TAPE_REM::npp;
uint16_t TAPE_REM::asp;
uint32_t TAPE_REM::totd;
uint8_t TAPE_REM::npd;
uint16_t TAPE_REM::asd;
uint32_t TAPE_REM::curGDBSymbol;
uint8_t TAPE_REM::curGDBPulse;
uint8_t TAPE_REM::GDBsymbol;
uint8_t TAPE_REM::nb;
uint8_t TAPE_REM::curBit;
bool TAPE_REM::GDBEnd = false;
Symdef* TAPE_REM::SymDefTable;

void (*TAPE_REM::GetBlock)() = &TAPE_REM::TAP_GetBlock;

void TAPE_REM::init(const tape_config_t& config) {

    cfg = config;
    if (cfg.clkNum == 0) cfg.clkNum = 1;
    if (cfg.clkDen == 0) cfg.clkDen = 1;

    tape = NULL;
    cswBlock = NULL;
    tapeFileType = TAPE_FTYPE_EMPTY;
    tapeStatus = TAPE_STOPPED;
    tapePhase = TAPE_PHASE_STOPPED;
    tapePaused = false;

}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Files
////////////////////////////////////////////////////////////////////////////////////////////////////

static int readFails = 0;  // Logged since the tape was opened
static int reopenFails = 0; // Reopens in a row that did not help

// Where the stream is, also after a read error. ftell asks the file, and FatFs
// refuses everything on a file that had an error; newlib still knows how far
// it had read.
static long streamPos(FILE *f) {
    long pos = ftell(f);
#ifdef __NEWLIB__
    if (pos < 0) pos = f->_offset - f->_r;
#endif
    return pos;
}

// A read from the tape that failed. An error on an open file sticks in FatFs
// until the file is closed, and every read after it gives 0xFF: the tape plays
// on as a steady tone and the listing finds nothing. So the tape is opened
// again, at the same place, and the read is tried once more.
uint8_t tapeReadFailed(FILE *f) {

    // The end of the file, not an error: the player reads a byte past the last
    // block when a tape ends
    if (feof(f) && !ferror(f)) return 0xff;

    const int err = errno;
    const long pos = streamPos(f);

    if (readFails < 8) {
        readFails++;
        printf("TAPE read failed (%s): block %d, at %ld of %u, eof %d err %d errno %d\n",
               f == TAPE_REM::tape ? "tape" : "other", TAPE_REM::tapeCurBlock, pos, (unsigned) TAPE_REM::tapeFileSize,
               feof(f), ferror(f), err);
    }

    if (f != TAPE_REM::tape || pos < 0 || reopenFails >= 4) return 0xff;

    uint8_t result;
    if (TAPE_REM::reopen(pos) && fread(&result, 1, 1, TAPE_REM::tape) == 1) {
        printf("TAPE reopened at %ld\n", pos);
        reopenFails = 0;
        return result;
    }

    reopenFails++;
    return 0xff;

}

// The tape's file, opened again at pos. The old handle goes only once the new
// one is there.
bool TAPE_REM::reopen(long pos) {

    FILE *f = fopen((tapeFilePath + tapeFileName).c_str(), tapeIsReadOnly ? "rb" : "rb+");
    if (f == NULL) return false;

    if (fseek(f, pos, SEEK_SET) != 0) {
        fclose(f);
        return false;
    }

    fclose(tape);
    tape = f;

    return true;

}

// Open a tape file. What it is comes from its first bytes: a TZX/CDT and a CSW
// say so in their header; anything else is taken as a TAP.
bool TAPE_REM::Open(const string& name, const string& path) {

    Eject();

    readFails = 0;
    reopenFails = 0;

    string fname = path + name;

    tapeIsReadOnly = access(fname.c_str(), W_OK) != 0;
    tape = fopen(fname.c_str(), tapeIsReadOnly ? "rb" : "rb+");
    if (tape == NULL) {
        error(TAPE_ERR_OPEN);
        return false;
    }

    fseek(tape, 0, SEEK_END);
    tapeFileSize = ftell(tape);
    rewind(tape);

    char hdr[23] = { 0 };
    size_t n = fread(hdr, 1, sizeof(hdr), tape);
    rewind(tape);

    tapeFilePath = path;
    tapeFileName = name;

    posBlock = -1;

    bool ok;
    if (n >= 8 && memcmp(hdr, "ZXTape!\x1a", 8) == 0)
        ok = TZX_Open();
    else if (n == sizeof(hdr) && memcmp(hdr, "Compressed Square Wave\x1a", sizeof(hdr)) == 0)
        ok = CSW_Open();
    else if (n >= 8 && memcmp(hdr, CAS_HEADER, 8) == 0)
        ok = CAS_Open();
    else {
        TAP_Open();
        ok = true;
    }

    if (!ok) {
        fclose(tape);
        tape = NULL;
        tapeFileType = TAPE_FTYPE_EMPTY;
        tapeFilePath = "none";
        tapeFileName = "none";
        TapeListing.clear();
        std::vector<TapeBlock>().swap(TapeListing);
        tapeNumBlocks = 0;
        return false;
    }

    tapeCurBlock = 0;
    rewind(tape);

    return true;

}

void TAPE_REM::Eject() {

    Stop();

    if (tape != NULL) {
        fclose(tape);
        tape = NULL;
    }

    if (cswBlock != NULL) {
        fclose(cswBlock);
        cswBlock = NULL;
    }

    tapeFileType = TAPE_FTYPE_EMPTY;
    tapeFileName = "none";
    tapeFilePath = "none";

    TapeListing.clear();
    std::vector<TapeBlock>().swap(TapeListing);
    tapeNumBlocks = 0;
    tapeCurBlock = 0;

}

// Read the blocks again after the file changed: the block under the head is
// kept if it is still there, and a tape that was playing starts again from it
bool TAPE_REM::rescan() {

    if (tape == NULL) return false;

    const int block = tapeCurBlock;
    const bool playing = tapeStatus == TAPE_LOADING;

    Stop();

    fflush(tape);
    fseek(tape, 0, SEEK_END);
    tapeFileSize = ftell(tape);
    rewind(tape);

    posBlock = -1;

    bool ok = true;
    switch (tapeFileType) {
        case TAPE_FTYPE_TAP: TAP_Open(); break;
        case TAPE_FTYPE_TZX: ok = TZX_Open(); break;
        case TAPE_FTYPE_CSW: ok = CSW_Open(); break;
        case TAPE_FTYPE_CAS: ok = CAS_Open(); break;
    }

    tapeCurBlock = block < tapeNumBlocks ? block : 0;
    rewind(tape);

    if (ok && playing) Play();

    return ok;

}

////////////////////////////////////////////////////////////////////////////////////////////////////
// TAP
////////////////////////////////////////////////////////////////////////////////////////////////////

void TAPE_REM::TAP_setBlockTimings() {

    // Set tape timing values
    if (timingRG) {

        tapeSyncLen = TAPE_SYNC_LEN_RG;
        tapeSync1Len = TAPE_SYNC1_LEN_RG;
        tapeSync2Len = TAPE_SYNC2_LEN_RG;
        tapeBit0PulseLen = TAPE_BIT0_PULSELEN_RG;
        tapeBit1PulseLen = TAPE_BIT1_PULSELEN_RG;
        tapeHdrLong = TAPE_HDR_LONG_RG;
        tapeHdrShort = TAPE_HDR_SHORT_RG;
        tapeBlkPauseLen = TAPE_BLK_PAUSELEN_RG;

    } else {

        tapeSyncLen = TAPE_SYNC_LEN;
        tapeSync1Len = TAPE_SYNC1_LEN;
        tapeSync2Len = TAPE_SYNC2_LEN;
        tapeBit0PulseLen = TAPE_BIT0_PULSELEN;
        tapeBit1PulseLen = TAPE_BIT1_PULSELEN;
        tapeHdrLong = TAPE_HDR_LONG;
        tapeHdrShort = TAPE_HDR_SHORT;
        tapeBlkPauseLen = TAPE_BLK_PAUSELEN;

    }

    tapeSyncLen *= tapeCompensation;
    tapeSync1Len *= tapeCompensation;
    tapeSync2Len *= tapeCompensation;
    tapeBit0PulseLen *= tapeCompensation;
    tapeBit1PulseLen *= tapeCompensation;
    tapeBlkPauseLen *= tapeCompensation;

}

void TAPE_REM::TAP_Open() {

    TapeListing.clear(); // Clear TapeListing vector
    std::vector<TapeBlock>().swap(TapeListing); // free memory

    int tapeListIndex = 0;
    uint32_t tapeContentIndex = 0;
    TapeBlock block;

    while (tapeContentIndex + 2 <= tapeFileSize) {

        fseek(tape, tapeContentIndex, SEEK_SET);
        uint16_t tapeBlkLen = tapeReadByte(tape) | (tapeReadByte(tape) << 8);

        if (tapeListIndex % listEvery() == 0) {
            block.StartPosition = tapeContentIndex;
            TapeListing.push_back(block);
        }

        tapeListIndex++;
        tapeContentIndex += tapeBlkLen + 2;

    }

    tapeCurBlock = 0;
    tapeNumBlocks = tapeListIndex;

    rewind(tape);

    tapeFileType = TAPE_FTYPE_TAP;

    TAP_setBlockTimings();

}

uint32_t TAPE_REM::CalcTapBlockPos(int block) {

    if (TapeListing.empty()) return 0;

    int TapeBlockRest = block % listEvery();
    int CurrentPos = TapeListing[block / listEvery()].StartPosition;

    fseek(tape,CurrentPos,SEEK_SET);

    while (TapeBlockRest-- != 0) {
        uint16_t tapeBlkLen=(tapeReadByte(tape) | (tapeReadByte(tape) << 8));
        fseek(tape,tapeBlkLen,SEEK_CUR);
        CurrentPos += tapeBlkLen + 2;
    }

    return CurrentPos;

}

void TAPE_REM::TAP_GetBlock() {

    // Check end of tape
    if (tapeCurBlock >= tapeNumBlocks) {
        endOfTape();
        return;
    }

    // Get block len and first byte of block
    tapeBlockLen += (tapeCurByte | (tapeReadByte(tape) << 8)) + 2;
    tapeCurByte = tapeReadByte(tape);
    tapebufByteCount += 2;

    // Set sync phase values
    tapePhase=TAPE_PHASE_SYNC;
    tapeNext=tapeSyncLen;
    if (tapeCurByte) tapeHdrPulses=tapeHdrShort; else tapeHdrPulses=tapeHdrLong;

}

////////////////////////////////////////////////////////////////////////////////////////////////////
// MSX CAS file: the data blocks of the tape, each behind an 8 byte header at a
// multiple of 8, with no timing at all. They play as the BIOS writes them: KCS
// at 1200 baud, after a long or a short header and a silence (as openMSX).
////////////////////////////////////////////////////////////////////////////////////////////////////

// Every block's start is kept: a CAS has no lengths to walk from one to the next
bool TAPE_REM::CAS_Open() {

    TapeListing.clear();
    std::vector<TapeBlock>().swap(TapeListing);

    static uint8_t buf[512];
    TapeBlock block;
    uint32_t pos = 0;

    rewind(tape);
    for (;;) {
        const size_t n = fread(buf, 1, sizeof(buf), tape);
        for (size_t i = 0; i + 8 <= n; i += 8)
            if (memcmp(buf + i, CAS_HEADER, 8) == 0) {
                block.StartPosition = pos + i;
                TapeListing.push_back(block);
            }
        pos += n;
        if (n < sizeof(buf)) break;
    }

    tapeCurBlock = 0;
    tapeNumBlocks = TapeListing.size();
    tapeFileType = TAPE_FTYPE_CAS;

    rewind(tape);

    return tapeNumBlocks > 0;

}

// Where a CAS block ends: the next one's header, or the end of the file
uint32_t TAPE_REM::CalcCASBlockEnd(int block) {
    return block + 1 < tapeNumBlocks ? TapeListing[block + 1].StartPosition : tapeFileSize;
}

void TAPE_REM::CAS_GetBlock() {

    if (tapeCurBlock >= tapeNumBlocks) {
        endOfTape();
        return;
    }

    tape_block_info_t info;
    tape_kcs_t k;
    if (!blockInfo(tapeCurBlock, info) || !kcsInfo(info, k)) {
        endOfTape();
        return;
    }

    // The counts, from where PLAY started, as the TZX blocks keep them
    fseek(tape, info.dataPos, SEEK_SET);
    tapebufByteCount = info.dataPos - tapePlayOffset;
    tapeBlockLen = info.pos + info.len - tapePlayOffset;

    tapeCurByte = tapeReadByte(tape);
    kcsSetup(k);

}

////////////////////////////////////////////////////////////////////////////////////////////////////
// CSW file: a single block of pulses
////////////////////////////////////////////////////////////////////////////////////////////////////

bool TAPE_REM::CSW_Open() {

    TapeListing.clear();
    std::vector<TapeBlock>().swap(TapeListing);
    tapeNumBlocks = 0;

    deleteCswTmp();

    fseek(tape, 0x17, SEEK_SET);
    uint8_t major = tapeReadByte(tape);
    tapeReadByte(tape); // Minor

    uint32_t rate;
    uint8_t flags;

    if (major == 1) {
        rate = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
        CSW_CompressionType = tapeReadByte(tape);
        flags = tapeReadByte(tape);
        CSW_DataPos = 0x20;
    } else if (major == 2) {
        rate = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
        CSW_StoredPulses = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
        CSW_CompressionType = tapeReadByte(tape);
        flags = tapeReadByte(tape);
        uint8_t extLen = tapeReadByte(tape);
        CSW_DataPos = 0x34 + extLen;
    } else {
        error(TAPE_ERR_FORMAT);
        return false;
    }

    if (rate == 0 || CSW_DataPos >= tapeFileSize || (CSW_CompressionType != 1 && CSW_CompressionType != 2)) {
        error(TAPE_ERR_FORMAT);
        return false;
    }

    CSW_SampleRate = 3500000 / rate; // Sample rate (hz) converted to t-states per sample
    CSW_SampleRate *= tapeCompensation;
    CSW_Polarity = flags & 1;

    if (CSW_CompressionType == 2 && inflateCSW(0, CSW_DataPos, tapeFileSize - CSW_DataPos) != EXIT_SUCCESS) {
        error(TAPE_ERR_FORMAT);
        return false;
    }

    TapeBlock block;
    block.StartPosition = 0;
    TapeListing.push_back(block);
    tapeNumBlocks = 1;
    tapeCurBlock = 0;

    tapeFileType = TAPE_FTYPE_CSW;

    rewind(tape);

    return true;

}

void TAPE_REM::CSW_GetBlock() {

    if (tapeCurBlock >= tapeNumBlocks) {
        tapePhase = TAPE_PHASE_END;
        tapeNext = TAPE_PHASE_TAIL_LEN;
        return;
    }

    tapeEarBit = CSW_Polarity ? TAPEHIGH : TAPELOW;
    tapeBlkPauseLen = 0;
    tapeBlockLen = tapeFileSize;

    if (CSW_CompressionType == 2) { // Z-RLE: the pulses come from the inflated copy

        if (cswBlock) fclose(cswBlock);
        cswBlock = openCswCopy(0, CSW_DataPos, tapeFileSize - CSW_DataPos);
        if (!cswBlock) {
            error(TAPE_ERR_OPEN);
            endOfTape();
            return;
        }
        CSW_PulseLenght = tapeReadByte(cswBlock);
        if (CSW_PulseLenght == 0)
            CSW_PulseLenght = tapeReadByte(cswBlock) | (tapeReadByte(cswBlock) << 8) | (tapeReadByte(cswBlock) << 16) | (tapeReadByte(cswBlock) << 24);
        fseek(tape, tapeFileSize, SEEK_SET); // What Read_CSW reads at the end: nothing
        tapebufByteCount = tapeFileSize;

    } else {

        // tapebufByteCount lags one byte behind, as in a TZX block: it reaches
        // tapeBlockLen once the byte past the last pulse has been read
        fseek(tape, CSW_DataPos, SEEK_SET);
        tapebufByteCount = CSW_DataPos;
        CSW_PulseLenght = tapeReadByte(tape);
        if (CSW_PulseLenght == 0) {
            CSW_PulseLenght = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
            tapebufByteCount += 4;
        }

    }

    tapePhase = TAPE_PHASE_CSW;
    tapeNext = CSW_SampleRate * CSW_PulseLenght;

}

////////////////////////////////////////////////////////////////////////////////////////////////////
// CSW Z-RLE: inflated to the scratch folder, one file per block
////////////////////////////////////////////////////////////////////////////////////////////////////

string TAPE_REM::cswTmpName(int blocknumber) {
    string dir = cfg.tmpDir ? cfg.tmpDir() : "";
    if (dir == "") return "";
    char name[16];
    snprintf(name, sizeof(name), "/csw%04d.tmp", blocknumber);
    return dir + name;
}

// Leftovers of the tape opened before: only the "csw...tmp" files, nothing else
// that lives in the scratch folder
void TAPE_REM::deleteCswTmp() {
    string dir = cfg.tmpDir ? cfg.tmpDir() : "";
    if (dir == "") return;
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    struct dirent* de;
    while ((de = readdir(d)) != NULL) {
        size_t l = strlen(de->d_name);
        if (l > 7 && strncasecmp(de->d_name, "csw", 3) == 0 && strcasecmp(de->d_name + l - 4, ".tmp") == 0)
            unlink((dir + "/" + de->d_name).c_str());
    }
    closedir(d);
}

// The inflated copy of a Z-RLE block, open at its start: its compressed data
// is len bytes at start, counted from tapePlayOffset (position())
FILE* TAPE_REM::openCswCopy(int block, uint32_t start, uint32_t len) {

    FILE* f = fopen(cswTmpName(block).c_str(), "rb");
    if (f == NULL) return NULL;

    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    rewind(f);

    cswZStart = start;
    cswZLen = len;
    cswZSize = size > 0 ? size : 0;

    return f;

}

int TAPE_REM::inflateCSW(int blocknumber, long startPos, long data_length) {

    if (!cfg.inflate) {
        printf("TAPE_REM: no inflate hook for CSW Z-RLE\n");
        return EXIT_FAILURE;
    }

    string destFileName = cswTmpName(blocknumber);
    if (destFileName == "") {
        printf("TAPE_REM: no tmp dir for CSW block\n");
        return EXIT_FAILURE;
    }

    // The copy is read back and checked against the stream's Adler-32 (the
    // inflate hook checks it too, on what it inflated): data spoilt on its
    // way to the card (seen on a board: a few words zeroed) would otherwise
    // play as a pulse that never ends. A second try, then the tape does not
    // open.
    for (int attempt = 0; attempt < 2; attempt++) {

        FILE *pOutfile = fopen(destFileName.c_str(), "wb");
        if (!pOutfile) {
            printf("TAPE_REM: failed opening %s\n", destFileName.c_str());
            return EXIT_FAILURE;
        }

        fseek(tape, startPos, SEEK_SET);

        uint32_t adler = 0;
        bool ok = cfg.inflate(tape, data_length, pOutfile, &adler);

        if (fclose(pOutfile) == EOF) ok = false;
        if (!ok) return EXIT_FAILURE;

        const uint32_t got = fileAdler32(destFileName);
        if (got == adler) return EXIT_SUCCESS;

        printf("TAPE_REM: CSW block %d inflated wrong (Adler-32 %08x, should be %08x)\n", blocknumber, (unsigned) got, (unsigned) adler);

    }

    return EXIT_FAILURE;

}

// Adler-32 of a file, as zlib computes it; 0 if it cannot be read (a real
// Adler-32 is never 0: its low half starts at 1)
uint32_t TAPE_REM::fileAdler32(const string& fname) {

    FILE *f = fopen(fname.c_str(), "rb");
    if (!f) return 0;

    uint8_t buf[512];
    uint32_t a = 1, b = 0;
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        // 512 bytes cannot overflow the sums before the modulo (zlib's NMAX is 5552)
        for (size_t i = 0; i < n; i++) {
            a += buf[i];
            b += a;
        }
        a %= 65521;
        b %= 65521;
    }

    const bool err = ferror(f);
    fclose(f);

    return err ? 0 : (b << 16) | a;

}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Playback
////////////////////////////////////////////////////////////////////////////////////////////////////

// The first block of a TZX with signal, past pauses and blocks that only carry
// information. Anything else (a level, a jump, a loop) stops the search there:
// it is not passed by.
int TAPE_REM::firstSignalBlock() {
    for (int i = 0; i < tapeNumBlocks && i < 256; i++) {
        tape_block_info_t info;
        if (!blockInfo(i, info)) return 0;
        switch (info.id) {
            case 0x20: case 0x21: case 0x22: case 0x30: case 0x31:
            case 0x32: case 0x33: case 0x35: case 0x5A:
                continue;
            default:
                return i;
        }
    }
    return 0;
}

void TAPE_REM::Play(bool leadIn, uint16_t leadMs) {

    if (tape == NULL) return;

    if (TapeListing.empty()) return;

    // From the start of a TZX: the pauses before its first signal are passed
    // by, the lead-in in their place (tape_config_t::skipLeadPauses)
    if (cfg.skipLeadPauses && tapeFileType == TAPE_FTYPE_TZX) {
        const int first = firstSignalBlock();
        if (tapeCurBlock < first) {
            tapeCurBlock = first;
            leadIn = true;
            if (leadMs < cfg.leadInMs) leadMs = cfg.leadInMs;
        }
    }

    // Prepare current block to play
    switch(tapeFileType) {
        case TAPE_FTYPE_TAP:
            tapePlayOffset = CalcTapBlockPos(tapeCurBlock);
            GetBlock = &TAP_GetBlock;
            break;
        case TAPE_FTYPE_TZX:
            tapePlayOffset = CalcTZXBlockPos(tapeCurBlock);
            GetBlock = &TZX_GetBlock;
            break;
        case TAPE_FTYPE_CSW:
            tapePlayOffset = 0;
            rewind(tape);
            GetBlock = &CSW_GetBlock;
            break;
        case TAPE_FTYPE_CAS:
            tapePlayOffset = TapeListing[tapeCurBlock < tapeNumBlocks ? tapeCurBlock : 0].StartPosition;
            fseek(tape, tapePlayOffset, SEEK_SET);
            GetBlock = &CAS_GetBlock;
            break;
        default:
            return;
    }

    motorPend = false; // The machine says whether the motor runs (tapePaused)
    motorUnsure = false;
    motorEff = motorWanted;

    // Init tape vars
    tapeEarBit = TAPEHIGH;
    tapeBitMask=0x80;
    tapeLastByteUsedBits = 8;
    tapeEndBitMask=0x80;
    tapeBlockLen = 0;
    tapebufByteCount = 0;
    GDBEnd = false;

    // Get block data
    tapeCurByte = tapeReadByte(tape);
    if (!feof(tape) && !ferror(tape)) { // check for empty tap

        GetBlock();

        // Start loading
        tapeStatus=TAPE_LOADING;
        tapeStart = clockNow();
        tapePausedAt = tapeStart;

        // Silence first: the block waits, ready, until it is over
        if (!leadMs) leadMs = cfg.leadInMs;
        if (leadIn && leadMs && tapeStatus == TAPE_LOADING) {
            leadPhase = tapePhase;
            leadNext = tapeNext;
            leadEar = tapeEarBit;
            tapePhase = TAPE_PHASE_LEADIN;
            tapeNext = leadMs * 3500;
            tapeEarBit = TAPELOW;
        }

    } else {
        tapeStatus=TAPE_STOPPED;
    }

}

void TAPE_REM::Stop() {

    tapeStatus=TAPE_STOPPED;
    tapePhase=TAPE_PHASE_STOPPED;
    tapeEarBit=TAPEHIGH;

}

void TAPE_REM::endOfTape() {

    tapeCurBlock = 0;
    Stop();
    rewind(tape);
    tapeNext = 0xFFFFFFFF;

}

// The motor stops: the signal is brought up to now and the tape's clock stays there
void TAPE_REM::Pause() {

    motorPend = false;

    if (tapePaused) return;

    if (tapeStatus == TAPE_LOADING) Read();

    tapePausedAt = clockNow();
    tapePaused = true;

}

// The motor starts again: the tape goes on from where it stopped
void TAPE_REM::Resume() {

    motorPend = false;

    if (!tapePaused) return;

    tapePaused = false;

    const uint64_t now = clockNow();
    if (tapeStatus == TAPE_LOADING && now > tapePausedAt) tapeStart += now - tapePausedAt;

}

void TAPE_REM::setMotorInertia(uint16_t startMs, uint16_t stopMs, uint16_t deafMs) {
    cfg.motorStartMs = startMs;
    cfg.motorStopMs = stopMs;
    cfg.motorDeafMs = deafMs;
}

// A stop or a start of the motor that has come due takes effect when it was
// due, not when it is noticed: the tape is read up to then and frozen there,
// or set going from then
void TAPE_REM::motorSettle(uint64_t now) {

    if (!motorPend || now < motorDue) return;

    motorPend = false;

    if (!motorDueOn) {
        if (tapePaused) return;
        if (tapeStatus == TAPE_LOADING) ReadTo(motorDue);
        tapePausedAt = motorDue;
        tapePaused = true;
    } else {
        if (!tapePaused) return;
        tapePaused = false;
        if (tapeStatus == TAPE_LOADING && motorDue > tapePausedAt) tapeStart += motorDue - tapePausedAt;
    }

}

// The relay: the tape follows the motor with the inertia set up. With
// motorGlitchMs, only what lasts (relaySettle)
void TAPE_REM::Motor(bool on) {

    const uint64_t now = clockNow();

    if (!cfg.motorGlitchMs) {
        relay(on, now, now);
        return;
    }

    if (on == motorWanted) return;

    relaySettle(now, false);   // What ends here counts if it lasted
    motorWanted = on;
    motorRawAt = now;
    motorUnsure = motorWanted != motorEff;

}

// What lasted, or what a read heard: the relay follows it from when it began
void TAPE_REM::relaySettle(uint64_t now, bool heard) {
    if (!motorUnsure) return;
    if ((heard && motorWanted) || now - motorRawAt >= msToClock(cfg.motorGlitchMs))
        relay(motorWanted, motorRawAt, now);
}

void TAPE_REM::motorPoll() {
    const uint64_t now = clockNow();
    if (motorUnsure) relaySettle(now, false);
    if (motorPend) motorSettle(now);
}

// The relay moves at "at" (now, or with motorGlitchMs when what it follows
// began): the tape after the motor, with the inertia set up
void TAPE_REM::relay(bool on, uint64_t at, uint64_t now) {

    const bool late = at != now;

    motorEff = on;
    motorUnsure = false;

    motorSettle(at);

    if (on) {
        if (motorPend && !motorDueOn) { motorPend = false; return; } // Still running down: it never stopped
        if (motorPend || !tapePaused) return;                        // Already starting, or running
        if (cfg.motorDeafMs) deafUntil = at + msToClock(cfg.motorDeafMs);
        if (cfg.motorStartMs || late) {
            motorPend = true;
            motorDueOn = true;
            motorDue = at + msToClock(cfg.motorStartMs);
            if (late) motorSettle(now);
        } else
            Resume();
    } else {
        if (motorPend && motorDueOn) { motorPend = false; return; }  // Not started yet: it stays still
        if (motorPend || tapePaused) return;                         // Already running down, or still
        if (cfg.motorStopMs || late) {
            motorPend = true;
            motorDueOn = false;
            motorDue = at + msToClock(cfg.motorStopMs);
            if (late) motorSettle(now);
        } else
            Pause();
    }

}

bool TAPE_REM::deaf() {
    return deafUntil && clockNow() < deafUntil;
}

// Apply GDB symbol flags to tapeEarBit
void TAPE_REM::applySymbolFlags() {
    switch (SymDefTable[GDBsymbol].SymbolFlags) {
        case 0: tapeEarBit ^= 1; break;
        case 1: break;
        case 2: tapeEarBit = TAPELOW; break;
        case 3: tapeEarBit = TAPEHIGH; break;
    }
}

// Advance to next block or enter tail/pause phase
void TAPE_REM::nextBlockOrTail() {
    if (tapeBlkPauseLen == 0) {
        tapeCurBlock++;
        GetBlock();
    } else {
        tapePhase = TAPE_PHASE_TAIL;
        tapeNext = TAPE_PHASE_TAIL_LEN;
    }
}

// Update the end bit mask after reading a new byte
void TAPE_REM::updateEndBitMask() {
    if ((tapebufByteCount + 1) == tapeBlockLen) {
        if (tapeLastByteUsedBits < 8)
            tapeEndBitMask >>= tapeLastByteUsedBits;
        else
            tapeEndBitMask = 0x80;
    } else {
        tapeEndBitMask = 0x80;
    }
}

// Read next GDB symbol (nb bits) from the data stream
void TAPE_REM::readGDBSymbolFromStream() {
    GDBsymbol = 0;
    for (int i = nb; i > 0; i--) {
        GDBsymbol <<= 1;
        GDBsymbol |= ((tapeCurByte >> curBit) & 0x01);
        if (curBit == 0) {
            tapeCurByte = tapeReadByte(tape);
            tapebufByteCount += 1;
            curBit = 7;
        } else
            curBit--;
    }
}

// Free all PulseLenghts arrays and the SymDefTable itself
void TAPE_REM::freeSymDefTableEntries(uint16_t count) {
    for (int i = 0; i < count; i++)
        delete[] SymDefTable[i].PulseLenghts;
    delete[] SymDefTable;
}

void TAPE_REM::Read_CSW() {
    tapeEarBit ^= 1;
    if (CSW_CompressionType == 1) { // RLE
        CSW_PulseLenght = tapeReadByte(tape);
        tapebufByteCount++;
        if (tapebufByteCount == tapeBlockLen) {
            tapeCurByte = CSW_PulseLenght;
            nextBlockOrTail();
            return;
        }
        if (CSW_PulseLenght == 0) {
            CSW_PulseLenght = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
            tapebufByteCount += 4;
        }
        tapeNext = CSW_SampleRate * CSW_PulseLenght;
    } else { // Z-RLE
        CSW_PulseLenght = tapeReadByte(cswBlock);
        if (feof(cswBlock)) {
            fclose(cswBlock);
            cswBlock = NULL;
            tapeCurByte = tapeReadByte(tape);
            nextBlockOrTail();
            return;
        }
        if (CSW_PulseLenght == 0) {
            CSW_PulseLenght = tapeReadByte(cswBlock) | (tapeReadByte(cswBlock) << 8) | (tapeReadByte(cswBlock) << 16) | (tapeReadByte(cswBlock) << 24);
        }
        tapeNext = CSW_SampleRate * CSW_PulseLenght;
    }
}

void TAPE_REM::Read_GDB_PilotSync() {
    // Get next pulse lenght from current symbol
    if (++curGDBPulse < npp)
        tapeNext = SymDefTable[GDBsymbol].PulseLenghts[curGDBPulse];

    if (tapeNext == 0 || curGDBPulse == npp) {
        // Next repetition
        if (--tapeHdrPulses == 0) {
            curGDBSymbol++;

            if (curGDBSymbol < totp) { // If not end of PRLE
                GDBsymbol = tapeReadByte(tape);
                applySymbolFlags();
                tapeNext = SymDefTable[GDBsymbol].PulseLenghts[0];
                tapeHdrPulses = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                curGDBPulse = 0;
                tapebufByteCount += 3;

            } else {
                // End of PRLE
                freeSymDefTableEntries(asp);

                if (totd > 0) { // Is there data stream?
                    SymDefTable = new Symdef[asd];
                    for (int i = 0; i < asd; i++) {
                        SymDefTable[i].SymbolFlags = tapeReadByte(tape);
                        tapebufByteCount += 1;
                        SymDefTable[i].PulseLenghts = new uint16_t[npd];
                        for(int j = 0; j < npd; j++) {
                            SymDefTable[i].PulseLenghts[j] = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                            SymDefTable[i].PulseLenghts[j] *= tapeCompensation;
                            tapebufByteCount += 2;
                        }
                    }

                    curGDBSymbol = 0;
                    curGDBPulse = 0;
                    curBit = 7;

                    tapeCurByte = tapeReadByte(tape);
                    tapebufByteCount += 1;

                    readGDBSymbolFromStream();
                    applySymbolFlags();
                    tapeNext = SymDefTable[GDBsymbol].PulseLenghts[0];
                    tapePhase = TAPE_PHASE_GDB_DATA;

                } else {
                    tapeCurByte = tapeReadByte(tape);
                    tapeEarBit ^= 1;
                    tapePhase=TAPE_PHASE_TAIL_GDB;
                    tapeNext = TAPE_PHASE_TAIL_LEN_GDB;
                }
            }

        } else {
            applySymbolFlags();
            tapeNext = SymDefTable[GDBsymbol].PulseLenghts[0];
            curGDBPulse = 0;
        }

    } else {
        tapeEarBit ^= 1;
    }
}

void TAPE_REM::Read_GDB_Data() {
    // Get next pulse lenght from current symbol
    if (++curGDBPulse < npd) tapeNext = SymDefTable[GDBsymbol].PulseLenghts[curGDBPulse];

    if (curGDBPulse == npd || tapeNext == 0) {
        curGDBSymbol++;

        if (curGDBSymbol < totd) { // If not end of data stream
            readGDBSymbolFromStream();
            applySymbolFlags();
            tapeNext = SymDefTable[GDBsymbol].PulseLenghts[0];
            curGDBPulse = 0;

        } else {
            tapebufByteCount--; // Needed Adjustment
            freeSymDefTableEntries(asd);

            if (tapeBlkPauseLen == 0) {
                if (tapeCurByte == 0x13) tapeEarBit ^= 1; // Needed for Basil, maybe others (next block == Pulse sequence)
                GDBEnd = true; // Provisional: add special end to GDB data blocks with pause 0
                tapeCurBlock++;
                GetBlock();
            } else {
                GDBEnd = false; // Provisional: add special end to GDB data blocks with pause 0
                tapeEarBit ^= 1;
                tapePhase=TAPE_PHASE_TAIL_GDB;
                tapeNext = TAPE_PHASE_TAIL_LEN_GDB;
            }
        }
    } else
        tapeEarBit ^= 1;
}

// A KCS block (TZX 0x4B, CAS) is ready to play: its timings, and the pilot,
// the first bit or the pause, whatever comes first. tapeCurByte holds the
// first data byte (or the next block's id), and the counts are at it.
void TAPE_REM::kcsSetup(const tape_kcs_t& k) {

    tapeSyncLen = k.pilot;
    tapeBit0PulseLen = k.zero;
    tapeBit1PulseLen = k.one;
    tapeBlkPauseLen = k.pause * 3500;

    tapeSyncLen *= tapeCompensation;
    tapeBit0PulseLen *= tapeCompensation;
    tapeBit1PulseLen *= tapeCompensation;
    tapeBlkPauseLen *= tapeCompensation;

    kcsZeroPulses = k.bitCfg >> 4 ? k.bitCfg >> 4 : 16;
    kcsOnePulses = k.bitCfg & 0x0f ? k.bitCfg & 0x0f : 16;
    kcsLead = k.byteCfg >> 6;
    kcsLeadVal = (k.byteCfg >> 5) & 1;
    kcsTrail = (k.byteCfg >> 3) & 3;
    kcsTrailVal = (k.byteCfg >> 2) & 1;
    kcsMsb = k.byteCfg & 1;
    kcsFrameBits = kcsLead + 8 + kcsTrail;

    if (k.pilotPulses) {
        tapeHdrPulses = k.pilotPulses;
        tapePhase = TAPE_PHASE_KCS_PILOT;
        tapeNext = tapeSyncLen;
    } else if (tapebufByteCount < tapeBlockLen) {
        kcsBit = 0;
        kcsBitStart();
        tapePhase = TAPE_PHASE_KCS_DATA;
    } else {
        tapeEarBit = TAPELOW;
        tapePhase = TAPE_PHASE_PAUSE;
        tapeNext = tapeBlkPauseLen;
    }

}

// The pulses of the bit kcsBit of the frame of tapeCurByte
void TAPE_REM::kcsBitStart() {
    uint8_t b = kcsBit;
    bool v;
    if (b < kcsLead) v = kcsLeadVal;
    else if ((b -= kcsLead) < 8) v = ((kcsMsb ? tapeCurByte << b >> 7 : tapeCurByte >> b) & 1);
    else v = kcsTrailVal;
    kcsPulses = v ? kcsOnePulses : kcsZeroPulses;
    tapeNext = v ? tapeBit1PulseLen : tapeBit0PulseLen;
}

void TAPE_REM::Read_KCS_Pilot() {
    tapeEarBit ^= 1;
    if (--tapeHdrPulses) return;
    if (tapebufByteCount == tapeBlockLen) { // A pilot with no data
        nextBlockOrTail();
        return;
    }
    kcsBit = 0;
    kcsBitStart();
    tapePhase = TAPE_PHASE_KCS_DATA;
}

void TAPE_REM::Read_KCS() {
    tapeEarBit ^= 1;
    if (--kcsPulses) return;
    if (++kcsBit == kcsFrameBits) {
        tapeCurByte = tapeReadByte(tape);
        tapebufByteCount++;
        if (tapebufByteCount == tapeBlockLen) {
            nextBlockOrTail();
            return;
        }
        kcsBit = 0;
    }
    kcsBitStart();
}

// Bring the signal up to the machine's clock. Times are compared in machine
// T-states x clkDen against pulse lengths x clkNum, so the scale between the
// TZX's 3.5 MHz and the machine's clock is exact and leaves no remainder behind.
TAPE_REM_HOT void TAPE_REM::Read() {

    ReadAt(cfg.clock ? cfg.clock() : 0);

}

TAPE_REM_HOT void TAPE_REM::ReadAt(uint64_t t) {

    // No edge due yet, nothing changed since it was worked out: a compare
    // (most reads: a loader reads the tape some 20 times a pulse)
    if (readIdle(t)) return;

    const uint64_t now = t * cfg.clkDen;

    if (__builtin_expect(motorPend | motorUnsure, 0)) {
        if (motorUnsure) relaySettle(now, true);   // A read hears a start
        motorSettle(now);
    }

    if (tapePaused) return;

    ReadTo(now);

    // The next edge: the first machine T-state its time is reached at
    const uint64_t due = tapeStart + (uint64_t) tapeNext * cfg.clkNum;
    dueAt = (due + cfg.clkDen - 1) / cfg.clkDen;
    dueFrom = t;
    dueStart = tapeStart;
    dueNext = tapeNext;

}

TAPE_REM_HOT void TAPE_REM::ReadTo(uint64_t now) {

    // The machine's clock went back (a reset, a snapshot): no time has passed
    if (now < tapeStart) {
        tapeStart = now;
        return;
    }

    uint64_t tapeCurrent = now - tapeStart;
    uint64_t next = (uint64_t) tapeNext * cfg.clkNum;

    if (tapeCurrent >= next) {
        do {
            tapeCurrent -= next;
            switch (tapePhase) {
            case TAPE_PHASE_CSW:
                Read_CSW();
                break;
            case TAPE_PHASE_GDB_PILOTSYNC:
                Read_GDB_PilotSync();
                break;
            case TAPE_PHASE_GDB_DATA:
                Read_GDB_Data();
                break;
            case TAPE_PHASE_KCS_PILOT:
                Read_KCS_Pilot();
                break;
            case TAPE_PHASE_KCS_DATA:
                Read_KCS();
                break;
            case TAPE_PHASE_TAIL_GDB:
                tapeEarBit = TAPELOW;
                tapePhase=TAPE_PHASE_PAUSE_GDB;
                tapeNext=tapeBlkPauseLen;
                break;
            case TAPE_PHASE_PAUSE_GDB:
                tapeEarBit = TAPEHIGH;
                tapeCurBlock++;
                GetBlock();
                break;
            case TAPE_PHASE_DRB:
                tapeBitMask = (tapeBitMask >> 1) | (tapeBitMask << 7);
                if (tapeBitMask == tapeEndBitMask) {
                    tapeCurByte = tapeReadByte(tape);
                    tapebufByteCount++;
                    if (tapebufByteCount == tapeBlockLen) {
                        nextBlockOrTail();
                        break;
                    }
                    updateEndBitMask();
                    tapeEarBit = tapeCurByte & tapeBitMask ? TAPEHIGH : TAPELOW;
                } else {
                    tapeEarBit = tapeCurByte & tapeBitMask ? TAPEHIGH : TAPELOW;
                }
                break;
            case TAPE_PHASE_SYNC:
                tapeEarBit ^= 1;
                if (--tapeHdrPulses == 0) {
                    tapePhase=TAPE_PHASE_SYNC1;
                    tapeNext=tapeSync1Len;
                }
                break;
            case TAPE_PHASE_SYNC1:
                tapeEarBit ^= 1;
                tapePhase=TAPE_PHASE_SYNC2;
                tapeNext=tapeSync2Len;
                break;
            case TAPE_PHASE_SYNC2:
                if (tapebufByteCount == tapeBlockLen) {
                    nextBlockOrTail();
                    break;
                }
                tapeEarBit ^= 1;
                tapePhase=TAPE_PHASE_DATA1;
                tapeNext = tapeCurByte & tapeBitMask ? tapeBit1PulseLen : tapeBit0PulseLen;
                break;
            case TAPE_PHASE_DATA1:
                tapeEarBit ^= 1;
                tapePhase=TAPE_PHASE_DATA2;
                break;
            case TAPE_PHASE_DATA2:
                tapeEarBit ^= 1;
                tapeBitMask = tapeBitMask >>1 | tapeBitMask <<7;
                if (tapeBitMask == tapeEndBitMask) {
                    tapeCurByte = tapeReadByte(tape);
                    tapebufByteCount++;
                    if (tapebufByteCount == tapeBlockLen) {
                        nextBlockOrTail();
                        break;
                    }
                    updateEndBitMask();
                }
                tapePhase=TAPE_PHASE_DATA1;
                tapeNext = tapeCurByte & tapeBitMask ? tapeBit1PulseLen : tapeBit0PulseLen;
                break;
            case TAPE_PHASE_PURETONE:
                tapeEarBit ^= 1;
                if (--tapeHdrPulses == 0) {
                    tapeCurByte = tapeReadByte(tape);
                    tapeCurBlock++;
                    GetBlock();
                }
                break;
            case TAPE_PHASE_PULSESEQ:
                tapeEarBit ^= 1;
                if (--tapeHdrPulses == 0) {
                    tapeCurByte = tapeReadByte(tape);
                    tapeCurBlock++;
                    GetBlock();
                } else {
                    tapeNext=(tapeReadByte(tape) | (tapeReadByte(tape) << 8));
                    tapebufByteCount += 2;
                }
                break;
            case TAPE_PHASE_END:
                endOfTape();
                break;
            case TAPE_PHASE_LEADIN:
                tapePhase = leadPhase;
                tapeNext = leadNext;
                tapeEarBit = leadEar;
                break;
            case TAPE_PHASE_TAIL:
                tapeEarBit = TAPELOW;
                tapePhase=TAPE_PHASE_PAUSE;
                tapeNext=tapeBlkPauseLen;
                break;
            case TAPE_PHASE_PAUSE:
                tapeEarBit = TAPEHIGH;
                tapeCurBlock++;
                GetBlock();
            }
            next = (uint64_t) tapeNext * cfg.clkNum;
        } while (tapeCurrent >= next);

        tapeStart = now - tapeCurrent;

    }

}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Blocks
////////////////////////////////////////////////////////////////////////////////////////////////////

uint32_t TAPE_REM::CalcBlockPos(int block) {
    switch (tapeFileType) {
        case TAPE_FTYPE_TAP: return CalcTapBlockPos(block);
        case TAPE_FTYPE_TZX: return CalcTZXBlockPos(block);
        case TAPE_FTYPE_CAS: return block >= 0 && block < tapeNumBlocks ? TapeListing[block].StartPosition : 0;
    }
    return 0;
}

// What a block is and where its bytes are. The file position is left as it was,
// so this can be called while the tape plays.
bool TAPE_REM::blockInfo(int block, tape_block_info_t& info) {

    if (tape == NULL || block < 0 || block >= tapeNumBlocks) return false;

    // A file left broken by a read error is opened again first
    long bck = streamPos(tape);
    if (ferror(tape) && bck >= 0) reopen(bck);

    memset(&info, 0, sizeof(info));

    if (tapeFileType == TAPE_FTYPE_TAP) {

        info.pos = CalcTapBlockPos(block);
        fseek(tape, info.pos, SEEK_SET);
        uint16_t len = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
        info.id = 0x10;
        info.len = len + 2;
        info.dataPos = info.pos + 2;
        info.dataLen = len;
        info.pause = 1000;

    } else if (tapeFileType == TAPE_FTYPE_TZX) {

        TZXBlock tzx;
        info.pos = CalcTZXBlockPos(block);
        fseek(tape, info.pos, SEEK_SET);
        TZX_BlockLen(tzx);
        info.id = tzx.BlockType == 0xF8 ? 0x18 : tzx.BlockType;
        info.len = tzx.BlockLenght;

        switch (info.id) {
            case 0x10:
                fseek(tape, info.pos + 1, SEEK_SET);
                info.pause = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                info.dataLen = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                info.dataPos = info.pos + 5;
                break;
            case 0x11:
                fseek(tape, info.pos + 14, SEEK_SET);
                info.pause = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                info.dataLen = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16);
                info.dataPos = info.pos + 19;
                break;
            case 0x14:
                fseek(tape, info.pos + 6, SEEK_SET);
                info.pause = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                info.dataLen = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16);
                info.dataPos = info.pos + 11;
                break;
            case 0x20:
                info.pause = tzx.PauseLenght;
                break;
            case 0x4B: {
                fseek(tape, info.pos + 1, SEEK_SET);
                const uint32_t len = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
                info.pause = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                info.dataLen = len > 12 ? len - 12 : 0;
                info.dataPos = info.dataLen ? info.pos + 17 : 0;
                break;
            }
        }

    } else if (tapeFileType == TAPE_FTYPE_CSW) {

        info.id = 0x18;
        info.pos = 0;
        info.len = tapeFileSize;

    } else if (tapeFileType == TAPE_FTYPE_CAS) {

        // A KCS block, with the silence before the next one as its pause
        info.id = 0x4B;
        info.pos = TapeListing[block].StartPosition;
        info.len = CalcCASBlockEnd(block) - info.pos;
        info.dataLen = info.len - 8;
        info.dataPos = info.dataLen ? info.pos + 8 : 0;
        info.pause = TAPE_MSX_SHORT_SILENCE;
        if (block + 1 < tapeNumBlocks) {
            tape_block_info_t next;
            next.pos = TapeListing[block + 1].StartPosition;
            next.len = CalcCASBlockEnd(block + 1) - next.pos;
            next.dataLen = next.len - 8;
            next.dataPos = next.dataLen ? next.pos + 8 : 0;
            if (casLongHeader(next)) info.pause = TAPE_MSX_LONG_SILENCE;
        }

    } else {
        fseek(tape, bck, SEEK_SET);
        return false;
    }

    fseek(tape, bck, SEEK_SET);

    return true;

}

bool TAPE_REM::casLongHeader(const tape_block_info_t& info) {
    uint8_t b[10];
    if (info.dataLen < sizeof(b) || !readBlockData(info, 0, b, sizeof(b))) return false;
    if (b[0] != 0xD0 && b[0] != 0xD3 && b[0] != 0xEA) return false;
    for (int i = 1; i < 10; i++) if (b[i] != b[0]) return false;
    return true;
}

bool TAPE_REM::kcsInfo(const tape_block_info_t& info, tape_kcs_t& k) {

    if (info.id != 0x4B) return false;

    if (tapeFileType == TAPE_FTYPE_CAS) {
        k.pause = info.pause;
        k.pilot = TAPE_MSX_ONE;
        k.pilotPulses = casLongHeader(info) ? TAPE_MSX_LONG_PILOT : TAPE_MSX_SHORT_PILOT;
        k.zero = TAPE_MSX_ZERO;
        k.one = TAPE_MSX_ONE;
        k.bitCfg = TAPE_MSX_BITCFG;
        k.byteCfg = TAPE_MSX_BYTECFG;
        return true;
    }

    // Its header, read as data
    tape_block_info_t hdr = info;
    hdr.dataPos = info.pos + 5;
    hdr.dataLen = 12;
    uint8_t h[12];
    if (!readBlockData(hdr, 0, h, sizeof(h))) return false;
    k.pause = h[0] | (h[1] << 8);
    k.pilot = h[2] | (h[3] << 8);
    k.pilotPulses = h[4] | (h[5] << 8);
    k.zero = h[6] | (h[7] << 8);
    k.one = h[8] | (h[9] << 8);
    k.bitCfg = h[10];
    k.byteCfg = h[11];
    return true;

}

uint32_t TAPE_REM::position() {

    if (tape == NULL) return 0;

    uint32_t pos;
    if (tapeStatus == TAPE_LOADING) {
        if (cswBlock != NULL && cswZSize) { // Z-RLE: how far into the inflated copy
            const long done = ftell(cswBlock);
            pos = tapePlayOffset + cswZStart + (uint32_t) ((uint64_t) cswZLen * (done > 0 ? done : 0) / cswZSize);
        } else
            pos = tapePlayOffset + tapebufByteCount;
    } else {
        // The start of the block: from the listing, once per block
        if (posBlock != tapeCurBlock) {
            tape_block_info_t info;
            posStart = blockInfo(tapeCurBlock, info) ? info.pos : 0;
            posBlock = tapeCurBlock;
        }
        pos = posStart;
    }

    return pos < tapeFileSize ? pos : tapeFileSize;

}

bool TAPE_REM::readBlockData(const tape_block_info_t& info, uint32_t offset, uint8_t* buf, uint32_t len) {

    if (tape == NULL || !info.dataPos || offset + len > info.dataLen) return false;

    // A file left broken by a read error is opened again first
    long bck = streamPos(tape);
    if (ferror(tape) && bck >= 0) reopen(bck);
    fseek(tape, info.dataPos + offset, SEEK_SET);
    bool ok = fread(buf, 1, len, tape) == len;
    fseek(tape, bck, SEEK_SET);

    return ok;

}

uint32_t TAPE_REM::dataTime(const tape_block_info_t& info, uint32_t from) {

    if (from >= info.dataLen) return 0;

    // A KCS block: each bit so many pulses, each byte framed
    if (info.id == 0x4B) {
        tape_kcs_t k;
        if (!kcsInfo(info, k)) return 0;
        const uint32_t zero = (k.bitCfg >> 4 ? k.bitCfg >> 4 : 16) * k.zero;
        const uint32_t one = (k.bitCfg & 0x0f ? k.bitCfg & 0x0f : 16) * k.one;
        const uint32_t frame = (k.byteCfg >> 6) * ((k.byteCfg >> 5) & 1 ? one : zero)
                             + ((k.byteCfg >> 3) & 3) * ((k.byteCfg >> 2) & 1 ? one : zero);
        uint64_t t = 0;
        uint8_t buf[64];
        for (uint32_t off = from; off < info.dataLen; off += sizeof(buf)) {
            const uint32_t n = info.dataLen - off < sizeof(buf) ? info.dataLen - off : sizeof(buf);
            if (!readBlockData(info, off, buf, n)) return 0;
            for (uint32_t i = 0; i < n; i++) {
                const int ones = __builtin_popcount(buf[i]);
                t += frame + ones * one + (8 - ones) * zero;
            }
        }
        return t < 0xffffffff ? (uint32_t) t : 0xffffffff;
    }

    // The bit pulses: the block's own, or the ROM's for a standard block
    uint16_t zero = 855, one = 1710;
    uint8_t used = 8;
    if (info.id == 0x11 || info.id == 0x14) {
        tape_block_info_t hdr = info; // Its header, read as data
        hdr.dataPos = info.pos + 1;
        hdr.dataLen = 13;
        uint8_t h[13];
        if (!readBlockData(hdr, 0, h, sizeof(h))) return 0;
        const uint8_t* p = info.id == 0x11 ? h + 6 : h;
        zero = p[0] | (p[1] << 8);
        one = p[2] | (p[3] << 8);
        used = info.id == 0x11 ? h[12] : h[4];
        if (used < 1 || used > 8) used = 8;
    }

    uint64_t t = 0;
    uint8_t buf[64];
    for (uint32_t off = from; off < info.dataLen; off += sizeof(buf)) {
        const uint32_t n = info.dataLen - off < sizeof(buf) ? info.dataLen - off : sizeof(buf);
        if (!readBlockData(info, off, buf, n)) return 0;
        for (uint32_t i = 0; i < n; i++) {
            const uint8_t bits = off + i == info.dataLen - 1 ? used : 8;
            for (uint8_t b = 0; b < bits; b++)
                t += (buf[i] << b) & 0x80 ? 2 * one : 2 * zero;
        }
    }

    return t < 0xffffffff ? (uint32_t) t : 0xffffffff;

}

uint32_t TAPE_REM::dataBitsAfter() {
    if (!dataBitStart()) return 0;
    const uint8_t used = tapeLastByteUsedBits >= 1 && tapeLastByteUsedBits <= 8 ? tapeLastByteUsedBits : 8;
    const uint32_t bytesAfter = tapeBlockLen - tapebufByteCount - 1;
    const uint32_t inThis = bytesAfter ? 8 : used;
    return inThis - 1 - dataBitIndex() + (bytesAfter ? (bytesAfter - 1) * 8 + used : 0);
}

bool TAPE_REM::skipDataBits(uint32_t n) {

    if (!dataBitStart() || !n || n > dataBitsAfter()) return false;

    const uint32_t to = dataBitIndex() + n;
    if (to >= 8) {
        // The file is past the head's byte: on to the one it lands in
        const uint32_t bytes = to / 8;
        if (bytes > 1) fseek(tape, (long) bytes - 1, SEEK_CUR);
        tapeCurByte = tapeReadByte(tape);
        tapebufByteCount += bytes;
        updateEndBitMask();
    }
    tapeBitMask = 0x80 >> (to & 7);
    tapeNext = tapeCurByte & tapeBitMask ? tapeBit1PulseLen : tapeBit0PulseLen;
    return true;

}

int8_t TAPE_REM::dataEdgePlace() {
    if (tapeStatus != TAPE_LOADING || !tapeBitMask) return -1;
    const int b = dataBitIndex();
    if (tapePhase == TAPE_PHASE_DATA2) return 2 * b;
    if (tapePhase == TAPE_PHASE_DATA1) return b ? 2 * b - 1 : 15;
    return -1;
}

bool TAPE_REM::setPulseElapsed(uint64_t e) {
    const uint64_t now = clockNow();
    if (e >= (uint64_t) tapeNext * cfg.clkNum || e > now) return false;
    tapeStart = now - e;
    return true;
}

uint32_t TAPE_REM::peekBytes(uint8_t* buf, uint32_t from, uint32_t n) {
    if (!dataBitStart()) return 0;
    const uint32_t have = tapeBlockLen - tapebufByteCount;
    if (from >= have) return 0;
    if (n > have - from) n = have - from;
    // The file is past the head's byte
    uint32_t i = 0;
    if (from == 0) buf[i++] = tapeCurByte;
    else fseek(tape, (long) from - 1, SEEK_CUR);
    for (; i < n; i++) buf[i] = tapeReadByte(tape);
    const long moved = (long) (from ? from - 1 + n : n - 1);
    if (moved) fseek(tape, -moved, SEEK_CUR);
    return n;
}
