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
#include <inttypes.h>
#include "nvs_flash.h"
#include "nvs.h"
#include "nvs_handle.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include <cctype>
#include <algorithm>
#include <locale>
#include "Config.h"
#include "input_rem.h"
#include "FileUtils.h"
#include "messages.h"
#include "CPCESP.h"
#include "pwm_audio.h"
#include "roms.h"
#include "OSDMain.h"

string   Config::arch = "464";
string   Config::romSet = "48K";
string   Config::pref_arch = "464";
string   Config::ram_file = NO_RAM_FILE;
string   Config::last_ram_file = NO_RAM_FILE;

bool     Config::slog_on = true;
bool     Config::aspect_16_9 = false;
uint8_t  Config::videomode = 1; // 400x300 VGA 60hz default
uint8_t  Config::lang = 0;
bool     Config::flashload = true;
bool     Config::tape_player = false; // Tape player mode

uint8_t  Config::crtcType = 0;
uint8_t  Config::egg = 0;
uint8_t  Config::romLang = 0;
uint8_t  Config::dosRom = 0;
uint8_t  Config::ramExp = 0;
uint8_t  Config::cartMode = 0;
string   Config::cartFile = "";
uint8_t  Config::diskWrite = 0;
bool     Config::diskFast = false;
uint8_t  Config::osd_fdcard = 0;
bool     Config::tapeAutoload = true;
uint8_t  Config::loadMonitor = 2; // The tape heard, as ESPectrum's BeeperMonitor
uint8_t  Config::FbrowserType[2] = { DISK_ALLFILES, DISK_ALLFILES }; // F2 and F3 start with all files
uint8_t  Config::ps2_dev2 = 0; // Second port PS/2 device: 0 -> None, 1 -> PS/2 keyboard, 2 -> PS/2 Mouse (CPCMouse reads it)
uint8_t  Config::mouse = 0;
uint8_t  Config::mousedpi = 2;
bool     Config::CursorAsJoy = false;
int8_t   Config::CenterH = 0;
int8_t   Config::CenterV = 0;

string   Config::SNA_Path = "/";

bool    Config::scanlines = false;
bool    Config::csync = true; // On by default: VGA-SCART cables without the sync gate need it; CRT modes only
uint8_t Config::render = 0;
bool    Config::mode2Blend320 = true;
bool    Config::mode2Blend640 = false;

bool     Config::StartMsg = true;

uint8_t Config::ps2reset = 0x3; // Bit 0: PS/2 port 0 reset, Bit 1: PS/2 port 1 reset
uint8_t Config::ps2fastreset = 0x0; // Bit 0: PS/2 port 0 fast reset, Bit 1: PS/2 port 1 fast reset (no 350 + 200 ms waits, as ESPectrum)

int8_t Config::volume = ESP_VOLUME_DEFAULT;

bool Config::AudioInMode = false;
uint8_t Config::AudioInGPIO = 0;
uint8_t Config::AudioInSR = 1; // 0 -> Low, 1 -> Medium, 2 -> High

uint8_t Config::ayConfig = 0; // 0-> Mono, 1-> ABC Stereo, 2-> ACB Stereo

uint8_t Config::rst_button = 0;
uint8_t Config::rst_btn_action = RST_ACTION_RESET;

#define NVS_NAMESPACE "cpcesp"

uint32_t Config::prevVersion = 0;
bool Config::firstBoot = false;

void Config::checkVersion() {
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) return;
    uint32_t v = 0;
    nvs_get_u32(handle, "version", &v);
    prevVersion = v;
    // 1.0 starts from a clean, full flash: there are no older settings to bring
    // over. The updates that keep them (from the SD or the network) begin with
    // 1.0.1, and their decisions go here, before the version is stored
    if (v != EMU_VERSION_CODE) {
        nvs_set_u32(handle, "version", EMU_VERSION_CODE);
        nvs_commit(handle);
    }
    nvs_close(handle);
    printf("Version %u, settings from %u%s\n", (unsigned) EMU_VERSION_CODE, (unsigned) prevVersion, firstBoot ? " (first boot)" : "");
}

