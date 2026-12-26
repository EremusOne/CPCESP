/*

AY_REM - shared AY-3-8910 components for the RETROESPMachine emulators

Tag editing. See ay_tags.h.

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

#include "ay_tags.h"
#include "ay_player.h"
#include <string.h>

// PT3 module header: 30 bytes of text naming the tracker, the title, " by " and the
// author, up to the first data at 0x63
#define PT3_TITLE   0x1E
#define PT3_AUTHOR  0x42
#define PT3_HEADER  0x63

// VGM header, 32 bit little endian fields, relative to the field
#define VGM_EOF     0x04
#define VGM_GD3     0x14
#define GD3_FIELDS  11          // track, game, system and author, each in English and
                                // Japanese, then date, ripper and notes
#define GD3_TRACK   0
#define GD3_AUTHOR  6

static uint32_t get32(const uint8_t* p) {
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t) p[3] << 24;
}

static void put32(uint8_t* p, uint32_t v) {
    p[0] = v;
    p[1] = v >> 8;
    p[2] = v >> 16;
    p[3] = v >> 24;
}

static char printable(char c) {
    return c >= 32 && c <= 126 ? c : '?';
}

// A PT3 text field: the text, then spaces up to its 32 characters, as trackers pad them
static bool pt3Field(const ay_file_t& f, uint32_t pos, const char* text) {
    uint8_t field[AYTAGS_PT3_LEN];
    memset(field, ' ', sizeof(field));
    for (int i = 0; i < AYTAGS_PT3_LEN && text[i]; i++) field[i] = printable(text[i]);
    return f.write(f.ctx, pos, field, sizeof(field));
}

static bool writePT3(const ay_file_t& f, const char* title, const char* author) {

    if (f.len < PT3_HEADER) return false;

    // A Turbosound file has a second module, with a header of its own
    uint32_t modules[2] = { 0, 0 };
    int n = 1;
    uint8_t foot[16];
    if (f.len > 16 && f.read(f.ctx, f.len - 16, foot, 16) == 16 &&
        !memcmp(foot + 12, "02TS", 4) && !memcmp(foot, "PT3!", 4) && !memcmp(foot + 6, "PT3!", 4)) {
        const uint32_t size1 = foot[4] | foot[5] << 8;
        const uint32_t size2 = foot[10] | foot[11] << 8;
        if (size1 + size2 <= f.len - 16 && size2 >= PT3_HEADER) modules[n++] = size1;
    }

    for (int m = 0; m < n; m++)
        if (!pt3Field(f, modules[m] + PT3_TITLE, title) || !pt3Field(f, modules[m] + PT3_AUTHOR, author))
            return false;

    return true;

}

// A GD3 field written as UTF-16, with its terminating zero
static bool gd3Text(const ay_file_t& f, uint32_t& pos, const char* text) {
    uint8_t buf[2 * AYTAGS_VGM_LEN + 2];
    int n = 0;
    for (int i = 0; i < AYTAGS_VGM_LEN && text[i]; i++) {
        buf[n++] = printable(text[i]);
        buf[n++] = 0;
    }
    buf[n++] = 0;
    buf[n++] = 0;
    if (!f.write(f.ctx, pos, buf, n)) return false;
    pos += n;
    return true;
}

static uint32_t gd3TextLen(const char* text) {
    return 2 * (strnlen(text, AYTAGS_VGM_LEN) + 1);
}

static bool writeVGM(const ay_file_t& f, const char* title, const char* author, uint8_t* scratch, uint32_t scratchLen) {

    uint8_t hdr[0x40];
    if (f.len < sizeof(hdr) || f.read(f.ctx, 0, hdr, sizeof(hdr)) != sizeof(hdr) || memcmp(hdr, "Vgm ", 4)) return false;

    // The old tag, whole, into scratch. It must end the file: whatever came after it
    // would be overwritten, or left behind, by a tag of another length.
    uint32_t tagPos, bodyLen = 0;
    const uint32_t gd3 = get32(hdr + VGM_GD3);
    if (gd3) {
        tagPos = VGM_GD3 + gd3;
        uint8_t th[12];
        if (tagPos + 12 > f.len || f.read(f.ctx, tagPos, th, 12) != 12 || memcmp(th, "Gd3 ", 4)) return false;
        bodyLen = get32(th + 8);
        if (tagPos + 12 + bodyLen != f.len || bodyLen > scratchLen) return false;
        if (f.read(f.ctx, tagPos + 12, scratch, bodyLen) != bodyLen) return false;
    } else {
        // No tag: one goes where the data ends
        const uint32_t eof = get32(hdr + VGM_EOF);
        tagPos = eof && VGM_EOF + eof < f.len ? VGM_EOF + eof : f.len;
    }

    // The old fields, as UTF-16 ranges of scratch; missing ones are empty
    uint32_t start[GD3_FIELDS], len[GD3_FIELDS];
    uint32_t p = 0;
    for (int i = 0; i < GD3_FIELDS; i++) {
        start[i] = p;
        while (p + 1 < bodyLen && (scratch[p] | scratch[p + 1])) p += 2;
        len[i] = p < bodyLen ? p - start[i] : 0;
        if (p + 1 < bodyLen) p += 2;    // its zero
    }

    uint32_t newLen = 0;
    for (int i = 0; i < GD3_FIELDS; i++)
        newLen += i == GD3_TRACK ? gd3TextLen(title) : i == GD3_AUTHOR ? gd3TextLen(author) : len[i] + 2;

    // The tag, then the header offsets that lead to it, then the file cut to its end
    uint8_t th[12] = { 'G', 'd', '3', ' ' };
    put32(th + 4, 0x100);
    put32(th + 8, newLen);
    uint32_t pos = tagPos;
    if (!f.write(f.ctx, pos, th, 12)) return false;
    pos += 12;

    static const uint8_t zero[2] = { 0, 0 };
    for (int i = 0; i < GD3_FIELDS; i++) {
        if (i == GD3_TRACK || i == GD3_AUTHOR) {
            if (!gd3Text(f, pos, i == GD3_TRACK ? title : author)) return false;
            continue;
        }
        if (len[i] && !f.write(f.ctx, pos, scratch + start[i], len[i])) return false;
        pos += len[i];
        if (!f.write(f.ctx, pos, zero, 2)) return false;
        pos += 2;
    }

    uint8_t off[4];
    put32(off, tagPos - VGM_GD3);
    if (!f.write(f.ctx, VGM_GD3, off, 4)) return false;
    put32(off, pos - VGM_EOF);
    if (!f.write(f.ctx, VGM_EOF, off, 4)) return false;

    return pos >= f.len || f.truncate(f.ctx, pos);

}

bool ayWriteTags(const ay_file_t& file, int fmt, const char* title, const char* author,
                 uint8_t* scratch, uint32_t scratchLen) {
    if (fmt == AYPlayer::FMT_PT3) return writePT3(file, title, author);
    if (fmt == AYPlayer::FMT_VGM) return writeVGM(file, title, author, scratch, scratchLen);
    return false;
}
