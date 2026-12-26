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

#ifndef CPCESP_h
#define CPCESP_h
#include "ay_chip.h"
#include <string>

#include "hardpins.h"
#include "CaptureBMP.h"
#include "fabgl.h"
#include "gate_array.hpp"
#include "CRTC.h"

#include "upd765/upd765Controller.h" // ../UPD765_REM

using namespace std;

#define ESP_AUDIO_FREQ_48 31250 // In 48K calcs are perfect :) -> ESP_AUDIO_SAMPLES_48 * 50,0801282 frames per second = 31250 Hz
#define ESP_AUDIO_SAMPLES_48  624
#define ESP_AUDIO_SAMPLES_DIV_48  7

// Emulation speeds (CPCESP::ESP_delay, as ESPectrum's): 0 as fast as it goes, 1 100%,
// 2 125%, 3 150%. The CPC's frame is the 48K's (19968 us, 624 samples): the same
// frame times, and an audio output that goes as much faster as the frames do, so
// a frame is still 624 samples (175% and 200% need ESPectrum's DAC output)
#define ESP_SPEEDS 4
static constexpr int64_t MICROS_FRAME_CPC[ESP_SPEEDS] = { 19968, 19968, 15974, 13312 };
static constexpr int AUDIO_FREQS_CPC[ESP_SPEEDS] = { 31250, 31250, 39063, 46875 };

#define ESP_VOLUME_DEFAULT -8
#define ESP_VOLUME_MAX 0
#define ESP_VOLUME_MIN -16
class CPCESP
{
public:

    static void setup();
    static void loop();
    static void reset();
    static bool romsOutdated();     // Config::romLang's and dosRom's ROMs not the ones in use (a reset applies them)

    static GateArray gate_array_chip;
    static CRTC crtc_jc;

    // Kbd
    static void processKeyboard();
    static void processRstButton(); // The board's button, once a frame
    static void rstButtonSetup();   // Its GPIO as input, again when the user picks another
    static bool rstButtonDown();    // Held now: for a dialog that the button has to leave too
    static bool boardWatch;         // First boot, Olimex guess: GPIO2 listened to for the RobGo-RG Stereo
    static bool uiKeyPS2;           // The last key the interface took came from a PS/2 keyboard, not the ZX one
    static bool port2Used;          // A key came from PS/2 port 1 (readKbdJoy), for the board question
    static void boardWatchPoll();   // From UI_readKbd while boardWatch: the Stereo found, saved and restarted
    // After anything that took the machine away: release the keys, invalidate
    // the border and the OSD bar, and keep the time it took out of the frame
    static void afterOSD(int64_t osd_start);
    static void bootKeyboard();
    static bool readKbd(fabgl::VirtualKeyItem *Nextkey);
    static void readKbdJoy();
    static void setCursorAsJoyKbd(bool enable);
    static void bindActions();  // The keys of the interface's actions to INPUT_REM (OSD::initShortCuts)
    static bool ps2kbd;         // A keyboard started on PS/2 port 0 (none on the one port boards with no second device)
    static bool ps2mouse;       // A PS/2 mouse answered at boot (Config::ps2_dev2 2); F7 reads it
    static fabgl::PS2Controller PS2Controller;

    static uint8_t model;

    // Audio
    static void BeeperGetSample();
    static void AYGetSample();
    static uint8_t* audioBuffer;    // A frame's output: interleaved L,R with two audioChannels
    static int audioChannels;       // 2: a stereo board with Config::ayConfig ABC or ACB
    static void audioClear();       // The output buffers emptied (a new rate or channels)
    static void audioFrameAway(bool ay); // A frame of sound while the machine is away (the credits' music): the AY's, or
                                    // what is already in SamplebufAY_L/R (a MOD)

    // The PSG (AY-3-8912): AY_REM's chip, driven by the PPI (Ports.cpp). Its
    // right channel's buffer only on a stereo board
    static AY8910 AY_chip;
    static uint8_t SamplebufAY_L[ESP_AUDIO_SAMPLES_48];
    static uint8_t* SamplebufAY_R;
    static void ayConfigure();      // Its rate (Audio_freq) and output (Config::ayConfig)
    static uint32_t* overSamplebuf;
    static unsigned char audioSampleDivider;
    static signed char aud_volume;
    static uint32_t audbufcnt;
    static uint32_t audbufcntover;
    static uint32_t audbufcntAY;
    static uint32_t faudbufcnt;
    static uint32_t faudbufcntAY;
    static int lastaudioBit;
    static int faudioBit;
    static int samplesPerFrame;
    static bool AY_emu;
    static int Audio_freq;

    static uint8_t ESP_delay;   // The emulation speed (ESP_SPEEDS): 0 no wait, 1 100%
    static void setSpeed(uint8_t speed);
    static int sync_cnt;


    static int64_t ts_start;
    static int64_t target;
    static double totalseconds;
    static double totalsecondsnodelay;
    static int64_t elapsed;
    static int64_t idle;
    static int ESPoffset;

    static volatile bool VID_vsync;

    static TaskHandle_t audioTaskHandle;

    static bool ps2kbd2;

    static uint8_t cpckeys[17];

    // Keys typed on the CPC's keyboard, as if pressed (the tape autoload):
    // after delay frames, one character every 4 frames; '\x01' waits 15
    static void autoType(const string& text, uint16_t delay);

    // Real audio in (TAPE_REM's AudioIn): Config's settings applied to it, and
    // on or off as AudioInMode says (off in turbo: the frames do not keep time)
    static void audioInApply();

    #define kRVMCPCHSyncRising 0x1
    #define kRVMCPCHSync       0x2
    #define kRVMCPCVSync       0x4
    #define kRVMCPCTapeMotor   0x8
    #define kRVMCPCIntDelay    0x10
    #define kRVMCPCCPUDisable  0x20
    #define kRVMCPCRelay       0x40

    #define kRVMCPCCRTCHSyncActive  0x1
    #define kRVMCPCGAHSync          0x2
    #define kRVMCPCGAVSync          0x4
    #define kRVMCPCTapeMotor        0x8
    #define kRVMCPCGAVSyncDelay     0x10
    #define kRVMCPCCPUDisabled      0x20

    static uint8_t penS,gateArray,vsync;
    static uint8_t gaIntLine,gaIntDelay,gaInterrupt;
    static uint8_t romSelect,videoMode;
    static uint32_t ma;
    static uint32_t gaIntTS;    // CPU::tstates when gaInterrupt was raised
    static uint8_t byteL,deL[16],raL[16],hsL[16];

    static uint32_t controlLines;

    static void crtcint();
    static void Ack();

    // The uPD765 and its two drives (../UPD765_REM), on the 664 and 6128
    static upd765DiskController upd765FDC;

private:

    static void audioTask(void* unused);

};

#define bitRead(value, bit) (((value) >> (bit)) & 0x01)
#define bitSet(value, bit) ((value) |= (1UL << (bit)))
#define bitClear(value, bit) ((value) &= ~(1UL << (bit)))
#define bitWrite(value, bit, bitvalue) ((bitvalue) ? bitSet(value, bit) : bitClear(value, bit))

inline void delay(uint32_t ms)
{
    vTaskDelay(ms / portTICK_PERIOD_MS);
}

void delayMicroseconds(int64_t us);

#endif