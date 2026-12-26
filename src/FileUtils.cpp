/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

Copyright (c) 2024-25 Víctor Iborra [Eremus]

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
#include <dirent.h>
#include <string>
#include <vector>
#include <algorithm>
#include "FileUtils.h"
#include "Config.h"
#include "cpuESP.h"
#include "MemESP.h"
#include "CPCESP.h"
#include "hardpins.h"
#include "messages.h"
#include "OSDMain.h"
#include "roms.h"
#include "Video.h"
#include "ZXKeyb.h"

#include "esp_vfs.h"
#include <sys/unistd.h>
#include <sys/stat.h>
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "diskio_sdmmc.h"
#include "esp_heap_caps.h"
#include "miniz/miniz.h"

using namespace std;

string FileUtils::MountPoint = MOUNT_POINT_SD; // Start with SD
bool FileUtils::SDReady = false;
sdmmc_card_t *FileUtils::card;

DISK_FTYPE FileUtils::fileTypes[NUM_FTYPES] = {
    {"sna,zip",".sc","/",{{0,2}},{{0,2}},0,"",0},
    {"cdt,csw,zip",".tc","/",{{0,2}},{{0,2}},0,"",0},
    {"dsk,zip",".dc","/",{{0,2}},{{0,2}},0,"",0},
    {"sna,dsk,cdt,csw,zip",".ac","/",{{0,2}},{{0,2}},0,"",0},
    {"sna",".qc","/",{{0,2}},{{0,2}},0,"",0}   // DISK_QSNFILE: no .zip (its snapshots would leave the folder
                                                 // at the one they are taken out to, and F7 would save there)
    ,{"rom",".kc","/",{{0,2}},{{0,2}},0,"",0}   // DISK_CARTFILE: a zip would need extracting to the memory it fills
};

// The board's SD card MISO: GPI35 on the Olimex, ESPectrum+ and RobGo-RG Stereo,
// GPIO2 on the others (the rest of the bus is the same on all)
static inline int sdMisoPin() {
    return Config::boardSDMiso35() ? PIN_NUM_MISO_SBCFABGL : PIN_NUM_MISO_LILYGO_ESPECTRUM;
}

void FileUtils::initFileSystem() {

    if (!SDReady) SDReady = mountSDCard(sdMisoPin(), PIN_NUM_MOSI_LILYGO_ESPECTRUM, PIN_NUM_CLK_LILYGO_ESPECTRUM, PIN_NUM_CS_LILYGO_ESPECTRUM);

}

// The clock is set on the card once it is up: asked of the mount instead, it
// is under all of the IDF's standard frequencies, none gets picked and the card
// stays at the 400 kHz it was probed with (ESPectrum)
static void setSDFreq(sdmmc_card_t* card) {
    card->host.max_freq_khz = SDCARD_HOST_FREQ;
    card->host.set_card_clk(card->host.slot, SDCARD_HOST_FREQ);
    printf("SD Host max freq: %d\n", SDCARD_HOST_FREQ);
}

bool FileUtils::mountSDCard(int PIN_MISO, int PIN_MOSI, int PIN_CLK, int PIN_CS) {

    // Init SD Card
    esp_err_t ret;

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 8,
        .allocation_unit_size = 16 * 1024
    };

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = PIN_MOSI,
        .miso_io_num = PIN_MISO,
        .sclk_io_num = PIN_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4000,
    };

    ret = spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH1);
    if (ret != ESP_OK) {
        printf("SD Card init: Failed to initialize bus.\n");
        vTaskDelay(20 / portTICK_PERIOD_MS);
        return false;
    }

    vTaskDelay(20 / portTICK_PERIOD_MS);

    sdspi_device_config_t slot_config =  {
    .host_id   = SDSPI_DEFAULT_HOST,
    .gpio_cs   = GPIO_NUM_13,
    .gpio_cd   = SDSPI_SLOT_NO_CD,
    .gpio_wp   = SDSPI_SLOT_NO_WP,
    .gpio_int  = GPIO_NUM_NC, \
    };
    slot_config.gpio_cs = (gpio_num_t) PIN_CS;
    slot_config.host_id = SPI2_HOST;

    ret = esp_vfs_fat_sdspi_mount(MOUNT_POINT_SD, &host, &slot_config, &mount_config, &FileUtils::card);
    if (ret != ESP_OK) {
        if (ret == ESP_FAIL) {
            printf("Failed to mount filesystem.\n");
        } else {
            printf("Failed to initialize the card.\n");
        }
        spi_bus_free(SPI2_HOST);
        vTaskDelay(20 / portTICK_PERIOD_MS);
        return false;
    }

    setSDFreq(card);

    // Card has been initialized, print its properties. Not with
    // sdmmc_card_print_info: its size goes as %llu, which the IDF's small
    // printf does not have ("Size: luMB")
    const uint32_t sizeMB = (uint32_t) (((uint64_t) card->csd.capacity * card->csd.sector_size) >> 20);
    printf("SD card: %s, %s, %u MB\n", card->cid.name, (card->ocr & SD_OCR_SDHC_CAP) ? "SDHC/SDXC" : "SDSC", (unsigned) sizeMB);

    OSD::clearDirCache(); // A card just mounted may not be the one indexed before

    vTaskDelay(20 / portTICK_PERIOD_MS);

    return true;

}

