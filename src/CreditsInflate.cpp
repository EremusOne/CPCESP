/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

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

// The credits' music is packed (zlib) to save flash; this
// unpacks it into RAM when they start, through miniz as the tapes do (Tape.cpp: tapeInflate): the
// window in PSRAM and the output through a buffer in internal RAM, copied to where it goes. Never
// inflating straight into PSRAM: miniz's copy from the window to the output zeroed words there on an
// ESP32 rev1 (the PSRAM cache errata; the workaround is off).

#include "miniz/miniz.h"

#include "esp_heap_caps.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

bool creditsInflate(const uint8_t* src, uint32_t srcLen, uint8_t* dst, uint32_t dstLen) {

    const size_t bufSize = 4096;
    uint8_t* dict = (uint8_t*) heap_caps_malloc(TINFL_LZ_DICT_SIZE, MALLOC_CAP_SPIRAM);
    uint8_t* outbuf = (uint8_t*) heap_caps_malloc(bufSize, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);

    bool ok = dict && outbuf;
    uint32_t done = 0;

    z_stream stream;
    memset(&stream, 0, sizeof(stream));
    if (ok) ok = inflateInit(&stream, dict) == Z_OK;

    if (ok) {
        stream.next_in = src;
        stream.avail_in = srcLen;
        for (;;) {
            stream.next_out = outbuf;
            stream.avail_out = bufSize;
            const int status = inflate(&stream, Z_SYNC_FLUSH);
            const size_t n = bufSize - stream.avail_out;
            if (n) {
                if (done + n > dstLen) { ok = false; break; }
                memcpy(dst + done, outbuf, n);
                done += n;
            }
            if (status == Z_STREAM_END) break;
            if (status != Z_OK) { ok = false; break; }
        }
        inflateEnd(&stream);
    }

    free(dict);
    free(outbuf);

    return ok && done == dstLen;

}
