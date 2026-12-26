/*

TAPE_REM, the tape of the RETROESPMachine emulators

Real audio in: the tape played on a real deck (or a phone), into a GPIO.
From ESPectrum's AudioIn (2026), with what depends on the machine given by
the emulator (audioin_config_t).

Copyright (c) 2023-2026 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]
https://github.com/EremusOne/ESPectrum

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

// A hardware timer samples the GPIO at a fixed rate into a ring of bits
// (the ISR); the emulator reads the bit for the machine's T-state of each read
// of its tape input (level()), half a ring behind the writing: the samples of
// a frame are read in the next one. PrepareFrame() moves the reading on a
// frame at the start of each one.

#ifndef TAPE_REM_AUDIOIN_H
#define TAPE_REM_AUDIOIN_H

#include <stdint.h>

#define AUDIOIN_STOP  0   // Stopped, the timer paused
#define AUDIOIN_PLAY  1   // Sampling
#define AUDIOIN_PAUSE 2   // Paused for a while (Resume() starts again)

// The ring: a power of 2, in samples (bits)
#define AUDIOIN_BUFSIZE 8192
#define AUDIOIN_BUFMASK (AUDIOIN_BUFSIZE - 1)
#define AUDIOIN_BUFBYTES (AUDIOIN_BUFSIZE >> 3)

struct audioin_config_t {
    // The GPIO the signal comes in on; 0: none (audio in off)
    uint8_t gpio = 0;
    // Samples a second: 31250, 62500, 100000 or 125000
    uint32_t sampleRate = 100000;
    // The machine's frame: real time in microseconds, and in its T-states
    double usPerFrame = 19968.0;
    uint32_t tstatesPerFrame = 69888;
    // The machine's frames do not run locked to usPerFrame (ESPectrum's 128K
    // machines): the reading is pulled back towards half a ring behind the
    // writing. Where they are locked (Spectrum 48K, CPC) it stays put.
    bool driftSync = false;
    // The level the machine reads is the GPIO's turned over
    bool inverted = true;
    // The core the timer's interrupt runs on
    int core = 1;
};

class AudioIn {

public:

    static volatile uint8_t Status;

    // Once at boot: the GPIO and the ring. Configure() for any change after.
    static void Init(const audioin_config_t& cfg);
    static void Configure(const audioin_config_t& cfg);
    static const audioin_config_t& config() { return cfg; }

    static void Play();      // Start sampling (from an empty ring)
    static void Pause();
    static void Stop();
    static void Resume();    // After a Pause(): Play() again

    // At the start of each frame: the reading a frame on
    static void PrepareFrame();

    // The level (0 or 1) at the machine's T-state tstates in this frame
    static inline uint8_t level(uint32_t tstates) {
        const int idx = (int) (SamplePosF + (float) tstates * FactorF) & AUDIOIN_BUFMASK;
        return (Buffer[idx >> 3] >> (idx & 7)) & 1;
    }

    // For a monitor (the input heard): the sample at idx (any int, the ring
    // wraps), where the reading of this frame starts, and the samples a second
    static inline uint8_t sample(int idx) { idx &= AUDIOIN_BUFMASK; return (Buffer[idx >> 3] >> (idx & 7)) & 1; }
    static double readPos() { return SamplePos; }
    static uint32_t sampleRate() { return cfg.sampleRate; }

    // Used by the ISR
    static volatile uint8_t* Buffer;
    static volatile int sample_index;
    static volatile uint32_t* gpio_in;
    static volatile uint32_t gpio_mask;

private:

    static audioin_config_t cfg;
    static void GPIOSetup();
    static void Start();

    static double SamplePos;         // Where the reading of this frame starts, in samples
    static double SamplesPerFrame;
    static double Factor;            // Samples a machine T-state
    static float FactorF, SamplePosF;
    static bool initialSyncDone;

};

#endif
