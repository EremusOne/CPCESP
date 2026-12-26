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

#pragma once
// Blank disks the disk browser makes (SHIFT+N): the formats of AMSDOS and ParaDOS 1.2 most
// used, each as its own FORMAT leaves a disk (UPD765_REM DSKLoader::createBlank). The values
// were taken from the FORMAT commands each DOS gives the FDC
#include "upd765/dsk_loader.h"

// The first ones, in the order of the list of formats (OSD_NEWDISK_FORMATS); the two faced
// ones after them, for the question of how many faces
enum { CPC_DISK_DATA, CPC_DISK_SYSTEM, CPC_DISK_PARADOS41, CPC_DISK_PARADOS80, CPC_DISK_ROMDOSD1,
       CPC_DISK_UNFORMATTED, CPC_DISK_DATA_2, CPC_DISK_SYSTEM_2, CPC_DISK_PARADOS41_2, CPC_DISK_FORMATS };

// A 3" disk of two faces, each one a disk of its own, formatted turned over (H 0 on both):
// the drive menu turns it (upd765Drive::Flip)
#define CPC_DISK_FLIPPY 1
// The most tracks of a disk the drive menu turns over: two sides of 3", not of 80 tracks,
// which are of a two head drive (ROMDOS D1)
#define CPC_DISK_FLIP_TRACKS 50

//                                             tracks sides sectors first N interleave gap3 filler flippy
static const DSKFormat CPC_DISK_FORMAT[CPC_DISK_FORMATS] = {
    /* Data, AMSDOS 178K          */ { 40, 1,  9, 0xC1, 2, 2, 0x52, 0xE5 },
    /* System (vendor), 169K      */ { 40, 1,  9, 0x41, 2, 2, 0x52, 0xE5 },
    /* PARADOS 41, 203K           */ { 41, 1, 10, 0x81, 2, 2, 0x10, 0xE5 },
    /* PARADOS 80, 396K           */ { 80, 1, 10, 0x91, 2, 2, 0x10, 0xE5 },
    /* ROMDOS D1, 716K            */ { 80, 2,  9, 0x01, 2, 2, 0x52, 0xE5 },
    /* Unformatted, 80 tracks DS  */ { 80, 2,  0, 0x00, 2, 1, 0x52, 0xE5 },
    /* Data, two faces            */ { 40, 2,  9, 0xC1, 2, 2, 0x52, 0xE5, CPC_DISK_FLIPPY },
    /* System, two faces          */ { 40, 2,  9, 0x41, 2, 2, 0x52, 0xE5, CPC_DISK_FLIPPY },
    /* PARADOS 41, two faces      */ { 41, 2, 10, 0x81, 2, 2, 0x10, 0xE5, CPC_DISK_FLIPPY },
};