void Config::loadKeymap() {
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) return;
    uint8_t blob[INPUT_BLOB_MAX];
    size_t len = sizeof(blob);
    if (nvs_get_blob(handle, "keymap", blob, &len) == ESP_OK) INPUT_REM::userLoad(blob, len);
    nvs_close(handle);
}

void Config::saveKeymap() {
    uint8_t blob[INPUT_BLOB_MAX];
    const size_t len = INPUT_REM::userSave(blob, sizeof(blob));
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) return;
    if (len <= 3) nvs_erase_key(handle, "keymap"); // No changes: no entry
    else nvs_set_blob(handle, "keymap", blob, len);
    nvs_commit(handle);
    nvs_close(handle);
}

size_t Config::psram_size = 0;
uint8_t Config::Board = BOARD_UNSET;
uint8_t Config::McpClkRate = 2; // 300 kHz, as ESPectrum

// By row: F4 the disks of the active drive, F5 the tape, F7 / F8 the CRT centring.
// Not kept in NVS: with no editor for
// them yet, a copy there only froze the defaults of the version that wrote it (as
// ESPectrum's shortf01-12, shortsf01-12, shortcf01-12 once there is one)
uint8_t Config::ShortCutKeys[36] = {
    // F1-F12
    SC_MAINMENU, SC_FILEBROWSER, SC_FILEBROWSER2, SC_DRIVE_SELECT, SC_TAPEPLAY, SC_SNAPBROWSER,
    SC_QUICKSNAP, SC_OSD_TOGGLE, SC_VOL_DOWN, SC_VOL_UP, SC_HARD_RESET, SC_ESP32_RESET,
    // SHIFT + F1-F12
    SC_SHOW_HWINFO, SC_AUDIO_IN, SC_NOACTION, SC_DISK_EJECT, SC_TAPE_EJECT, SC_NOACTION,
    SC_CRT_HCENTER_MINUS, SC_CRT_HCENTER_PLUS, SC_NOACTION, SC_NOACTION, SC_NOACTION, SC_NOACTION,
    // CTRL + F1-F12
    SC_HELP, SC_TURBO, SC_NOACTION, SC_DISK_FLIP, SC_TAPEBROWSER, SC_NOACTION,
    SC_CRT_VCENTER_MINUS, SC_CRT_VCENTER_PLUS, SC_NOACTION, SC_NOACTION, SC_NOACTION, SC_NOACTION
};

const char *Config::boardName(uint8_t board) {
    switch (board) {
        case BOARD_LILYGO:            return "Lilygo TTGO VGA32";
        case BOARD_OLIMEX:            return "Olimex ESP32-SBC-FabGL";
        case BOARD_ESPECTRUM_NOPSRAM: return "ESPectrum (No PSRAM)";
        case BOARD_ESPECTRUM_PSRAM:   return "ESPectrum (PSRAM)";
        case BOARD_ESPECTRUMPLUS:     return "ESPectrum+";
        case BOARD_ROBGO_MONO:        return "RobGo-RG Mono";
        case BOARD_ROBGO_STEREO:      return "RobGo-RG Stereo";
    }
    return "";
}

// Board dependent settings, over the factory values: every board sets all of
// them, so choosing a board other than the detected one leaves nothing behind.
// As ESPectrum's: the second PS/2 device is the keyboard (or a DB9 adapter) on
// the one port boards, where it is the port beside the ZX keyboard, and none on
// the boards with two ports (CPCESP's factory value there)
void Config::boardDefaults(uint8_t board) {

    ps2_dev2 = (board == BOARD_ESPECTRUM_NOPSRAM || board == BOARD_ESPECTRUM_PSRAM || board == BOARD_ESPECTRUMPLUS) ? 1 : 0;
    AudioInGPIO = 0;
    rst_button = 0; // Fixed boards derive it; on the rest the user wires and picks it
    ayConfig = (board == BOARD_ESPECTRUMPLUS || board == BOARD_ROBGO_STEREO) ? 1 : 0; // ABC: the CPC's own stereo

    switch (board) {
        case BOARD_ESPECTRUMPLUS:
            AudioInGPIO = 36;
            break;
        case BOARD_ROBGO_MONO:
        case BOARD_ROBGO_STEREO:
            AudioInGPIO = 34;
            break;
    }

}

