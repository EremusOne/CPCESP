/*

AY_REM - shared AY-3-8910 components for the RETROESPMachine emulators

AY-3-8910 sound chip emulation (ay_chip.h), based on libayemu by:
Sashnov Alexander <sashnov@ngs.ru> and Roman Scherbakov <v_soft@nm.ru>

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

#include "ay_chip.h"
#include <string.h>
#include <math.h>
#include "esp_attr.h"

// The per-sample generator gen_sound() is already IRAM_ATTR. These are the
// register-side functions, which run on every AY write - a Pentagon demo
// hammering the AY spends a measurable slice of its frame fetching them from
// flash. reset() is deliberately left out: it runs once, and IRAM is scarce.
// The project can put them back in flash (ay_chip.h).
#ifndef AY_REM_REGS_IN_IRAM
#define AY_REM_REGS_IN_IRAM 1
#endif

#if AY_REM_REGS_IN_IRAM
#define AY_ATTR IRAM_ATTR
#else
#define AY_ATTR
#endif

// The silent fast path in gen_sound() fills the buffer with zeros without running
// the sample loop. At 1 it still advances the three tone flip-flops and the noise
// register in closed form, so a channel coming back from volume 0 resumes on the
// phase and the noise sequence the real chip would be on. At 0 only the envelope
// advances, which is what the emulator did up to 1.5rc4: the generators stay
// frozen for as long as the channels are muted. Set to 0 to A/B a program whose
// music changed after rc4.
#define AY_ADVANCE_MUTED_GENERATORS 1

#pragma GCC optimize("O3")
#pragma GCC optimize("unroll-loops")
#pragma GCC optimize("inline-functions")

#define AYEMU_MAX_AMP 140 // This results in output values between 0-158

static const uint8_t Envelope [16][128] = {
{31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0},
{31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0},
{31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0},
{31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0},
{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0},
{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0},
{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0},
{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0},
{31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0,31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0,31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0,31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0},
{31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0},
{31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31},
{31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31},
{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31},
{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31,31},
{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0},
{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0}
};

static const uint8_t Rampa_AY_table[16] = {0,3,5,7,9,11,13,15,17,19,21,23,25,27,29,31};

// The volumes, and how many chip counts make an output sample
void AY8910::configure(const ay_config_t& c) {

    cfg = c;
    buf_l = cfg.buf_l;
    buf_r = cfg.buf_r;
    mixMode = buf_r ? cfg.mix : AY_MIX_MONO;

    const float max_volume = float (AYEMU_MAX_AMP / 3.0f);	// As there are three channels.
    const float root_two = 1.414213562373095f;

    for(int v = 0; v < 32; v++) table[v] = int(max_volume / powf(root_two, float(v ^ 0x1f) / 3.18f));

	for(int v = 31; v >= 0; --v) table[v] -= table[0]; // Tie level 0 to silence.

    ChipTacts_per_outcount = cfg.chip_clock / cfg.sample_rate / 8;

    const int max_mix = ChipTacts_per_outcount * table[31] * 3; // The three channels at full volume
    const int amp_div = max_mix / AYEMU_MAX_AMP;
    Amp_Global = (1 << 16) / (amp_div > 0 ? amp_div : 1);

    // With few counts a sample (the CPC at 150%: 2) the integer division above lets
    // a loud chip past 255, where the byte wraps: scaled to fit, there only
    if (((max_mix * Amp_Global) >> 16) > 255) Amp_Global = (255 << 16) / max_mix;

}

#if AY_ADVANCE_MUTED_GENERATORS
// Advances one of the chip's counter/period generators by `ticks` without running
// the sample loop, and returns how many times it fired. Mirrors what the inner
// A period of 0 fires on every tick, and a counter left above its period by a
// register write fires immediately - both as the loop does.
IRAM_ATTR static inline int advanceGenerator(int &cnt, int period, int ticks) {

    if (ticks <= 0) return 0;

    if (period <= 0) { cnt = 0; return ticks; }

    const int first = (cnt < period) ? (period - cnt) : 1;
    if (ticks < first) { cnt += ticks; return 0; }

    const int rest = ticks - first;
    cnt = rest % period;
    return 1 + rest / period;

}
#endif

IRAM_ATTR void AY8910::gen_sound(int sound_bufsize, int bufpos) {

    uint8_t *sound_buf_l = buf_l + bufpos;
    uint8_t *sound_buf_r;

    // Fast path: if all channels are effectively silent, fill with zeros and return.
    // This avoids running the full inner-loop oscillators when the AY has no audible
    // output, preventing timing-induced artifacts (50 Hz hum) in 48K AY mode.
    if (ayregs.vol_a == 0 && ayregs.vol_b == 0 && ayregs.vol_c == 0
        && !ayregs.env_a && !ayregs.env_b && !ayregs.env_c) {
        memset(sound_buf_l, 0, sound_bufsize);
        if (mixMode) memset(buf_r + bufpos, 0, sound_bufsize);

        const int total_ticks = sound_bufsize * ChipTacts_per_outcount;

#if AY_ADVANCE_MUTED_GENERATORS

        // A real AY keeps every generator running while the channels are muted:
        // the three tone flip-flops keep flipping and the 17-bit noise register
        // keeps shifting. Freezing them here makes the chip resume, once the
        // volumes come back, on a phase and a noise sequence the hardware would
        // never have produced. So advance them in closed form, which is still far
        // cheaper than the sample loop this fast path exists to avoid.
        bit_a ^= advanceGenerator(cnt_a, ayregs.tone_a.word, total_ticks) & 1;
        bit_b ^= advanceGenerator(cnt_b, ayregs.tone_b.word, total_ticks) & 1;
        bit_c ^= advanceGenerator(cnt_c, ayregs.tone_c.word, total_ticks) & 1;

        // The noise register has no closed form, but it only shifts once per
        // noise period, so stepping it is a fraction of the work the sample loop
        // would have done over the same span.
        int shifts = advanceGenerator(cnt_n, ayregs.noise << 1, total_ticks);
        while (shifts-- > 0)
            Cur_Seed = ((Cur_Seed << 1) + 1) ^ (((Cur_Seed >> 16) ^ (Cur_Seed >> 13)) & 1);
        bit_n = (Cur_Seed >> 16) & 1;

        const int advances = advanceGenerator(cnt_e, ayregs.env_freq.word, total_ticks);

#else

        // Pre-rc5 behaviour: only the envelope generator is advanced. The tone
        // flip-flops and the noise register are left exactly where the last
        // audible sample left them.
        const uint16_t ef = ayregs.env_freq.word;
        int advances;
        if (ef > 0) {
            int total = cnt_e + total_ticks;
            advances = total / ef;
            cnt_e = total % ef;
        } else {
            advances = total_ticks;
            cnt_e = 0;
        }

#endif

        if (advances > 0) {
            int ep = env_pos + advances;
            if (ep > 127)
                ep = 64 + ((ep - (env_pos < 64 ? 128 : 64)) % 64);
            env_pos = ep;
        }

        return;
    }

    // Preload into local variables for better register allocation
    int local_cnt_a = cnt_a; int local_cnt_b = cnt_b; int local_cnt_c = cnt_c; int local_cnt_n = cnt_n; int local_cnt_e = cnt_e;
    int local_bit_a = bit_a; int local_bit_b = bit_b; int local_bit_c = bit_c; int local_bit_n = bit_n;
    int local_env_pos = env_pos; int local_seed = Cur_Seed;

    const uint16_t tone_a = ayregs.tone_a.word;
    const uint16_t tone_b = ayregs.tone_b.word;
    const uint16_t tone_c = ayregs.tone_c.word;
    const int noise_period = ayregs.noise << 1;
    const uint16_t env_freq = ayregs.env_freq.word;

    const bool r7_tone_a = !ayregs.R7_tone_a;
    const bool r7_tone_b = !ayregs.R7_tone_b;
    const bool r7_tone_c = !ayregs.R7_tone_c;
    const bool r7_noise_a = !ayregs.R7_noise_a;
    const bool r7_noise_b = !ayregs.R7_noise_b;
    const bool r7_noise_c = !ayregs.R7_noise_c;

    const bool env_a_on = ayregs.env_a;
    const bool env_b_on = ayregs.env_b;
    const bool env_c_on = ayregs.env_c;

    uint8_t ENVVOL = Current_envelope[local_env_pos];
    uint8_t vol_idx_a = table[env_a_on ? ENVVOL : Rampa_AY_table[ayregs.vol_a]];
    uint8_t vol_idx_b = table[env_b_on ? ENVVOL : Rampa_AY_table[ayregs.vol_b]];
    uint8_t vol_idx_c = table[env_c_on ? ENVVOL : Rampa_AY_table[ayregs.vol_c]];

    switch (mixMode) {

        case 0: // Mono

            while (sound_bufsize-- > 0) {

                int mix = 0;

                for (int m = ChipTacts_per_outcount; m > 0; --m) {

                    if (++local_cnt_a >= tone_a) {
                        local_cnt_a = 0;
                        local_bit_a ^= 1;
                    }
                    if (++local_cnt_b >= tone_b) {
                        local_cnt_b = 0;
                        local_bit_b ^= 1;
                    }
                    if (++local_cnt_c >= tone_c) {
                        local_cnt_c = 0;
                        local_bit_c ^= 1;
                    }

                    // Noise generator
                    if (++local_cnt_n >= noise_period) {
                        local_cnt_n = 0;
                        local_seed = ((local_seed << 1) + 1) ^ (((local_seed >> 16) ^ (local_seed >> 13)) & 1);
                        local_bit_n = (local_seed >> 16) & 1;
                    }

                    // Envelope generator
                    if (++local_cnt_e >= env_freq) {
                        local_cnt_e = 0;
                        if (++local_env_pos > 127) local_env_pos = 64;
                        ENVVOL = Current_envelope[local_env_pos];
                        if (env_a_on) vol_idx_a = table[ENVVOL];
                        if (env_b_on) vol_idx_b = table[ENVVOL];
                        if (env_c_on) vol_idx_c = table[ENVVOL];
                    }

                    if ((local_bit_a | r7_tone_a) & (local_bit_n | r7_noise_a)) mix += vol_idx_a;
                    if ((local_bit_b | r7_tone_b) & (local_bit_n | r7_noise_b)) mix += vol_idx_b;
                    if ((local_bit_c | r7_tone_c) & (local_bit_n | r7_noise_c)) mix += vol_idx_c;
                }

                *sound_buf_l++ = (mix * Amp_Global) >> 16;
            }

            break;

        case 1: // ABC

            sound_buf_r = buf_r + bufpos;

            while (sound_bufsize-- > 0) {

                int mix_l = 0;
                int mix_r = 0;

                for (int m = ChipTacts_per_outcount; m > 0; --m) {
                    if (++local_cnt_a >= tone_a) { local_cnt_a = 0; local_bit_a ^= 1; }
                    if (++local_cnt_b >= tone_b) { local_cnt_b = 0; local_bit_b ^= 1; }
                    if (++local_cnt_c >= tone_c) { local_cnt_c = 0; local_bit_c ^= 1; }
                    if (++local_cnt_n >= noise_period) {
                        local_cnt_n = 0;
                        local_seed = ((local_seed << 1) + 1) ^ (((local_seed >> 16) ^ (local_seed >> 13)) & 1);
                        local_bit_n = (local_seed >> 16) & 1;
                    }
                    if (++local_cnt_e >= env_freq) {
                        local_cnt_e = 0;
                        if (++local_env_pos > 127) local_env_pos = 64;
                        ENVVOL = Current_envelope[local_env_pos];
                        if (env_a_on) vol_idx_a = table[ENVVOL];
                        if (env_b_on) vol_idx_b = table[ENVVOL];
                        if (env_c_on) vol_idx_c = table[ENVVOL];
                    }

                    // ABC: A=left, B=center, C=right
                    if ((local_bit_a | r7_tone_a) & (local_bit_n | r7_noise_a)) mix_l += vol_idx_a;
                    if ((local_bit_b | r7_tone_b) & (local_bit_n | r7_noise_b)) {
                        mix_l += vol_idx_b;
                        mix_r += vol_idx_b;
                    }
                    if ((local_bit_c | r7_tone_c) & (local_bit_n | r7_noise_c)) mix_r += vol_idx_c;

                }

                *sound_buf_l++ = (mix_l * Amp_Global) >> 16;
                *sound_buf_r++ = (mix_r * Amp_Global) >> 16;

            }

            break;

        case 2: // ACB

            sound_buf_r = buf_r + bufpos;

            while (sound_bufsize-- > 0) {

                int mix_l = 0;
                int mix_r = 0;

                for (int m = ChipTacts_per_outcount; m > 0; --m) {
                    if (++local_cnt_a >= tone_a) { local_cnt_a = 0; local_bit_a ^= 1; }
                    if (++local_cnt_b >= tone_b) { local_cnt_b = 0; local_bit_b ^= 1; }
                    if (++local_cnt_c >= tone_c) { local_cnt_c = 0; local_bit_c ^= 1; }
                    if (++local_cnt_n >= noise_period) {
                        local_cnt_n = 0;
                        local_seed = ((local_seed << 1) + 1) ^ (((local_seed >> 16) ^ (local_seed >> 13)) & 1);
                        local_bit_n = (local_seed >> 16) & 1;
                    }
                    if (++local_cnt_e >= env_freq) {
                        local_cnt_e = 0;
                        if (++local_env_pos > 127) local_env_pos = 64;
                        ENVVOL = Current_envelope[local_env_pos];
                        if (env_a_on) vol_idx_a = table[ENVVOL];
                        if (env_b_on) vol_idx_b = table[ENVVOL];
                        if (env_c_on) vol_idx_c = table[ENVVOL];
                    }

                    // ACB: A=left, C=center, B=right
                    if ((local_bit_a | r7_tone_a) & (local_bit_n | r7_noise_a)) mix_l += vol_idx_a;
                    if ((local_bit_b | r7_tone_b) & (local_bit_n | r7_noise_b)) mix_r += vol_idx_b;
                    if ((local_bit_c | r7_tone_c) & (local_bit_n | r7_noise_c)) {
                        mix_l += vol_idx_c;
                        mix_r += vol_idx_c;
                    }

                }

                *sound_buf_l++ = (mix_l * Amp_Global) >> 16;
                *sound_buf_r++ = (mix_r * Amp_Global) >> 16;

            }

            break;
    }

    // Write back to member variables
    cnt_a = local_cnt_a; cnt_b = local_cnt_b; cnt_c = local_cnt_c; cnt_n = local_cnt_n; cnt_e = local_cnt_e;
    bit_a = local_bit_a; bit_b = local_bit_b; bit_c = local_bit_c; bit_n = local_bit_n;
    env_pos = local_env_pos; Cur_Seed = local_seed;

}


AY_ATTR void AY8910::updToneA() {
    ayregs.tone_a.byte8.hi = regs[1] & 0x0f;
    ayregs.tone_a.byte8.lo = regs[0];
}

AY_ATTR void AY8910::updToneB() {
    ayregs.tone_b.byte8.hi = regs[3] & 0x0f;
    ayregs.tone_b.byte8.lo = regs[2];
}

AY_ATTR void AY8910::updToneC() {
    ayregs.tone_c.byte8.hi = regs[5] & 0x0f;
    ayregs.tone_c.byte8.lo = regs[4];
}

AY_ATTR void AY8910::updNoisePitch() {
    ayregs.noise = regs[6] & 0x1f;
}

AY_ATTR void AY8910::updMixer() {
    ayregs.R7_tone_a = !(regs[7] & 0x01);
    ayregs.R7_tone_b = !(regs[7] & 0x02);
    ayregs.R7_tone_c = !(regs[7] & 0x04);

    ayregs.R7_noise_a = !(regs[7] & 0x08);
    ayregs.R7_noise_b = !(regs[7] & 0x10);
    ayregs.R7_noise_c = !(regs[7] & 0x20);
}

AY_ATTR void AY8910::updVolA() {
    ayregs.vol_a = regs[8] & 0x0f;
    ayregs.env_a = regs[8] & 0x10;
}

AY_ATTR void AY8910::updVolB() {
    ayregs.vol_b = regs[9] & 0x0f;
    ayregs.env_b = regs[9] & 0x10;
}

AY_ATTR void AY8910::updVolC() {
    ayregs.vol_c = regs[10] & 0x0f;
    ayregs.env_c = regs[10] & 0x10;
}

AY_ATTR void AY8910::updEnvFreq() {
    ayregs.env_freq.byte8.hi = regs[12];
    ayregs.env_freq.byte8.lo = regs[11];

}

AY_ATTR void AY8910::updEnvType() {

    ayregs.env_style = regs[13] & 0x0f;
    Current_envelope = Envelope[ayregs.env_style];
    env_pos = cnt_e = 0;

}

AY_ATTR void AY8910::updIOPortA() {
    ayregs.IOPortA = regs[14] & 0xff;
}

AY_ATTR void AY8910::updIOPortB() {
    ayregs.IOPortB = regs[15] & 0xff;
}

AY_ATTR uint8_t AY8910::getRegisterData() {

    if (selectedRegister > 15) return 0xFF;

    // R14 and R15 as inputs (R7 bits 6 and 7 at 0): what is wired to the port
    if ((selectedRegister >= 14) && ((regs[7] >> (selectedRegister - 8)) & 1) == 0) {
        if (selectedRegister == 14) return cfg.read_port_a ? cfg.read_port_a(cfg.port_ctx) : 0xFF;
        return cfg.read_port_b ? cfg.read_port_b(cfg.port_ctx) : 0xFF;
    }

    switch(selectedRegister) {
      case 0x00: return ayregs.tone_a.byte8.lo;
      case 0x01: return ayregs.tone_a.byte8.hi;
      case 0x02: return ayregs.tone_b.byte8.lo;
      case 0x03: return ayregs.tone_b.byte8.hi;
      case 0x04: return ayregs.tone_c.byte8.lo;
      case 0x05: return ayregs.tone_c.byte8.hi;
      case 0x06: return ayregs.noise;
      case 0x07: return regs[7];
      case 0x08: return ayregs.env_a + ayregs.vol_a;
      case 0x09: return ayregs.env_b + ayregs.vol_b;
      case 0x0a: return ayregs.env_c + ayregs.vol_c;
      case 0x0b: return ayregs.env_freq.byte8.lo;
      case 0x0c: return ayregs.env_freq.byte8.hi;
      case 0x0d: return ayregs.env_style;
      case 0x0e: return ayregs.IOPortA;
      case 0x0f: return ayregs.IOPortB;
    }

    return 0;

}

AY_ATTR void AY8910::setRegisterData(uint8_t data) {
    if (selectedRegister > 15) return;
    regs[selectedRegister] = data;
    (this->*updateReg[selectedRegister])();
}

// Which update each register takes. Constant, so it stays in flash.
void (AY8910::* const AY8910::defaultUpdate[16])() = {
    &AY8910::updToneA, &AY8910::updToneA, &AY8910::updToneB, &AY8910::updToneB,
    &AY8910::updToneC, &AY8910::updToneC, &AY8910::updNoisePitch, &AY8910::updMixer,
    &AY8910::updVolA, &AY8910::updVolB, &AY8910::updVolC, &AY8910::updEnvFreq,
    &AY8910::updEnvFreq, &AY8910::updEnvType, &AY8910::updIOPortA, &AY8910::updIOPortB
};

void (*AY8910::writeHook)(AY8910* chip, uint8_t reg, uint8_t val) = nullptr;

// The update every register takes while recording. Only then is it in the write path,
// so it stays out of IRAM.
void AY8910::recUpdate() {
    writeHook(this, selectedRegister, regs[selectedRegister]);
    (this->*defaultUpdate[selectedRegister])();
}

void AY8910::recordWrites(bool on) {
    for (int i = 0; i < 16; i++) updateReg[i] = on ? &AY8910::recUpdate : defaultUpdate[i];
}

AY8910::AY8910() {

    memset(&cfg, 0, sizeof(cfg));
    buf_l = buf_r = nullptr;
    mixMode = AY_MIX_MONO;
    Current_envelope = nullptr;
    selectedRegister = 0;

    for (int i = 0; i < 16; i++) updateReg[i] = defaultUpdate[i];

}

void AY8910::reset() {

    cnt_a = cnt_b = cnt_c = cnt_n = cnt_e = 0;
    bit_a = bit_b = bit_c = bit_n = 0;
    env_pos = 0;

    Cur_Seed = 0xffff; // GenNoise (c) Hacker KAY & Sergey Bulba

    for (int i=0;i<16;i++) regs[i] = 0; // All registers are set to 0

    regs[7] = 0xff; // Mixer register

    selectedRegister = 0;

    for(int i=0; i < 16; i++) (this->*updateReg[i])(); // Update all registers

}