void FileUtils::unmountSDCard() {
    // Unmount partition and disable SPI peripheral
    esp_vfs_fat_sdcard_unmount(MOUNT_POINT_SD, card);
    spi_bus_free(SPI2_HOST);
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// UI_REM hooks
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// FatFs path ("0:/...") of a VFS path under the mount point, for the browser
// to read sizes and dates while it indexes; "" if the card isn't mounted
string FileUtils::fatfsPath(const string& path) {
    if (!SDReady || !card) return "";
    if (path.compare(0, MountPoint.length(), MountPoint) != 0) return "";
    const BYTE pdrv = ff_diskio_get_pdrv_card(card);
    if (pdrv == 0xff) return "";
    string rest = path.substr(MountPoint.length());
    if (rest.empty()) rest = "/";
    return to_string(pdrv) + ":" + rest;
}

// A file's read only attribute on the card: a disk's write protect tab, kept with the disk
// as the real one (the DSK loader opens such a file protected). -1 if it cannot be read
int FileUtils::readOnly(const string& path) {
    const string fp = fatfsPath(path);
    FILINFO fi;
    if (fp == "" || f_stat(fp.c_str(), &fi) != FR_OK) return -1;
    return (fi.fattrib & AM_RDO) ? 1 : 0;
}

bool FileUtils::setReadOnly(const string& path, bool on) {
    const string fp = fatfsPath(path);
    return fp != "" && f_chmod(fp.c_str(), on ? AM_RDO : 0, AM_RDO) == FR_OK;
}

// The card is there and mounted, or can be mounted now
bool FileUtils::storageReady() {
    if (!SDReady) initFileSystem();
    if (!SDReady) {
        OSD::osdCenteredMsg(ERR_FS_EXT_FAIL, LEVEL_ERROR);
        return false;
    }
    return true;
}

// A folder could not be read: the card is gone
void FileUtils::storageError() {
    if (SDReady) unmountSDCard();
    SDReady = false;
    OSD::clearDirCache();
}

// miniz lets a mz_zip_archive be given custom heap hooks (used for its internal
// state and central directory storage, and any scratch buffers extraction needs):
// route all of that through PSRAM instead of internal SRAM, the tightest resource
// on the ESP32, falling back to internal RAM only if PSRAM is exhausted.
static void* zipPsramAlloc(void* opaque, size_t items, size_t size) {
    size_t total = items * size;
    void* p = heap_caps_malloc(total, MALLOC_CAP_SPIRAM);
    if (!p) p = malloc(total);
    return p;
}
static void zipPsramFree(void* opaque, void* address) {
    free(address);
}
static void* zipPsramRealloc(void* opaque, void* address, size_t items, size_t size) {
    size_t total = items * size;
    void* p = heap_caps_realloc(address, total, MALLOC_CAP_SPIRAM);
    if (!p) p = realloc(address, total);
    return p;
}

static void initZipArchive(mz_zip_archive* zip) {
    memset(zip, 0, sizeof(mz_zip_archive));
    zip->m_pAlloc = zipPsramAlloc;
    zip->m_pFree = zipPsramFree;
    zip->m_pRealloc = zipPsramRealloc;
}

// mz_zip_archive_file_stat is ~1KB (two 512-byte name/comment buffers): too big
// for a stack local on top of an already deep OSD call chain
static mz_zip_archive_file_stat* allocZipStat() {
    void* p = heap_caps_malloc(sizeof(mz_zip_archive_file_stat), MALLOC_CAP_SPIRAM);
    if (!p) p = malloc(sizeof(mz_zip_archive_file_stat));
    return (mz_zip_archive_file_stat*) p;
}

// Every file entry of a .zip, with its full internal path
bool FileUtils::zipList(const string& zipPath, vector<string>& names) {

    mz_zip_archive zip;
    initZipArchive(&zip);

    if (!mz_zip_reader_init_file(&zip, zipPath.c_str(), 0)) return false;

    mz_zip_archive_file_stat* stat = allocZipStat();
    if (!stat) {
        mz_zip_reader_end(&zip);
        return false;
    }

    mz_uint numFiles = mz_zip_reader_get_num_files(&zip);
    for (mz_uint i = 0; i < numFiles; i++) {
        if (!mz_zip_reader_file_stat(&zip, i, stat)) continue;
        if (stat->m_is_directory) continue;
        names.push_back(stat->m_filename);
    }

    free(stat);
    mz_zip_reader_end(&zip);

    return true;
}

bool FileUtils::zipExtract(const string& zipPath, const string& entry, const string& destPath) {

    mz_zip_archive zip;
    initZipArchive(&zip);

    if (!mz_zip_reader_init_file(&zip, zipPath.c_str(), 0)) return false;

    int fileIndex = mz_zip_reader_locate_file(&zip, entry.c_str(), NULL, 0);
    bool ok = fileIndex >= 0 && mz_zip_reader_extract_to_file(&zip, (mz_uint) fileIndex, destPath.c_str(), 0);

    mz_zip_reader_end(&zip);

    return ok;
}

bool FileUtils::zipEntryInfo(const string& zipPath, const string& entry, long& size, long& csize) {

    mz_zip_archive zip;
    initZipArchive(&zip);

    if (!mz_zip_reader_init_file(&zip, zipPath.c_str(), 0)) return false;

    int fileIndex = mz_zip_reader_locate_file(&zip, entry.c_str(), NULL, 0);
    bool ok = false;
    if (fileIndex >= 0) {
        mz_zip_archive_file_stat* stat = allocZipStat();
        if (stat) {
            if (mz_zip_reader_file_stat(&zip, (mz_uint) fileIndex, stat)) {
                size = (long) stat->m_uncomp_size;
                csize = (long) stat->m_comp_size;
                ok = true;
            }
            free(stat);
        }
    }

    mz_zip_reader_end(&zip);

    return ok;
}
