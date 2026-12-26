/*

TAPE_REM, the tape player shared by the RETROESPMachine emulators

Writing and editing tapes. The block shuffling follows ESPectrum's
Tape::removeSelectedBlocks / moveSelectedBlocks, made format independent:
a block is a range of bytes in the file, wherever it comes from.

Copyright (c) 2023-2026 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]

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
#include "esp_heap_caps.h"
#include "tape_rem.h"

static const uint8_t TZX_HEADER[10] = { 'Z', 'X', 'T', 'a', 'p', 'e', '!', 0x1a, 1, 20 }; // TZX 1.20

// Copy buffers come from PSRAM when there is some: these run from the menus,
// on a main task stack with no room for them
static uint8_t* copyBuffer(size_t size) {
    uint8_t* buf = (uint8_t*) heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
    if (!buf) buf = (uint8_t*) malloc(size);
    return buf;
}

// An empty TZX: just the header. A tape to SAVE to.
bool TAPE_REM::createEmpty(const string& fname) {

    FILE* f = fopen(fname.c_str(), "wb");
    if (!f) {
        error(TAPE_ERR_WRITE);
        return false;
    }

    bool ok = fwrite(TZX_HEADER, 1, sizeof(TZX_HEADER), f) == sizeof(TZX_HEADER);
    if (fclose(f) == EOF) ok = false;

    if (!ok) error(TAPE_ERR_WRITE);

    return ok;

}

// Append a turbo speed data block (0x11) at the end of the tape
bool TAPE_REM::appendTurboBlock(const tape_turbo_t& t, const uint8_t* data, uint32_t len) {

    if (tape == NULL || tapeFileType != TAPE_FTYPE_TZX || tapeIsReadOnly) {
        error(TAPE_ERR_WRITE);
        return false;
    }

    uint8_t hdr[19];
    hdr[0] = 0x11;
    hdr[1] = t.pilot & 0xff;       hdr[2] = t.pilot >> 8;
    hdr[3] = t.sync1 & 0xff;       hdr[4] = t.sync1 >> 8;
    hdr[5] = t.sync2 & 0xff;       hdr[6] = t.sync2 >> 8;
    hdr[7] = t.zero & 0xff;        hdr[8] = t.zero >> 8;
    hdr[9] = t.one & 0xff;         hdr[10] = t.one >> 8;
    hdr[11] = t.pilotPulses & 0xff; hdr[12] = t.pilotPulses >> 8;
    hdr[13] = t.usedBits;
    hdr[14] = t.pause & 0xff;      hdr[15] = t.pause >> 8;
    hdr[16] = len & 0xff;          hdr[17] = (len >> 8) & 0xff; hdr[18] = (len >> 16) & 0xff;

    fseek(tape, 0, SEEK_END);
    bool ok = fwrite(hdr, 1, sizeof(hdr), tape) == sizeof(hdr);
    if (ok) ok = fwrite(data, 1, len, tape) == len;
    if (fflush(tape) != 0) ok = false;

    if (!ok) error(TAPE_ERR_WRITE);

    rescan();

    return ok;

}

// Append a Kansas City Standard block (0x4B, as in TSX files) at the end of the tape
bool TAPE_REM::appendKCSBlock(const tape_kcs_t& k, const uint8_t* data, uint32_t len) {

    if (tape == NULL || tapeFileType != TAPE_FTYPE_TZX || tapeIsReadOnly) {
        error(TAPE_ERR_WRITE);
        return false;
    }

    const uint32_t blen = len + 12;
    uint8_t hdr[17];
    hdr[0] = 0x4B;
    hdr[1] = blen & 0xff;            hdr[2] = (blen >> 8) & 0xff;
    hdr[3] = (blen >> 16) & 0xff;    hdr[4] = blen >> 24;
    hdr[5] = k.pause & 0xff;         hdr[6] = k.pause >> 8;
    hdr[7] = k.pilot & 0xff;         hdr[8] = k.pilot >> 8;
    hdr[9] = k.pilotPulses & 0xff;   hdr[10] = k.pilotPulses >> 8;
    hdr[11] = k.zero & 0xff;         hdr[12] = k.zero >> 8;
    hdr[13] = k.one & 0xff;          hdr[14] = k.one >> 8;
    hdr[15] = k.bitCfg;
    hdr[16] = k.byteCfg;

    fseek(tape, 0, SEEK_END);
    bool ok = fwrite(hdr, 1, sizeof(hdr), tape) == sizeof(hdr);
    if (ok && len) ok = fwrite(data, 1, len, tape) == len;
    if (fflush(tape) != 0) ok = false;

    if (!ok) error(TAPE_ERR_WRITE);

    rescan();

    return ok;

}

static const uint8_t CAS_HEADER[8] = { 0x1F, 0xA6, 0xDE, 0xBA, 0xCC, 0x13, 0x7D, 0x74 };

// Append a block to an MSX CAS file: zeros up to a multiple of 8, the header
// and the data. An empty file becomes a CAS with it.
bool TAPE_REM::appendCASBlock(const uint8_t* data, uint32_t len) {

    if (tape == NULL || tapeIsReadOnly || (tapeFileType != TAPE_FTYPE_CAS && tapeFileSize != 0)) {
        error(TAPE_ERR_WRITE);
        return false;
    }

    static const uint8_t zeros[8] = { 0 };

    fseek(tape, 0, SEEK_END);
    const long end = ftell(tape);
    bool ok = end >= 0;
    if (ok && (end & 7)) ok = fwrite(zeros, 1, 8 - (end & 7), tape) == (size_t) (8 - (end & 7));
    if (ok) ok = fwrite(CAS_HEADER, 1, sizeof(CAS_HEADER), tape) == sizeof(CAS_HEADER);
    if (ok && len) ok = fwrite(data, 1, len, tape) == len;
    if (fflush(tape) != 0) ok = false;

    if (!ok) error(TAPE_ERR_WRITE);

    if (tapeFileType != TAPE_FTYPE_CAS) {
        // It was empty: opened anew, now that it says what it is
        const string name = tapeFileName, path = tapeFilePath;
        return Open(name, path) && ok;
    }

    rescan();

    return ok;

}

// Append a pause block (0x20): silence on the tape. 0 would mean "stop the tape".
bool TAPE_REM::appendPause(uint16_t ms) {

    if (tape == NULL || tapeFileType != TAPE_FTYPE_TZX || tapeIsReadOnly || ms == 0) {
        error(TAPE_ERR_WRITE);
        return false;
    }

    const uint8_t blk[3] = { 0x20, (uint8_t) (ms & 0xff), (uint8_t) (ms >> 8) };

    fseek(tape, 0, SEEK_END);
    bool ok = fwrite(blk, 1, sizeof(blk), tape) == sizeof(blk);
    if (fflush(tape) != 0) ok = false;

    if (!ok) error(TAPE_ERR_WRITE);

    rescan();

    return ok;

}

// Overwrite bytes in place (a name in a header, its checksum)
bool TAPE_REM::writeAt(uint32_t pos, const uint8_t* data, uint32_t len) {

    if (tape == NULL || tapeIsReadOnly) {
        error(TAPE_ERR_WRITE);
        return false;
    }

    long bck = ftell(tape);
    fseek(tape, pos, SEEK_SET);
    bool ok = fwrite(data, 1, len, tape) == len;
    if (fflush(tape) != 0) ok = false;
    fseek(tape, bck, SEEK_SET);

    if (!ok) error(TAPE_ERR_WRITE);

    return ok;

}

// Write the tape again with only the given blocks, in the given order: this
// is both deleting and moving. The file header (TZX) is kept.
bool TAPE_REM::rewriteBlocks(const std::vector<int>& order) {

    if (tape == NULL || tapeIsReadOnly || (tapeFileType != TAPE_FTYPE_TAP && tapeFileType != TAPE_FTYPE_TZX && tapeFileType != TAPE_FTYPE_CAS)) {
        error(TAPE_ERR_WRITE);
        return false;
    }

    string dir = cfg.tmpDir ? cfg.tmpDir() : "";
    if (dir == "") {
        error(TAPE_ERR_WRITE);
        return false;
    }

    // Where every block is
    std::vector<tape_block_info_t> blocks(tapeNumBlocks);
    for (int i = 0; i < tapeNumBlocks; i++)
        if (!blockInfo(i, blocks[i])) {
            error(TAPE_ERR_BLOCK);
            return false;
        }

    const size_t bufSize = 2048;
    uint8_t* buffer = copyBuffer(bufSize);
    if (!buffer) {
        error(TAPE_ERR_WRITE);
        return false;
    }

    string tmpName = dir + "/tape.tmp";
    FILE* out = fopen(tmpName.c_str(), "wb");
    if (!out) {
        free(buffer);
        error(TAPE_ERR_WRITE);
        return false;
    }

    auto copy = [&](uint32_t pos, uint32_t len) {
        fseek(tape, pos, SEEK_SET);
        while (len) {
            size_t n = len < bufSize ? len : bufSize;
            if (fread(buffer, 1, n, tape) != n) return false;
            if (fwrite(buffer, 1, n, out) != n) return false;
            len -= n;
        }
        return true;
    };

    // A CAS block's header goes at a multiple of 8: a block that ended the
    // file (and may not fill its last 8 bytes) is padded with zeros when
    // another comes after it
    static const uint8_t zeros[8] = { 0 };
    long written = 0;

    bool ok = true;
    if (tapeFileType == TAPE_FTYPE_TZX) ok = copy(0, 10);
    for (int b : order) {
        if (!ok) break;
        if (b < 0 || b >= tapeNumBlocks) continue;
        if (tapeFileType == TAPE_FTYPE_CAS && (written & 7)) {
            ok = fwrite(zeros, 1, 8 - (written & 7), out) == (size_t) (8 - (written & 7));
            written += 8 - (written & 7);
            if (!ok) break;
        }
        ok = copy(blocks[b].pos, blocks[b].len);
        written += blocks[b].len;
    }

    if (fclose(out) == EOF) ok = false;
    free(buffer);

    if (!ok) {
        remove(tmpName.c_str());
        error(TAPE_ERR_WRITE);
        return false;
    }

    // Put the new tape in place of the old one and open it again
    const string name = tapeFileName, path = tapeFilePath;
    const int block = tapeCurBlock;

    Eject();

    string fname = path + name;
    remove(fname.c_str());
    if (rename(tmpName.c_str(), fname.c_str()) != 0) {
        error(TAPE_ERR_WRITE);
        return false;
    }

    if (!Open(name, path)) return false;

    tapeCurBlock = block < tapeNumBlocks ? block : 0;

    return true;

}
