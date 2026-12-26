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

#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
#include "upd765/disk.h"
#include "upd765/dsk_loader.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_random.h"

#include "freertos/FreeRTOS.h"

#pragma GCC optimize("O3")

rvmDisk* rvmDiskCreate(uint32_t tracks,uint32_t sides,uint32_t seekDelay) {

  rvmDisk *r = (rvmDisk *) heap_caps_calloc(1, sizeof(rvmDisk), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!r) return nullptr;

  // calloc leaves every flag at 0 and every pointer at NULL
  r->tracks=tracks;
  r->sides=sides > 2 ? 2 : sides;
  r->seekDelay=100; //Todo: Adjust this

  r->index = (rvmDiskTrack *) heap_caps_calloc(r->tracks,sizeof(rvmDiskTrack),MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);

  // Allocate track metadata array
  r->trackMeta = (rvmTrackMeta *) heap_caps_calloc(r->tracks, sizeof(rvmTrackMeta), MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);

  if (!r->index || !r->trackMeta) {
    rvmDiskFree(r);
    return nullptr;
  }

  return r;
}

void rvmDiskReset(rvmDisk *disk) {

  if (!disk) return;

  disk->t = 0;  // Volver a pista 0
  disk->i = 0;  // Volver al inicio de la pista (índice)
  disk->id = 0; // Cancelar retardos de índice

  disk->a = 0;
  disk->s = 0;
  disk->sh = 0;

  // Actualizar el puntero a la pista actual (track 0, side 0)
  // Asumiendo que 'index' es el array base de pistas y están ordenadas:
  // Track 0 Side 0 suele ser la primera.
  if (disk->index) {
      disk->actual = disk->index;
  } else {
      disk->actual = nullptr;
  }

}

