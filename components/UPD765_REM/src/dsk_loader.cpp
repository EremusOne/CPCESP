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

#include "upd765/dsk_loader.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "esp_attr.h"

const char* DSKLoader::creator = "ESPectrum";

// The creator field of a Disk-Info header: 14 bytes, the name and spaces after it
static void putCreator(uint8_t* header) {
    const char* c = DSKLoader::creator ? DSKLoader::creator : "";
    for (int i = 0; i < 14; i++) header[34 + i] = *c ? *c++ : ' ';
}

// ============================================================================
// DSKLoader::createEmpty - Crea un disco DSK formateado
// Usa formato DSK estándar (no EDSK) para compatibilidad máxima
// ============================================================================
bool DSKLoader::createEmpty(const char* path, DiskType type) {
    if (!path) return false;

    // Determinar parámetros según tipo
    uint8_t tracks, sides;
    switch (type) {
        case DISK_40T_1S: tracks = 40; sides = 1; break;
        case DISK_40T_2S: tracks = 40; sides = 2; break;
        case DISK_80T_2S: tracks = 80; sides = 2; break;
        default: return false;
    }

    // Formato +3DOS estándar: 9 sectores de 512 bytes
    const uint8_t SECTORS_PER_TRACK = 9;
    const uint16_t SECTOR_SIZE = 512;
    const uint8_t GAP3 = 0x4E;
    const uint8_t FILLER = 0xE5;

    // Tamaño de pista: 256 (header) + 9*512 (datos) = 4864 bytes
    const uint16_t TRACK_SIZE = 256 + SECTORS_PER_TRACK * SECTOR_SIZE;

    // Crear header DSK estándar (256 bytes)
    uint8_t header[256];
    memset(header, 0, sizeof(header));

    // Signature DSK estándar (como SpecEmu)
    memcpy(header, "MV - CPCEMU Disk-File\r\nDisk-Info\r\n", 34);

    // Creator
    putCreator(header);

    // Geometry
    header[48] = tracks;
    header[49] = sides;

    // Track size (little-endian) - en DSK estándar va en offset 50-51
    header[50] = TRACK_SIZE & 0xFF;
    header[51] = (TRACK_SIZE >> 8) & 0xFF;

    // Bytes 52-255 no se usan en DSK estándar (ya están a 0)

    // Escribir archivo
    FILE* f = fopen(path, "wb");
    if (!f) {
        return false;
    }

    // Escribir header
    if (fwrite(header, 1, 256, f) != 256) {
        fclose(f);
        return false;
    }

    // Buffer para una pista (4864 bytes)
    uint8_t* trackBuffer = (uint8_t*)malloc(TRACK_SIZE);
    if (!trackBuffer) {
        fclose(f);
            return false;
        }

        for (int t = 0; t < tracks; t++) {
            for (int s = 0; s < sides; s++) {
                memset(trackBuffer, 0, TRACK_SIZE);

                // Track-Info header
                memcpy(trackBuffer, "Track-Info\r\n", 12);
                trackBuffer[16] = t;              // Track number
                trackBuffer[17] = s;              // Side number
                trackBuffer[18] = 0;              // Data rate (unknown)
                trackBuffer[19] = 2;              // Recording mode (MFM)
                trackBuffer[20] = 2;              // Sector size (N=2 -> 512 bytes)
                trackBuffer[21] = SECTORS_PER_TRACK;
                trackBuffer[22] = GAP3;
                trackBuffer[23] = FILLER;

                // Sector info table (8 bytes por sector, empieza en offset 24)
                for (int sec = 0; sec < SECTORS_PER_TRACK; sec++) {
                    uint8_t* sectorInfo = trackBuffer + 24 + sec * 8;
                    sectorInfo[0] = t;            // C - Track
                    sectorInfo[1] = s;            // H - Side
                    sectorInfo[2] = sec + 1;      // R - Sector ID (1-9)
                    sectorInfo[3] = 2;            // N - Size (512 bytes)
                    sectorInfo[4] = 0;            // ST1
                    sectorInfo[5] = 0;            // ST2
                    sectorInfo[6] = (SECTOR_SIZE & 0xFF);        // Size low
                    sectorInfo[7] = (SECTOR_SIZE >> 8) & 0xFF;   // Size high
                }

                // Sector data (256 offset + 9*512 bytes, filled with FILLER)
                memset(trackBuffer + 256, FILLER, SECTORS_PER_TRACK * SECTOR_SIZE);

                // +3DOS Disk Specification en Track 0, Side 0, Sector 1
                // Los primeros 16 bytes del sector 1 contienen el DPB
                if (t == 0 && s == 0) {
                    // Sector 1 está en offset 256 (header) + 0*512 = 256
                    uint8_t* bootSector = trackBuffer + 256;

                    // +3DOS Disk Parameter Block (DPB)
                    // Byte 0: Disk type (0=SS/SD, 1=DS/SD, 2=SS/DD, 3=DS/DD)
                    // Byte 1: Sides config (0=single-sided, 1=double-sided alternating)
                    // Byte 2: Tracks per side
                    // Byte 3: Sectors per track
                    // Byte 4: Sector size log2 (2=512)
                    // Byte 5: Reserved tracks
                    // Byte 6: Block shift (BSH)
                    // Byte 7: Directory blocks
                    // Byte 8: Gap length (read/write)
                    // Byte 9: Gap length (format)
                    switch (type) {
                        case DISK_40T_1S:
                            // 40T/1S: 173K - Single-sided
                            bootSector[0] = 0x00;   // SS/SD
                            bootSector[1] = 0x00;   // Single sided
                            bootSector[2] = 0x28;   // 40 tracks
                            bootSector[3] = 0x09;   // 9 sectors/track
                            bootSector[4] = 0x02;   // 512 bytes/sector
                            bootSector[5] = 0x01;   // 1 reserved track
                            bootSector[6] = 0x03;   // Block shift (1K blocks)
                            bootSector[7] = 0x02;   // 2 directory blocks
                            bootSector[8] = 0x2A;   // Gap R/W
                            bootSector[9] = 0x52;   // Gap format
                            break;
                        case DISK_40T_2S:
                            // 40T/2S: 360K - Double-sided
                            bootSector[0] = 0x03;   // DS/DD
                            bootSector[1] = 0x01;   // Double sided alternating
                            bootSector[2] = 0x28;   // 40 tracks
                            bootSector[3] = 0x09;   // 9 sectors/track
                            bootSector[4] = 0x02;   // 512 bytes/sector
                            bootSector[5] = 0x01;   // 1 reserved track
                            bootSector[6] = 0x04;   // Block shift (2K blocks)
                            bootSector[7] = 0x02;   // 2 directory blocks
                            bootSector[8] = 0x2A;   // Gap R/W
                            bootSector[9] = 0x52;   // Gap format
                            break;
                        case DISK_80T_2S:
                            // 80T/2S: 720K - Double-sided
                            bootSector[0] = 0x03;   // DS/DD
                            bootSector[1] = 0x01;   // Double sided alternating
                            bootSector[2] = 0x50;   // 80 tracks
                            bootSector[3] = 0x09;   // 9 sectors/track
                            bootSector[4] = 0x02;   // 512 bytes/sector
                            bootSector[5] = 0x01;   // 1 reserved track
                            bootSector[6] = 0x04;   // Block shift (2K blocks)
                            bootSector[7] = 0x04;   // 4 directory blocks
                            bootSector[8] = 0x2A;   // Gap R/W
                            bootSector[9] = 0x52;   // Gap format
                            break;
                    }
                    // Bytes 10-15 se dejan en 0 (ya está por memset de FILLER=0xE5 pero sobrescribimos)
                    bootSector[10] = 0x00;
                    bootSector[11] = 0x00;
                    bootSector[12] = 0x00;
                    bootSector[13] = 0x00;
                    bootSector[14] = 0x00;
                    bootSector[15] = 0x00;
                }

                // Escribir pista
                if (fwrite(trackBuffer, 1, TRACK_SIZE, f) != TRACK_SIZE) {
                    free(trackBuffer);
                    fclose(f);
                    return false;
                }
            }
    }

    free(trackBuffer);
    fclose(f);
    return true;
}

