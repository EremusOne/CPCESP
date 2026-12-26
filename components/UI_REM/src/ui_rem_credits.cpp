/*

UI_REM, the interface shared by the RETROESPMachine emulators, from ESPectrum's OSD

Copyright (c) 2023-2026 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]
https://github.com/EremusOne/ESPectrum

Based on ZX-ESPectrum-Wiimote
Copyright (c) 2020-2022 David Crespo [dcrespo3d]
https://github.com/dcrespo3d/ZX-ESPectrum-Wiimote

Based on previous work by Ramón Martinez and Jorge Fuertes
https://github.com/rampa069/ZX-ESPectrum

Inspired by Pete Todd's Awful Spectrum Emulator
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

*/

/*

UI_REM credits: the ESP32 side of the engine (ui_rem_credits_engine.cpp).

The engine and everything it takes live in PSRAM only while the credits run, and
the screen goes back as it was: closed, they cost nothing. The frame is drawn
right after the vertical sync, top to bottom, ahead of the beam, on both cores:
the machine is stopped and the other one has little to do.

*/

#include "ui_rem.h"
#include "ui_rem_credits.h"

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include <new>
#include <stdio.h>

static void* crdAlloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }

// Internal RAM, only with room to spare after it: the emulator's other tasks (the
// audio task, the SD card) may still allocate while the credits run
#define CRD_INTERNAL_SPARE (48 * 1024)
static void* crdAllocFast(size_t n) {
    if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < n + CRD_INTERNAL_SPARE) return nullptr;
    return heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
static void crdRelease(void* p) { heap_caps_free(p); }
static uint32_t crdClock() { return (uint32_t) esp_timer_get_time(); }

// The other core draws the odd rows while this one draws the even ones. With the machine
// stopped it has little to do: the audio task, above this one, and the video interrupt.
// A task of its own, only while the credits run
struct CrdSplit {
    void (*rows)(void*, int, int);
    void* ctx;
    SemaphoreHandle_t go, done;
    volatile bool quit;
};
static CrdSplit* crdSplitNow = nullptr;

static void crdWorker(void* arg) {
    CrdSplit* s = (CrdSplit*) arg;
    for (;;) {
        xSemaphoreTake(s->go, portMAX_DELAY);
        if (s->quit) break;
        s->rows(s->ctx, 1, 2);
        xSemaphoreGive(s->done);
    }
    xSemaphoreGive(s->done);
    vTaskDelete(NULL);
}

static void crdSplit(void (*rows)(void*, int, int), void* ctx) {
    CrdSplit* s = crdSplitNow;
    s->rows = rows;
    s->ctx = ctx;
    xSemaphoreGive(s->go);
    rows(ctx, 0, 2);
    xSemaphoreTake(s->done, portMAX_DELAY);
}

static bool crdSplitStart(CrdSplit* s) {
    s->quit = false;
    s->go = xSemaphoreCreateBinary();
    s->done = xSemaphoreCreateBinary();
    if (s->go && s->done &&
        xTaskCreatePinnedToCore(crdWorker, "credits", 4096, s, 5, nullptr, xPortGetCoreID() ? 0 : 1) == pdPASS) {
        crdSplitNow = s;
        return true;
    }
    if (s->go) vSemaphoreDelete(s->go);
    if (s->done) vSemaphoreDelete(s->done);
    return false;
}

static void crdSplitStop(CrdSplit* s) {
    s->quit = true;
    xSemaphoreGive(s->go);
    xSemaphoreTake(s->done, portMAX_DELAY);    // It has left its loop
    vSemaphoreDelete(s->go);
    vSemaphoreDelete(s->done);
    crdSplitNow = nullptr;
}

