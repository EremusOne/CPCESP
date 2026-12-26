/*
Copyright ©2017 Juan Carlos González Amestoy

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
*/

#ifndef __rvmDisk
#define __rvmDisk

#include <inttypes.h>

// UPD765_REM_IRAM (the emulator's CMake COMPILE_OPTIONS, on the ESP32): the code that runs at
// each access to the FDC's ports and at each byte of the disk, in IRAM, out of reach of the
// flash cache misses. The commands' state machine stays in flash, out of line (UPD765_REM_COLD)
#if defined(UPD765_REM_IRAM) && defined(ESP_PLATFORM)
#include "esp_attr.h"
#define UPD765_REM_HOT IRAM_ATTR
#define UPD765_REM_COLD __attribute__((noinline))
#else
#define UPD765_REM_HOT
#define UPD765_REM_COLD
#endif

#define kRVMDiskControlRead     0x000
#define kRVMDiskControlSeekUp   0x100
#define kRVMDiskControlSeekDown 0x300
#define kRVMDiskControlWrite    0x400

#define kRVMDiskOutStepping 0x40
#define kRVMDiskOutTrack0   0x80
#define kRVMDiskOutIndex    0x20

// Máximo de sectores por cara de pista (para EDSK con formatos exóticos)
#define RVM_MAX_SECTORS_PER_SIDE 29

// Metadata de un sector (preservada para guardar EDSK)
typedef struct {
  uint8_t track;      // C - Cylinder
  uint8_t side;       // H - Head
  uint8_t sector;     // R - Sector ID
  uint8_t size;       // N - Size code (0=128, 1=256, 2=512, 3=1024...)
  uint8_t st1;        // Status Register 1 (errores)
  uint8_t st2;        // Status Register 2 (errores)
  uint16_t dataSize;  // Tamaño real de datos (puede diferir de 128<<N en EDSK)
} rvmSectorMeta;

// Metadata de una cara de pista
typedef struct {
  uint32_t fileOffset;    // Where this side's Track-Info block is in the file
  uint16_t fileSize;      // Its size in the file, in 256-byte units (0: not in the file)
  uint8_t gap3;           // GAP3 length
  uint8_t filler;         // Filler byte
  uint8_t sectorCount;    // Número de sectores en esta cara
  rvmSectorMeta sectors[RVM_MAX_SECTORS_PER_SIDE];
} rvmTrackSideMeta;

// Metadata de una pista completa (2 caras)
typedef struct {
  rvmTrackSideMeta sides[2];
  uint8_t formatted;      // 1 si la pista tiene formato válido
} rvmTrackMeta;

// A track is size bytes of MFM a turn (four cells a byte), each side in a buffer of its
// own. A side with nothing on it (side B of a single sided disk, say) shares the disk's
// zeroSide, which reads as the blank side it is, until something is written to it
typedef struct {
  uint32_t size;          // Bytes a turn; 0: unformatted, and data[] are NULL
  uint8_t *data[2];       // One buffer a side
  uint8_t dirty;          // Written since it last went to the file
}rvmDiskTrack;

// Bytes of a side's buffer for a track of this size: what the encoder fills and wraps at
static inline uint32_t rvmDiskSideBytes(uint32_t size) { return (size + 511) & ~511u; }
#define RVM_SIDE_HEADROOM 16  // Past it, for a turn that ends right at the end of the buffer

typedef struct {
  uint16_t tracks;
  uint8_t sides;
  uint32_t seekDelay;
  uint8_t a,s,sh;
  uint32_t t; //trackIndex
  uint32_t i; //index
  uint32_t id; //index delay
  uint8_t dirty;           // Some track is written and not yet in the file
  uint8_t wrote;           // Written to since the main loop last looked (upd765DiskController::TakeWrites)
  uint8_t needsSync;       // The file was written and not yet fsync'ed
  uint8_t wp;
  uint8_t isEDSK;         // 1 si fue cargado como EDSK
  uint8_t canWriteInPlace; // 1 si las pistas tienen offsets válidos para escritura directa
  uint8_t needsEjectToSave; // 1 si on-the-fly falló y necesita eject para guardar
  uint8_t flipped;         // Turned over (rvmDiskFlip): each track's sides swapped in memory
  char *filePath;          // Path of the DSK file (in PSRAM)
  void* fileHandle;        // FILE* handle kept open for fast writes (cast to avoid including stdio.h)
  rvmDiskTrack *actual;
  rvmDiskTrack *index;
  uint8_t *zeroSide;       // The sides with nothing on them (rvmDiskTrack)
  rvmTrackMeta *trackMeta; // Metadata para guardar EDSK (array de tracks)
}rvmDisk;

typedef struct {
  uint8_t track;
  uint8_t side;
  uint8_t sector;
  uint8_t size;
  uint8_t flag;
  uint8_t error;
  uint32_t rsize;
  uint8_t *data;
}rvmDiskSector;

#define kRVMDiskHeaderError 1
#define kRVMDiskDataError 2

rvmDisk* rvmDiskCreate(uint32_t tracks,uint32_t sides,uint32_t seekDelay);
void rvmDiskReset(rvmDisk *disk);
uint8_t* rvmDiskCreateSide(rvmDisk *disk, uint16_t track, uint8_t side, uint32_t size);
bool rvmDiskFillSides(rvmDisk *disk);
// The disk turned over, as a 3" disk taken out and put back the other way: side 0, the one a
// single head drive reads, is the file's side 1, and the other way round. The sides swap in
// memory, so the FDC and its hot path know nothing of it; DSKLoader swaps them back while it
// writes the file, which keeps them in place
void rvmDiskFlip(rvmDisk *disk);
void rvmDiskFlipTrack(rvmDisk *disk, int track);  // One track, what saving it needs
void rvmDiskFree(rvmDisk *disk);
void rvmDiskFreeTrack(rvmDisk *disk, uint16_t track);
uint8_t rvmDiskStep(rvmDisk *disk,uint32_t control);
void rvmDiskStepForward(rvmDisk *d, int steps);
void rvmDiskEndWrite(rvmDisk *d, uint32_t control);
uint32_t rvmDiskFindID(rvmDisk *disk, uint32_t side, uint8_t r);  // Fast mode (rvmUpd765SetFast)
void rvmDiskEncodeTrack(uint8_t *tr,uint32_t trsz,rvmDiskSector *sectors,uint8_t gap3);

uint16_t rvmDiskReadDataByte(rvmDisk *disk, uint16_t side);
#endif