// ============================================================================
// DSKLoader::createBlank - A blank disk as an EDSK: every track formatted alike,
// or none (sectors 0), for the machine to format
// ============================================================================
bool DSKLoader::createBlank(const char* path, const DSKFormat& fmt) {
    if (!path || !fmt.tracks || fmt.tracks > 85 || !fmt.sides || fmt.sides > 2) return false;
    if (fmt.sectors > RVM_MAX_SECTORS_PER_SIDE || fmt.sizeCode > 6) return false;

    const uint32_t sectorSize = 0x80u << fmt.sizeCode;
    const uint32_t blockSize = fmt.sectors ? 0x100 + fmt.sectors * sectorSize : 0;  // A multiple of 256
    if (blockSize > 0xff00) return false;  // The most the size table holds

    uint8_t header[256];
    memset(header, 0, sizeof(header));
    memcpy(header, "EXTENDED CPC DSK File\r\nDisk-Info\r\n", 34);
    putCreator(header);
    header[48] = fmt.tracks;
    header[49] = fmt.sides;
    for (int i = 0; i < fmt.tracks * fmt.sides; i++) header[0x34 + i] = blockSize >> 8;

    // The sector IDs in the order they go by: the next free place interleave places on
    uint8_t order[RVM_MAX_SECTORS_PER_SIDE];
    bool used[RVM_MAX_SECTORS_PER_SIDE] = { false };
    const uint8_t il = fmt.interleave ? fmt.interleave : 1;
    for (int k = 0, slot = 0; k < fmt.sectors; k++) {
        while (used[slot]) slot = (slot + 1) % fmt.sectors;
        order[slot] = fmt.firstId + k;
        used[slot] = true;
        slot = (slot + il) % fmt.sectors;
    }

    FILE* f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(header, 1, 256, f) == 256;

    uint8_t* block = blockSize ? (uint8_t*)heap_caps_malloc(blockSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : nullptr;
    if (blockSize && !block) ok = false;

    for (int t = 0; ok && blockSize && t < fmt.tracks; t++) {
        for (int s = 0; ok && s < fmt.sides; s++) {
            memset(block, 0, 0x100);
            memcpy(block, "Track-Info\r\n", 12);
            block[16] = t;
            block[17] = s;
            block[18] = 0;              // Data rate: unknown
            block[19] = 2;              // MFM
            block[20] = fmt.sizeCode;
            block[21] = fmt.sectors;
            block[22] = fmt.gap3;
            block[23] = fmt.filler;
            for (int i = 0; i < fmt.sectors; i++) {
                uint8_t* si = block + 0x18 + i * 8;
                si[0] = t;              // C
                si[1] = fmt.flippy ? 0 : s;  // H
                si[2] = order[i];       // R
                si[3] = fmt.sizeCode;   // N
                si[4] = si[5] = 0;      // ST1, ST2
                si[6] = sectorSize & 0xff;
                si[7] = sectorSize >> 8;
            }
            memset(block + 0x100, fmt.filler, blockSize - 0x100);
            ok = fwrite(block, 1, blockSize, f) == blockSize;
        }
    }

    free(block);
    if (fclose(f) != 0) ok = false;
    if (!ok) remove(path);
    return ok;
}

// Estructuras DSK
#pragma pack(push, 1)

typedef struct {
    uint8_t sig[34];
    uint8_t creator[14];
    uint8_t ntracks;
    uint8_t nsides;
    uint16_t tsize;
} rvmDskHeader;

typedef struct {
    uint8_t sig[12];
    uint32_t unused1;
    uint8_t track;
    uint8_t side;
    // John Elliott extension: Data rate and Recording mode
    uint8_t dataRate;      // 0=Unknown, 1=SD/DD, 2=HD, 3=ED
    uint8_t recordingMode; // 0=Unknown, 1=FM, 2=MFM
    uint8_t ssize;
    uint8_t nsector;
    uint8_t gap3;
    uint8_t filler;
} rvmDskTrack;

typedef struct {
    uint8_t track;
    uint8_t side;
    uint8_t sector;
    uint8_t size;
    uint8_t st1;
    uint8_t st2;
    uint16_t rsize;
} rvmDskSectorInfo;

#pragma pack(pop)

struct TrackFaceInfo {
    rvmDiskSector* sectors;
    uint32_t size;
    bool present;
};

struct TrackInfo {
    TrackFaceInfo faces[2];
    uint8_t gap3;
};

DSKLoadError DSKLoader::lastError = DSK_OK;

rvmDisk* DSKLoader::load(const char* path) {

    lastError = DSK_ERR_FILE;
    FILE* f = fopen(path, "rb");
    if (!f) return nullptr;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (size < (long)sizeof(rvmDskHeader)) { fclose(f); lastError = DSK_ERR_FORMAT; return nullptr; }

    uint8_t* buf = (uint8_t*)heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) { fclose(f); lastError = DSK_ERR_MEMORY; return nullptr; }

    if (fread(buf, 1, size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return nullptr;
    }
    fclose(f);

    rvmDisk* disk = nullptr;

    const rvmDskHeader* header = (const rvmDskHeader*)buf;

    // The parsers only fail for want of memory
    lastError = DSK_ERR_MEMORY;
    if (strncmp((const char*)header->sig, "MV - CPC", 8) == 0) {
        disk = parseDSK(buf, size);
    } else if (strncmp((const char*)header->sig, "EXTENDED", 8) == 0) {
        disk = parseEDSK(buf, size);
    } else {
        lastError = DSK_ERR_FORMAT;
    }

    // Store file path for on-the-fly writes
    if (disk) {
        size_t len = strlen(path) + 1;
        disk->filePath = (char*)heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (disk->filePath) {
            memcpy(disk->filePath, path, len);

            // Kept open for the writes. A file that cannot be written to is a write
            // protected disk, so the DOS says so instead of the writes being lost
            disk->fileHandle = fopen(path, "r+b");
            if (disk->fileHandle) setvbuf((FILE*)disk->fileHandle, NULL, _IOFBF, 4096);  // Optimize SD writes
            else disk->wp = 1;
            lastError = DSK_OK;
        } else {
            rvmDiskFree(disk);
            disk = nullptr;
        }
    }

    free(buf);

    return disk;
}

rvmDisk* DSKLoader::parseDSK(const uint8_t* data, size_t size) {
    const rvmDskHeader* header = (const rvmDskHeader*)data;
    uint32_t et = (header->ntracks > 43) ? 82 : 43;
    rvmDisk* disk = rvmDiskCreate(et, header->nsides, 1000);
    if (!disk) return nullptr;
    disk->isEDSK = 0;  // DSK estándar
    disk->canWriteInPlace = 1;  // DSK estándar siempre puede escribir in-place

    TrackInfo* tracks = (TrackInfo*)heap_caps_calloc(et, sizeof(TrackInfo), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!tracks) {
        rvmDiskFree(disk);
        return nullptr;
    }

    // Inicializar gap3 por defecto
    for(uint32_t i=0; i<et; i++) tracks[i].gap3 = 0x4e;

    // Obtener el tamaño de pista declarado en la cabecera (usado para avanzar entre pistas)
    uint32_t declaredTrackSize = header->tsize;

    const uint8_t* btp = data + 0x100;
    uint32_t n = header->ntracks * header->nsides;

    for (uint32_t i = 0; i < n; ++i) {
        // Capturar offset de esta pista en el archivo
        uint32_t currentOffset = (uint32_t)(btp - data);

        if (btp + sizeof(rvmDskTrack) > data + size) break;

        const rvmDskTrack* tpt = (const rvmDskTrack*)btp;
        const uint8_t* dpt = btp + 0x100;
        const rvmDskSectorInfo* spt = (const rvmDskSectorInfo*)(btp + 0x18);

        uint32_t trackIdx = tpt->track;
        uint32_t sideIdx = tpt->side;

        // En DSK estándar, si track/side en cabecera de pista son 0, usar índice secuencial
        if (trackIdx == 0 && sideIdx == 0 && i > 0) {
            sideIdx = (header->nsides > 1) ? (i & 1) : 0;
            trackIdx = (header->nsides > 1) ? (i >> 1) : i;
        }

        if (trackIdx >= et) {
            btp += declaredTrackSize;
            continue;
        }
        if (sideIdx >= header->nsides || sideIdx > 1) {
            btp += declaredTrackSize;
            continue;
        }

        // Where this side is in the file, for the writes
        disk->trackMeta[trackIdx].sides[sideIdx].fileOffset = currentOffset;
        disk->trackMeta[trackIdx].sides[sideIdx].fileSize = declaredTrackSize >> 8;

        TrackFaceInfo* face = &tracks[trackIdx].faces[sideIdx];
        face->present = true;
        tracks[trackIdx].gap3 = tpt->gap3 ? tpt->gap3 : 0x4e;

        uint32_t sz = 0;
        // Para DSK estándar, el tamaño de sector viene del header de pista
        uint8_t tptSizeCode = tpt->ssize;
        if (tptSizeCode > 8) tptSizeCode = 8;
        uint32_t sectorStep = (0x80 << tptSizeCode);

        // Allocar sectores (nsector + 1 para el terminador)
        // Para DSK estándar limitamos a 29, pero esto es razonable
        uint8_t nsector = tpt->nsector;
        if (nsector > 29) nsector = 29;

        // A file cut short: only the sector entries it holds (past them is not the file)
        uint32_t listRoom = (data + size > btp + 0x18) ? (uint32_t)(data + size - btp - 0x18) / 8 : 0;
        if (nsector > listRoom) nsector = listRoom;

        face->sectors = (rvmDiskSector*)heap_caps_calloc(nsector + 1, sizeof(rvmDiskSector), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!face->sectors) {
            btp += declaredTrackSize;
            continue;
        }

        for (int ns = 0; ns < nsector; ++ns) {
            rvmDiskSector* s = &face->sectors[ns];
            s->track = spt[ns].track;
            s->side = spt[ns].side;
            s->sector = spt[ns].sector;
            s->size = spt[ns].size;
            s->flag = 0xfb; // Default Data Mark
            s->error = 0;

            // EDSK Extension: Soportar tamaños hasta N=8 (32K)
            uint8_t sizeCode = s->size;
            if (sizeCode > 8) sizeCode = 8;
            uint32_t nsz = (0x80 << sizeCode);
            sz += nsz + 62 + tracks[trackIdx].gap3;

            s->rsize = nsz;

            const uint8_t* sDataPtr = dpt + ns * sectorStep;
            if (sDataPtr + nsz > data + size) {
                s->data = nullptr;
                s->rsize = 0;
            } else {
                s->data = (uint8_t*)sDataPtr;
            }

            // Guardar metadata del sector
            if (disk->trackMeta && ns < RVM_MAX_SECTORS_PER_SIDE) {
                rvmSectorMeta* meta = &disk->trackMeta[trackIdx].sides[sideIdx].sectors[ns];
                meta->track = spt[ns].track;
                meta->side = spt[ns].side;
                meta->sector = spt[ns].sector;
                meta->size = spt[ns].size;
                meta->st1 = spt[ns].st1;
                meta->st2 = spt[ns].st2;
                meta->dataSize = s->rsize;
            }
        }

        // Guardar metadata de la pista
        if (disk->trackMeta) {
            disk->trackMeta[trackIdx].sides[sideIdx].gap3 = tpt->gap3 ? tpt->gap3 : 0x4e;
            disk->trackMeta[trackIdx].sides[sideIdx].filler = tpt->filler ? tpt->filler : 0xe5;
            disk->trackMeta[trackIdx].sides[sideIdx].sectorCount = nsector;
            disk->trackMeta[trackIdx].formatted = 1;
        }

        // Terminador
        face->sectors[nsector].error = 0xff;

        if (face->size < sz) face->size = sz;

        // CORRECCIÓN: Usar el tamaño de pista declarado en la cabecera del DSK
        // en lugar de calcular basándose en los sectores
        btp += declaredTrackSize;
    }

    bool ok = true;
    for (uint32_t k = 0; k < et; ++k) {
        uint32_t maxSz = 0;
        if (tracks[k].faces[0].present) maxSz = (maxSz > tracks[k].faces[0].size) ? maxSz : tracks[k].faces[0].size;
        if (tracks[k].faces[1].present) maxSz = (maxSz > tracks[k].faces[1].size) ? maxSz : tracks[k].faces[1].size;

        if (maxSz == 0 && !tracks[k].faces[0].present && !tracks[k].faces[1].present) continue;

        uint32_t b = 146 + 235 + maxSz;
        if (b < 6249) b = 6249; // Tamaño mínimo de pista en DSK estándar

        // Only the sides with something on them take PSRAM; the rest share the zeroSide
        disk->index[k].size = b << 1;
        for (int s = 0; s < 2; s++) {
            if (!tracks[k].faces[s].present || !tracks[k].faces[s].sectors) continue;
            uint8_t* pt = rvmDiskCreateSide(disk, k, s, b);
            if (!pt) { ok = false; break; }  // Out of PSRAM
            rvmDiskEncodeTrack(pt, rvmDiskSideBytes(disk->index[k].size), tracks[k].faces[s].sectors, tracks[k].gap3);
        }
        if (!ok) break;
    }

    // Cleanup
    for(uint32_t i=0; i<et; i++) {
        if (tracks[i].faces[0].sectors) free(tracks[i].faces[0].sectors);
        if (tracks[i].faces[1].sectors) free(tracks[i].faces[1].sectors);
    }
    free(tracks);

    if (!ok || !rvmDiskFillSides(disk)) {
        rvmDiskFree(disk);
        return nullptr;
    }

    disk->actual = disk->index;
    return disk;
}

rvmDisk* DSKLoader::parseEDSK(const uint8_t* data, size_t size) {
    const rvmDskHeader* header = (const rvmDskHeader*)data;
    uint32_t et = (header->ntracks > 43) ? 82 : 43;
    rvmDisk* disk = rvmDiskCreate(et, header->nsides, 1000);
    if (!disk) return nullptr;
    disk->isEDSK = 1;  // EDSK format
    disk->canWriteInPlace = 1;  // Assume we can write in-place (will be disabled if FORMAT changes track size)

    TrackInfo* tracks = (TrackInfo*)heap_caps_calloc(et, sizeof(TrackInfo), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!tracks) {
        rvmDiskFree(disk);
        return nullptr;
    }
    for(uint32_t i=0; i<et; i++) tracks[i].gap3 = 0x4e;

    const uint8_t* btp = data + 0x100;
    const uint8_t* tspt = data + 0x34;

    uint32_t n = header->ntracks * header->nsides;

    for (uint32_t i = 0; i < n; ++i) {
        uint32_t trackSize = tspt[i] * 256;

        // Capturar offset y tamaño de esta pista en el archivo
        uint32_t currentOffset = (uint32_t)(btp - data);

        uint32_t side = (header->nsides > 1) ? (i & 1) : 0;
        uint32_t track = (header->nsides > 1) ? (i >> 1) : i;

        if (track >= et) {
             btp += trackSize;
             continue;
        }

        // Where this side is in the file, for the writes. Each side has its own
        // block and its own size, which may differ from the other side's
        disk->trackMeta[track].sides[side].fileOffset = currentOffset;
        disk->trackMeta[track].sides[side].fileSize = tspt[i];

        if (trackSize != 0) {
            // Validar que hay suficientes datos para leer la cabecera de pista
            if (btp + sizeof(rvmDskTrack) > data + size) break;

            // Calcular el límite real de esta pista basándose en trackSize
            const uint8_t* trackEnd = btp + trackSize;
            if (trackEnd > data + size) {
                trackEnd = data + size;
            }

            const rvmDskTrack* tpt = (const rvmDskTrack*)btp;
            const rvmDskSectorInfo* spt = (const rvmDskSectorInfo*)(btp + 0x18);

            // EDSK Extension: Soportar más de 29 sectores por pista
            // El header se extiende en bloques de 256 bytes si hay más sectores
            // Cada sector necesita 8 bytes en la Sector Information List
            // El offset 0x18 tiene el primer sector, cada 8 bytes = 1 sector
            // Header base = 24 bytes (0x18) + 8 bytes * nsector
            uint8_t nsector = tpt->nsector;

            // Calcular el tamaño real del header (redondeado a 256 bytes)
            uint32_t headerSize = 0x18 + (nsector * 8);
            headerSize = ((headerSize + 255) / 256) * 256;

            // El offset de datos es el tamaño del header redondeado
            const uint8_t* dpt = btp + headerSize;

            // Limitar a un máximo razonable (130 sectores para ED 1Mbps según extensión)
            if (nsector > 130) {
                nsector = 130;
            }

            // A file cut short: only the sector entries it holds (past them is not the file)
            uint32_t listRoom = (trackEnd > btp + 0x18) ? (uint32_t)(trackEnd - btp - 0x18) / 8 : 0;
            if (nsector > listRoom) nsector = listRoom;

            TrackFaceInfo* face = &tracks[track].faces[side];
            face->present = true;
            tracks[track].gap3 = tpt->gap3 ? tpt->gap3 : 0x4e;

            uint32_t sz = 0;

            face->sectors = (rvmDiskSector*)heap_caps_calloc(nsector + 1, sizeof(rvmDiskSector), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!face->sectors) {
                btp += trackSize;
                continue;
            }

            for (int ns = 0; ns < nsector; ++ns) {
                rvmDiskSector* s = &face->sectors[ns];
                s->track = spt[ns].track;
                s->side = spt[ns].side;
                s->sector = spt[ns].sector;
                s->size = spt[ns].size;
                s->flag = 0;
                s->error = 0;

                // EDSK Extension: Soportar códigos de tamaño hasta N=8
                // Para N >= 6 sin datos (rsize=0), solo existe el header.
                // Protecciones como Captain Blood usan N=6..15 sin datos,
                // solo verifican headers con ReadID.
                uint8_t sizeCode = s->size;
                uint32_t nsz;
                if (sizeCode >= 6 && spt[ns].rsize == 0) {
                    // N>=6 sin datos: sector solo-header
                    nsz = 0;
                } else if (sizeCode > 8) {
                    // N>8 con datos: limitar a 32K
                    nsz = 0x80 << 8;
                } else {
                    nsz = (0x80 << sizeCode);
                }
                uint32_t rsize = spt[ns].rsize;

                uint8_t gap3val = tracks[track].gap3 ? tracks[track].gap3 : 0x4e;
                // Para sectores solo-header, no hay campo de datos
                uint32_t dataSize = (rsize > 0) ? rsize : nsz;
                sz += dataSize + 62 + gap3val;

                // ST1 bit 5 = Data Error in Data Field (DE)
                // ST2 bit 5 = CRC Error in Data Field
                // ST2 bit 6 = Control Mark (Deleted Data)
                if ((spt[ns].st1 & 0x20) && (spt[ns].st2 & 0x20)) {
                    s->error |= kRVMDiskDataError;  // CRC error in data
                }
                if ((spt[ns].st1 & 0x20) && !(spt[ns].st2 & 0x20)) {
                    s->error |= kRVMDiskHeaderError;  // CRC error in header
                }
                if (spt[ns].st2 & 0x40) {
                    s->flag = 0xf8;  // Deleted Data Address Mark
                } else {
                    s->flag = 0xfb;  // Normal Data Address Mark
                }

                // EDSK Extension: Detectar weak/random sectors
                // Si rsize es múltiplo exacto de nsz y mayor que nsz, hay múltiples copias
                // Solo aplica para sectores con datos (nsz > 0)
                if (nsz > 0 && rsize > nsz && (rsize % nsz) == 0) {
                    s->error |= kRVMDiskDataError;  // Marcar como weak sector
                }

                // EDSK Extension: Para sectores N>=6 (wrap-around candidates) donde
                // rsize < 25% del tamaño declarado, SOLO extender si faltan bytes
                // para cumplir con los requisitos mínimos de protección OperaSoft.
                // La protección compara 255 bytes desde offset 1298, así que necesita
                // al menos 1553 bytes (1298 + 255).
                // Solo extendemos si rsize < 1553 y hay bytes disponibles.
                // NOTA: Solo aplicar al sector R=8 que es el que usa la protección OperaSoft.
                bool isWrapAround = (sizeCode >= 6) && (rsize > 0) && (rsize < nsz / 4);
                const uint32_t MIN_OPERASOFT_RSIZE = 1553;  // 1298 + 255
                if (isWrapAround && s->sector == 8 && rsize < MIN_OPERASOFT_RSIZE) {
                    // Calcular bytes disponibles hasta el final del track
                    uint32_t bytesAvailable = (trackEnd > dpt) ? (trackEnd - dpt) : 0;
                    if (bytesAvailable > rsize) {
                        // Solo extender hasta el mínimo necesario, no más
                        uint32_t targetRsize = (bytesAvailable < MIN_OPERASOFT_RSIZE) ? bytesAvailable : MIN_OPERASOFT_RSIZE;
                        if (targetRsize > rsize) {
                            rsize = targetRsize;
                        }
                    }
                }

                // Verificar que los datos del sector están dentro de los límites de la pista
                if (dpt + rsize > trackEnd || rsize == 0) {
                    // Sin datos o fuera de límites
                    s->rsize = 0;
                    s->data = nullptr;
                } else {
                    s->rsize = rsize;
                    s->data = (uint8_t*)dpt;
                    dpt += rsize;
                }

                // Guardar metadata del sector para EDSK
                if (disk->trackMeta && ns < RVM_MAX_SECTORS_PER_SIDE) {
                    rvmSectorMeta* meta = &disk->trackMeta[track].sides[side].sectors[ns];
                    meta->track = spt[ns].track;
                    meta->side = spt[ns].side;
                    meta->sector = spt[ns].sector;
                    meta->size = spt[ns].size;
                    meta->st1 = spt[ns].st1;
                    meta->st2 = spt[ns].st2;
                    meta->dataSize = spt[ns].rsize;  // Tamaño original del EDSK
                }
            }

            // Guardar metadata de la pista
            if (disk->trackMeta) {
                disk->trackMeta[track].sides[side].gap3 = tpt->gap3 ? tpt->gap3 : 0x4e;
                disk->trackMeta[track].sides[side].filler = tpt->filler ? tpt->filler : 0xe5;
                disk->trackMeta[track].sides[side].sectorCount = nsector;
                disk->trackMeta[track].formatted = 1;
            }

            // Usar nsector validado para el terminador
            face->sectors[nsector].error = 0xff;

            if (face->size < sz) face->size = sz;

            btp += trackSize;
        }
    }

    bool ok = true;
    for (uint32_t k = 0; k < et; ++k) {
        uint32_t maxSz = 0;
        if (tracks[k].faces[0].present) maxSz = (maxSz > tracks[k].faces[0].size) ? maxSz : tracks[k].faces[0].size;
        if (tracks[k].faces[1].present) maxSz = (maxSz > tracks[k].faces[1].size) ? maxSz : tracks[k].faces[1].size;

        if (maxSz == 0 && !tracks[k].faces[0].present && !tracks[k].faces[1].present) continue;

        uint32_t b = 146 + 235 + maxSz;
        if (b < 6249) b = 6249; // Tamaño mínimo de pista en DSK estándar

        // Only the sides with something on them take PSRAM; the rest share the zeroSide
        disk->index[k].size = b << 1;
        for (int s = 0; s < 2; s++) {
            if (!tracks[k].faces[s].present || !tracks[k].faces[s].sectors) continue;
            uint8_t* pt = rvmDiskCreateSide(disk, k, s, b);
            if (!pt) { ok = false; break; }  // Out of PSRAM
            rvmDiskEncodeTrack(pt, rvmDiskSideBytes(disk->index[k].size), tracks[k].faces[s].sectors, tracks[k].gap3);
        }
        if (!ok) break;
    }

    // Cleanup parseEDSK
    for(uint32_t i=0; i<et; i++) {
        if (tracks[i].faces[0].sectors) free(tracks[i].faces[0].sectors);
        if (tracks[i].faces[1].sectors) free(tracks[i].faces[1].sectors);
    }
    free(tracks);

    if (!ok || !rvmDiskFillSides(disk)) {
        rvmDiskFree(disk);
        return nullptr;
    }

    disk->actual = disk->index;
    return disk;
}

// ============================================================================
// Putting what the machine wrote back in the file
//
// The emulated disk is MFM (see disk.cpp), so a track that was written is read
// back out of it, sector by sector, and turned into its Track-Info block again.
// ============================================================================

// The two bits of MFM cell o of a side's buffer, four cells a byte
static inline uint32_t mfmCell(const uint8_t* tr, uint32_t o) {
    return (tr[o >> 2] >> ((o & 3) << 1)) & 0x3;
}

// The cell just past the next A1A1A1 sync from cell o on, or 0xffffffff. The last
// 24 cells slide through a window, so each cell is read once
static uint32_t mfmFindSync(const uint8_t* tr, uint32_t o, uint32_t end) {
    const uint64_t sync = 0x912291229122ULL;  // Its first cell in the low bits
    uint64_t w = 0;
    for (; o < end; o++) {
        w = (w >> 2) | ((uint64_t)mfmCell(tr, o) << 46);
        if (w == sync) return o + 1;
    }
    return 0xffffffff;
}

// n bytes from cell o on, a data bit per cell (its high bit), MSB first. False if the turn ends first
static bool mfmDecode(const uint8_t* tr, uint32_t o, uint32_t end, uint8_t* buf, uint32_t n) {
    if (o > end || n * 8 > end - o) return false;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t b = 0;
        for (int k = 0; k < 8; k++) b = (b << 1) | (mfmCell(tr, o++) >> 1);
        buf[i] = b;
    }
    return true;
}