// Read config from FS
void Config::load() {

    // Initialize NVS
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        // NVS partition was truncated and needs to be erased
        // Retry nvs_flash_init
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK( err );

    // Open
    nvs_handle_t handle;
    err = nvs_open("cpcesp", NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
    } else {

        size_t required_size;
        char* str_data;

        err = nvs_get_str(handle, "arch", NULL, &required_size);
        if (err == ESP_OK) {
            str_data = (char *)malloc(required_size);
            nvs_get_str(handle, "arch", str_data, &required_size);
            arch = str_data;

            free(str_data);
        } else {
            // No nvs data found. Save it
            nvs_close(handle);
            firstBoot = true;
            Config::save();
            return;
        }

        err = nvs_get_str(handle, "romSet", NULL, &required_size);
        if (err == ESP_OK) {
            str_data = (char *)malloc(required_size);
            nvs_get_str(handle, "romSet", str_data, &required_size);
            romSet = str_data;
            free(str_data);
        }

        err = nvs_get_str(handle, "pref_arch", NULL, &required_size);
        if (err == ESP_OK) {
            str_data = (char *)malloc(required_size);
            nvs_get_str(handle, "pref_arch", str_data, &required_size);
            pref_arch = str_data;
            free(str_data);
        }

        err = nvs_get_str(handle, "ram", NULL, &required_size);
        if (err == ESP_OK) {
            str_data = (char *)malloc(required_size);
            nvs_get_str(handle, "ram", str_data, &required_size);
            ram_file = str_data;
            free(str_data);
        }

        err = nvs_get_str(handle, "slog", NULL, &required_size);
        if (err == ESP_OK) {
            str_data = (char *)malloc(required_size);
            nvs_get_str(handle, "slog", str_data, &required_size);
            slog_on = strcmp(str_data, "false");
            free(str_data);

        }

        err = nvs_get_str(handle, "sdstorage", NULL, &required_size);
        if (err == ESP_OK) {
            str_data = (char *)malloc(required_size);
            nvs_get_str(handle, "sdstorage", str_data, &required_size);

            // Force SD from now on
            FileUtils::MountPoint = MOUNT_POINT_SD;

            free(str_data);
        }

        err = nvs_get_str(handle, "asp169", NULL, &required_size);
        if (err == ESP_OK) {
            str_data = (char *)malloc(required_size);
            nvs_get_str(handle, "asp169", str_data, &required_size);
            aspect_16_9 = strcmp(str_data, "false");
            free(str_data);
        }

        err = nvs_get_u8(handle, "videomode", &Config::videomode);
        if (err == ESP_OK) {
        }

        err = nvs_get_u8(handle, "language", &Config::lang);
        if (err == ESP_OK) {
            if (Config::lang != 1 && Config::lang != 4) Config::lang = 0; // English, Spanish or French
        }

        err = nvs_get_str(handle, "flashload", NULL, &required_size);
        if (err == ESP_OK) {
            str_data = (char *)malloc(required_size);
            nvs_get_str(handle, "flashload", str_data, &required_size);
            flashload = strcmp(str_data, "false");
            free(str_data);
        }

        err = nvs_get_str(handle, "tape_player", NULL, &required_size);
        if (err == ESP_OK) {
            str_data = (char *)malloc(required_size);
            nvs_get_str(handle, "tape_player", str_data, &required_size);
            tape_player = strcmp(str_data, "false");
            free(str_data);
        }

        err = nvs_get_u8(handle, "crtcType", &Config::crtcType);
        if (err == ESP_OK) {
            if (Config::crtcType > 1) Config::crtcType = 0;
        }

        err = nvs_get_u8(handle, "egg", &Config::egg);
        if (err == ESP_OK) {
            if (Config::egg > 1) Config::egg = 0;
        }

        err = nvs_get_u8(handle, "romLang", &Config::romLang);
        if (err == ESP_OK) {
            if (Config::romLang > 2) Config::romLang = 0;
        }

        err = nvs_get_u8(handle, "dosRom", &Config::dosRom);
        if (err == ESP_OK) {
            if (Config::dosRom > 1) Config::dosRom = 0;
        }

        err = nvs_get_u8(handle, "ramExp", &Config::ramExp);
        if (err == ESP_OK) {
            if (Config::ramExp > 3) Config::ramExp = 0;
        }

        err = nvs_get_u8(handle, "cartMode", &Config::cartMode);
        if (err == ESP_OK && Config::cartMode > 3) Config::cartMode = 0;

        err = nvs_get_str(handle, "cartFile", NULL, &required_size);
        if (err == ESP_OK) {
            str_data = (char *)malloc(required_size);
            nvs_get_str(handle, "cartFile", str_data, &required_size);
            cartFile = str_data;
            free(str_data);
        }

        err = nvs_get_u8(handle, "diskWrite", &Config::diskWrite);
        if (err == ESP_OK && Config::diskWrite > 1) Config::diskWrite = 0;

        uint8_t diskFast;
        if (nvs_get_u8(handle, "diskFast", &diskFast) == ESP_OK) Config::diskFast = diskFast != 0;

        uint8_t autoload;
        if (nvs_get_u8(handle, "tapeAutoload", &autoload) == ESP_OK) Config::tapeAutoload = autoload != 0;

        err = nvs_get_u8(handle, "loadMonitor", &Config::loadMonitor);
        if (err == ESP_OK) Config::loadMonitor &= 3; // Bit 0 audio in, bit 1 tape files

        err = nvs_get_u8(handle, "osd_fdcard", &Config::osd_fdcard);
        if (err == ESP_OK) {
            if (Config::osd_fdcard > 1) Config::osd_fdcard = 0;
        }

        for (int i = 0; i < 2; i++) {
            uint8_t fbt;
            if (nvs_get_u8(handle, ("FbrowserType" + to_string(i)).c_str(), &fbt) == ESP_OK && fbt <= DISK_ALLFILES)
                Config::FbrowserType[i] = fbt;
        }

        err = nvs_get_u8(handle, "PS2Dev2", &Config::ps2_dev2);
        if (err == ESP_OK) {
        }

        err = nvs_get_str(handle, "CursorAsJoy", NULL, &required_size);
        if (err == ESP_OK) {
            str_data = (char *)malloc(required_size);
            nvs_get_str(handle, "CursorAsJoy", str_data, &required_size);
            CursorAsJoy = strcmp(str_data, "false");
            free(str_data);
        }

        err = nvs_get_i8(handle, "CenterH", &Config::CenterH);
        if (err == ESP_OK) {
        }

        err = nvs_get_i8(handle, "CenterV", &Config::CenterV);
        if (err == ESP_OK) {
        }

        err = nvs_get_str(handle, "SNA_Path", NULL, &required_size);
        if (err == ESP_OK) {
            str_data = (char *)malloc(required_size);
            nvs_get_str(handle, "SNA_Path", str_data, &required_size);
            SNA_Path = str_data;
            free(str_data);
        }

        uint8_t scan;
        if (nvs_get_u8(handle, "scanlines", &scan) == ESP_OK) Config::scanlines = scan != 0;
        if (nvs_get_u8(handle, "csync", &scan) == ESP_OK) Config::csync = scan != 0;

        err = nvs_get_u8(handle, "render", &Config::render);
        if (err == ESP_OK) {
        }

        uint8_t blend;
        if (nvs_get_u8(handle, "mode2Blend320", &blend) == ESP_OK) Config::mode2Blend320 = blend != 0;
        if (nvs_get_u8(handle, "mode2Blend640", &blend) == ESP_OK) Config::mode2Blend640 = blend != 0;

        err = nvs_get_str(handle, "StartMsg", NULL, &required_size);
        if (err == ESP_OK) {
            str_data = (char *)malloc(required_size);
            nvs_get_str(handle, "StartMsg", str_data, &required_size);
            StartMsg = strcmp(str_data, "false");
            free(str_data);
        }

        nvs_get_u8(handle, "ps2reset", &Config::ps2reset);
        nvs_get_u8(handle, "ps2fastreset", &Config::ps2fastreset);
        nvs_get_u8(handle, "mouse", &Config::mouse);
        nvs_get_u8(handle, "mousedpi", &Config::mousedpi);
        if (Config::mouse > 2) Config::mouse = 0;
        if (Config::mousedpi > 3) Config::mousedpi = 2;
        nvs_get_i8(handle, "volume", &Config::volume);

        nvs_get_u8(handle, "Board", &Config::Board);
        nvs_get_u8(handle, "McpClkRate", &Config::McpClkRate);
        uint8_t aim = Config::AudioInMode;
        if (nvs_get_u8(handle, "AudioInMode", &aim) == ESP_OK) Config::AudioInMode = aim;
        nvs_get_u8(handle, "AudioInGPIO", &Config::AudioInGPIO);
        nvs_get_u8(handle, "rst_button", &Config::rst_button);
        nvs_get_u8(handle, "rst_btn_action", &Config::rst_btn_action);
        nvs_get_u8(handle, "AudioInSR", &Config::AudioInSR);
        nvs_get_u8(handle, "ayConfig", &Config::ayConfig);
        if (!boardStereo() || Config::ayConfig > 2) Config::ayConfig = 0; // Stereo needs the board's two outputs

        // Close
        nvs_close(handle);
    }

}