bool UI_REM::credits(const ui_credits_t& c) {

    if (!c.data || !vga || !vga->frameBuffer) return false;

    // The engine's own state is read on every row: internal RAM if there is room
    void* m = crdAllocFast(sizeof(CreditsEngine));
    if (!m) m = crdAlloc(sizeof(CreditsEngine));
    if (!m) return false;
    CreditsEngine* eng = new (m) CreditsEngine();

    crd_screen_t s = {};
    s.lines = (uint8_t**) vga->frameBuffer;
    s.scrW = scrW;
    s.scrH = scrH;
    s.hscale = c.hscale;
    s.sbits = vga->SBits;
    s.swizzle = true;
    s.clockUs = crdClock;
    CrdSplit split;
    const bool twoCores = crdSplitStart(&split);
    if (twoCores) s.split = crdSplit;
    const crd_alloc_t mem = { crdAlloc, crdRelease, crdAllocFast };

    if (!eng->begin(c.data, s, curLang(), mem)) {
        printf("Credits: not enough memory\n");
        if (twoCores) crdSplitStop(&split);
        heap_caps_free(m);
        return false;
    }

    uint32_t mlen, mclock;
    const uint8_t* mod = eng->music(mlen, mclock);
    // Packed music: inflated into RAM, where it plays from while the credits last
    uint8_t* unpacked = nullptr;
    if (mod && eng->musicRawLen()) {
        const uint32_t raw = eng->musicRawLen();
        unpacked = c.inflate ? (uint8_t*) crdAlloc(raw) : nullptr;
        if (unpacked && c.inflate(mod, mlen, unpacked, raw)) {
            mod = unpacked;
            mlen = raw;
        } else {
            printf("Credits: no music, it could not be unpacked (%u bytes)\n", (unsigned) raw);
            crdRelease(unpacked);
            unpacked = nullptr;
            mod = nullptr;
        }
    }
    const bool music = mod && c.musicStart && c.musicFrame && c.musicStart(mod, mlen, mclock);

    // The slowest frame, and where its time went: before the engine's own clock started,
    // in the engine, after it stopped. And the slowest turn of the whole loop (the frame,
    // the music, the keys), which has to fit in a frame
    uint32_t musicTicks = 0;
    int secretPos = 0;              // Letters of c.secret typed so far
    if (c.secretTyped) *c.secretTyped = false;
    int64_t worst = 0, worstLoop = 0;
    uint32_t worstAt = 0, worstInside = 0, worstBefore = 0, worstAfter = 0, worstLoopAt = 0, worstMusic = 0;
    for (;;) {
        if (c.waitFrame) c.waitFrame(); else vTaskDelay(20 / portTICK_PERIOD_MS);

        const uint32_t n = eng->frames();
        const int64_t t0 = esp_timer_get_time();
        if (!eng->frame()) break;
        const int64_t t1 = esp_timer_get_time();
        if (t1 - t0 > worst) {
            const CreditsEngine::Profile& p = eng->profile();
            worst = t1 - t0;
            worstAt = n;
            worstInside = p.last;
            worstBefore = p.lastStart - (uint32_t) t0;
            worstAfter = (uint32_t) t1 - p.lastEnd;
        }

        // The music's clock: what is seen follows what is heard, whatever the frames' rate
        if (music && c.musicFrame(eng->volume())) eng->setClock(++musicTicks);
        const int64_t t2 = esp_timer_get_time();

        fabgl::VirtualKeyItem k;
        while (readKbd(&k)) {
            // The easter egg's word, on the last screen: its letters, in turn, and the shift keys
            // do not close the credits
            if (c.secret && k.down && eng->atEnd()) {
                const int v = k.vk;
                const char ch = v >= fabgl::VK_a && v <= fabgl::VK_z ? 'A' + (v - fabgl::VK_a)
                              : v >= fabgl::VK_A && v <= fabgl::VK_Z ? 'A' + (v - fabgl::VK_A) : 0;
                if (ch && ch == c.secret[secretPos]) {
                    if (!c.secret[++secretPos]) {
                        if (c.secretTyped) *c.secretTyped = true;
                        eng->key(CRD_KEY_EXIT, true);
                    }
                    continue;
                }
                if (v == fabgl::VK_LSHIFT || v == fabgl::VK_RSHIFT || v == fabgl::VK_CAPSLOCK) continue;
                secretPos = 0;
            }
            switch (k.vk) {
                case fabgl::VK_ESCAPE: case fabgl::VK_F1: case fabgl::VK_RETURN: case fabgl::VK_SPACE:
                case fabgl::VK_JOY1A: case fabgl::VK_JOY1B: case fabgl::VK_JOY2A: case fabgl::VK_JOY2B:
                    if (k.down) eng->key(CRD_KEY_EXIT, true);
                    break;
                case fabgl::VK_DOWN: case fabgl::VK_JOY1DOWN: case fabgl::VK_JOY2DOWN:
                    eng->key(CRD_KEY_FAST, k.down);
                    break;
                case fabgl::VK_UP: case fabgl::VK_JOY1UP: case fabgl::VK_JOY2UP:
                    eng->key(CRD_KEY_BACK, k.down);
                    break;
                default:
                    // Any other key closes them too
                    if (k.down) eng->key(CRD_KEY_EXIT, true);
                    break;
            }
        }

        const int64_t loop = esp_timer_get_time() - t0;
        if (loop > worstLoop) { worstLoop = loop; worstLoopAt = n; worstMusic = (uint32_t) (t2 - t1); }
    }

    if (music && c.musicStop) c.musicStop();
    crdRelease(unpacked);
    const uint32_t frames = eng->frames();
    const uint32_t ticks = eng->ticks();
    const CreditsEngine::Profile prof = eng->profile();
    eng->end();
    eng->~CreditsEngine();
    heap_caps_free(m);
    if (twoCores) crdSplitStop(&split);

    printf("Credits: %u frames (rows and stars on %s, star lists in %s)\n", (unsigned) frames,
           twoCores ? "two cores" : "one core", prof.fastLists ? "internal RAM" : "PSRAM");
    printf("  clock: %u ticks for %u frames (the music's, if it has one)\n", (unsigned) ticks, (unsigned) frames);
    printf("  longest frame %u us, frame %u: %u before the engine, %u in it, %u after\n", (unsigned) worst,
           (unsigned) worstAt, (unsigned) worstBefore, (unsigned) worstInside, (unsigned) worstAfter);
    printf("  longest loop turn %u us, frame %u, music %u us\n", (unsigned) worstLoop, (unsigned) worstLoopAt,
           (unsigned) worstMusic);
    printf("  the intro's model: up to %u entries in the rows' lists\n", (unsigned) prof.wireEntries);
    static const char* const scene[4] = { "open ", "logo ", "burst", "roll " };
    for (int i = 0; i < 4; i++)
        if (prof.worst[i])
            printf("  %s worst %5u us: rows after the sync %5u, next frame %5u; longest next frame %5u\n", scene[i],
                   (unsigned) prof.worst[i], (unsigned) prof.rows[i], (unsigned) prof.points[i], (unsigned) prof.nextMax[i]);
    return true;
}