// CRC-CCITT, as the uPD765 checks it: 0 over a field and its CRC means the field is good
static uint16_t crc16(uint16_t crc, const uint8_t* p, uint32_t n) {
    while (n--) {
        crc ^= (uint16_t)(*p++) << 8;
        for (int k = 0; k < 8; k++) crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : (crc << 1);
    }
    return crc;
}

#define CRC_AFTER_SYNC 0xCDB4  // After A1 A1 A1

// A sector found on an MFM track
struct FoundSector {
    uint8_t c, h, r, n;
    uint8_t mark;       // 0xFB data, 0xF8 deleted data
    uint8_t idError;    // Its ID field fails its CRC
    uint16_t size;      // Bytes of data: 128 << N, up to 8K
    uint32_t data;      // Cell where its data starts
};

// The sectors on one side of a track, in the order they go by from the index hole. The
// turn is over at a sector seen already, or one of another cylinder. A sector without a
// data field, or with one cut short by the end of the turn, is left out
static int findSectors(const rvmDiskTrack* t, uint32_t si, FoundSector* out, int max) {
    const uint8_t* tr = t->data[si];
    const uint32_t end = t->size << 2;  // Cells in a turn: the FDC turns over t->size bytes
    uint32_t o = 0;
    int count = 0;
    uint8_t id[7];

    while (count < max) {
        o = mfmFindSync(tr, o, end);
        if (o == 0xffffffff || !mfmDecode(tr, o, end, id, 7)) break;
        if (id[0] != 0xfe) { o += 8; continue; }  // A data field: its ID was taken already
        o += 7 * 8;

        FoundSector& s = out[count];
        s.c = id[1]; s.h = id[2]; s.r = id[3]; s.n = id[4];
        s.idError = crc16(CRC_AFTER_SYNC, id, 7) != 0;

        if (count > 0 && s.c != out[0].c) break;
        bool seen = false;
        for (int i = 0; i < count && !seen; i++)
            seen = out[i].c == s.c && out[i].h == s.h && out[i].r == s.r;
        if (seen) break;

        uint32_t d = mfmFindSync(tr, o, end);
        if (d == 0xffffffff || !mfmDecode(tr, d, end, &s.mark, 1)) continue;
        if (s.mark != 0xfb && s.mark != 0xf8) continue;  // Another ID: this sector has no data
        s.size = 128u << (s.n > 6 ? 6 : s.n);
        s.data = d + 8;
        if (s.data > end || s.size * 8 > end - s.data) continue;
        count++;
    }

    return count;
}