void Config::save() {
    Config::save("all");
}

// Dump actual config to FS
void Config::save(string value) {

    // Initialize NVS
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        // NVS partition was truncated and needs to be erased
        // Retry nvs_flash_init
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK( err );

    // Open
    nvs_handle_t handle;
    err = nvs_open("cpcesp", NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
    } else {

        if((value=="arch") || (value=="all")) {
            nvs_set_str(handle,"arch",arch.c_str());
            printf("Saved arch: %s\n",arch.c_str());
        }

        if((value=="romSet") || (value=="all"))
            nvs_set_str(handle,"romSet",romSet.c_str());

        if((value=="pref_arch") || (value=="all"))
            nvs_set_str(handle,"pref_arch",pref_arch.c_str());

        if((value=="ram") || (value=="all"))
            nvs_set_str(handle,"ram",ram_file.c_str());

        if((value=="slog") || (value=="all"))
            nvs_set_str(handle,"slog",slog_on ? "true" : "false");

        if((value=="sdstorage") || (value=="all"))
            nvs_set_str(handle,"sdstorage",FileUtils::MountPoint == MOUNT_POINT_SD ? "true" : "false");

        if((value=="asp169") || (value=="all"))
            nvs_set_str(handle,"asp169",aspect_16_9 ? "true" : "false");

        if((value=="videomode") || (value=="all"))
            nvs_set_u8(handle,"videomode",Config::videomode);

        if((value=="language") || (value=="all"))
            nvs_set_u8(handle,"language",Config::lang);

        if((value=="flashload") || (value=="all"))
            nvs_set_str(handle,"flashload",flashload ? "true" : "false");

        if((value=="tape_player") || (value=="all"))
            nvs_set_str(handle,"tape_player",tape_player ? "true" : "false");

        if((value=="crtcType") || (value=="all"))
            nvs_set_u8(handle,"crtcType",Config::crtcType);

        if((value=="egg") || (value=="all"))
            nvs_set_u8(handle,"egg",Config::egg);

        if((value=="romLang") || (value=="all"))
            nvs_set_u8(handle,"romLang",Config::romLang);

        if((value=="dosRom") || (value=="all"))
            nvs_set_u8(handle,"dosRom",Config::dosRom);

        if((value=="ramExp") || (value=="all"))
            nvs_set_u8(handle,"ramExp",Config::ramExp);

        if((value=="cartMode") || (value=="all"))
            nvs_set_u8(handle,"cartMode",Config::cartMode);

        if((value=="cartFile") || (value=="all"))
            nvs_set_str(handle,"cartFile",Config::cartFile.c_str());

        if((value=="diskWrite") || (value=="all"))
            nvs_set_u8(handle,"diskWrite",Config::diskWrite);

        if((value=="diskFast") || (value=="all"))
            nvs_set_u8(handle,"diskFast",Config::diskFast ? 1 : 0);

        if((value=="tapeAutoload") || (value=="all"))
            nvs_set_u8(handle,"tapeAutoload",Config::tapeAutoload ? 1 : 0);

        if((value=="loadMonitor") || (value=="all"))
            nvs_set_u8(handle,"loadMonitor",Config::loadMonitor);

        if((value=="osd_fdcard") || (value=="all"))
            nvs_set_u8(handle,"osd_fdcard",Config::osd_fdcard);

        if((value=="FbrowserType") || (value=="all"))
            for (int i = 0; i < 2; i++)
                nvs_set_u8(handle,("FbrowserType" + to_string(i)).c_str(),Config::FbrowserType[i]);

        if((value=="PS2Dev2") || (value=="all"))
            nvs_set_u8(handle,"PS2Dev2",Config::ps2_dev2);

        if((value=="CursorAsJoy") || (value=="all"))
            nvs_set_str(handle,"CursorAsJoy", CursorAsJoy ? "true" : "false");

        if((value=="CenterH") || (value=="all"))
            nvs_set_i8(handle,"CenterH",Config::CenterH);

        if((value=="CenterV") || (value=="all"))
            nvs_set_i8(handle,"CenterV",Config::CenterV);

        if((value=="SNA_Path") || (value=="all"))
            nvs_set_str(handle,"SNA_Path",Config::SNA_Path.c_str());

        if((value=="scanlines") || (value=="all"))
            nvs_set_u8(handle,"scanlines",Config::scanlines ? 1 : 0);

        if((value=="csync") || (value=="all"))
            nvs_set_u8(handle,"csync",Config::csync ? 1 : 0);

        if((value=="render") || (value=="all"))
            nvs_set_u8(handle,"render",Config::render);

        if((value=="mode2Blend320") || (value=="all"))
            nvs_set_u8(handle,"mode2Blend320",Config::mode2Blend320 ? 1 : 0);

        if((value=="mode2Blend640") || (value=="all"))
            nvs_set_u8(handle,"mode2Blend640",Config::mode2Blend640 ? 1 : 0);

        if((value=="StartMsg") || (value=="all"))
            nvs_set_str(handle,"StartMsg", StartMsg ? "true" : "false");

        if((value=="ps2reset") || (value=="all"))
            nvs_set_u8(handle,"ps2reset",Config::ps2reset);

        if((value=="ps2fastreset") || (value=="all"))
            nvs_set_u8(handle,"ps2fastreset",Config::ps2fastreset);

        if((value=="mouse") || (value=="all"))
            nvs_set_u8(handle,"mouse",Config::mouse);

        if((value=="mousedpi") || (value=="all"))
            nvs_set_u8(handle,"mousedpi",Config::mousedpi);

        if((value=="volume") || (value=="all"))
            nvs_set_i8(handle,"volume",Config::volume);

        if((value=="Board") || (value=="all"))
            nvs_set_u8(handle,"Board",Config::Board);

        if((value=="McpClkRate") || (value=="all"))
            nvs_set_u8(handle,"McpClkRate",Config::McpClkRate);

        if((value=="AudioInMode") || (value=="all"))
            nvs_set_u8(handle,"AudioInMode",Config::AudioInMode);

        if((value=="AudioInGPIO") || (value=="all"))
            nvs_set_u8(handle,"AudioInGPIO",Config::AudioInGPIO);

        if((value=="rst_button") || (value=="all"))
            nvs_set_u8(handle,"rst_button",Config::rst_button);

        if((value=="rst_btn_action") || (value=="all"))
            nvs_set_u8(handle,"rst_btn_action",Config::rst_btn_action);

        if((value=="AudioInSR") || (value=="all"))
            nvs_set_u8(handle,"AudioInSR",Config::AudioInSR);

        if((value=="ayConfig") || (value=="all"))
            nvs_set_u8(handle,"ayConfig",Config::ayConfig);

        err = nvs_commit(handle);
        if (err != ESP_OK) {
            printf("Error (%s) commiting updates to NVS!\n", esp_err_to_name(err));
        }

        // Close
        nvs_close(handle);
    }

}

void Config::requestMachine(string newArch, string newRomSet) {

    arch = newArch;

    if (arch == "464") {
        CPCESP::model=0;
    } else
    if (arch == "664") {
        CPCESP::model=1;
    } else
    if (arch == "6128") {
        CPCESP::model=2;
    }

}
