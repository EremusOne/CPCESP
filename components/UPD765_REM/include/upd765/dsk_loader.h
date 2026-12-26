/*

UPD765_REM, the uPD765 disk controller shared by the RETROESPMachine emulators

Copyright (c) 2025-2026 Víctor Iborra [Eremus]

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

#ifndef DSK_LOADER_H
#define DSK_LOADER_H

#include <stdint.h>
#include <stddef.h>
#include "upd765/disk.h"

// Tipos de disco vacío para createEmpty() (+3DOS)
enum DiskType {
    DISK_40T_1S = 0,  // 40 pistas, 1 cara (~180KB)
    DISK_40T_2S = 1,  // 40 pistas, 2 caras (~360KB)
    DISK_80T_2S = 2   // 80 pistas, 2 caras (~720KB)
};

// A blank disk for createBlank(): every track alike, as a FORMAT of the DOS leaves it.
// sectors 0 is an unformatted disk, for the machine to format: tracks and sides are then
// how far the drive may write on it
struct DSKFormat {
    uint8_t tracks;     // A side
    uint8_t sides;      // 1 or 2
    uint8_t sectors;    // A track; 0: unformatted
    uint8_t firstId;    // R of the first sector, the next ones follow it
    uint8_t sizeCode;   // N: 128 << N bytes a sector
    uint8_t interleave; // 1: in order; 2: every other one (C1 C6 C2 C7... as AMSDOS formats)
    uint8_t gap3;       // GAP3 of the FORMAT, in the Track-Info and between the sectors
    uint8_t filler;     // Byte the sectors are filled with
    uint8_t flippy;     // 1: side 1 is the other face of a 3" disk, H 0 as a single head drive
                        // formats it, turned over (rvmDiskFlip); 0: H is the side (two heads)
};

// Why the last load failed
enum DSKLoadError {
    DSK_OK = 0,
    DSK_ERR_FILE,    // Could not be read
    DSK_ERR_FORMAT,  // Not a DSK or EDSK
    DSK_ERR_MEMORY   // Not enough PSRAM for it
};

class DSKLoader {
public:
    static rvmDisk* load(const char* path);
    static DSKLoadError lastError;
    static bool saveTrack(rvmDisk* disk, int track);  // One written track, in its place in the file
    static bool sync(rvmDisk* disk);                  // What saveTrack wrote, onto the card (fflush + fsync)
    static bool flush(rvmDisk* disk);                 // Every written track in place, then sync
    static bool save(rvmDisk* disk);                  // flush, or the whole file again if a track no longer fits
    static bool createEmpty(const char* path, DiskType type);       // +3DOS, a standard DSK
    static bool createBlank(const char* path, const DSKFormat& f);  // Any other, an EDSK

    // The emulator's name, in the header of the files it creates or writes again (up to 14
    // characters)
    static const char* creator;

private:
    static rvmDisk* parseDSK(const uint8_t* data, size_t size);
    static rvmDisk* parseEDSK(const uint8_t* data, size_t size);
};

#endif