// Size in the file of a side with these sectors, rounded to 256 as EDSK wants it
static uint32_t blockSize(const FoundSector* s, int count) {
    uint32_t size = 0x100;  // Track-Info and sector list
    for (int i = 0; i < count; i++) size += s[i].size;
    return (size + 0xff) & ~0xffu;
}

// The file block of one side of a track, bufSize bytes (the block, then zeros), from its MFM.
// The track's metadata becomes what is on it now, as a FORMAT can change all of it. The
// errors come from the CRCs on the track, which is what the uPD765 would see reading it
static void buildBlock(rvmDisk* disk, int track, int side, const FoundSector* s, int count, uint8_t* buf, uint32_t bufSize) {
    const rvmDiskTrack* t = &disk->index[track];
    const uint32_t end = t->size << 2;
    rvmTrackMeta* tm = &disk->trackMeta[track];
    rvmTrackSideMeta* meta = &tm->sides[side];

    memset(buf, 0, bufSize);

    rvmDskTrack* ti = (rvmDskTrack*)buf;
    memcpy(ti->sig, "Track-Info\r\n", 12);
    ti->track = track;
    ti->side = side;
    ti->dataRate = 0;
    ti->recordingMode = 2;
    ti->ssize = s[0].n;
    ti->nsector = count;
    ti->gap3 = meta->gap3 ? meta->gap3 : 0x4e;
    ti->filler = meta->filler ? meta->filler : 0xe5;

    rvmDskSectorInfo* list = (rvmDskSectorInfo*)(buf + 0x18);
    uint8_t* data = buf + 0x100;

    for (int i = 0; i < count; i++) {
        uint8_t crc[2];
        mfmDecode(t->data[side], s[i].data, end, data, s[i].size);  // findSectors made sure it is there
        bool dataError = !mfmDecode(t->data[side], s[i].data + s[i].size * 8, end, crc, 2) ||
                         crc16(crc16(crc16(CRC_AFTER_SYNC, &s[i].mark, 1), data, s[i].size), crc, 2) != 0;

        // As EDSK tells them apart (see parseEDSK)
        uint8_t st1 = (s[i].idError || dataError) ? 0x20 : 0;
        uint8_t st2 = (dataError ? 0x20 : 0) | (s[i].mark == 0xf8 ? 0x40 : 0);

        list[i].track = s[i].c;
        list[i].side = s[i].h;
        list[i].sector = s[i].r;
        list[i].size = s[i].n;
        list[i].st1 = st1;
        list[i].st2 = st2;
        list[i].rsize = s[i].size;

        rvmSectorMeta* m = &meta->sectors[i];
        m->track = s[i].c;
        m->side = s[i].h;
        m->sector = s[i].r;
        m->size = s[i].n;
        m->st1 = st1;
        m->st2 = st2;
        m->dataSize = s[i].size;

        data += s[i].size;
    }

    meta->gap3 = ti->gap3;
    meta->filler = ti->filler;
    meta->sectorCount = count;
    tm->formatted = 1;
}

