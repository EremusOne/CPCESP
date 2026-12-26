/*

ESPectrum, a Sinclair ZX Spectrum emulator for Espressif ESP32 SoC

Copyright (c) 2023, 2024 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]
https://github.com/EremusOne/ZX-ESPectrum-IDF

Based on ZX-ESPectrum-Wiimote
Copyright (c) 2020, 2022 David Crespo [dcrespo3d]
https://github.com/dcrespo3d/ZX-ESPectrum-Wiimote

Based on previous work by Ramón Martinez and Jorge Fuertes
https://github.com/rampa069/ZX-ESPectrum

Original project by Pete Todd
https://github.com/retrogubbins/paseVGA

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

To Contact the dev team you can write to zxespectrum@gmail.com or 
visit https://zxespectrum.speccy.org/contacto

*/

#ifndef FileUtils_h
#define FileUtils_h

#include <stdio.h>
#include <inttypes.h>
#include <string>
#include <vector>
#include "sdmmc_cmd.h"
#include "ui_rem.h"

using namespace std;

#include "MemESP.h"

// Defines
#define ASCII_NL 10

#define NUM_FTYPES 6

#define DISK_SNAFILE 0
#define DISK_TAPFILE 1
#define DISK_DSKFILE 2
#define DISK_ALLFILES 3
#define DISK_QSNFILE 4      // The F6 browser's snapshots, a folder of its own: where F7 saves
#define DISK_CARTFILE 5     // Cartridges for the expansion port (Cartridge.h)

// File types the browser lists; the browser itself is UI_REM's
typedef ui_ftype_t DISK_FTYPE;

class FileUtils
{
public:
    static void initFileSystem();
    static bool mountSDCard(int PIN_MISO, int PIN_MOSI, int PIN_CLK, int PIN_CS);
    static void unmountSDCard();

    static string MountPoint;
    static bool SDReady;

    // UI_REM hooks: the card for the browser, and ZIP archives through miniz
    static bool storageReady();
    static string fatfsPath(const string& path);
    static int readOnly(const string& path);              // 1, 0, or -1 if it cannot be read
    static bool setReadOnly(const string& path, bool on); // A disk's write protect tab
    static void storageError();
    static bool zipList(const string& zipPath, vector<string>& names);
    static bool zipExtract(const string& zipPath, const string& entry, const string& destPath);
    static bool zipEntryInfo(const string& zipPath, const string& entry, long& size, long& csize);

    static DISK_FTYPE fileTypes[NUM_FTYPES];

private:
    friend class Config;
    static sdmmc_card_t *card;    
};

#define MOUNT_POINT_SD "/sd"

// SD bus clock (kHz). ESPectrum's standard 16 MHz failed on the boards: an
// ESPectrum+ could not write (ESP_ERR_INVALID_RESPONSE), and reads failed in
// the 720x288 modes, whose pixel clock (28.5-32.7 MHz) doubles the 384 ones'
// (the video DMA reading the frame buffer, or noise; not analysed yet). Its
// safe 13.3 MHz holds in every video mode. CPCESP ran at 10 MHz before.
#define SDCARD_HOST_FREQ 13333

// Use internal spiffs first

// Everything CPCESP keeps on the SD card for itself, under one hidden folder
#define DISK_BASE_DIR "/.cpcesp"
#define DISK_TMP_DIR  DISK_BASE_DIR "/tmp" // scratch dir (zip extraction, dir indexes)
#define DISK_SCR_DIR  DISK_BASE_DIR "/bmp" // BMP screen captures

#define NO_RAM_FILE "none"

// Experimental values for PSRAM

// inline utility functions for uniform access to file/memory
// and making it easy to to implement SNA/Z80 functions

static inline uint8_t readByteFile(FILE *f)
{
    uint8_t result;

    if (fread(&result, 1, 1, f) != 1) {
        return -1;
    }

    return result;
}

static inline uint16_t readWordFileLE(FILE *f)
{
    uint8_t lo = readByteFile(f);
    uint8_t hi = readByteFile(f);
    return lo | (hi << 8);
}

static inline uint16_t readWordFileBE(FILE *f)
{
    uint8_t hi = readByteFile(f);
    uint8_t lo = readByteFile(f);
    return lo | (hi << 8);
}

static inline size_t readBlockFile(FILE *f, uint8_t* dstBuffer, size_t size)
{
    return fread(dstBuffer, 0x4000, 1, f);
}

static inline void writeByteFile(uint8_t value, FILE *f)
{
    fwrite(&value,1,1,f);
}

static inline void writeWordFileLE(uint16_t value, FILE *f)
{
    uint8_t lo =  value       & 0xFF;
    uint8_t hi = (value >> 8) & 0xFF;
    fwrite(&lo,1,1,f);
    fwrite(&hi,1,1,f);
}

#endif // FileUtils_h