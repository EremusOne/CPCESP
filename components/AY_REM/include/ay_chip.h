/*

AY_REM - shared AY-3-8910 components for the RETROESPMachine emulators

AY-3-8910 sound chip emulation, based on libayemu by Sashnov Alexander
<sashnov@ngs.ru> and Roman Scherbakov <v_soft@nm.ru>, as ESPectrum's AySound
(its fast path for silence, RegPair registers, write recording).

Only the chip: its clock, its output (mono, ABC or ACB stereo) and what is wired
to its I/O ports come from the emulator (ay_config_t). The emulator's Ports.cpp
drives the registers (selectedRegister, setRegisterData, getRegisterData) as its
machine does, and owns the sample buffers gen_sound fills.

IRAM: gen_sound always is. The register updates and accesses also are, unless
the project builds with AY_REM_REGS_IN_IRAM=0 (about 1.9 KB less IRAM, a slower
OUT to the chip):
    idf_build_set_property(COMPILE_DEFINITIONS "AY_REM_REGS_IN_IRAM=0" APPEND)

Copyright (c) 2023-2026 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]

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

#ifndef AY_CHIP_H
#define AY_CHIP_H

#include <inttypes.h>
#include <stddef.h>

// The output: one buffer, or two (left, right) with the channels spread as the
// stereo machines did
#define AY_MIX_MONO 0
#define AY_MIX_ABC  1   // A left, B both, C right
#define AY_MIX_ACB  2   // A left, C both, B right

struct ay_config_t {
    uint32_t chip_clock;    // 1773400 Spectrum, 1789772 MSX, 1000000 CPC
    uint32_t sample_rate;   // Samples per second of the output buffers
    uint8_t  mix;           // AY_MIX_*; mono if there is no buf_r
    uint8_t* buf_l;         // The emulator's, as long as a frame's samples (mono: the only one)
    uint8_t* buf_r;         // nullptr: mono only

    // What is wired to the I/O ports, read while R7 makes them inputs (bits 6
    // and 7): the CPC's keyboard matrix, the MSX's joysticks. nullptr: nothing,
    // 0xFF (the Spectrum). As outputs they read what was written.
    uint8_t (*read_port_a)(void* ctx);
    uint8_t (*read_port_b)(void* ctx);
    void*   port_ctx;
};

typedef union {
    struct {
        uint8_t lo, hi;
    } byte8;
    uint16_t word;
} RegPair;

// The registers, as the generators use them
typedef struct {
    RegPair tone_a;     // R0, R1
    RegPair tone_b;     // R2, R3
    RegPair tone_c;     // R4, R5
    int noise;          // R6
    int R7_tone_a;      // R7 bit 0
    int R7_tone_b;      // R7 bit 1
    int R7_tone_c;      // R7 bit 2
    int R7_noise_a;     // R7 bit 3
    int R7_noise_b;     // R7 bit 4
    int R7_noise_c;     // R7 bit 5
    int vol_a;          // R8 bits 3-0
    int vol_b;          // R9 bits 3-0
    int vol_c;          // R10 bits 3-0
    int env_a;          // R8 bit 4
    int env_b;          // R9 bit 4
    int env_c;          // R10 bit 4
    RegPair env_freq;   // R11, R12
    int env_style;      // R13
    int IOPortA;        // R14
    int IOPortB;        // R15
} ay_regdata_t;

class AY8910 {

public:

    AY8910();

    // The clock, the output and the ports. Does not touch the chip's state:
    // also for changing the sample rate or the mix while it runs (not while
    // gen_sound does)
    void configure(const ay_config_t& cfg);
    const ay_config_t& config() const { return cfg; }

    // The chip as at power on: generators stopped, registers at 0 (R7 0xFF)
    void reset();

    // The registers, as the machine's ports reach them. A register number
    // over 15 leaves the chip out: writes go nowhere, reads give 0xFF
    uint8_t selectedRegister;
    void setRegisterData(uint8_t data);
    uint8_t getRegisterData();
    uint8_t regs[16];   // As written

    // Fills the output buffers' samples [bufpos, bufpos + samples)
    void gen_sound(int samples, int bufpos);

    // The output buffers (ay_config_t's), for the emulator's mixing
    uint8_t* buf_l;
    uint8_t* buf_r;

    // Recording: while on, every register write also goes to writeHook, before
    // doing what it always does. Off, nothing is added to the write path
    static void (*writeHook)(AY8910* chip, uint8_t reg, uint8_t val);
    void recordWrites(bool on);

    // Where the envelope stands, 0-15: for meters, never called by the emulation
    uint8_t envelopeLevel() const { return Current_envelope ? Current_envelope[env_pos] >> 1 : 0; }

private:

    void updToneA();
    void updToneB();
    void updToneC();
    void updNoisePitch();
    void updMixer();
    void updVolA();
    void updVolB();
    void updVolC();
    void updEnvFreq();
    void updEnvType();
    void updIOPortA();
    void updIOPortB();

    void (AY8910::*updateReg[16])();
    static void (AY8910::* const defaultUpdate[16])();
    void recUpdate();

    ay_config_t cfg;
    uint8_t mixMode;                // cfg.mix, mono without buf_r

    const uint8_t* Current_envelope;

    int table[32];                  // Volumes
    ay_regdata_t ayregs;

    int bit_a;                      // Channel A generator's state
    int bit_b;                      // Channel B generator's state
    int bit_c;                      // Channel C generator's state
    int bit_n;                      // Noise generator's state
    int cnt_a;                      // Back counter of A
    int cnt_b;                      // Back counter of B
    int cnt_c;                      // Back counter of C
    int cnt_n;                      // Back counter of the noise generator
    int cnt_e;                      // Back counter of the envelope generator
    int ChipTacts_per_outcount;     // Chip's counts per output sample
    int Amp_Global;                 // Amplitude scale factor (x 65536)
    int env_pos;                    // Position in the envelope (0...127)
    int Cur_Seed;                   // Noise's random numbers

};

#endif // AY_CHIP_H