// buf with room for need bytes at least, in PSRAM
static bool reserve(uint8_t*& buf, uint32_t& cap, uint32_t need) {
    if (need <= cap) return true;
    free(buf);
    buf = (uint8_t*)heap_caps_malloc(need, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    cap = buf ? need : 0;
    return buf != nullptr;
}

// A standard DSK block has the sector size in the track header only; EDSK wants it per sector
static void dskSizesToEdsk(uint8_t* block) {
    const rvmDskTrack* ti = (const rvmDskTrack*)block;
    rvmDskSectorInfo* list = (rvmDskSectorInfo*)(block + 0x18);
    uint16_t size = 0x80 << (ti->ssize > 8 ? 8 : ti->ssize);  // The step parseDSK takes
    int n = ti->nsector > RVM_MAX_SECTORS_PER_SIDE ? RVM_MAX_SECTORS_PER_SIDE : ti->nsector;
    for (int i = 0; i < n; i++) list[i].rsize = size;
}

// ============================================================================
// saveTrackInPlace (DSKLoader::saveTrack) - A written track, back in its place in the file
// Only while it still fits in the room it had there. If not, the whole file has
// to be written again (save), and needsEjectToSave says so
// ============================================================================
static bool saveTrackInPlace(rvmDisk* disk, int track) {

    rvmDiskTrack* t = &disk->index[track];
    if (!t->dirty) return true;  // Nothing to save
    if (!disk->canWriteInPlace) return false;

    FILE* f = (FILE*)disk->fileHandle;
    FoundSector* found = (FoundSector*)heap_caps_malloc(RVM_MAX_SECTORS_PER_SIDE * sizeof(FoundSector), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t* buf = nullptr;
    uint32_t cap = 0;
    bool ok = f && t->size && found;

    // Both sides, whatever the file has: a FORMAT of side B on a single sided file (a DOS of
    // double sided formats, ParaDOS) is not in the file, and has no room in it
    for (int s = 0; ok && s < 2; s++) {

        if (!t->data[s] || t->data[s] == disk->zeroSide) continue;  // Nothing ever written to this side
        int count = findSectors(t, s, found, RVM_MAX_SECTORS_PER_SIDE);
        if (!count) continue;  // Nothing readable on this side: its block stays as it is

        rvmTrackSideMeta* meta = &disk->trackMeta[track].sides[s];
        uint32_t room = meta->fileSize << 8;
        if (blockSize(found, count) > room) {  // It grew, or it never was in the file
            ok = false;
            break;
        }

        if (!reserve(buf, cap, room)) { ok = false; break; }
        buildBlock(disk, track, s, found, count, buf, room);

        disk->needsSync = 1;
        ok = fseek(f, meta->fileOffset, SEEK_SET) == 0 && fwrite(buf, 1, room, f) == room;
    }

    free(found);
    free(buf);

    if (!ok) {
        // Nothing more goes to the file in place: it has to be written whole (save)
        disk->canWriteInPlace = 0;
        disk->needsEjectToSave = 1;
        return false;
    }

    t->dirty = 0;
    disk->dirty = 0;
    for (int i = 0; i < disk->tracks; i++)
        if (disk->index[i].dirty) { disk->dirty = 1; break; }

    return true;
}

// A disk turned over (rvmDiskFlip) has its sides swapped in memory: they go back while the
// track is written, so the file keeps each side in its place
bool DSKLoader::saveTrack(rvmDisk* disk, int track) {
    if (!disk || track < 0 || track >= disk->tracks) return false;
    if (disk->flipped) rvmDiskFlipTrack(disk, track);
    bool ok = saveTrackInPlace(disk, track);
    if (disk->flipped) rvmDiskFlipTrack(disk, track);
    return ok;
}

// What saveTrack wrote, out of the stdio and FatFs buffers and onto the card
bool DSKLoader::sync(rvmDisk* disk) {
    if (!disk || !disk->needsSync) return true;
    disk->needsSync = 0;
    FILE* f = (FILE*)disk->fileHandle;
    return f && fflush(f) == 0 && fsync(fileno(f)) == 0;
}

// Every written track in its place, and on the card
bool DSKLoader::flush(rvmDisk* disk) {
    if (!disk) return true;
    bool ok = true;
    for (int t = 0; t < disk->tracks && ok; t++)
        if (disk->index[t].dirty) ok = saveTrack(disk, t);
    return sync(disk) && ok;
}

// The whole file again, as EDSK, for when what the machine wrote no longer fits in the old
// one. It is written beside it and only then takes its place, so a power cut halfway
// leaves the old file whole. The tracks that were not written are copied from the old
// file as they are, whatever protection they carry; the written ones come out of the MFM
static bool rewrite(rvmDisk* disk) {

    FILE* src = (FILE*)disk->fileHandle;
    if (!src || !disk->filePath) return false;
    fflush(src);  // What in-place writes left in its buffer, before reading from it

    const size_t plen = strlen(disk->filePath);
    char* tmp = (char*)heap_caps_malloc(plen + 5, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!tmp) return false;
    memcpy(tmp, disk->filePath, plen);
    memcpy(tmp + plen, ".tmp", 5);

    // Where each side's block goes in the new file, for the metadata once it is in place
    struct Layout { uint32_t offset; uint16_t size; };
    Layout* layout = (Layout*)heap_caps_calloc(disk->tracks * 2, sizeof(Layout), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    FoundSector* found = (FoundSector*)heap_caps_malloc(RVM_MAX_SECTORS_PER_SIDE * sizeof(FoundSector), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t* buf = nullptr;
    uint32_t cap = 0;

    FILE* dst = (layout && found) ? fopen(tmp, "wb") : nullptr;
    bool ok = dst != nullptr;

    // Side B goes in the file if it has something: what it had in the file, or something
    // readable written to it. A single sided file can become double sided (a DOS that
    // formats both sides), and a double sided one with nothing on side B single sided (a
    // blank, unformatted disk formatted on one side)
    int sides = 1;
    for (int t = 0; found && sides < 2 && t < disk->tracks; t++) {
        const rvmDiskTrack* tr = &disk->index[t];
        if (disk->sides > 1 && disk->trackMeta[t].sides[1].fileSize) sides = 2;
        else if (tr->dirty && tr->size && tr->data[1] && tr->data[1] != disk->zeroSide &&
                 findSectors(tr, 1, found, RVM_MAX_SECTORS_PER_SIDE)) sides = 2;
    }

    uint8_t header[256];
    memset(header, 0, sizeof(header));
    memcpy(header, "EXTENDED CPC DSK File\r\nDisk-Info\r\n", 34);
    putCreator(header);
    header[49] = sides;
    if (ok) ok = fwrite(header, 1, 256, dst) == 256;  // Again at the end, with the track sizes

    uint32_t offset = 256;
    int tracksUsed = 0;

    for (int t = 0; ok && t < disk->tracks; t++) {
        for (int s = 0; ok && s < sides; s++) {

            rvmDiskTrack* tr = &disk->index[t];
            rvmTrackSideMeta* meta = &disk->trackMeta[t].sides[s];
            uint32_t size = 0;
            bool rebuilt = false;

            if (tr->dirty && tr->size && tr->data[s] && tr->data[s] != disk->zeroSide) {
                int count = findSectors(tr, s, found, RVM_MAX_SECTORS_PER_SIDE);
                size = count ? blockSize(found, count) : 0;
                if (size && size <= 0xff00 && reserve(buf, cap, size)) {  // 0xff00: the most the size table holds
                    buildBlock(disk, t, s, found, count, buf, size);
                    rebuilt = true;
                } else size = 0;
            }

            if (!rebuilt && meta->fileSize) {
                // Not written since it was read (or nothing readable on it now): the old block
                size = meta->fileSize << 8;
                ok = reserve(buf, cap, size) && fseek(src, meta->fileOffset, SEEK_SET) == 0 &&
                     fread(buf, 1, size, src) == size;
                if (ok && !disk->isEDSK) dskSizesToEdsk(buf);
            }

            if (ok && size) {
                ok = fwrite(buf, 1, size, dst) == size;
                tracksUsed = t + 1;
            }

            header[0x34 + t * sides + s] = size >> 8;
            layout[t * 2 + s].offset = offset;
            layout[t * 2 + s].size = size >> 8;
            offset += size;
        }
    }

    header[48] = tracksUsed;
    if (ok) ok = fseek(dst, 0, SEEK_SET) == 0 && fwrite(header, 1, 256, dst) == 256;
    if (ok) ok = fflush(dst) == 0 && fsync(fileno(dst)) == 0;
    if (dst && fclose(dst) != 0) ok = false;

    // The new file takes the old one's place
    bool replaced = false;
    if (ok) {
        fclose(src);
        disk->fileHandle = nullptr;
        if (remove(disk->filePath) != 0) remove(tmp);  // The old file stays
        else replaced = rename(tmp, disk->filePath) == 0;  // If not, the .tmp is the only copy now: it stays
        disk->fileHandle = fopen(disk->filePath, "r+b");
        if (disk->fileHandle) setvbuf((FILE*)disk->fileHandle, NULL, _IOFBF, 4096);
        else disk->wp = 1;  // No file to write to any more
    } else if (dst) {
        remove(tmp);
    }

    if (replaced) {
        disk->sides = sides;
        for (int t = 0; t < disk->tracks; t++) {
            for (int s = 0; s < sides; s++) {
                disk->trackMeta[t].sides[s].fileOffset = layout[t * 2 + s].offset;
                disk->trackMeta[t].sides[s].fileSize = layout[t * 2 + s].size;
            }
            disk->index[t].dirty = 0;
        }
        disk->dirty = 0;
        disk->needsSync = 0;
        disk->isEDSK = 1;
        disk->canWriteInPlace = disk->fileHandle != nullptr;
        disk->needsEjectToSave = 0;
    }

    free(tmp);
    free(layout);
    free(found);
    free(buf);

    return replaced;
}

// =========================================================================================
// DSKLoader::save - Everything the machine wrote, in the file: in place if it fits, and if not
// the whole file again
// =========================================================================================
bool DSKLoader::save(rvmDisk* disk) {
    if (!disk) return false;
    if (!disk->dirty) return sync(disk);
    if (disk->canWriteInPlace && flush(disk)) return true;
    const bool flipped = disk->flipped;
    if (flipped) rvmDiskFlip(disk);  // The sides back in place while the file is written (saveTrack)
    bool ok = rewrite(disk);
    if (flipped) rvmDiskFlip(disk);
    return ok;
}
