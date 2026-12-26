/*

TAPE_REM, the tape of the RETROESPMachine emulators

Real audio in (see tape_rem_audioin.h). From ESPectrum's AudioIn (2026).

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

#include "tape_rem_audioin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "driver/gpio.h"
#include "driver/timer.h"
#include "soc/gpio_struct.h"
#include "soc/timer_group_struct.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_intr_alloc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#pragma GCC optimize("O3")

// TIMER_GROUP_0 / TIMER_1: the group's timer 0 is pwm_audio's
#define AUDIOIN_TIMER_GROUP TIMER_GROUP_0
#define AUDIOIN_TIMER_IDX   TIMER_1
#define TIMER_DIVIDER 10    // 80 MHz / 10 = 8 MHz: 0.125 us a tick

volatile uint8_t AudioIn::Status = AUDIOIN_STOP;
volatile uint8_t* AudioIn::Buffer = NULL;
volatile int AudioIn::sample_index = 0;
volatile uint32_t* AudioIn::gpio_in = NULL;
volatile uint32_t AudioIn::gpio_mask = 0;
audioin_config_t AudioIn::cfg;
double AudioIn::SamplePos = 0;
double AudioIn::SamplesPerFrame = 0;
double AudioIn::Factor = 0;
float AudioIn::FactorF = 0;
float AudioIn::SamplePosF = 0;
bool AudioIn::initialSyncDone = false;

static bool timer_initialized = false;
static intr_handle_t timer_isr_handle = NULL;   // Freed in deinitSamplingTimer()
static timg_dev_t* const timer_dev = &TIMERG0;
static uint8_t isr_accum = 0;                    // The byte of samples being filled
static bool isr_inverted = true;

// The sample: as short as it can be. A byte of the ring is written whole
// every 8 samples.
static void IRAM_ATTR audioInTimerISR(void* arg) {

    timer_dev->int_clr_timers.val = 2;  // TIMER_1's (write 1 to clear: the 0 leaves pwm_audio's alone)
    timer_dev->hw_timer[1].config.alarm_en = 1;

    const uint32_t idx = AudioIn::sample_index;
    const uint8_t bit_pos = idx & 7;
    if (((*AudioIn::gpio_in & AudioIn::gpio_mask) == 0) == isr_inverted)
        isr_accum |= (1 << bit_pos);
    if (bit_pos == 7) {
        AudioIn::Buffer[idx >> 3] = isr_accum;
        isr_accum = 0;
    }
    AudioIn::sample_index = (idx + 1) & AUDIOIN_BUFMASK;

}

void AudioIn::GPIOSetup() {

    if (cfg.gpio == 0) {
        gpio_in = NULL;
        gpio_mask = 0;
        return;
    }

    // GPIOs 0-31 in GPIO.in, 32-39 in GPIO.in1
    if (cfg.gpio < 32) {
        gpio_in = &GPIO.in;
        gpio_mask = 1 << cfg.gpio;
    } else {
        gpio_in = &GPIO.in1.val;
        gpio_mask = 1 << (cfg.gpio - 32);
    }

    gpio_set_direction((gpio_num_t) cfg.gpio, GPIO_MODE_INPUT);

}

static void initSamplingTimer() {

    if (timer_initialized) return;

    timer_config_t config = {
        .alarm_en = TIMER_ALARM_EN,
        .counter_en = TIMER_PAUSE,
        .intr_type = TIMER_INTR_LEVEL,
        .counter_dir = TIMER_COUNT_UP,
        .auto_reload = TIMER_AUTORELOAD_EN,
        .divider = TIMER_DIVIDER
    };

    ESP_ERROR_CHECK(timer_init(AUDIOIN_TIMER_GROUP, AUDIOIN_TIMER_IDX, &config));
    ESP_ERROR_CHECK(timer_set_counter_value(AUDIOIN_TIMER_GROUP, AUDIOIN_TIMER_IDX, 0));
    ESP_ERROR_CHECK(timer_set_alarm_value(AUDIOIN_TIMER_GROUP, AUDIOIN_TIMER_IDX, 8000000 / AudioIn::sampleRate()));
    ESP_ERROR_CHECK(timer_enable_intr(AUDIOIN_TIMER_GROUP, AUDIOIN_TIMER_IDX));

    // Level 2, over pwm_audio's level 1: at 125 kHz a sample every 8 us, the
    // audio's every 32 us. The handle is kept to free the interrupt in
    // deinitSamplingTimer() (timer_deinit() does not, and each Play() took
    // another level 2 line). Checked by hand: ESP_ERROR_CHECK does nothing
    // with NDEBUG.
    const esp_err_t err = timer_isr_register(AUDIOIN_TIMER_GROUP, AUDIOIN_TIMER_IDX, audioInTimerISR, NULL,
                                             ESP_INTR_FLAG_IRAM | ESP_INTR_FLAG_LEVEL2, &timer_isr_handle);
    if (err != ESP_OK) {
        printf("AudioIn: timer_isr_register failed: %d\n", err);
        timer_isr_handle = NULL;
        timer_deinit(AUDIOIN_TIMER_GROUP, AUDIOIN_TIMER_IDX);
        return;
    }

    timer_initialized = true;

}

static void deinitSamplingTimer() {

    if (!timer_initialized) return;

    timer_pause(AUDIOIN_TIMER_GROUP, AUDIOIN_TIMER_IDX);
    timer_disable_intr(AUDIOIN_TIMER_GROUP, AUDIOIN_TIMER_IDX);
    if (timer_isr_handle) {
        esp_intr_free(timer_isr_handle);   // From the other core too (IPC)
        timer_isr_handle = NULL;
    }
    timer_deinit(AUDIOIN_TIMER_GROUP, AUDIOIN_TIMER_IDX);
    timer_initialized = false;

}

void AudioIn::Init(const audioin_config_t& c) {

    cfg = c;
    isr_inverted = cfg.inverted;
    GPIOSetup();

    // In internal RAM: the ISR writes it 100000 times a second
    if (Buffer == NULL) {
        Buffer = (volatile uint8_t*) heap_caps_malloc(AUDIOIN_BUFBYTES, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
        if (Buffer) memset((void*) Buffer, 0, AUDIOIN_BUFBYTES);
    }

    Status = AUDIOIN_STOP;
    Start();

}

void AudioIn::Configure(const audioin_config_t& c) {

    const bool playing = Status == AUDIOIN_PLAY;
    if (Status != AUDIOIN_STOP) Stop();
    deinitSamplingTimer();   // The sample rate may change
    cfg = c;
    isr_inverted = cfg.inverted;
    GPIOSetup();
    Start();
    if (playing && gpio_in) Play();

}

// The reading's pace: samples a frame, and a machine T-state
void AudioIn::Start() {

    SamplesPerFrame = (double) cfg.sampleRate * cfg.usPerFrame / 1000000.0;
    Factor = SamplesPerFrame / (double) cfg.tstatesPerFrame;
    FactorF = (float) Factor;

}

void AudioIn::Play() {

    if (Buffer == NULL || gpio_in == NULL) return;

    deinitSamplingTimer();
    Status = AUDIOIN_STOP;

    // The timer's interrupt goes to the core it is registered on
    xTaskCreatePinnedToCore([](void* param) { initSamplingTimer(); vTaskDelete(NULL); },
                            "AudioInTimer", 2048, NULL, 5, NULL, cfg.core);
    vTaskDelay(pdMS_TO_TICKS(20));
    if (!timer_initialized) {
        printf("AudioIn::Play() failed: no timer\n");
        return;
    }

    memset((void*) Buffer, 0, AUDIOIN_BUFBYTES);
    isr_accum = 0;

    // Writing from half the ring on: the reading starts half a ring behind
    sample_index = AUDIOIN_BUFSIZE >> 1;
    SamplePos = 0.0;
    SamplePosF = 0.0f;
    initialSyncDone = false;

    Status = AUDIOIN_PLAY;   // Before the timer runs

    const esp_err_t err = timer_start(AUDIOIN_TIMER_GROUP, AUDIOIN_TIMER_IDX);
    if (err != ESP_OK) printf("AudioIn::Play() timer_start failed: %d\n", err);

}

void AudioIn::Pause() {
    if (Status == AUDIOIN_PLAY && timer_pause(AUDIOIN_TIMER_GROUP, AUDIOIN_TIMER_IDX) == ESP_OK) Status = AUDIOIN_PAUSE;
}

void AudioIn::Stop() {
    if (timer_initialized) timer_pause(AUDIOIN_TIMER_GROUP, AUDIOIN_TIMER_IDX);
    Status = AUDIOIN_STOP;
}

void AudioIn::Resume() {
    if (Status == AUDIOIN_PAUSE) Play();
}

void AudioIn::PrepareFrame() {

    if (Status != AUDIOIN_PLAY) return;

    const int write_idx = sample_index;
    const int read_idx = (int) SamplePos & AUDIOIN_BUFMASK;
    const int ahead = (write_idx - read_idx + AUDIOIN_BUFSIZE) & AUDIOIN_BUFMASK;

    // The start, without waiting here: once half a ring is written, the
    // reading goes exactly half a ring behind
    if (!initialSyncDone) {
        if (ahead < (AUDIOIN_BUFSIZE >> 1)) return;
        SamplePos = write_idx - (AUDIOIN_BUFSIZE >> 1);
        if (SamplePos < 0) SamplePos += AUDIOIN_BUFSIZE;
        initialSyncDone = true;
    }

    if (cfg.driftSync) {
        // Off the half ring by more than 64 samples: a frame 0.05 % longer
        // or shorter, until it is back
        double correction = 1.0;
        const int error = ahead - (AUDIOIN_BUFSIZE >> 1);
        if (abs(error) > 64) correction += copysign(0.0005, error);
        SamplePos += SamplesPerFrame * correction;
    } else
        SamplePos += SamplesPerFrame;

    if (SamplePos >= AUDIOIN_BUFSIZE) SamplePos -= AUDIOIN_BUFSIZE;
    SamplePosF = (float) SamplePos;

}