// A side of a track, blank, for size bytes of data (the track's turn is twice that, in MFM)
// if the track has no size yet. The other side, if it has nothing, is the zeroSide
uint8_t* rvmDiskCreateSide(rvmDisk *disk, uint16_t track, uint8_t side, uint32_t size) {
  if (track >= disk->tracks) return nullptr;

  rvmDiskTrack *t = disk->index + track;
  bool wasUnformatted = !t->size;
  if (wasUnformatted) t->size = size << 1;

  uint8_t *p = (uint8_t *) heap_caps_calloc(1, rvmDiskSideBytes(t->size) + RVM_SIDE_HEADROOM, MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
  if (!p) {
    // Out of PSRAM: a track just made stays unformatted rather than half made
    if (wasUnformatted) {
      t->size = 0;
      t->data[0] = t->data[1] = nullptr;
    }
    return nullptr;
  }

  if (t->data[side] != disk->zeroSide) free(t->data[side]);
  t->data[side] = p;
  if (!t->data[side ^ 1]) t->data[side ^ 1] = disk->zeroSide;  // Until the loader has it: rvmDiskFillSides

  return p;
}

// Once loaded, the sides with nothing on them get the zeroSide, as big as the biggest side
bool rvmDiskFillSides(rvmDisk *disk) {
  uint32_t bytes = rvmDiskSideBytes(6249 << 1);  // A track rvmDiskStep makes to format it
  for (uint32_t i = 0; i < disk->tracks; i++) {
    uint32_t b = rvmDiskSideBytes(disk->index[i].size);
    if (b > bytes) bytes = b;
  }

  disk->zeroSide = (uint8_t *) heap_caps_calloc(1, bytes + RVM_SIDE_HEADROOM, MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
  if (!disk->zeroSide) return false;

  for (uint32_t i = 0; i < disk->tracks; i++) {
    rvmDiskTrack *t = disk->index + i;
    if (!t->size) continue;
    if (!t->data[0]) t->data[0] = disk->zeroSide;
    if (!t->data[1]) t->data[1] = disk->zeroSide;
  }

  return true;
}

void rvmDiskFlipTrack(rvmDisk *disk, int track) {
  rvmDiskTrack *t = disk->index + track;
  uint8_t *d = t->data[0];
  t->data[0] = t->data[1];
  t->data[1] = d;
  rvmTrackSideMeta *m = disk->trackMeta[track].sides;
  rvmTrackSideMeta s = m[0];
  m[0] = m[1];
  m[1] = s;
}

void rvmDiskFlip(rvmDisk *disk) {
  for (int i = 0; i < disk->tracks; i++) rvmDiskFlipTrack(disk, i);
  disk->flipped ^= 1;
}

void rvmDiskFree(rvmDisk *disk) {
  // Close cached file handle if open
  if (disk->fileHandle) {
    fclose((FILE*)disk->fileHandle);
    disk->fileHandle = nullptr;
  }

  if (disk->index) {
    for(uint32_t i=0;i<disk->tracks;i++) {
      rvmDiskFreeTrack(disk,i);
    }
    free(disk->index);
  }

  free(disk->zeroSide);
  free(disk->trackMeta);
  free(disk->filePath);
  free(disk);
}

void rvmDiskFreeTrack(rvmDisk *disk,uint16_t track) {
  if(track<disk->tracks) {
    rvmDiskTrack *t=disk->index+track;
    for (int side = 0; side < 2; side++) {
      if (t->data[side] != disk->zeroSide) free(t->data[side]);
      t->data[side] = NULL;
    }
    t->size = 0;
  }
}

// Función optimizada para avanzar el disco N pasos de golpe
UPD765_REM_HOT void rvmDiskStepForward(rvmDisk *d, int steps) {

    if (!d || !d->actual) return;

    // Protección contra pista con tamaño inválido
    if (d->actual->size == 0) return;

    // Suma directa
    d->i += steps;

    // Comprobación de límite (simulando el disco circular)
    // Usamos while por si steps es muy grande (mayor que una vuelta completa),
    // aunque con 128 steps y pistas de ~50000 bits, un if suele bastar.
    while (d->i >= d->actual->size) {
        d->i -= d->actual->size;
    }
}

UPD765_REM_HOT uint8_t rvmDiskStep(rvmDisk *disk, uint32_t control) {

  disk->s = 0x0; // Reset status register

  if (!disk->t) disk->s |= kRVMDiskOutTrack0; // Señal de pista 0

  // ---------------------------------------------------------
  // CORRECCIÓN: Manejo de Pistas Vacías / No Formateadas
  // ---------------------------------------------------------

  const uint32_t side = (control >> 11) & 0x1;
  rvmDiskTrack *tr = disk->actual;
  uint8_t *data = nullptr;
  bool isUnformatted = (!tr || !(data = tr->data[side]) || tr->size == 0);

  // Caso 1: ESCRITURA en pista vacía (FORMAT)
  // Si intentamos escribir y la pista no existe, la creamos al vuelo. Lo mismo para
  // una cara sin nada, que hasta ahora compartía los ceros del disco (zeroSide)
  if ((control & kRVMDiskControlWrite) && (isUnformatted || data == disk->zeroSide)) {
      // 6249 bytes es el tamaño estándar "unformatted" para CPC/Spectrum (+/- un poco)
      data = rvmDiskCreateSide(disk, disk->t, side, 6249);

      // Actualizamos punteros
      disk->actual = disk->index + disk->t;
      isUnformatted = !data; // Still empty if there was no PSRAM for it

  }

  // Definimos el tamaño de la pista (real o virtual si está vacía)
  // AJUSTE FINO (RVM COMPATIBLE):
  // 12500 bytes es el tamaño aproximado de una pista RAW real.
  // A la velocidad de emulación, esto genera un timeout de ~1.6s por vuelta.
  // Total hasta error de OS: ~6 segundos (Igual que Retro Virtual Machine).
  uint32_t track_limit = isUnformatted ? 12498 : disk->actual->size;

  // ---------------------------------------------------------

  if (disk->id) { // Retardo de índice
    disk->id--;
    disk->s |= kRVMDiskOutIndex; // Señal de índice
    disk->i = 0xffffffff;
    return disk->s;
  }

  // Cachear valores en registros locales para acceso más rápido
  uint8_t sh = disk->sh;

  if (!sh) { // Necesitamos cargar un nuevo byte (o simularlo)

    uint32_t idx = disk->i;

    // Usamos el límite calculado (real o virtual)
    if (idx != 0xffffffff && idx >= track_limit) {

      // Fin de la vuelta
      disk->i = 0xffffffff;
      disk->id = 50; // Duración del pulso de índice (doblada)
      return disk->s; // Retornamos sin activar Index aun (se activará en la sig llamada por disk->id)

    } else {

      idx++;
      disk->i = idx;

      if (!isUnformatted) {
          // Lectura normal de memoria
          disk->a = data[idx];
      } else {
          // Lectura de pista vacía: Ruido o Ceros.
          // Devolver 0 simula un disco virgen perfecto.
          // Devolver random() simula un disco desimantado.
          // Para que CAT falle rápido, 0 es más seguro (no hay marcas accidentales).
          disk->a = 0;
      }
      sh = 8;
    }
  }

  if (control & kRVMDiskControlWrite) {
    // Si llegamos aquí con isUnformatted == true, algo raro pasó,
    // pero el Caso 1 arriba debería haberlo arreglado.

    uint8_t d = 8 - sh;
    uint8_t m = 0x3 << d;
    uint8_t a = disk->a;
    a = (a & ~m) | ((control & 0x3) << d);
    disk->a = a;
    sh -= 2;
    disk->sh = sh;

    if (!isUnformatted) {
      // The main loop puts dirty tracks on the card once the FDC is quiet
      disk->actual->dirty = 1;
      disk->dirty = 1;
      disk->wrote = 1;

      if (!sh) { // Escribir el byte completo
          data[disk->i] = a;
      }
    }

    return 0;

  } else {

    // Lectura
    uint8_t d = 8 - sh;
    uint8_t r = disk->s | ((disk->a >> d) & 0x3);
    disk->sh = sh - 2;
    return r;
  }
}

void rvmDiskEndWrite(rvmDisk *d,uint32_t control) {
  if(d->sh && d->i != 0xffffffff) {  // Not at the index hole, where there is no byte
    uint8_t *data = d->actual->data[(control >> 11) & 0x1];
    if (data && data != d->zeroSide) data[d->i] = d->a;
  }
}

// Raw byte where the sync of the next ID field of sector r starts, from where the head is on
// and once round the turn, or 0xffffffff. Fast mode turns the disk there (rvmUpd765SetFast).
// Scans the MFM cells once, with the last 24 in a window: the next sector, the usual
// case, is a few thousand cells away
uint32_t rvmDiskFindID(rvmDisk *disk, uint32_t side, uint8_t r) {
  rvmDiskTrack *t = disk->actual;
  const uint8_t *data = t ? t->data[side] : nullptr;
  if (!data || data == disk->zeroSide || !t->size) return 0xffffffff;

  const uint32_t cells = t->size << 2;
  const uint32_t from = (disk->i == 0xffffffff || disk->i >= t->size) ? 0 : (disk->i + 1) << 2;
  const uint64_t sync = 0x912291229122ULL;  // A1 A1 A1, first cell in the low bits
  uint64_t w = 0;

  for (uint32_t n = 0; n < cells + 24; n++) {  // + a sync across the index hole
    uint32_t o = from + n;
    if (o >= cells) o -= cells;
    w = (w >> 2) | ((uint64_t)((data[o >> 2] >> ((o & 3) << 1)) & 0x3) << 46);
    if (w != sync) continue;

    // FE C H R after it: one data bit a cell, its high bit
    uint8_t id[4];
    uint32_t c = o + 1;
    for (int b = 0; b < 4; b++) {
      uint8_t v = 0;
      for (int k = 0; k < 8; k++, c++) {
        if (c >= cells) c -= cells;
        v = (v << 1) | (((data[c >> 2] >> ((c & 3) << 1)) & 0x3) >> 1);
      }
      id[b] = v;
    }

    if (id[0] == 0xfe && id[3] == r) {
      uint32_t start = (o + 1 >= 24) ? o + 1 - 24 : o + 1 + cells - 24;  // The sync is 24 cells
      return start >> 2;
    }
  }

  return 0xffffffff;
}

// Tabla: Byte RAW (LSB First) -> 4 Bits DATA (Nibble)
// CORREGIDA: Los bits bajos del RAW corresponden a los bits ALTOS del Dato.
static const uint8_t DRAM_ATTR mfm_lookup[256] = {
    0, 0, 8, 0, 0, 0, 8, 0, 4, 4, 12, 4, 0, 0, 8, 0,
    0, 0, 8, 0, 0, 0, 8, 0, 4, 4, 12, 4, 0, 0, 8, 0,
    2, 2, 10, 2, 2, 2, 10, 2, 6, 6, 14, 6, 2, 2, 10, 2,
    0, 0, 8, 0, 0, 0, 8, 0, 4, 4, 12, 4, 0, 0, 8, 0,
    0, 0, 8, 0, 0, 0, 8, 0, 4, 4, 12, 4, 0, 0, 8, 0,
    0, 0, 8, 0, 0, 0, 8, 0, 4, 4, 12, 4, 0, 0, 8, 0,
    2, 2, 10, 2, 2, 2, 10, 2, 6, 6, 14, 6, 2, 2, 10, 2,
    0, 0, 8, 0, 0, 0, 8, 0, 4, 4, 12, 4, 0, 0, 8, 0,
    1, 1, 9, 1, 1, 1, 9, 1, 5, 5, 13, 5, 1, 1, 9, 1,
    1, 1, 9, 1, 1, 1, 9, 1, 5, 5, 13, 5, 1, 1, 9, 1,
    3, 3, 11, 3, 3, 3, 11, 3, 7, 7, 15, 7, 3, 3, 11, 3,
    1, 1, 9, 1, 1, 1, 9, 1, 5, 5, 13, 5, 1, 1, 9, 1,
    0, 0, 8, 0, 0, 0, 8, 0, 4, 4, 12, 4, 0, 0, 8, 0,
    0, 0, 8, 0, 0, 0, 8, 0, 4, 4, 12, 4, 0, 0, 8, 0,
    2, 2, 10, 2, 2, 2, 10, 2, 6, 6, 14, 6, 2, 2, 10, 2,
    0, 0, 8, 0, 0, 0, 8, 0, 4, 4, 12, 4, 0, 0, 8, 0
};

// Tabla: Máscara Weak Bits (1=Estable, 0=Weak)
// CORREGIDA: Alineada con el orden de bits LSB->MSB
static const uint8_t DRAM_ATTR mfm_weak_mask[256] = {
    15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7,
    15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7,
    15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7,
    11, 11, 11, 3, 11, 11, 11, 3, 11, 11, 11, 3, 11, 11, 11, 3,
    15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7,
    15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7,
    15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7,
    11, 11, 11, 3, 11, 11, 11, 3, 11, 11, 11, 3, 11, 11, 11, 3,
    15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7,
    15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7,
    15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7, 15, 15, 15, 7,
    11, 11, 11, 3, 11, 11, 11, 3, 11, 11, 11, 3, 11, 11, 11, 3,
    13, 13, 13, 5, 13, 13, 13, 5, 13, 13, 13, 5, 13, 13, 13, 5,
    13, 13, 13, 5, 13, 13, 13, 5, 13, 13, 13, 5, 13, 13, 13, 5,
    13, 13, 13, 5, 13, 13, 13, 5, 13, 13, 13, 5, 13, 13, 13, 5,
    9, 9, 9, 1, 9, 9, 9, 1, 9, 9, 9, 1, 9, 9, 9, 1
};

UPD765_REM_HOT uint16_t rvmDiskReadDataByte(rvmDisk *disk, uint16_t side) {
  disk->s = 0;
  if (!disk->t) disk->s |= kRVMDiskOutTrack0;

  // 1. Prioridad: Pulso de índice activo (sea pista real o simulada)
  if (disk->id) {
    disk->id--;
    disk->s |= kRVMDiskOutIndex;
    disk->i = 0xffffffff;
    return 0x100 | kRVMDiskOutIndex;
  }

  // 2. Pista Vacía: Simular rotación (CORRECCIÓN CRÍTICA PARA CAT)
  rvmDiskTrack *tr = disk->actual;
  uint8_t *data_ptr = nullptr;
  if (!tr || !(data_ptr = tr->data[side >> 8]) || tr->size == 0) {
    // 12500 bytes ~ Tamaño físico real. Genera el timeout correcto (~2s).
    if (disk->i >= 12500) {
        disk->id = 50; // Activar pulso
        return 0x100 | kRVMDiskOutIndex;
    }
    disk->i++;
    return 0; // Silencio mientras gira
  }

  // 3. Lectura Normal (Pista con datos)
  uint32_t track_size = tr->size;

  // --- RUTA RÁPIDA (TABLAS) ---
  if (disk->sh == 0) {
      uint32_t next_i = disk->i;
      if (next_i != 0xffffffff && (next_i + 2) < track_size) {
          next_i++;
          uint8_t raw1 = data_ptr[next_i];
          next_i++;
          uint8_t raw2 = data_ptr[next_i];

          disk->i = next_i;
          disk->a = raw2;
          disk->sh = 0;

          uint8_t data = (mfm_lookup[raw1] << 4) | mfm_lookup[raw2];
          uint8_t mask = (mfm_weak_mask[raw1] << 4) | mfm_weak_mask[raw2];

          if (mask == 0xFF) return data;
          else return (data & mask) | (esp_random() & ~mask);
      }
  }

  // --- RUTA LENTA (FALLBACK) ---
  uint8_t acc = 0;
  for (int bit = 0; bit < 8; bit++) {
    if (!disk->sh) {
      if (disk->i != 0xffffffff && disk->i >= track_size) {
        disk->i = 0xffffffff;
        disk->id = 25;
        return 0x100 | kRVMDiskOutIndex;
      }
      disk->i++;
      disk->a = data_ptr[disk->i];
      disk->sh = 8;
    }
    uint8_t d_shift = 8 - disk->sh;
    uint8_t raw_pair = (disk->a >> d_shift) & 0x3;
    disk->sh -= 2;
    acc <<= 1;
    if (raw_pair == 0x2) acc |= 1;
    else if (raw_pair == 0x3) acc |= (esp_random() & 0x1);
  }
  return acc;
}

//Disk Encoding/Decoding

static void _writeBit(uint8_t* tr,uint32_t *o,uint32_t da,uint32_t trsz) {
  // Wrap-around: cuando el offset excede el tamaño de la pista, volver al inicio
  // Esto es necesario para protecciones OperaSoft donde sectores N>=8 "envuelven"
  uint32_t trackBits = trsz << 2;         // Cells in the side's buffer, four a byte
  uint32_t wrappedO = *o % trackBits;     // Wrap al tamaño de la pista

  uint32_t bo=wrappedO>>2;
  uint32_t d=(wrappedO & 3)<<1;

  uint32_t m=~(3<<d);
  if(bo<trsz) {
    tr[bo]=(tr[bo] & m) | (da<<d);
  }
  *o=*o+1;
}

static void _encodeMFMByte(uint8_t *tr,uint32_t trsz,uint32_t *o,uint32_t b,uint32_t *one) {
  for(int i=0;i<8;i++) {
    uint32_t bit=b & 0x80;
    b<<=1;

    if(!bit) {
      _writeBit(tr,o,*one?0:1,trsz);
      *one=0;
    } else {
      _writeBit(tr,o,2,trsz);
      *one=1;
    }
  }
}

static void _encodeMFMByteWeak(uint8_t *tr,uint32_t trsz,uint32_t *o,uint32_t b,uint32_t m,uint32_t *one) {
  for(int i=0;i<8;i++) {
    uint32_t bit=b & 0x80;
    uint32_t w=m & 0x80;
    b<<=1;
    m<<=1;

    if(!w) {
      if(!bit) {
        _writeBit(tr,o,*one?0:1,trsz);
        *one=0;
      } else {
        _writeBit(tr,o,2,trsz);
        *one=1;
      }
    } else {
      _writeBit(tr,o,3,trsz);
      *one=1;
    }
  }
}

static void _encodeWord(uint8_t *tr,uint32_t trsz,uint32_t *o,uint16_t w) {
  for(int i=0;i<8;i++) {
    uint32_t d=w & 0x3;
    w=w>>2;
    _writeBit(tr,o,d,trsz);
  }
}

static const uint8_t _crct[32]={0,33,66,99,132,165,198,231,8,41,74,107,140,173,206,239,0,16,32,48,64,80,96,112,129,145,161,177,193,209,225,241};

static void _crcU4(uint8_t *h,uint8_t *l,uint8_t v) {
  uint8_t t=*h>>4;
  t=t^v;
  *h=(*h<<4) | (*l>>4);
  *l<<=4;
  *h=*h^_crct[t+16];
  *l=*l^_crct[t];
}

static void _crcByte(uint8_t *h,uint8_t *l,uint8_t b) {
  _crcU4(h,l,b>>4);
  _crcU4(h,l,b & 0xf);
}

static void _encodeMFMByteCRC(uint8_t *tr,uint32_t trsz,uint32_t *o,uint8_t b,uint32_t *one,uint8_t *h,uint8_t *l) {
  _encodeMFMByte(tr,trsz,o,b,one);
  _crcByte(h,l,b);
}

static const uint8_t _nullBuf[512]={0};

// trsz: bytes of the side's buffer, rvmDiskSideBytes of the track's size
void rvmDiskEncodeTrack(uint8_t *tr,uint32_t trsz,rvmDiskSector *sectors,uint8_t gap3) {
  uint32_t one=0,o=0;

  for(uint32_t k=0;k<80;k++) _encodeMFMByte(tr,trsz,&o,0x4e,&one);
  for(uint32_t k=0;k<12;k++) _encodeMFMByte(tr,trsz,&o,0x00,&one);
  for(uint32_t k=0;k<3;k++) _encodeWord(tr,trsz,&o,0x244a);
  _encodeWord(tr,trsz,&o,0x4aaa);

  //¿¿?? Deberia reiniciarse one aqui?
  for(uint32_t k=0;k<50;k++) _encodeMFMByte(tr,trsz,&o,0x4e,&one);

  rvmDiskSector *pt=sectors;
  while(pt->error!=0xff) {

    for(uint32_t k=0;k<12;k++) _encodeMFMByte(tr,trsz,&o,0x00,&one);
    uint8_t h=0xff,l=0xff;

    for(uint32_t k=0;k<3;k++) {
      _encodeWord(tr,trsz,&o,0x9122);
      _crcByte(&h,&l,0xa1);
    }

    _encodeMFMByteCRC(tr,trsz,&o,0xfe,&one,&h,&l);
    _encodeMFMByteCRC(tr,trsz,&o,pt->track,&one,&h,&l);
    _encodeMFMByteCRC(tr,trsz,&o,pt->side,&one,&h,&l);
    _encodeMFMByteCRC(tr,trsz,&o,pt->sector,&one,&h,&l);
    _encodeMFMByteCRC(tr,trsz,&o,pt->size,&one,&h,&l);

    // EDSK Extension: Header CRC error - corromper CRC del IDAM
    if(pt->error & kRVMDiskHeaderError) h++;

    _encodeMFMByte(tr,trsz,&o,h,&one);
    _encodeMFMByte(tr,trsz,&o,l,&one);

    // EDSK Extension: Para sectores con N>=6 y sin datos (rsize=0),
    // solo existe el header - no hay campo de datos.
    // Usado por protecciones como Captain Blood (N=6..15 sin datos).
    // Estos sectores son "imposibles" en disco real (no caben) y solo
    // sirven para que ReadID devuelva valores específicos de CHRN.
    if(pt->size >= 6 && pt->rsize == 0) {
      // Solo header, sin marca de datos ni datos
      // Escribir gap3 y continuar al siguiente sector
      for(uint32_t k=0;k<gap3;k++) {
        _encodeMFMByte(tr,trsz,&o,0x4e,&one);
      }
      pt++;
      continue;
    }

    for(uint32_t k=0;k<22;k++) _encodeMFMByte(tr,trsz,&o,0x4e,&one);
    for(uint32_t k=0;k<12;k++) _encodeMFMByte(tr,trsz,&o,0x00,&one);

    h=l=0xff;

    for(uint32_t k=0;k<3;k++) {
      _encodeWord(tr,trsz,&o,0x9122);
      _crcByte(&h,&l,0xa1);
    }

    _encodeMFMByteCRC(tr,trsz,&o,pt->flag,&one,&h,&l);

    // EDSK Extension: Soportar tamaños hasta N=8 (32K)
    // Para N >= 8, tratar como N=8 según comportamiento real del uPD765
    uint8_t sizeCode = pt->size;
    if (sizeCode > 8) sizeCode = 8;
    uint32_t sz = 0x80 << sizeCode;
    uint8_t* ptd=pt->data;

    // Manejar sectores sin datos o con puntero nulo
    if(pt->rsize==0 || ptd==nullptr) {
      // Usar tamaño declarado en el header del sector y buffer de ceros
      ptd=(uint8_t*)_nullBuf;
      // Si rsize es 0, escribir el tamaño completo declarado
      if(pt->rsize==0) {
        // Escribir sz bytes de datos (el tamaño declarado)
        for(uint32_t k=0;k<sz && k<512;k++) {
          _encodeMFMByte(tr,trsz,&o,0xe5,&one);
          _crcByte(&h,&l,0xe5);
        }
        _encodeMFMByte(tr,trsz,&o,h,&one);
        _encodeMFMByte(tr,trsz,&o,l,&one);
        for(uint32_t k=0;k<gap3;k++) {
          _encodeMFMByte(tr,trsz,&o,0x4e,&one);
        }
        pt++;
        continue;
      }
    }

    double f=(double)pt->rsize/(double)sz;

    // Calcular isWrapAround aquí para usarlo en ambos bloques
    // Wrap-around: N>=8 (o N>=6 sin error) y datos < 25% del tamaño declarado
    uint32_t dataToWriteCalc = (pt->rsize < sz) ? pt->rsize : sz;
    bool isWrapAround = (pt->size >= 6) && (dataToWriteCalc < sz) && (dataToWriteCalc < (sz / 4));
    // Si N>=8 siempre es wrap-around cuando datos < 25%, ignora el flag de error
    // Si N=6 o N=7, solo es wrap-around si NO hay error (Captain Blood usa N=6 con error)
    if (pt->size < 8 && (pt->error & kRVMDiskDataError)) {
      isWrapAround = false;
    }

    if((pt->error & kRVMDiskDataError) && f>=2.0) {
      // EDSK Extension: Weak/Random sectors con múltiples copias
      // Comparar todas las copias para encontrar bits que varían
      uint32_t numCopies = (uint32_t)f;
      for(uint32_t k=0;k<sz;k++) {
        uint8_t m=0xff;  // Máscara de bits que son iguales en todas las copias
        uint8_t d=ptd[k];  // Valor de la primera copia
        for(uint32_t ii=1;ii<numCopies;ii++) {
          // m &= ~(d ^ ptd[k+sz*ii]) marca como 0 los bits que difieren
          m = m & ~(d ^ ptd[k+sz*ii]);
        }
        // Bits que varían entre copias se marcan como weak (m invertida)
        _encodeMFMByteWeak(tr,trsz,&o,d,~m,&one);
        _crcByte(&h,&l,d);
      }
    } else {
      // Caso normal: escribir datos del sector
      uint32_t dataToWrite = (pt->rsize < sz) ? pt->rsize : sz;
      for(uint32_t k=0;k<dataToWrite;k++) {
        uint8_t b=ptd[k];
        if(k==(sz-1) && (pt->error & kRVMDiskDataError) && f==1.0) {
          // Último byte de un sector con error de datos -> weak
          _encodeMFMByteWeak(tr,trsz,&o,0xff,0xff,&one);
        } else {
          _encodeMFMByte(tr,trsz,&o,b,&one);
        }
        _crcByte(&h,&l,b);
      }

      // EDSK Extension: Decidir si rellenar o no según el tipo de sector
      // Casos:
      // 1. N>=8 + rsize < 25% de sz: wrap-around (OperaSoft), NO rellenar
      //    Esto tiene prioridad incluso si hay kRVMDiskDataError porque
      //    OperaSoft DSKs a veces marcan el sector con error.
      // 2. kRVMDiskDataError + rsize < sz (pero no wrap-around): sector truncado (Captain Blood)
      //    El CRC incorrecto va inmediatamente después de los datos reales.
      // 3. Otros casos: rellenar con 0xe5

      // isWrapAround ya se calculó arriba, antes del if(f>=2.0)

      bool hasTruncatedError = (pt->error & kRVMDiskDataError) && (dataToWrite < sz) && (f < 2.0) && !isWrapAround;

      if (!hasTruncatedError && !isWrapAround) {
        for(uint32_t k=dataToWrite;k<sz;k++) {
          _encodeMFMByte(tr,trsz,&o,0xe5,&one);
          _crcByte(&h,&l,0xe5);
        }
      }
    }

    // EDSK Extension: Gap data handling
    // Si rsize > sz pero NO es múltiplo exacto, los bytes extra son gap data
    // Esto se usa en protecciones que ocultan datos en gap3 (Jim Power, Skweek, etc.)
    if(f>1.0 && f<2.0) {
      // Escribir CRC primero (corrompido si tiene DataError)
      if (pt->error & kRVMDiskDataError) {
        h ^= 0xff;  // Corromper el CRC
      }
      _encodeMFMByte(tr,trsz,&o,h,&one);
      _encodeMFMByte(tr,trsz,&o,l,&one);
      // Luego los datos del gap (desde sz hasta rsize)
      for(uint32_t k=sz;k<pt->rsize;k++) {
        _encodeMFMByte(tr,trsz,&o,ptd[k],&one);
      }
      // Rellenar el resto del gap3 si es necesario
      uint32_t gapDataLen = pt->rsize - sz;
      if(gapDataLen < gap3) {
        for(uint32_t k=gapDataLen;k<gap3;k++) {
          _encodeMFMByte(tr,trsz,&o,0x4e,&one);
        }
      }
    } else if (isWrapAround) {
      // EDSK Extension: Sector grande (N>=6 o N>=8 con error) con datos MUY truncados.
      // Solo aplicar "wrap around" cuando rsize < 25% de sz.
      // Esto es para protecciones como OperaSoft (N=8) donde el sector
      // tiene muy pocos datos y la lectura "envuelve" la pista.
      // No escribimos CRC ni gap - el FDC seguirá leyendo lo que viene después.

      // IMPORTANTE: Después del sector wrap-around, rellenar con 0x4E (gap4)
      // hasta el final de la pista. Esto es necesario porque:
      // 1. El buffer está inicializado a 0x00
      // 2. Algunas protecciones (MOT, Opera Soft) esperan leer gap data (0x4E)
      //    después de los datos del sector truncado
      // 3. El gap4 simula el espacio real entre el último sector y el IAM
      //
      // Solo rellenamos hasta trackBits (una vuelta), NO hacemos wrap-around
      // porque eso sobrescribiría los sectores 0-7 ya codificados.
      uint32_t trackBits = trsz << 2;  // Cells in the side's buffer
      if (o < trackBits) {
        // Aún no hemos completado una vuelta, rellenar hasta el final
        while (o < trackBits - 16) {  // -16 para dejar margen
          _encodeMFMByte(tr,trsz,&o,0x4e,&one);
        }
      }
      // Si o >= trackBits, ya hemos dado la vuelta y los datos wrap-around
      // sobrescribieron el inicio. No hacemos nada más.
    } else {
      // Caso normal: escribir CRC y gap3 estándar
      // Siempre escribir CRC si hay datos (rsize > 0) o weak sectors (f >= 2.0)
      if(pt->rsize > 0 || f >= 2.0) {
        // EDSK Extension: Si el sector tiene kRVMDiskDataError y NO es weak sector,
        // debemos escribir un CRC incorrecto para simular el error de datos.
        // Esto es usado por protecciones como Captain Blood.
        if ((pt->error & kRVMDiskDataError) && f < 2.0) {
          h ^= 0xff;  // Corromper el CRC
        }
        _encodeMFMByte(tr,trsz,&o,h,&one);
        _encodeMFMByte(tr,trsz,&o,l,&one);
      }
      for(uint32_t k=0;k<gap3;k++) {
        _encodeMFMByte(tr,trsz,&o,0x4e,&one);
      }
    }

    pt++;
  }

  while((o<<4)<trsz) {
    _encodeMFMByte(tr,trsz,&o,0x4e,&one);
  }
}
