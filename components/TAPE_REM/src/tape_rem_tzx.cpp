/*

TAPE_REM, the tape player shared by the RETROESPMachine emulators

Rebuilt from ESPectrum's Tape_TZX.cpp:

Copyright (c) 2023-2025 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]
https://github.com/EremusOne/ESPectrum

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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tape_rem.h"

// Length of the block at the current file position, which is left at the
// next block. BlockLenght is 0 for a block the player does not know.
void TAPE_REM::TZX_BlockLen(TZXBlock &blockdata) {

    uint32_t tapeBlkLen;

    uint8_t tzx_blk_type = tapeReadByte(tape);

    blockdata.PauseLenght = 0;

    switch (tzx_blk_type) {

        case 0x10: // Standard Speed Data

            fseek(tape,2,SEEK_CUR); // Jump pause len data
            tapeBlkLen=tapeReadByte(tape) | (tapeReadByte(tape) << 8);
            fseek(tape,tapeBlkLen,SEEK_CUR);
            tapeBlkLen += 0x4; // Add pause len and block len bytes

            break;

        case 0x11: // Turbo Speed Data

            fseek(tape,0xf,SEEK_CUR); // Jump block data
            tapeBlkLen=tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16);
            fseek(tape,tapeBlkLen,SEEK_CUR);

            tapeBlkLen +=  0x12; // Add block data bytes lenght

            break;

        case 0x12: // Pure Tone

            fseek(tape,0x4,SEEK_CUR); // Jump block data
            tapeBlkLen = 0x4;

            break;

        case 0x13: // Pulse sequence

            tapeBlkLen = tapeReadByte(tape) << 1;
            fseek(tape,tapeBlkLen,SEEK_CUR);
            tapeBlkLen += 0x01;

            break;

        case 0x14: // Pure Data

            fseek(tape,0x7,SEEK_CUR); // Jump block data
            tapeBlkLen=tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16);
            fseek(tape,tapeBlkLen,SEEK_CUR);

            tapeBlkLen +=  0x0a;

            break;

        case 0x15: // Direct recording

            fseek(tape,0x5,SEEK_CUR); // Jump block data
            tapeBlkLen=tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16);
            fseek(tape,tapeBlkLen,SEEK_CUR);
            tapeBlkLen +=  0x08;

            break;

        case 0x18: // CSW Recording

            tapeBlkLen=tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
            fseek(tape,0x5,SEEK_CUR);

            if (tapeReadByte(tape) == 2) // Z-RLE
                tzx_blk_type = 0xF8; // Use this code to signal Z-RLE 0x18 block

            fseek(tape,tapeBlkLen - 0x6,SEEK_CUR);
            tapeBlkLen +=  0x04;

            break;

        case 0x19: // Generalized Data Block

            tapeBlkLen=tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
            fseek(tape,tapeBlkLen,SEEK_CUR);
            tapeBlkLen +=  0x04;

            break;

        case 0x20: // Pause or Stop the tape

            blockdata.PauseLenght = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
            tapeBlkLen = 0x2;

            break;

        case 0x21:

            tapeBlkLen = tapeReadByte(tape);
            fseek(tape,tapeBlkLen,SEEK_CUR);
            tapeBlkLen += 0x1;

            break;

        case 0x22:
        case 0x25:
        case 0x27:

            tapeBlkLen = 0;

            break;

        case 0x23: // Jump to block
        case 0x24: // Loop start

            fseek(tape,0x2,SEEK_CUR);
            tapeBlkLen = 0x2;

            break;

        case 0x26:

            tapeBlkLen=(tapeReadByte(tape) | (tapeReadByte(tape) << 8)) << 1;
            fseek(tape,tapeBlkLen,SEEK_CUR);

            tapeBlkLen +=  0x02;

            break;

        case 0x28:

            tapeBlkLen= tapeReadByte(tape) | (tapeReadByte(tape) << 8);
            fseek(tape,tapeBlkLen,SEEK_CUR);

            tapeBlkLen +=  0x02;

            break;

        case 0x2A:

            fseek(tape,0x4,SEEK_CUR);
            tapeBlkLen = 0x4;

            break;

        case 0x2B:

            fseek(tape,0x5,SEEK_CUR);
            tapeBlkLen = 0x5;

            break;

        case 0x30:

            tapeBlkLen = tapeReadByte(tape);
            fseek(tape,tapeBlkLen,SEEK_CUR);
            tapeBlkLen += 0x1;

            break;

        case 0x31:

            fseek(tape,1,SEEK_CUR);
            tapeBlkLen = tapeReadByte(tape);
            fseek(tape,tapeBlkLen,SEEK_CUR);
            tapeBlkLen += 0x2;

            break;

        case 0x32:

            tapeBlkLen=tapeReadByte(tape) | (tapeReadByte(tape) << 8);
            fseek(tape,tapeBlkLen,SEEK_CUR);
            tapeBlkLen += 0x2;

            break;

        case 0x33:

            tapeBlkLen=tapeReadByte(tape) * 0x3;
            fseek(tape,tapeBlkLen,SEEK_CUR);
            tapeBlkLen += 0x1;

            break;

        case 0x35:

            fseek(tape,0x10,SEEK_CUR);
            tapeBlkLen=tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
            fseek(tape,tapeBlkLen,SEEK_CUR);

            tapeBlkLen += 0x14;

            break;

        case 0x5a:

            fseek(tape,0x9,SEEK_CUR);
            tapeBlkLen = 0x9;

            break;

        default:

            // Blocks defined after TZX 1.10 start with their length as a
            // DWORD, so one the player does not know can be skipped
            if (tzx_blk_type >= 0x40 && tzx_blk_type != 0x5a) {
                tapeBlkLen=tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
                fseek(tape,tapeBlkLen,SEEK_CUR);
                tapeBlkLen += 0x04;
            } else
                tapeBlkLen = -1;

    }

    blockdata.BlockType = tzx_blk_type;
    blockdata.BlockLenght = tapeBlkLen + 1;

}

// Read the blocks of the TZX/CDT open in tape: its header was already checked.
// A tape with no blocks (just made, for SAVE) is a valid tape.
bool TAPE_REM::TZX_Open() {

    if (cswBlock != NULL) {
        fclose(cswBlock);
        cswBlock = NULL;
    }

    // This tape's own leftover CSW blocks from a previous open
    deleteCswTmp();

    TapeListing.clear(); // Clear TapeListing vector
    std::vector<TapeBlock>().swap(TapeListing); // free memory

    int tapeListIndex=0;
    uint32_t tapeContentIndex=10;
    uint32_t tapeBlkLen=0;

    TapeBlock block;
    TZXBlock TZXblock;

    fseek(tape, tapeContentIndex, SEEK_SET);

    while (tapeContentIndex < tapeFileSize) {

        TZX_BlockLen(TZXblock);
        tapeBlkLen = TZXblock.BlockLenght;

        if (tapeBlkLen == 0) {
            TapeListing.clear(); // Clear TapeListing vector
            std::vector<TapeBlock>().swap(TapeListing); // free memory
            tapeNumBlocks = 0;
            error(TAPE_ERR_BLOCK);
            return false;
        }

        // If block is CSW Z-RLE decompress it to the scratch folder
        // If block is CSW Z-RLE decompress it to the scratch folder. A copy cut
        // short would play on as noise: the tape does not open.
        if (TZXblock.BlockType == 0xf8 ) {
            printf("Inflating CSW Z-RLE block!\n");
            if (inflateCSW(tapeListIndex, tapeContentIndex + 0x0e + 1,TZXblock.BlockLenght - 0x0e - 1) != EXIT_SUCCESS) {
                TapeListing.clear();
                std::vector<TapeBlock>().swap(TapeListing);
                tapeNumBlocks = 0;
                deleteCswTmp();
                error(TAPE_ERR_FORMAT);
                return false;
            }
            TZXblock.BlockType = 0x18;
        }

        if (tapeListIndex % listEvery() == 0) {
            block.StartPosition = tapeContentIndex;
            TapeListing.push_back(block);
        }

        tapeListIndex++;

        tapeContentIndex += tapeBlkLen;

        fseek(tape, tapeContentIndex, SEEK_SET);

    }

    tapeCurBlock = 0;
    tapeNumBlocks = tapeListIndex;

    tapeFileType = TAPE_FTYPE_TZX;

    rewind(tape);

    return true;

}

uint32_t TAPE_REM::CalcTZXBlockPos(int block) {

    if (TapeListing.empty()) return 10;

    TZXBlock TZXblock;

    int TapeBlockRest = block % listEvery();
    int CurrentPos = TapeListing[block / listEvery()].StartPosition;

    fseek(tape,CurrentPos,SEEK_SET);

    while (TapeBlockRest-- != 0) {
        TZX_BlockLen(TZXblock);
        CurrentPos += TZXblock.BlockLenght;
    }

    return CurrentPos;

}

void TAPE_REM::TZX_GetBlock() {

    int tapeData;
    short jumpDistance;

    for (;;) {

        if (tapeCurBlock >= tapeNumBlocks) {
            if (GDBEnd) {
                tapeEarBit ^= 1;
                tapePhase = TAPE_PHASE_END;
                tapeNext = TAPE_PHASE_TAIL_LEN;
            } else {
                if (tapePhase == TAPE_PHASE_PURETONE) {
                    // A pure tone ends the tape: no edge after its last pulse
                    // (the one just played would start a pulse that is not
                    // there), and the level holds for a tail before the tape
                    // stops. Killer Ring counts the edges of that tone for
                    // its decryption key (RVM gets it right too). Data and
                    // pulse sequences do end with that edge: the loader times
                    // the last bit by it (1942, Infodroid, Technician Ted).
                    tapeEarBit ^= 1;
                    tapePhase=TAPE_PHASE_END;
                    tapeNext=TAPE_PHASE_TAIL_LEN;
                } else if (tapeBlkPauseLen == 0) {
                    tapePhase=TAPE_PHASE_END;
                    tapeNext=TAPE_PHASE_TAIL_LEN;
                } else {
                    endOfTape();
                }
            }
            return;
        }

        switch (tapeCurByte) {

            case 0x10: // Standard Speed Data

                // Set tape timing values
                if (timingRG) {
                    tapeSyncLen = TAPE_SYNC_LEN_RG;
                    tapeSync1Len = TAPE_SYNC1_LEN_RG;
                    tapeSync2Len = TAPE_SYNC2_LEN_RG;
                    tapeBit0PulseLen = TAPE_BIT0_PULSELEN_RG;
                    tapeBit1PulseLen = TAPE_BIT1_PULSELEN_RG;
                    tapeHdrLong = TAPE_HDR_LONG_RG;
                    tapeHdrShort = TAPE_HDR_SHORT_RG;
                } else {
                    tapeSyncLen = TAPE_SYNC_LEN;
                    tapeSync1Len = TAPE_SYNC1_LEN;
                    tapeSync2Len = TAPE_SYNC2_LEN;
                    tapeBit0PulseLen = TAPE_BIT0_PULSELEN;
                    tapeBit1PulseLen = TAPE_BIT1_PULSELEN;
                    tapeHdrLong = TAPE_HDR_LONG;
                    tapeHdrShort = TAPE_HDR_SHORT;
                }

                tapeBlkPauseLen = (tapeReadByte(tape) | (tapeReadByte(tape) << 8)) * 3500;
                tapeBlockLen += (tapeReadByte(tape) | (tapeReadByte(tape) << 8)) + 4 + 1;
                tapebufByteCount += 4 + 1;

                tapeBitMask=0x80;
                tapeLastByteUsedBits = 8;
                tapeEndBitMask = 0x80;

                tapeCurByte = tapeReadByte(tape);
                if (tapeCurByte & 0x80) tapeHdrPulses=tapeHdrShort; else tapeHdrPulses=tapeHdrLong;

                tapeSyncLen *= tapeCompensation;
                tapeSync1Len *= tapeCompensation;
                tapeSync2Len *= tapeCompensation;
                tapeBit0PulseLen *= tapeCompensation;
                tapeBit1PulseLen *= tapeCompensation;
                tapeBlkPauseLen *= tapeCompensation;

                tapePhase = TAPE_PHASE_SYNC;
                tapeNext = tapeSyncLen;

                return;

            case 0x11: // Turbo Speed Data

                tapeSyncLen = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                tapeSync1Len = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                tapeSync2Len = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                tapeBit0PulseLen = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                tapeBit1PulseLen = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                tapeHdrPulses = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                tapeLastByteUsedBits = tapeReadByte(tape);
                tapeBlkPauseLen = (tapeReadByte(tape) | (tapeReadByte(tape) << 8)) * 3500;
                tapeBlockLen += (tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16)) + 0x12 + 1;
                tapebufByteCount += 0x12 + 1;

                tapeBitMask=0x80;
                tapeEndBitMask = 0x80;
                if (((tapebufByteCount + 1) == tapeBlockLen) && (tapeLastByteUsedBits < 8)) tapeEndBitMask >>= tapeLastByteUsedBits;

                tapeCurByte = tapeReadByte(tape);

                tapeSyncLen *= tapeCompensation;
                tapeSync1Len *= tapeCompensation;
                tapeSync2Len *= tapeCompensation;
                tapeBit0PulseLen *= tapeCompensation;
                tapeBit1PulseLen *= tapeCompensation;
                tapeBlkPauseLen *= tapeCompensation;

                tapePhase=TAPE_PHASE_SYNC;
                tapeNext = tapeSyncLen;

                return;

            case 0x12: // Pure Tone

                tapeSyncLen = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                tapeHdrPulses = tapeReadByte(tape) | (tapeReadByte(tape) << 8);

                tapeBlockLen += 0x4 + 1;
                tapebufByteCount += 0x4 + 1;

                tapeSyncLen *= tapeCompensation;

                tapePhase = TAPE_PHASE_PURETONE;
                tapeNext = tapeSyncLen;

                return;

            case 0x13: // Pulse sequence

                tapeHdrPulses = tapeReadByte(tape);
                tapeSyncLen=tapeReadByte(tape) | (tapeReadByte(tape) << 8);

                tapeBlockLen += (tapeHdrPulses << 1) + 1 + 1;
                tapebufByteCount += 0x3 + 1;

                tapeSyncLen *= tapeCompensation;

                tapePhase = TAPE_PHASE_PULSESEQ;
                tapeNext = tapeSyncLen;

                return;

            case 0x14: // Pure Data

                tapeBit0PulseLen = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                tapeBit1PulseLen = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                tapeLastByteUsedBits=tapeReadByte(tape);
                tapeBlkPauseLen = (tapeReadByte(tape) | (tapeReadByte(tape) << 8)) * 3500;

                tapeBlockLen += (tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16)) + 0x0a + 1;
                tapebufByteCount += 0x0a + 1;

                tapeBitMask=0x80;
                tapeEndBitMask = 0x80;
                if (((tapebufByteCount + 1) == tapeBlockLen) && (tapeLastByteUsedBits < 8)) tapeEndBitMask >>= tapeLastByteUsedBits;

                tapeCurByte = tapeReadByte(tape);

                tapeBit0PulseLen *= tapeCompensation;
                tapeBit1PulseLen *= tapeCompensation;
                tapeBlkPauseLen *= tapeCompensation;

                tapePhase=TAPE_PHASE_DATA1;
                tapeNext = tapeCurByte & tapeBitMask ? tapeBit1PulseLen : tapeBit0PulseLen;

                return;

            case 0x15: // Direct recording

                tapeSyncLen = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                tapeBlkPauseLen = (tapeReadByte(tape) | (tapeReadByte(tape) << 8)) * 3500;
                tapeLastByteUsedBits = tapeReadByte(tape);

                tapeBlockLen += (tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16)) + 0x08 + 1;
                tapebufByteCount += 0x08 + 1;

                tapeBitMask=0x80;
                tapeEndBitMask = 0x80;
                if (((tapebufByteCount + 1) == tapeBlockLen) && (tapeLastByteUsedBits < 8)) tapeEndBitMask >>= tapeLastByteUsedBits;

                tapeCurByte = tapeReadByte(tape);
                tapeEarBit = tapeCurByte & tapeBitMask ? TAPEHIGH : TAPELOW;

                tapeSyncLen *= tapeCompensation;
                tapeBlkPauseLen *= tapeCompensation;

                tapePhase=TAPE_PHASE_DRB;
                tapeNext = tapeSyncLen;

                return;

            case 0x18: // CSW recording

                tapeData = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
                tapeBlockLen += tapeData + 0x04 + 1;
                tapeBlkPauseLen = (tapeReadByte(tape) | (tapeReadByte(tape) << 8)) * 3500;
                CSW_SampleRate = 3500000 / (tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16)); // Sample rate (hz) converted to t-states per sample
                CSW_CompressionType = tapeReadByte(tape);
                CSW_StoredPulses = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);

                tapebufByteCount += 0x0e + 1;

                CSW_SampleRate *= tapeCompensation;
                tapeBlkPauseLen *= tapeCompensation;

                if (CSW_CompressionType == 0x2) { // Z-RLE compression

                    // Open the copy TZX_Open inflated for this block
                    cswBlock = openCswCopy(tapeCurBlock, tapebufByteCount, tapeData - 0x0a);
                    if (!cswBlock) {
                        printf("Failed opening csw block!\n");
                        error(TAPE_ERR_OPEN);
                        endOfTape();
                        return;
                    }
                    CSW_PulseLenght = tapeReadByte(cswBlock);
                    if (CSW_PulseLenght == 0) {
                        CSW_PulseLenght = tapeReadByte(cswBlock) | (tapeReadByte(cswBlock) << 8) | (tapeReadByte(cswBlock) << 16) | (tapeReadByte(cswBlock) << 24);
                    }
                    fseek(tape,tapeData - 0x0a,SEEK_CUR);
                    tapebufByteCount = tapeBlockLen;
                } else {
                    CSW_PulseLenght = tapeReadByte(tape);
                    if (CSW_PulseLenght == 0) {
                        CSW_PulseLenght = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
                        tapebufByteCount += 4;
                    }
                }

                tapePhase=TAPE_PHASE_CSW;
                tapeNext = CSW_SampleRate * CSW_PulseLenght;

                return;

            case 0x19:

                tapeData = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);

                tapeBlkPauseLen = (tapeReadByte(tape) | (tapeReadByte(tape) << 8)) * 3500;

                totp = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
                npp = tapeReadByte(tape);
                asp = tapeReadByte(tape);
                if (asp == 0) asp = 256;

                totd = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
                npd = tapeReadByte(tape);
                asd = tapeReadByte(tape);
                if (asd == 0) asd = 256;

                tapebufByteCount += 18;

                // Calc number of bits -> nb = ceil(log2(asd))
                nb = 0;
                for (int i = asd; i > 0; i >>=1, nb++);
                if ((asd & (asd - 1)) == 0) nb--;

                tapeBlkPauseLen *= tapeCompensation; // Apply TZX compensation

                // Populate Pilot and Sync definition table
                if (totp > 0) {

                    // Allocate memory for the array of pointers to struct Symdef
                    SymDefTable = new Symdef[asp];

                    // Allocate memory for each row
                    for (int i = 0; i < asp; i++) {
                        // Initialize each element in the row
                        SymDefTable[i].SymbolFlags = tapeReadByte(tape);
                        tapebufByteCount += 1;
                        SymDefTable[i].PulseLenghts = new uint16_t[npp];
                        for(int j = 0; j < npp; j++) {
                            SymDefTable[i].PulseLenghts[j] = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                            SymDefTable[i].PulseLenghts[j] *= tapeCompensation; // Apply TZX compensation
                            tapebufByteCount += 2;
                        }

                    }

                    // Read pulse data
                    GDBsymbol = tapeReadByte(tape); // Read Symbol to be represented from PRLE[0]

                    applySymbolFlags();

                    // Get first pulse lenght from array of pulse lenghts
                    tapeNext = SymDefTable[GDBsymbol].PulseLenghts[0];

                    // Get number of repetitions from PRLE[0]
                    tapeHdrPulses = tapeReadByte(tape) | (tapeReadByte(tape) << 8); // Number of repetitions of symbol

                    curGDBSymbol = 0;
                    curGDBPulse = 0;

                    tapebufByteCount += 3;

                    tapePhase=TAPE_PHASE_GDB_PILOTSYNC;

                } else if (totd > 0) {

                    // Allocate memory for the array of pointers to struct Symdef
                    SymDefTable = new Symdef[asd];

                    // Allocate memory for each row
                    for (int i = 0; i < asd; i++) {
                        // Initialize each element in the row
                        SymDefTable[i].SymbolFlags = tapeReadByte(tape);
                        tapebufByteCount += 1;
                        SymDefTable[i].PulseLenghts = new uint16_t[npd];
                        for(int j = 0; j < npd; j++) {
                            SymDefTable[i].PulseLenghts[j] = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                            SymDefTable[i].PulseLenghts[j] *= tapeCompensation; // Apply TZX compensation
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

                    // Get first pulse lenght from array of pulse lenghts
                    tapeNext = SymDefTable[GDBsymbol].PulseLenghts[0];
                    tapePhase = TAPE_PHASE_GDB_DATA;

                }

                // Provisional GDB in development
                tapeBlockLen += tapeData + 4 + 1;
                tapebufByteCount += 1;

                return;

            case 0x20:

                tapeBlkPauseLen = (tapeReadByte(tape) | (tapeReadByte(tape) << 8)) * 3500;

                if (tapeBlkPauseLen == 0 && !cfg.stopBlocks) {

                    // "Stop the tape", where the motor already does it: passed by
                    tapeBlockLen += 2 + 1;
                    tapebufByteCount += 2 + 1;
                    break;

                } else if (tapeBlkPauseLen == 0) {

                    Stop();

                    if (tapeCurBlock < (tapeNumBlocks - 1)) {
                        tapeCurBlock++;
                    } else {
                        tapeCurBlock = 0;
                        rewind(tape);
                    }

                } else {

                    tapeBlkPauseLen *= tapeCompensation; // Apply TZX compensation

                    tapeBlockLen += 2 + 1;
                    tapebufByteCount += 2 + 1;

                    tapeEarBit = TAPELOW;
                    tapePhase=TAPE_PHASE_PAUSE;
                    tapeNext=tapeBlkPauseLen;

                    tapeCurByte = tapeReadByte(tape);

                }

                return;

            case 0x21:

                tapeData = tapeReadByte(tape);
                fseek(tape,tapeData,SEEK_CUR);
                tapeData += 0x01 + 1;

                tapeBlockLen += tapeData;
                tapebufByteCount += tapeData;

                break;

            case 0x22:

                tapeBlockLen++;
                tapebufByteCount++;

                break;

            case 0x23:

                jumpDistance = tapeReadByte(tape) | (tapeReadByte(tape) << 8);

                tapeCurBlock += jumpDistance;

                if (tapeCurBlock >= (tapeNumBlocks - 1)) {
                    tapeCurBlock = 0;
                    Stop();
                    rewind(tape);
                    return;
                }

                if (tapeCurBlock < 0) tapeCurBlock = 0;

                tapeBlockLen += 2 + 1;
                tapebufByteCount += 2 + 1;

                fseek(tape,CalcTZXBlockPos(tapeCurBlock),SEEK_SET);

                tapeCurByte = tapeReadByte(tape);

                continue;

            case 0x24:

                nLoops=tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                loopStart = tapeCurBlock;
                loop_first = true;

                tapeBlockLen += 2 + 1;
                tapebufByteCount += 2 + 1;

                break;

            case 0x25:

                if (loop_first) {
                    tapeBlockLen++;
                    tapebufByteCount++;
                    loop_tapeBlockLen = tapeBlockLen;
                    loop_tapebufByteCount = tapebufByteCount;
                    loop_first = false;
                }

                nLoops--;

                if (nLoops > 0) {
                    tapeCurBlock = loopStart;
                    fseek(tape,CalcTZXBlockPos(tapeCurBlock + 1),SEEK_SET);
                } else {
                    tapeBlockLen = loop_tapeBlockLen;
                    tapebufByteCount = loop_tapebufByteCount;
                }

                break;

            case 0x26: // Call Sequence

                if (callSeq == 0) {
                    callSeq = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                    tapeBlockLen += (callSeq << 1) + 1;
                    tapebufByteCount += (callSeq << 1) + 1;
                } else {
                    fseek(tape, (callSeq << 1) + 2 ,SEEK_CUR);
                }

                jumpDistance = tapeReadByte(tape) | (tapeReadByte(tape) << 8);

                callBlock = tapeCurBlock;

                tapeCurBlock += jumpDistance;

                callSeq--;

                if (tapeCurBlock >= (tapeNumBlocks - 1)) {
                    tapeCurBlock = 0;
                    Stop();
                    rewind(tape);
                    return;
                }

                if (tapeCurBlock < 0) tapeCurBlock = 0;

                fseek(tape,CalcTZXBlockPos(tapeCurBlock),SEEK_SET);

                tapeCurByte = tapeReadByte(tape);

                continue;

            case 0x27: // Return from Sequence

                tapeCurBlock = callBlock;

                if (callSeq == 0) tapeCurBlock++;

                tapeBlockLen++;
                tapebufByteCount++;

                fseek(tape,CalcTZXBlockPos(tapeCurBlock),SEEK_SET);

                tapeCurByte = tapeReadByte(tape);

                continue;

            case 0x28: // Select Block

                // NOTE: Selection dialog not implemented. Now, this just jumps to next block.

                tapeData = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                fseek(tape,tapeData,SEEK_CUR);
                tapeData += 0x02 + 1;

                tapeBlockLen += tapeData;
                tapebufByteCount += tapeData;

                break;

            case 0x2A:

                // Stop the tape if in 48K mode: only the Spectrum has one
                fseek(tape,4,SEEK_CUR);

                if (is48K) {

                    Stop();

                    if (tapeCurBlock < (tapeNumBlocks - 1)) {
                        tapeCurBlock++;
                    } else {
                        tapeCurBlock = 0;
                        rewind(tape);
                    }

                    return;

                }

                tapeBlockLen += 4 + 1;
                tapebufByteCount += 4 + 1;

                break;

            case 0x2B:

                fseek(tape,4,SEEK_CUR);
                tapeEarBit = tapeReadByte(tape);

                tapeBlockLen += 5 + 1;
                tapebufByteCount += 5 + 1;

                break;

            case 0x30:

                tapeData = tapeReadByte(tape);
                fseek(tape,tapeData,SEEK_CUR);
                tapeData += 0x01 + 1;

                tapeBlockLen += tapeData;
                tapebufByteCount += tapeData;

                break;

            case 0x31:

                fseek(tape,1,SEEK_CUR);
                tapeData = tapeReadByte(tape);
                fseek(tape,tapeData,SEEK_CUR);
                tapeData += 0x02 + 1;

                tapeBlockLen += tapeData;
                tapebufByteCount += tapeData;

                break;

            case 0x32:

                tapeData=tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                fseek(tape,tapeData,SEEK_CUR);
                tapeData += 0x02 + 1;

                tapeBlockLen += tapeData;
                tapebufByteCount += tapeData;

                break;

            case 0x33:

                tapeData = tapeReadByte(tape) * 3;
                fseek(tape,tapeData,SEEK_CUR);
                tapeData += 0x01 + 1;

                tapeBlockLen += tapeData;
                tapebufByteCount += tapeData;

                break;

            case 0x35:

                fseek(tape,0x10,SEEK_CUR);
                tapeData = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
                fseek(tape,tapeData,SEEK_CUR);
                tapeData += 0x14 + 1;

                tapeBlockLen += tapeData;
                tapebufByteCount += tapeData;

                break;

            case 0x4B: // Kansas City Standard data (TSX)
            {
                tape_kcs_t k;
                const uint32_t len = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
                k.pause = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                k.pilot = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                k.pilotPulses = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                k.zero = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                k.one = tapeReadByte(tape) | (tapeReadByte(tape) << 8);
                k.bitCfg = tapeReadByte(tape);
                k.byteCfg = tapeReadByte(tape);

                if (len < 12) { // Broken: what is left of it is passed by
                    fseek(tape, -(long) (12 - len), SEEK_CUR);
                    tapeBlockLen += len + 4 + 1;
                    tapebufByteCount += len + 4 + 1;
                    break;
                }

                tapeBlockLen += len + 4 + 1;
                tapebufByteCount += 0x10 + 1;

                if (k.pilotPulses == 0 && len == 12 && k.pause == 0) break; // Nothing to play

                tapeCurByte = tapeReadByte(tape); // First data byte, or the next block's id
                kcsSetup(k);
                return;
            }

            case 0x5a:

                fseek(tape,0x9,SEEK_CUR);

                tapeBlockLen += 9 + 1;
                tapebufByteCount += 9 + 1;

                break;

            default:

                // A block of TZX 1.10 or later the player does not know
                // (TZX_BlockLen only lets those through): skipped
                tapeData = tapeReadByte(tape) | (tapeReadByte(tape) << 8) | (tapeReadByte(tape) << 16) | (tapeReadByte(tape) << 24);
                fseek(tape,tapeData,SEEK_CUR);
                tapeData += 0x04 + 1;

                tapeBlockLen += tapeData;
                tapebufByteCount += tapeData;

                break;

        }

        tapeCurBlock++;
        tapeCurByte = tapeReadByte(tape);

    }

}
