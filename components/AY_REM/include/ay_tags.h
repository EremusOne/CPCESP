/*

AY_REM - shared AY-3-8910 components for the RETROESPMachine emulators

Tag editing: rewrites the title and author a music file carries, in place.

  PT3  The two 32 character text fields of the module header (in both modules of a
       Turbosound file). The file keeps its size.
  VGM  The English track name and author of the GD3 tag at the end of the file; its
       other fields are kept as they were. Only the tag and two header offsets are
       written, never the music data, and the file is cut if the tag gets shorter.

PSG has nowhere to keep them, and a .vgz would have to be packed again: neither is
editable. The file is reached through callbacks, as AYPlayer's sources are.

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

#ifndef AY_TAGS_H
#define AY_TAGS_H

#include <stdint.h>

// A file open for reading and writing
struct ay_file_t {
    uint32_t (*read)(void* ctx, uint32_t pos, uint8_t* buf, uint32_t len);     // bytes read
    bool     (*write)(void* ctx, uint32_t pos, const uint8_t* buf, uint32_t len);
    bool     (*truncate)(void* ctx, uint32_t len);
    void*    ctx;
    uint32_t len;
};

#define AYTAGS_PT3_LEN 32       // longest title or author a PT3 holds
#define AYTAGS_VGM_LEN 64       // longest AYPlayer shows from a VGM

// Title and author, in printable ASCII (anything else is written as '?'), longer ones
// cut to the format's length. fmt is AYPlayer::FMT_PT3 or FMT_VGM. For a VGM, scratch
// holds its old GD3 tag while the new one is written: a larger tag is refused. False
// if the file is not what fmt says, or on an error writing it.
bool ayWriteTags(const ay_file_t& file, int fmt, const char* title, const char* author,
                 uint8_t* scratch, uint32_t scratchLen);

#endif
