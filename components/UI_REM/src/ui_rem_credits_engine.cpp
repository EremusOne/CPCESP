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

UI_REM credits engine: see ui_rem_credits.h.

Plain C++ with no ESP32 or fabgl headers.

The window is drawn row by row. Each row is put together in a line buffer on the
stack: its background, the stars that fall on it, then what the scene shows there
(the logo, the subtitle, the roll), and the frame. Then it goes to the frame buffer
in one pass. The frame buffer rows are internal RAM and there is no room for a
second picture; row by row, and faster than the beam, nothing is ever seen half drawn.

The stars and the logo's particles are projected once a frame, before the rows, and
sorted into lists per row (head[], ents[]), so that each row picks up its own.

*/

#include "ui_rem_credits.h"

#include <string.h>
#include <math.h>
#include <new>

#ifndef __clang__
#pragma GCC optimize("O2")
#endif

// Scenes
enum : uint8_t { SC_OPEN = 0, SC_LOGO, SC_BURST, SC_ROLL };

// Timing, in ticks (50 a second). What the data does not say, these
#define T_OPEN_LINE   12    // The CRT's line widens
#define T_OPEN        30    // ... and opens into the window
#define T_CONVERGE    110   // The three guns take this long to meet
#define T_FLASH       16    // Whitening after they meet
#define T_GLINT       120   // The glint starts, from the logo's coming
#define T_TYPE        132   // The subtitle starts being typed, a character every 2 ticks
#define T_LOGO_HOLD   110   // Shown whole for this long before the burst
#define T_TYPE_BEFORE 150   // With the burst set: the subtitle starts this long before it
#define T_GLINT_BEFORE 90   // ... and the glint
#define T_SHATTER     10    // The burst: pixels come loose
#define T_ACCEL       70    // ... the camera reaches warp speed
#define T_WARP        100   // ... holds it
#define T_DECEL       230   // ... and slows down to cruise
#define T_ROLL_START  70    // The roll starts while the camera slows down, the stars still streaking
#define T_HOT         12    // The particles come out white hot, and cool down
#define ROT_FRAMES    6000  // The starfield turns once in two minutes
#define T_CLOSE_V     12    // Closing: the picture folds into a line
#define T_CLOSE       20    // ... and the line into a dot

#define SPEED_DRIFT   0.3f
#define SPEED_WARP    48.0f
#define SPEED_CRUISE  1.2f
#define ZFAR          1024.0f
#define FOCAL         256.0f
#define NSTARS        520
#define TRAIL_ROWS    24    // Rows of a trail drawn at most (a longer one, one row in each few)
#define FADE_ROWS     20    // The roll fades in and out over these rows at the window's edges
#define NOPOS         -32768

static const uint8_t bayer4[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

// sin, 64 steps, +-127
static const int8_t sinTab[64] = {
    0, 12, 25, 37, 49, 60, 71, 81, 90, 98, 106, 112, 117, 122, 125, 126,
    127, 126, 125, 122, 117, 112, 106, 98, 90, 81, 71, 60, 49, 37, 25, 12,
    0, -12, -25, -37, -49, -60, -71, -81, -90, -98, -106, -112, -117, -122, -125, -126,
    -127, -126, -125, -122, -117, -112, -106, -98, -90, -81, -71, -60, -49, -37, -25, -12 };

static inline uint8_t whitenRGB(uint8_t c, int l) {
    uint8_t r = c & 3, g = (c >> 2) & 3, b = (c >> 4) & 3;
    if (r < l) r = l;
    if (g < l) g = l;
    if (b < l) b = l;
    return r | (g << 2) | (b << 4);
}

static inline uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t) p[3] << 24); }

static inline float easeOut(float s) { return 1.0f - (1.0f - s) * (1.0f - s) * (1.0f - s); }

// ---------------------------------------------------------------------------
// Memory
// ---------------------------------------------------------------------------

void* CreditsEngine::take(size_t bytes) {
    if (nblocks >= CRD_MAX_BLOCKS) return nullptr;
    void* p = mem.alloc(bytes);
    if (p) blocks[nblocks++] = p;
    return p;
}

void CreditsEngine::releaseAll() {
    while (nblocks) mem.release(blocks[--nblocks]);
}

// ---------------------------------------------------------------------------
// Start and end
// ---------------------------------------------------------------------------

bool CreditsEngine::begin(const uint8_t* data, const crd_screen_t& screen, uint8_t language, const crd_alloc_t& m) {

    blob = data;
    hdr = (const crd_header_t*) data;
    scr = screen;
    mem = m;
    lang = language < CRD_LANGS ? language : 0;
    nblocks = 0;
    saved = nullptr;

    if (hdr->magic != CRD_MAGIC || hdr->version != CRD_VERSION || !hdr->n_fonts || !hdr->n_styles) return false;
    slides = (const crd_slide_t*) (blob + hdr->off_slides);
    models = (const crd_model_t*) (blob + hdr->off_models);
    nModels = hdr->n_models;
    nSlides = hdr->n_slides > CRD_MAX_SLIDES ? CRD_MAX_SLIDES : hdr->n_slides;
    badgeSlide = -1;
    for (int i = 0; i < nSlides; i++) {
        if (slides[i].model >= nModels) { nSlides = i; break; }
        if (slides[i].bw) badgeSlide = i;
    }
    wproj = nullptr;
    wvis = nullptr;

    fonts = blob + hdr->off_fonts;
    styles = (const crd_style_t*) (blob + hdr->off_styles);
    images = (const crd_image_t*) (blob + hdr->off_images);
    items = (const crd_item_t*) (blob + hdr->off_items);

    // The window: 85% of the screen unless told, in logical pixels (a pixel
    // of the wide modes is two), on whole 32 bit words of the frame buffer
    const int hs = scr.hscale > 1 ? 2 : 1;
    int ww = scr.winW ? scr.winW : scr.scrW * 85 / 100;
    LW = ww / hs;
    if (LW > CRD_MAX_LW) LW = CRD_MAX_LW;
    LW &= hs == 2 ? ~1 : ~3;
    ww = LW * hs;
    X0 = scr.winW ? scr.winX : ((scr.scrW - ww) / 2) & ~3;
    H = scr.winH ? scr.winH : scr.scrH * 85 / 100;
    if (H > CRD_MAX_H) H = CRD_MAX_H;
    Y0 = scr.winH ? scr.winY : (scr.scrH - H) / 2;

    // What the window covers, to be put back, and the room around it dimmed
    for (int i = 0; i < 64; i++) {
        dim[i] = ((i & 0x03) >> 1) | (((i & 0x0C) >> 1) & 0x0C) | (((i & 0x30) >> 1) & 0x30);
        for (int l = 0; l < 4; l++) white[l][i] = whitenRGB(i, l);
    }
    saved = (uint8_t*) take((size_t) scr.scrW * scr.scrH);
    if (!saved) { releaseAll(); return false; }
    for (int y = 0; y < scr.scrH; y++) {
        uint8_t* row = scr.lines[y];
        memcpy(saved + y * scr.scrW, row, scr.scrW);
        for (int x = 0; x < scr.scrW; x++) row[x] = (row[x] & 0xC0) | dim[dim[row[x] & 0x3F]];
    }

    // Glyph metrics: where each glyph's pixels start, and how far it advances
    metrics = (int8_t*) take(hdr->n_fonts * 512);
    if (!metrics) { end(); return false; }
    for (int f = 0; f < hdr->n_fonts; f++) {
        const uint8_t* fnt = fonts + f * 2048;
        int8_t mt[512];             // Built here, copied whole: no byte stores into PSRAM
        for (int c = 0; c < 256; c++) {
            uint8_t cols = 0;
            for (int r = 0; r < 8; r++) cols |= fnt[c * 8 + r];
            if (!cols) { mt[c * 2] = 0; mt[c * 2 + 1] = 3; continue; } // A blank: a narrow space
            int l = 0, r = 7;
            while (!(cols & (0x80 >> l))) l++;
            while (!(cols & (0x80 >> r))) r--;
            mt[c * 2] = l;
            mt[c * 2 + 1] = r - l + 1;
        }
        // Digits share one width, so numbers line up
        int dw = 0;
        for (int c = '0'; c <= '9'; c++) if (mt[c * 2 + 1] > dw) dw = mt[c * 2 + 1];
        for (int c = '0'; c <= '9'; c++) { mt[c * 2] -= (dw - mt[c * 2 + 1]) / 2; mt[c * 2 + 1] = dw; }
        memcpy(metrics + f * 512, mt, 512);
    }

    // Pictures are streamed from the blob a row at a time; only the logo is unpacked: its
    // particles and its three guns read it all the time
    const bool hasLogo = hdr->logo != CRD_NONE && hdr->logo < hdr->n_images;
    logoPix = nullptr;
    if (hasLogo) {
        const crd_image_t& im = images[hdr->logo];
        logoPix = (uint8_t*) take((size_t) im.w * im.h);
        if (!logoPix) { end(); return false; }
        uint8_t row[CRD_MAX_LW];
        for (int r = 0; r < im.h; r++) {
            decodeRow(im, r, row);
            memcpy(logoPix + r * im.w, row, im.w);
        }
    }

    // The logo's particles: one for each 2x2 block with something in it
    int nblk = 0;
    if (hasLogo) {
        const crd_image_t& im = images[hdr->logo];
        for (int by = 0; by < im.h; by += 2)
            for (int bx = 0; bx < im.w; bx += 2)
                if (blockColour(bx, by) != CRD_TRANSPARENT) nblk++;
    }
    npts = nblk + NSTARS;
    pts = (Point*) take(sizeof(Point) * npts);
    // The rows' lists are read on every row: internal RAM if the emulator can spare it.
    // A star a row, a particle's 2x2, the warp's trails: what does not fit is not drawn
    entCap = npts * 2 + NSTARS * 16;
    if (entCap > 32000) entCap = 32000;
    ents = nullptr;
    bool fastLists = false;
    if (mem.allocFast && nblocks < CRD_MAX_BLOCKS) {
        ents = (Entry*) mem.allocFast(sizeof(Entry) * entCap);
        if (ents) { blocks[nblocks++] = ents; fastLists = true; }
    }
    if (!ents) ents = (Entry*) take(sizeof(Entry) * entCap);
    entHalf = entCap / 2;
    for (int z = 1; z <= (int) ZFAR; z++) recip[z] = (uint32_t) (FOCAL * 256.0f / z);
    recip[0] = recip[1];
    alive[0] = alive[1] = 0;
    lay = (Layout*) take(sizeof(Layout) * (hdr->n_items ? hdr->n_items : 1));
    uint32_t nnames = 0;
    for (int i = 0; i < hdr->n_items; i++) if (items[i].type == CRD_NAMES) nnames += items[i].a;
    widths = (int32_t*) take(sizeof(int32_t) * (nnames ? nnames : 1));
    if (nSlides) {
        int mv = 1, mf = 1;
        for (int i = 0; i < nSlides; i++) {
            const crd_model_t& md = models[slides[i].model];
            if (md.n_verts > mv) mv = md.n_verts;
            if (md.n_faces > mf) mf = md.n_faces;
        }
        // Read for every edge: internal RAM if there is room (a few KB), else where the rest is
        if (mem.allocFast && nblocks + 2 <= CRD_MAX_BLOCKS) {
            wproj = (float*) mem.allocFast(sizeof(float) * 2 * mv + sizeof(uint32_t) * mf);
            if (wproj) { blocks[nblocks++] = wproj; wvis = (uint32_t*) (wproj + 2 * mv); }
        }
        if (!wproj) {
            wproj = (float*) take(sizeof(float) * 2 * mv);
            wvis = (uint32_t*) take(sizeof(uint32_t) * mf);
        }
        if (!wproj || !wvis) { end(); return false; }
    }
    if (!pts || !ents || !lay || !widths) { end(); return false; }
    nstars = 0;
    nents[0] = nents[1] = 0;
    for (int y = 0; y < H; y++) head[0][y] = head[1][y] = -1;
    memset(&prof, 0, sizeof(prof));
    prof.fastLists = fastLists;
    prof.twoCores = scr.split != nullptr;
    firstItem = 0;

    seed = 0x2545F491;
    t = 0;
    clk = extClk = dclk = 0;
    extSet = false;
    scene = SC_OPEN;
    sceneT = sceneStart = 0;
    logoOn = false;
    logoDX = logoDY = logoDW = logoDH = 0;
    logoInv = 65536;
    memset(slideFade, 0, sizeof(slideFade));
    rollRate = 16 << 16;
    rollAcc = 0;
    speed = 0;
    focal = FOCAL;
    flash = 0;
    glint = -1;
    typed = 0;
    subFade = 16;
    openW = openH = 0;
    closing = false;
    closeT = 0;
    vol = 16;
    fast = back = false;
    rolling = false;
    holdLeft = 0;
    holdNext = 0;
    scroll16 = 0;
    fadeRows = FADE_ROWS;
    for (int c = 0; c < 3; c++) ch[c][0] = ch[c][1] = 0;
    rotC = 65536;
    rotS = 0;
    burstT0 = 0;
    prepared = finished = false;

    if (hasLogo) {
        const crd_image_t& im = images[hdr->logo];
        logoX = (LW - im.w) / 2;
        logoY = H * (nSlides ? 42 : 38) / 100 - im.h / 2;
        scrCX = logoX + im.w / 2;
        scrCY = logoY + im.h / 2;
    } else {
        logoX = logoY = 0;
        scrCX = LW / 2;
        scrCY = H * 42 / 100;
    }

    if (hdr->subtitle) {
        const crd_style_t& st = style(hdr->subtitle_style);
        const uint8_t* s = text(hdr->subtitle);
        subLen = strlen((const char*) s);
        subX = (LW - textWidth(s, subLen, st)) / 2;
        subY = hasLogo ? logoY + images[hdr->logo].h + 14 : H / 2;
    } else subLen = 0;

    layout();
    layoutTimeline();
    buildParticles();

    return true;
}

// When things happen. What the data leaves out, the logo alone's timing; the roll's speed,
// so that it ends with the music
void CreditsEngine::layoutTimeline() {

    const bool hasLogo = hdr->logo != CRD_NONE && hdr->logo < hdr->n_images;
    memset(&tim, 0, sizeof(tim));

    if (!hasLogo) {
        tMeet = tZoom0 = tZoom1 = tType = tGlint = tBurst = T_OPEN;
    } else if (hdr->t_burst) {
        tBurst = hdr->t_burst;
        tMeet = hdr->t_meet ? hdr->t_meet : tBurst - 500;
        tZoom0 = hdr->t_zoom0;
        tZoom1 = hdr->t_zoom1 > hdr->t_zoom0 ? hdr->t_zoom1 : tZoom0;
        // The subtitle: once the logo is whole and the flash is over
        tType = tZoom1 ? (tZoom1 + 5 > tMeet + 40 ? tZoom1 + 5 : tMeet + 40) : tBurst - T_TYPE_BEFORE;
        if (tType + subLen * 2 + 20 > tBurst) tType = tBurst > (uint32_t) (subLen * 2 + 20) ? tBurst - (subLen * 2 + 20) : 0;
        tGlint = tBurst > T_GLINT_BEFORE ? tBurst - T_GLINT_BEFORE : 0;
    } else {
        tMeet = hdr->t_meet ? hdr->t_meet : T_OPEN + T_CONVERGE;
        tZoom0 = hdr->t_zoom0;
        tZoom1 = hdr->t_zoom1 > hdr->t_zoom0 ? hdr->t_zoom1 : tZoom0;
        tGlint = T_OPEN + T_GLINT;
        tType = T_OPEN + T_TYPE;
        const uint32_t typedAt = tType + subLen * 2;
        tBurst = (typedAt > tMeet + 40 ? typedAt : tMeet + 40) + T_LOGO_HOLD;
    }

    // The roll's speed: from when it starts to when its last item is centred, the holds
    // not counted, so that it is there `tail` before the CRT closes
    const uint32_t rollStart = tBurst + T_ROLL_START;
    uint32_t holds = 0;
    for (int i = 0; i < hdr->n_items; i++) if (items[i].type == CRD_HOLD && lay[i].stop >= 0) holds += items[i].a;
    const int32_t span = endScroll16 >= 0 ? endScroll16 : (total + H) * 16;
    tim.length = hdr->length;
    tim.burst = tBurst;
    tim.rollStart = rollStart;
    tim.holdTicks = holds;
    tim.rollRows = span / 16;
    // Staying (CRD_FLAG_STAY), nothing closes it but a key: the last item comes `tail` before the music ends
    const bool stay = hdr->flags & CRD_FLAG_STAY;
    tim.closeAt = !stay && hdr->length > T_CLOSE ? hdr->length - T_CLOSE : 0;
    tim.fits = true;
    if (hdr->speed16) {
        rollRate = (int32_t) hdr->speed16 << 16;
    } else if (hdr->length && endScroll16 > 0) {
        const int32_t avail = (int32_t) hdr->length - (stay ? 0 : T_CLOSE) - (int32_t) hdr->tail - (int32_t) rollStart - (int32_t) holds;
        if (avail > 100) rollRate = (int32_t) (((uint64_t) span << 16) / (uint32_t) avail);
        else tim.fits = false;
    }
    tim.pixelsPerSecond = rollRate / 65536.0f / 16.0f * 50.0f;
    tim.rollEnd = rollStart + holds + (uint32_t) (((uint64_t) span << 16) / (uint32_t) (rollRate ? rollRate : 1));
}

void CreditsEngine::end() {
    if (saved) {
        for (int y = 0; y < scr.scrH; y++) memcpy(scr.lines[y], saved + y * scr.scrW, scr.scrW);
        saved = nullptr;
    }
    releaseAll();
}

const uint8_t* CreditsEngine::music(uint32_t& len, uint32_t& clock) const {
    len = hdr->len_music;
    clock = hdr->music_clock;
    return hdr->off_music && hdr->len_music ? blob + hdr->off_music : nullptr;
}

uint8_t CreditsEngine::volume() const { return vol; }

void CreditsEngine::key(uint8_t k, bool down) {
    switch (k) {
        case CRD_KEY_EXIT:
            if (down && !closing) { closing = true; closeT = 0; }
            break;
        case CRD_KEY_FAST: fast = down; break;
        case CRD_KEY_BACK: back = down; break;
    }
}

// The string of a text reference, in the language in use
const uint8_t* CreditsEngine::text(uint32_t ref) const {
    if (ref & CRD_PLAIN) return blob + (ref & ~CRD_PLAIN);
    const uint8_t* tab = blob + ref;
    uint32_t off = rd32(tab + lang * 4);
    if (!off) off = rd32(tab);
    return blob + off;
}

uint8_t CreditsEngine::blockColour(int bx, int by) const {
    const crd_image_t& im = images[hdr->logo];
    const uint8_t* p = logoPix;
    for (int dy = 0; dy < 2 && by + dy < im.h; dy++)
        for (int dx = 0; dx < 2 && bx + dx < im.w; dx++) {
            const uint8_t v = p[(by + dy) * im.w + bx + dx];
            if (v != CRD_TRANSPARENT) return v;
        }
    return CRD_TRANSPARENT;
}

// ---------------------------------------------------------------------------
// Layout of the roll: each item's place on a long strip
// ---------------------------------------------------------------------------

int CreditsEngine::itemHeight(const crd_item_t& it, Layout& l) {
    switch (it.type) {
        case CRD_SPACE: return it.a;
        case CRD_TEXT: {
            crd_style_t s = style(it.style);
            const uint8_t* str = text(it.t1);
            const int len = strlen((const char*) str);
            int w = textWidth(str, len, s);
            // Too wide for this window: narrower letters, as tall
            while (w > LW - 8 && s.sx > 1) { s.sx--; w = textWidth(str, len, s); }
            l.sx = s.sx;
            l.w1 = w;
            return 8 * s.sy + s.gap;
        }
        case CRD_PAIR: {
            const crd_style_t& a = style(it.style);
            const crd_style_t& b = style(it.style2);
            const uint8_t* ta = text(it.t1);
            const uint8_t* tb = text(it.t2);
            l.w1 = textWidth(ta, strlen((const char*) ta), a);
            l.w2 = textWidth(tb, strlen((const char*) tb), b);
            const int ha = 8 * a.sy + a.gap, hb = 8 * b.sy + b.gap;
            return ha > hb ? ha : hb;
        }
        case CRD_NAMES: {
            const crd_style_t& s = style(it.style);
            const uint8_t* refs = blob + it.t1;
            int wmax = 8;
            for (int i = 0; i < it.a; i++) {
                const uint8_t* n = text(rd32(refs + i * 4));
                const int w = textWidth(n, strlen((const char*) n), s);
                widths[l.wIdx + i] = w;
                if (w > wmax) wmax = w;
            }
            // Columns of the widest name, a gap between them (none after the last)
            const int gap = 4 * s.sx + 4;
            l.colW = wmax + gap;
            l.w1 = wmax;
            int cols = (LW - 4 + gap) / l.colW;
            if (it.b && cols > it.b) cols = it.b;
            if (cols < 1) cols = 1;
            if (cols > it.a) cols = it.a ? it.a : 1;
            l.cols = cols;
            l.rowH = 8 * s.sy + s.gap;
            return (it.a + cols - 1) / cols * l.rowH;
        }
        case CRD_IMAGE: return it.a < hdr->n_images ? images[it.a].h : 0;
        case CRD_RULE: return it.a;
    }
    return 0;
}

void CreditsEngine::layout() {
    int32_t y = 0;
    int lastShown = -1;
    uint32_t wNext = 0;
    endScroll16 = -1;
    for (int i = 0; i < hdr->n_items; i++) {
        Layout l;                   // Built here, copied whole: no small stores into PSRAM
        memset(&l, 0, sizeof(l));
        l.y = y;
        l.wIdx = wNext;
        if (items[i].type == CRD_NAMES) wNext += items[i].a;
        l.h = itemHeight(items[i], l);
        lay[i] = l;
        y += l.h;
        if (l.h && items[i].type != CRD_SPACE) lastShown = i;
        if (items[i].type == CRD_END && endScroll16 < 0 && lastShown >= 0)
            endScroll16 = (lay[lastShown].y + lay[lastShown].h / 2 + H / 2) * 16;
    }
    total = y;
    // A hold stops the roll with the item after it centred
    for (int i = 0; i < hdr->n_items; i++) {
        if (items[i].type != CRD_HOLD) continue;
        int j = i + 1;
        while (j < hdr->n_items && (!lay[j].h || items[j].type == CRD_SPACE)) j++;
        lay[i].stop = j < hdr->n_items ? (lay[j].y + lay[j].h / 2 + H / 2) * 16 : -1;
    }
}

// ---------------------------------------------------------------------------
// The frame
// ---------------------------------------------------------------------------

bool CreditsEngine::frame() {

    if (!prepared) prepare();   // The very first
    if (finished) return false;

    const uint32_t t0 = scr.clockUs ? scr.clockUs() : 0;

    // The rows of the frame prepared, right after the sync
    if (scr.split) scr.split(rowsPart, this);
    else drawRows(0, 1);

    const uint32_t t1 = scr.clockUs ? scr.clockUs() : 0;
    const int k = scene < 4 ? scene : 3;

    // And the next one, with the beam away from the window
    t++;
    advance();
    prepare();

    if (scr.clockUs) {
        const uint32_t t2 = scr.clockUs();
        prof.last = t2 - t0;
        prof.lastStart = t0;
        prof.lastEnd = t2;
        if (t2 - t1 > prof.nextMax[k]) prof.nextMax[k] = t2 - t1;
        if (t2 - t0 > prof.worst[k]) {
            prof.worst[k] = t2 - t0;
            prof.rows[k] = t1 - t0;
            prof.points[k] = t2 - t1;
        }
    }

    return true;
}

// Everything a frame's rows need, so that drawing them only reads
void CreditsEngine::prepare() {

    prepared = true;
    if (closing && closeT >= T_CLOSE) { finished = true; return; }

    stepScene();

    // The starfield turns, slowly
    const float ang = scene >= SC_BURST ? (float) (t - burstT0) * (6.2831853f / ROT_FRAMES) : 0.0f;
    rotC = (int32_t) (cosf(ang) * 65536);
    rotS = (int32_t) (sinf(ang) * 65536);

    // Stars and particles, into their rows: each half on a core, with lists of its own
    for (int y = 0; y < H; y++) head[0][y] = head[1][y] = -1;
    nents[0] = nents[1] = 0;
    if (scene >= SC_BURST) {
        if (scr.split) scr.split(pointsPart, this);
        else { stepPoints(0); stepPoints(1); }
    }
    // The intro's wire models, into the same lists
    else if (scene == SC_LOGO) {
        for (int i = 0; i < nSlides; i++) if (slideFade[i]) buildWire(i);
    }

    // The roll: the first item that reaches the window's top
    if (rolling) {
        const int32_t top = (scroll16 >> 4) - H;
        firstItem = 0;
        while (firstItem < hdr->n_items && lay[firstItem].y + lay[firstItem].h <= top) firstItem++;
    }
}

// Rows first, first + step...: the CRT's lit area, and in it the picture, squeezed when
// it folds. Only reads the engine's state: both cores run it at once
void CreditsEngine::drawRows(int first, int step) {
    const int cy = H / 2;
    const int top = cy - openH / 2, bot = top + openH;   // Lit rows [top, bot)
    // x (9 bits) and w (8 bits) of an entry reach 511 + 255 at most: room for that, whatever an
    // entry holds, though plot() clips them to the window
    uint8_t line[0x1FF + 0xFF + 1];
    for (int y = first; y < H; y += step) {
        if (y < top || y >= bot) {
            memset(line, 0, LW);
        } else if (openH <= 2) {
            // The CRT's line: white, as wide as it has opened
            memset(line, 0, LW);
            memset(line + (LW - openW) / 2, 0x3F, openW);
        } else {
            const int src = openH >= H ? y : cy + (y - cy) * H / openH;
            composeRow(src, line);
            if (openW < LW) { // Not open across yet
                const int x0 = (LW - openW) / 2;
                memset(line, 0, x0);
                memset(line + x0 + openW, 0, LW - x0 - openW);
            }
            drawFrame(y, top, bot, line);
        }
        outputRow(y, line);
    }
}

// The clock: the host's if it keeps one, else a tick a frame
void CreditsEngine::advance() {
    const uint32_t c = extSet ? extClk : clk + 1;
    dclk = c > clk ? c - clk : 0;
    if (c > clk) clk = c;
    sceneT = clk - sceneStart;
}

void CreditsEngine::setScene(uint8_t s) {
    scene = s;
    sceneStart = clk;
    sceneT = 0;
}

void CreditsEngine::stepScene() {

    // The end of the run, the music's: the CRT is off when it is
    if (!closing && hdr->length && !(hdr->flags & CRD_FLAG_STAY) && clk + T_CLOSE >= hdr->length) { closing = true; closeT = 0; }

    // Staying past the music's end: silence, faded in its last T_CLOSE ticks as the closing does (the
    // MOD's level goes to 0 with its volume: no step). The music still runs, at volume 0, as it is
    // the clock, so the stars go on turning
    if ((hdr->flags & CRD_FLAG_STAY) && hdr->length && clk + T_CLOSE >= hdr->length) {
        const uint32_t left = clk < hdr->length ? hdr->length - clk : 0;
        vol = (uint8_t) (16 * left / T_CLOSE);
    }

    // Closing: the picture folds into a line, the line into a dot
    if (closing) {
        if (closeT < T_CLOSE_V) {
            const float s = (float) closeT / T_CLOSE_V;
            openH = 2 + (int) ((H - 2) * (1.0f - s * s));
        } else {
            const float s = (float) (closeT - T_CLOSE_V) / (T_CLOSE - T_CLOSE_V);
            openH = 2;
            openW = ((int) (LW * (1.0f - easeOut(s)))) & ~1;
        }
        // Down to 0 on the last frame: the machine's sound comes back from silence
        const uint8_t v = (uint8_t) (16 * (T_CLOSE - 1 - closeT) / (T_CLOSE - 1));
        if (v < vol) vol = v;
        closeT++;
        return;
    }

    switch (scene) {

        case SC_OPEN:
            if (sceneT < T_OPEN_LINE) {
                openW = ((int) (LW * easeOut((float) (sceneT + 1) / T_OPEN_LINE))) & ~1;
                openH = 2;
            } else {
                openW = LW;
                openH = 2 + (int) ((H - 2) * easeOut((float) (sceneT + 1 - T_OPEN_LINE) / (T_OPEN - T_OPEN_LINE)));
                if (openH > H) openH = H;
            }
            if (sceneT + 1 >= T_OPEN) {
                openW = LW;
                openH = H;
                setScene(hdr->logo != CRD_NONE ? SC_LOGO : SC_BURST);
                if (scene == SC_BURST) startBurst();
                else introState();
            }
            break;

        case SC_LOGO:
            introState();
            if (clk >= tBurst) {
                setScene(SC_BURST);
                startBurst();
            }
            break;

        case SC_BURST: {
            const float s = (float) sceneT;
            if (sceneT < T_SHATTER) speed = SPEED_DRIFT;
            else if (sceneT < T_ACCEL) speed = SPEED_DRIFT * expf(logf(SPEED_WARP / SPEED_DRIFT) * (s - T_SHATTER) / (T_ACCEL - T_SHATTER));
            else if (sceneT < T_WARP) speed = SPEED_WARP;
            else if (sceneT < T_DECEL) {
                const float k = 1.0f - (s - T_WARP) / (T_DECEL - T_WARP);
                speed = SPEED_CRUISE + (SPEED_WARP - SPEED_CRUISE) * k * k * k;
            } else {
                speed = SPEED_CRUISE;
                setScene(SC_ROLL);
            }
            if (subFade > 0) subFade--;
            if (sceneT >= T_ROLL_START) rolling = true;
            break;
        }

        case SC_ROLL:
            speed = fast ? SPEED_CRUISE * 4 : SPEED_CRUISE;
            break;
    }

    if (rolling) stepRoll();
}

static inline float smooth(uint32_t c, uint32_t t0, uint32_t t1) {
    if (t1 <= t0) return 1.0f;
    const float u = c <= t0 ? 0.0f : c >= t1 ? 1.0f : (float) (c - t0) / (float) (t1 - t0);
    return u * u * (3.0f - 2.0f * u);
}

// The camera of a slide at this tick: between its two keys, each quantity eased from one to the
// other (the scale as a ratio, so that a zoom is even)
void CreditsEngine::slideCam(int i, WCam& w) const {
    const crd_slide_t& sl = slides[i];
    const int n = sl.nk > CRD_MAX_KEYS ? CRD_MAX_KEYS : sl.nk;
    float t[3] = { 0, 40, 0 }, scale = 1.0f, pitch = 600.0f;
    if (n > 0) {
        int a = 0;
        while (a < n - 1 && clk >= sl.k[a + 1].t) a++;
        const crd_wkey& ka = sl.k[a];
        const crd_wkey& kb = sl.k[a + 1 < n ? a + 1 : a];
        const float e = a + 1 < n ? smooth(clk, ka.t, kb.t) : 0.0f;
        t[0] = (ka.x + (kb.x - ka.x) * e) * 0.1f;
        t[1] = (ka.y + (kb.y - ka.y) * e) * 0.1f;
        t[2] = (ka.z + (kb.z - ka.z) * e) * 0.1f;
        scale = 0.001f * ka.scale * (ka.scale == kb.scale ? 1.0f : expf(logf((float) kb.scale / ka.scale) * e));
        pitch = ka.pitch + (kb.pitch - ka.pitch) * e;
    }
    const float ang = pitch * 0.1f * (3.14159265f / 180.0f);
    const float sp = sinf(ang), cp = cosf(ang);
    w.d[0] = 0; w.d[1] = -sp; w.d[2] = cp;
    w.u[0] = 0; w.u[1] = cp; w.u[2] = sp;
    const float dist = sl.dist ? (float) sl.dist : 900.0f;
    for (int a = 0; a < 3; a++) w.c[a] = t[a] - w.d[a] * dist;
    w.f = scale * dist;
    w.scale = scale;
}

// A point of the model on the window, false if it is behind the camera
bool CreditsEngine::wproject(const WCam& w, const float* p, float& x, float& y) const {
    const float rx = p[0] - w.c[0], ry = p[1] - w.c[1], rz = p[2] - w.c[2];
    const float zc = ry * w.d[1] + rz * w.d[2];
    if (zc < 4.0f) return false;
    const float k = w.f / zc;
    x = scrCX + rx * k;
    y = scrCY - (ry * w.u[1] + rz * w.u[2]) * k;
    return true;
}

// The intro's state at this tick: the slides' fades, the logo's place and size (on the plate,
// wherever the camera has it), the guns, the glint and the subtitle. All of it a function of the clock
void CreditsEngine::introState() {

    const uint32_t c = clk;
    const bool hasLogo = hdr->logo != CRD_NONE && hdr->logo < hdr->n_images;

    for (int i = 0; i < nSlides; i++) {
        const crd_slide_t& sl = slides[i];
        int f = 0;
        if (c >= sl.t0 && c < sl.t3) {
            const int fi = c >= sl.t1 || sl.t1 <= sl.t0 ? 16 : (int) (c - sl.t0) * 16 / (int) (sl.t1 - sl.t0);
            const int fo = c < sl.t2 || sl.t3 <= sl.t2 ? 16 : 16 - (int) (c - sl.t2) * 16 / (int) (sl.t3 - sl.t2);
            f = fi < fo ? fi : fo;
        }
        slideFade[i] = f < 0 ? 0 : f;
    }

    // The logo on the plate: as wide as the plate looks, centred where it is
    const int lw = hasLogo ? images[hdr->logo].w : 1, lh = hasLogo ? images[hdr->logo].h : 1;
    float cx = (float) scrCX, cy = (float) scrCY, logoZ = 1.0f;
    if (badgeSlide >= 0 && hasLogo) {
        const crd_slide_t& sl = slides[badgeSlide];
        WCam w;
        slideCam(badgeSlide, w);
        const float t[3] = { sl.plate[0] * 0.1f, sl.plate[1] * 0.1f, sl.plate[2] * 0.1f };
        const float tr[3] = { t[0] + sl.bw * 0.05f, t[1], t[2] };
        float xr, yr;
        if (wproject(w, t, cx, cy) && wproject(w, tr, xr, yr)) logoZ = 2.0f * (xr - cx) / lw;
        else { cx = (float) scrCX; cy = (float) scrCY; }
    }
    logoDW = (int) lroundf(lw * logoZ);
    logoDH = (int) lroundf(lh * logoZ);
    if (logoDW < 1) logoDW = 1;
    if (logoDH < 1) logoDH = 1;
    logoDX = (int) lroundf(cx - lw * logoZ / 2.0f);
    logoDY = (int) lroundf(cy - lh * logoZ / 2.0f);
    logoInv = (int32_t) (((uint32_t) lw << 16) / (uint32_t) logoDW);

    // The guns: each comes from its side and swings in, damped, until they meet
    const int32_t g0 = (int32_t) tMeet - T_CONVERGE;
    logoOn = hasLogo && (int32_t) c >= g0;
    if (logoOn && (int32_t) c < (int32_t) tMeet) {
        const float s = (float) ((int32_t) c - g0);
        const float k = expf(-s / 20.0f) * (1.0f - s / T_CONVERGE);
        const float aw = LW * 0.6f, ah = H * 0.55f;
        ch[0][0] = (int) (-aw * k * cosf(s * 0.11f));
        ch[0][1] = (int) (-ah * 0.3f * k * cosf(s * 0.09f));
        ch[1][0] = (int) (aw * k * cosf(s * 0.10f + 0.6f));
        ch[1][1] = (int) (-ah * 0.25f * k * cosf(s * 0.12f));
        ch[2][0] = (int) (aw * 0.12f * k * cosf(s * 0.13f));
        ch[2][1] = (int) (ah * k * cosf(s * 0.10f + 0.3f));
    } else {
        for (int g = 0; g < 3; g++) ch[g][0] = ch[g][1] = 0;
    }
    // The flash when they meet, and the glint
    flash = c >= tMeet && c < tMeet + T_FLASH ? 3 - (int) (c - tMeet) * 4 / T_FLASH : 0;
    glint = c >= tGlint && c < tGlint + 60 ? (int) (c - tGlint) * 8 - 40 : -1;
    typed = c >= tType ? (int) (c - tType) / 2 + 1 : 0;
    if (typed > subLen) typed = subLen;
}

// ---------------------------------------------------------------------------
// The wire models
// ---------------------------------------------------------------------------

void CreditsEngine::wirePlot(int part, int x, int y, int w, uint8_t col) {
    // An entry's width is a byte: a longer run (a long edge across a wide window) is in pieces
    for (; w > 0; x += 255, w -= 255) plot(part, x, y, col, w > 255 ? 255 : w);
}

// A line from a to b (window pixels) into one half's row lists: clipped to the window, one entry a
// run of pixels where it is flatter than it is steep, dithered away as the slide fades
void CreditsEngine::wireLine(int part, float ax, float ay, float bx, float by, uint8_t col, int fade) {

    // Clipped to the window (Liang-Barsky)
    const float xmin = 1.0f, xmax = (float) (LW - 2), ymin = 0.0f, ymax = (float) (H - 1);
    const float dx = bx - ax, dy = by - ay;
    float t0 = 0.0f, t1 = 1.0f;
    // Most lines are wholly inside: no clipping, and none of its divisions
    const bool inside = ax >= xmin && ax <= xmax && bx >= xmin && bx <= xmax && ay >= ymin && ay <= ymax && by >= ymin && by <= ymax;
    if (!inside) {
        const float pp[4] = { -dx, dx, -dy, dy };
        const float qq[4] = { ax - xmin, xmax - ax, ay - ymin, ymax - ay };
        for (int k = 0; k < 4; k++) {
            if (pp[k] == 0.0f) { if (qq[k] < 0.0f) return; continue; }
            const float r = qq[k] / pp[k];
            if (pp[k] < 0.0f) { if (r > t1) return; if (r > t0) t0 = r; }
            else { if (r < t0) return; if (r < t1) t1 = r; }
        }
    }
    // Inside the window, so never negative: a plain cast is a rounding
    const int x0 = (int) (ax + dx * t0 + 0.5f), y0 = (int) (ay + dy * t0 + 0.5f);
    const int x1 = (int) (ax + dx * t1 + 0.5f), y1 = (int) (ay + dy * t1 + 0.5f);
    const int ddx = x1 - x0, ddy = y1 - y0;
    const int adx = ddx < 0 ? -ddx : ddx, ady = ddy < 0 ? -ddy : ddy;
    const int n = adx > ady ? adx : ady;
    const bool dither = fade < 16;
    if (n == 0) {
        if (!dither || fade > bayer4[((y0 & 3) << 2) | (x0 & 3)]) wirePlot(part, x0, y0, 1, col);
        return;
    }
    if (adx >= ady) {
        const int sx = ddx < 0 ? -1 : 1;
        const int32_t sy16 = (ddy * 65536) / n;
        int32_t y16 = (y0 << 16) + 0x8000;
        int runY = y0, runX = x0, last = x0;
        for (int i = 0; i <= n; i++, y16 += sy16) {
            const int x = x0 + sx * i, y = y16 >> 16;
            if (dither) {
                if (fade > bayer4[((y & 3) << 2) | (x & 3)]) wirePlot(part, x, y, 1, col);
                continue;
            }
            if (y != runY) {
                wirePlot(part, runX < last ? runX : last, runY, (runX < last ? last - runX : runX - last) + 1, col);
                runY = y;
                runX = x;
            }
            last = x;
        }
        if (!dither) wirePlot(part, runX < last ? runX : last, runY, (runX < last ? last - runX : runX - last) + 1, col);
    } else {
        const int sy = ddy < 0 ? -1 : 1;
        const int32_t sx16 = (ddx * 65536) / n;
        int32_t x16 = (x0 << 16) + 0x8000;
        for (int i = 0; i <= n; i++, x16 += sx16) {
            const int y = y0 + sy * i, x = x16 >> 16;
            if (!dither || fade > bayer4[((y & 3) << 2) | (x & 3)]) wirePlot(part, x, y, 1, col);
        }
    }
}

// The vertices (projected) and the faces (told whether they look at the camera) of the model on
// show, every other one: each core does half
void CreditsEngine::wireProject(int part) {
    const crd_model_t& md = models[slides[wslide].model];
    const crd_wvert_t* vt = (const crd_wvert_t*) (blob + md.off_verts);
    for (int v = part; v < md.n_verts; v += 2) {
        const float p[3] = { vt[v].x * 0.1f, vt[v].y * 0.1f, vt[v].z * 0.1f };
        float x, y;
        if (wproject(wcam, p, x, y)) { wproj[v * 2] = x; wproj[v * 2 + 1] = y; }
        else wproj[v * 2] = wproj[v * 2 + 1] = -1.0e9f;
    }
    const crd_wface_t* fc = (const crd_wface_t*) (blob + md.off_faces);
    for (int f = part; f < md.n_faces; f += 2)
        wvis[f] = fc[f].nx * wcam.c[0] + fc[f].ny * wcam.c[1] + fc[f].nz * wcam.c[2] - fc[f].d > 0.0f;
}

// The edges of the faces that look at the camera, as lines, every other one, into this half's lists.
// From afar the fine ones (a key's sides, small letters) are left out
void CreditsEngine::wireEdges(int part) {
    const crd_model_t& md = models[slides[wslide].model];
    const crd_wedge_t* ed = (const crd_wedge_t*) (blob + md.off_edges);
    const float xlo = 1.0f, xhi = (float) (LW - 2), yhi = (float) (H - 1);
    for (int e = part; e < md.n_edges; e += 2) {
        const crd_wedge_t& g = ed[e];
        if (g.lod > wlod) continue;
        if (!wvis[g.fa] && (g.fb == CRD_NOFACE || !wvis[g.fb])) continue;
        const float ax = wproj[g.a * 2], ay = wproj[g.a * 2 + 1], bx = wproj[g.b * 2], by = wproj[g.b * 2 + 1];
        if (ax < -1.0e8f || bx < -1.0e8f) continue;
        // Wholly off the window to one side
        if ((ax < xlo && bx < xlo) || (ax > xhi && bx > xhi) || (ay < 0 && by < 0) || (ay > yhi && by > yhi)) continue;
        wireLine(part, ax, ay, bx, by, g.col, wfade);
    }
}

// A slide's model through its camera, into the row lists, on both cores if there are two
void CreditsEngine::buildWire(int i) {
    wslide = i;
    wfade = slideFade[i];
    slideCam(i, wcam);
    wlod = (int) (wcam.scale * 10.0f + 0.5f);
    if (scr.split) {
        scr.split(wireProjectPart, this);
        scr.split(wireEdgesPart, this);
    } else {
        wireProject(0); wireProject(1);
        wireEdges(0); wireEdges(1);
    }
    const uint32_t n = (uint32_t) (nents[0] + nents[1]);
    prof.wireNow = n;
    if (n > prof.wireEntries) prof.wireEntries = n;
}

void CreditsEngine::stepRoll() {

    if (holdLeft > 0) {
        if (fast || back) holdLeft = 0;
        else { holdLeft = holdLeft > (int) dclk ? holdLeft - (int) dclk : 0; return; }
    }

    // The speed is in 1/16 pixel a tick with 16 bits of fraction, so that the roll can be
    // paced to end with the music; what is left over carries on
    int32_t k = back ? -3 : fast ? 4 : 1;
    rollAcc += rollRate * k * (int32_t) dclk;
    int32_t d = rollAcc >> 16;
    rollAcc -= d * 65536;
    int32_t ns = scroll16 + d;

    const int32_t endAt = endScroll16 >= 0 ? endScroll16 : (total + H) * 16;
    if (d > 0) {
        for (int i = holdNext; i < hdr->n_items; i++) {
            if (items[i].type != CRD_HOLD || lay[i].stop < 0) continue;
            if (lay[i].stop > scroll16 && lay[i].stop <= ns) {
                ns = lay[i].stop;
                if (!fast) holdLeft = items[i].a;
                holdNext = i + 1;
            }
            break;
        }
    } else if (d < 0) {
        // Going back: the holds behind count again
        while (holdNext > 0 && (items[holdNext - 1].type != CRD_HOLD || lay[holdNext - 1].stop > ns)) holdNext--;
    }

    if (ns < 0) ns = 0;
    if (ns >= endAt) {
        if (endScroll16 >= 0) ns = endAt;
        else { ns = 0; holdNext = 0; } // No end: round again
    }
    scroll16 = ns;

    // Stopped for good, the fades at the edges open a row a tick: the last screen has the whole window
    if (endScroll16 >= 0 && scroll16 == endScroll16) fadeRows = fadeRows > (int) dclk ? fadeRows - (int) dclk : 0;
    else fadeRows = FADE_ROWS;
}

// ---------------------------------------------------------------------------
// Stars and particles
// ---------------------------------------------------------------------------

// A star comes back, far away (or anywhere, at the start). sd: the random numbers of
// the half of the points it belongs to, as both halves move at once
void CreditsEngine::respawnStar(Point& p, bool far, uint32_t& sd) {
    p.kind = 0;
    p.z = far ? (int32_t) (ZFAR * 0.6f) * 256 + (int32_t) (rndOf(sd) % (uint32_t) (ZFAR * 0.4f * 256))
              : 8 * 256 + (int32_t) (rndOf(sd) % (uint32_t) ((ZFAR - 8) * 256));
    // Where the far plane covers the window: the window times ZFAR / FOCAL (its diagonal,
    // so that the corners stay full as the field turns)
    const int32_t sw = (LW + H / 2) * (int32_t) (ZFAR / FOCAL) * 256, sh = (H + LW / 2) * (int32_t) (ZFAR / FOCAL) * 256;
    p.x = (int32_t) (rndOf(sd) % (uint32_t) sw) - sw / 2;
    p.y = (int32_t) (rndOf(sd) % (uint32_t) sh) - sh / 2;
    p.vx = p.vy = 0;
    p.col = hdr->n_star_colors ? hdr->star_colors[rndOf(sd) % hdr->n_star_colors] : 0x3F;
    p.px = NOPOS;
}

// The logo's particles and the stars, ready before anything is shown: the burst
// starts with no work. Two halves of the array, each moved by one core, with the
// particles dealt alternately so that both get the same work. The particles fly out
// from the centre, unevenly, a few of them as sparks three times as fast
void CreditsEngine::buildParticles() {
    base[0] = 0;
    base[1] = (npts + 1) / 2;
    int n[2] = { 0, 0 };
    const int cap[2] = { base[1], npts - base[1] };
    int k = 0;
    if (hdr->logo != CRD_NONE && hdr->logo < hdr->n_images) {
        const crd_image_t& im = images[hdr->logo];
        for (int by = 0; by < im.h; by += 2)
            for (int bx = 0; bx < im.w; bx += 2) {
                const uint8_t c = blockColour(bx, by);
                if (c == CRD_TRANSPARENT || k >= npts - NSTARS) continue;
                const int h = k++ & 1;
                if (n[h] >= cap[h]) continue;
                Point& p = pts[base[h] + n[h]++];
                p.kind = 1;
                p.x = ((logoX + bx) - LW / 2) * 256;
                p.y = ((logoY + by) - H / 2) * 256;
                p.z = (int32_t) FOCAL * 256;
                const int32_t v = 6 + (int32_t) (rnd() % 14) * ((rnd() % 12) ? 1 : 3);     // /1000
                p.vx = p.x * v / 1000 + (int32_t) (rnd() & 255) - 128;
                p.vy = p.y * v / 1000 + (int32_t) (rnd() & 255) - 128;
                p.col = c;
                p.px = NOPOS;
            }
    }
    for (int h = 0; h < 2; h++) {
        while (n[h] < cap[h]) respawnStar(pts[base[h] + n[h]++], false, seed);
        alive[h] = cap[h];
        pseed[h] = seed ^ (0x9E3779B9u * (h + 1));
    }
}

void CreditsEngine::startBurst() {
    burstT0 = t;
}

// w pixels from x on row y, clipped to the window, in one half's lists
void CreditsEngine::plot(int part, int x, int y, uint8_t col, int w) {
    if ((unsigned) y >= (unsigned) H || nents[part] >= entHalf) return;
    if (x < 0) { w += x; x = 0; }
    if (x + w > LW) w = LW - x;
    if (w <= 0) return;
    const int i = part * entHalf + nents[part]++;
    Entry& e = ents[i];
    e.xwc = (uint32_t) x | (uint32_t) (w > 255 ? 255 : w) << 9 | (uint32_t) (col & 0x3F) << 17;
    e.next = head[part][y];
    head[part][y] = i;
}

// One half of the stars and the logo's particles (both cores at once): moved,
// projected (fixed point: 1/256 of a unit, FOCAL / z from a table), turned with the
// field and put in that half's row lists. All in 32 bits: a 64 bit product is a
// library call on the ESP32, and these run for every point. A particle that leaves is gone; a star
// comes back far away. Only touches its own half's points, lists and random numbers
void CreditsEngine::stepPoints(int part) {
    const int cx = LW / 2, cy = H / 2;
    const bool trails = speed > 3.0f;
    const int32_t sp = (int32_t) (speed * 256);
    const int32_t zDim2 = (int32_t) (ZFAR * 0.55f) * 256, zDim1 = (int32_t) (ZFAR * 0.25f) * 256;
    const int32_t zBig = (int32_t) (FOCAL * 0.3f) * 256;
    const int hot = scene == SC_BURST && sceneT < T_HOT ? 3 - (int) sceneT * 4 / T_HOT : 0;
    const int32_t rc = rotC, rs = rotS;
    uint32_t& sd = pseed[part];
    Point* const pp = pts + base[part];
    int& n = alive[part];
    for (int i = 0; i < n; ) {
        Point& p = pp[i];
        p.x += p.vx;
        p.y += p.vy;
        p.z -= sp;
        int zi = p.z >> 8;
        int sx = 0, sy = 0;
        bool gone = zi < 2;
        if (!gone) {
            if (zi > (int) ZFAR) zi = (int) ZFAR;
            // x in 1/16 of a unit (+-14000) times FOCAL * 256 / z (at most 32768, z >= 2)
            const int32_t k = (int32_t) recip[zi];
            const int32_t ox = ((p.x >> 4) * k) >> 12, oy = ((p.y >> 4) * k) >> 12;
            // Pixels (+-2000) times cos and sin x 65536
            sx = cx + ((ox * rc - oy * rs) >> 16);
            sy = cy + ((ox * rs + oy * rc) >> 16);
            gone = sx < 0 || sx >= LW || sy < 0 || sy >= H;
        }
        if (gone) {
            if (p.kind) { p = pp[--n]; continue; }     // A particle: the last takes its place
            respawnStar(p, true, sd);
            i++;
            continue;
        }

        uint8_t c = p.col;
        if (p.kind) {
            if (hot > 0) c = white[hot][c];     // White hot as it breaks, cooling to its colour
        } else {
            if (p.z > zDim2) c = dim[dim[c]];
            else if (p.z > zDim1) c = dim[c];
            // Twinkle: now and then a star flares, or fades a moment
            const unsigned tw = (t + (base[part] + i) * 29u) & 127;
            if (tw < 2) c = white[2][c];
            else if (tw < 5) c = dim[c];
        }
        if (!c) c = 0x15;

        // The trail, from where it was to where it is: one run of pixels per row it
        // crosses, as in hyperspace: the star's colour lifted to blue near it, pale blue,
        // then deep blue at the tail. Very long ones, one row in each few
        if (trails && p.px != NOPOS) {
            const int dx = sx - p.px, dy = sy - p.py;
            const int ady = dy < 0 ? -dy : dy;
            const uint8_t c0 = c | 0x30, c1 = (dim[c] & 0x0F) | 0x30, c2 = (dim[dim[c]] & 0x0F) | 0x20;
            if (!ady) {
                if (dx > 1) plot(part, p.px, sy, c1, dx);
                else if (dx < -1) plot(part, sx + 1, sy, c1, -dx);
            } else {
                const int step = ady > TRAIL_ROWS ? (ady + TRAIL_ROWS - 1) / TRAIL_ROWS : 1;
                const int sgn = dy < 0 ? -1 : 1;
                for (int r = 0; r < ady; r += step) {
                    const int xa = p.px + dx * r / ady, xb = p.px + dx * (r + 1) / ady;
                    int lo = xa < xb ? xa : xb, hi = xa < xb ? xb : xa;
                    if (hi > lo) hi--;
                    plot(part, lo, p.py + sgn * r, r * 3 < ady ? c2 : r * 3 < 2 * ady ? c1 : c0, hi - lo + 1);
                }
            }
        }

        if (p.z >= zBig) plot(part, sx, sy, c, 1);
        else if (p.kind) {
            plot(part, sx, sy, c, 2);           // A near particle: 2x2
            plot(part, sx, sy + 1, c, 2);
        } else {
            plot(part, sx - 1, sy, c, 3);       // A near star: a cross
            plot(part, sx, sy - 1, dim[c], 1);
            plot(part, sx, sy + 1, dim[c], 1);
        }
        p.px = sx;
        p.py = sy;
        i++;
    }
}

// ---------------------------------------------------------------------------
// A row
// ---------------------------------------------------------------------------

int CreditsEngine::fadeLevel(int y) const {
    if (fadeRows <= 0) return 16;
    int a = y * 16 / fadeRows, b = (H - 1 - y) * 16 / fadeRows;
    int f = a < b ? a : b;
    return f > 16 ? 16 : f;
}

void CreditsEngine::composeRow(int y, uint8_t* line) {

    // Background: black, the flash's white when the guns meet and when the logo breaks
    int bgFlash = 0;
    if (scene == SC_LOGO && clk >= tMeet && clk < tMeet + 6) {
        bgFlash = 3 - (int) (clk - tMeet) / 2;
        if (nSlides && bgFlash > 1) bgFlash = 1;    // Over the slides, a glow, not a blank
    } else if (scene == SC_BURST && sceneT < 6) bgFlash = 3 - (int) sceneT / 2;
    memset(line, bgFlash * 0x15, LW);

    // Stars
    for (int h = 0; h < 2; h++)
        for (int32_t e = head[h][y]; e >= 0; e = ents[e].next) {
            const uint32_t v = ents[e].xwc;
            const int x = v & 0x1FF, w = (v >> 9) & 0xFF;
            const uint8_t col = (v >> 17) & 0x3F;
            if (w == 1) line[x] = col;
            else memset(line + x, col, w);
        }

    switch (scene) {
        case SC_LOGO:
            if (logoOn) drawLogoRow(y, line);
            drawSubtitleRow(y, line);
            break;
        case SC_BURST: drawSubtitleRow(y, line); break;
        default: break;
    }
    if (rolling) drawRollRow(y, line);
}

// The window's frame, one colour
void CreditsEngine::drawFrame(int y, int top, int bot, uint8_t* line) {
    const uint8_t c = hdr->frame_color;
    const int x0 = (LW - openW) / 2, x1 = x0 + openW - 1;
    if (y == top || y == bot - 1) memset(line + x0, c, openW);
    else line[x0] = line[x1] = c;
}

// The logo, its three guns each where it has got to, and as big as the camera has it. Pixels a
// gun has not reached keep only the others' colours, as on a misconverged monitor
void CreditsEngine::drawLogoRow(int y, uint8_t* line) {
    const crd_image_t& im = images[hdr->logo];
    static const uint8_t mask[3] = { 0x03, 0x0C, 0x30 };
    uint8_t acc[CRD_MAX_LW];
    bool any = false;
    int xa = LW, xb = 0;
    for (int c = 0; c < 3; c++) {
        const int dy = y - logoDY - ch[c][1];
        if (dy < 0 || dy >= logoDH) continue;
        int sy = (int) (((uint32_t) dy * (uint32_t) logoInv) >> 16);
        if (sy >= im.h) sy = im.h - 1;
        const uint8_t* src = logoPix + sy * im.w;
        const int x0 = logoDX + ch[c][0];
        int d0 = x0 < 1 ? 1 - x0 : 0, d1 = logoDW;
        if (x0 + d1 > LW - 1) d1 = LW - 1 - x0;
        if (d0 >= d1) continue;
        if (!any) { memset(acc, 0, LW); any = true; }
        if (x0 + d0 < xa) xa = x0 + d0;
        if (x0 + d1 > xb) xb = x0 + d1;
        uint32_t sx16 = (uint32_t) d0 * (uint32_t) logoInv;
        for (int dx = d0; dx < d1; dx++, sx16 += (uint32_t) logoInv) {
            const uint8_t p = src[sx16 >> 16];
            if (p != CRD_TRANSPARENT) acc[x0 + dx] |= 0x40 | (p & mask[c]);
        }
    }
    if (!any) return;
    const uint8_t* wl = white[flash];
    for (int x = xa; x < xb; x++) {
        if (!(acc[x] & 0x40)) continue;
        uint8_t v = wl[acc[x] & 0x3F];
        if (glint >= 0) {
            const unsigned d = (unsigned) ((x - logoDX) + (y - logoDY) - glint);
            if (d < 7) v = white[d == 0 || d == 6 ? 2 : 3][v];
        }
        line[x] = v;
    }
}

// The subtitle, typed with the cursor of the machine, and dissolving at the burst
void CreditsEngine::drawSubtitleRow(int y, uint8_t* line) {
    if (!subLen || !subFade) return;
    const crd_style_t& st = style(hdr->subtitle_style);
    const int row = y - subY;
    if (row < 0 || row > 8 * st.sy) return;
    const int fade = subFade;
    const uint8_t* s = text(hdr->subtitle);
    drawText(line, subX, s, typed, st, row, y, fade);
    const int xe = subX + textWidth(s, typed, st);
    // The cursor: on while typing, blinking after
    if (scene == SC_LOGO && clk + 20 >= tType && row < 8 * st.sy && (typed < subLen || !((t >> 4) & 1))) {
        const uint8_t c = st.n_grad ? st.grad[st.n_grad - 1] : 0x3F;
        const int cw = 7 * st.sx;
        for (int x = xe + st.sx; x < xe + st.sx + cw && x < LW - 1; x++) line[x] = c;
    }
}

void CreditsEngine::drawRollRow(int y, uint8_t* line) {
    const int32_t r = (scroll16 >> 4) + y - H;
    if (r < 0 || r >= total) return;
    const int fade = fadeLevel(y);
    if (!fade) return;
    const int n = hdr->n_items;
    for (int i = firstItem; i < n; i++) {
        const Layout& l = lay[i];
        if (l.y > r) break;
        if (r >= l.y + l.h) continue;
        const crd_item_t& it = items[i];
        const int lr = r - l.y;
        switch (it.type) {

            case CRD_TEXT: {
                crd_style_t st = style(it.style);
                if (lr > 8 * st.sy) break;  // Its gap
                st.sx = l.sx;               // Narrowed if it did not fit (layout)
                const uint8_t* s = text(it.t1);
                const int w = l.w1;
                const int x = it.align == CRD_ALIGN_LEFT ? 10 : it.align == CRD_ALIGN_RIGHT ? LW - 10 - w : (LW - w) / 2;
                drawText(line, x, s, strlen((const char*) s), st, lr, y, fade);
                break;
            }

            case CRD_PAIR: {
                const crd_style_t& sa = style(it.style);
                const crd_style_t& sb = style(it.style2);
                const int gap = 5;
                const int ya = (l.h - (8 * sa.sy + sa.gap)) / 2, yb = (l.h - (8 * sb.sy + sb.gap)) / 2;
                const int wa = l.w1, wb = l.w2;
                // Either side of the centre; a side too long for its half moves both
                int mid = LW / 2;
                if (wa > mid - gap - 4 || wb > LW - mid - gap - 4) mid = (LW - wa - wb) / 2 + wa;
                if (lr - ya >= 0 && lr - ya <= 8 * sa.sy) {
                    const uint8_t* a = text(it.t1);
                    drawText(line, mid - gap - wa, a, strlen((const char*) a), sa, lr - ya, y, fade);
                }
                if (lr - yb >= 0 && lr - yb <= 8 * sb.sy) {
                    const uint8_t* b = text(it.t2);
                    drawText(line, mid + gap, b, strlen((const char*) b), sb, lr - yb, y, fade);
                }
                break;
            }

            case CRD_NAMES: {
                const crd_style_t& st = style(it.style);
                const int ri = lr / l.rowH, cr = lr % l.rowH;
                if (cr > 8 * st.sy) break;  // The gap between rows
                const int first = ri * l.cols;
                int count = it.a - first;
                if (count > l.cols) count = l.cols;
                const int x0 = (LW - (count * l.colW - (l.colW - l.w1))) / 2;
                const uint8_t* refs = blob + it.t1;
                const int32_t* ws = widths + l.wIdx + first;
                for (int c = 0; c < count; c++) {
                    const uint8_t* s = text(rd32(refs + (first + c) * 4));
                    drawText(line, x0 + c * l.colW + (l.w1 - ws[c]) / 2, s, strlen((const char*) s), st, cr, y, fade);
                }
                break;
            }

            case CRD_IMAGE:
                if (it.a < hdr->n_images) drawImageRow(line, (LW - images[it.a].w) / 2, it.a, lr, y, fade);
                break;

            case CRD_RULE: {
                const int nc = hdr->n_rule_colors;
                if (!nc) break;
                const int w = LW * (it.b ? it.b : 60) / 100;
                const int x0 = (LW - w) / 2;
                for (int x = 0; x < w; x++) {
                    // Its ends taper off
                    const int edge = x < w - 1 - x ? x : w - 1 - x;
                    const int f = edge * 16 / 24 < fade ? edge * 16 / 24 : fade;
                    if (f > bayer4[((y & 3) << 2) | ((x0 + x) & 3)])
                        line[x0 + x] = hdr->rule_colors[(unsigned) ((x >> 2) + t) % nc];
                }
                break;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Text and pictures
// ---------------------------------------------------------------------------

int CreditsEngine::textWidth(const uint8_t* s, int n, const crd_style_t& st) const {
    if (!(st.fx & CRD_FX_PROP)) return n * 8 * st.sx;
    const int8_t* mt = metrics + (st.font < hdr->n_fonts ? st.font : 0) * 512;
    int w = 0;
    for (int i = 0; i < n; i++) w += (mt[s[i] * 2 + 1] + st.spacing) * st.sx;
    return w;
}

// Row `row` of the cell (0 to 8 * sy; the last one is the shadow's alone) of the
// first n characters of s, from x
void CreditsEngine::drawText(uint8_t* line, int x, const uint8_t* s, int n, const crd_style_t& st, int row, int y, int fade) {

    const int cellH = 8 * st.sy;
    if (row < 0 || row > cellH) return;

    const uint8_t* fnt = fonts + (st.font < hdr->n_fonts ? st.font : 0) * 2048;
    const int8_t* mt = metrics + (st.font < hdr->n_fonts ? st.font : 0) * 512;
    const bool prop = st.fx & CRD_FX_PROP;
    const int sx = st.sx;
    const uint8_t* dith = bayer4 + ((y & 3) << 2);

    int wave = 0;
    if (st.fx & CRD_FX_WAVE) wave = sinTab[(row * 3 + t * 3) & 63] * sx / 64;

    // The gradient's colour for this row
    uint8_t col = 0x3F;
    if (row < cellH && st.n_grad) {
        int gi = row * st.n_grad / cellH;
        if (st.fx & CRD_FX_CYCLE) gi = (gi + (t >> 2)) % st.n_grad;
        col = st.grad[gi];
    }
    const bool shimmer = st.fx & CRD_FX_SHIMMER;
    const int shimPos = (int) (t * 4) & 255;

    // Two passes: the shadow (the row above, one pixel right), then the letters
    for (int pass = 0; pass < 2; pass++) {
        int gr;
        uint8_t c;
        int dx;
        if (!pass) {
            if (st.shadow == CRD_TRANSPARENT || row < 1) continue;
            gr = (row - 1) / st.sy;
            c = st.shadow;
            dx = x + wave + 1;
        } else {
            if (row >= cellH) continue;
            gr = row / st.sy;
            c = col;
            dx = x + wave;
        }
        int px = dx;
        for (int i = 0; i < n; i++) {
            const uint8_t g = s[i];
            uint8_t bits = fnt[g * 8 + gr];
            int adv = 8;
            if (prop) { bits <<= mt[g * 2]; adv = mt[g * 2 + 1] + st.spacing; }
            for (int b = 0; bits; b++, bits <<= 1) {
                if (!(bits & 0x80)) continue;
                int xx = px + b * sx;
                for (int k = 0; k < sx; k++, xx++) {
                    if ((unsigned) (xx - 1) >= (unsigned) (LW - 2)) continue;
                    if (fade < 16 && fade <= dith[xx & 3]) continue;
                    uint8_t v = c;
                    if (pass && shimmer && (unsigned) ((xx + row * 2 - shimPos) & 255) < 6) v = white[2][c];
                    line[xx] = v;
                }
            }
            px += adv * sx;
        }
    }
}

// A row of a picture, from its RLE in the blob
void CreditsEngine::decodeRow(const crd_image_t& im, int row, uint8_t* dst) const {
    const uint8_t* base = blob + im.off;
    const uint16_t* tab = (const uint16_t*) base;
    const uint8_t* s = base + tab[row];
    const uint8_t* se = base + (row + 1 < im.h ? tab[row + 1] : im.len);
    uint8_t* d = dst;
    uint8_t* const de = dst + im.w;
    while (s < se && d < de) {
        const uint8_t c = *s++;
        if (c < 0x80) {
            int n = c + 1;
            while (n-- && d < de && s < se) *d++ = *s++;
        } else {
            int n = c - 0x7F;
            const uint8_t v = s < se ? *s++ : CRD_TRANSPARENT;
            while (n-- && d < de) *d++ = v;
        }
    }
    while (d < de) *d++ = CRD_TRANSPARENT;
}

void CreditsEngine::drawImageRow(uint8_t* line, int x, int img, int row, int y, int fade) {
    const crd_image_t& im = images[img];
    if (row < 0 || row >= im.h) return;
    uint8_t src[CRD_MAX_LW];
    decodeRow(im, row, src);
    const uint8_t* dith = bayer4 + ((y & 3) << 2);
    for (int i = 0; i < im.w; i++) {
        const int xx = x + i;
        if ((unsigned) (xx - 1) >= (unsigned) (LW - 2)) continue;
        const uint8_t p = src[i];
        if (p == CRD_TRANSPARENT) continue;
        if (fade < 16 && fade <= dith[xx & 3]) continue;
        line[xx] = p;
    }
}

// ---------------------------------------------------------------------------
// To the frame buffer
// ---------------------------------------------------------------------------

void CreditsEngine::outputRow(int y, const uint8_t* line) {
    uint8_t* row = scr.lines[Y0 + y] + X0;
    const uint32_t sb = scr.sbits * 0x01010101u;
    uint32_t* w = (uint32_t*) row;
    if (scr.hscale > 1) {
        // Each logical pixel twice; 4 bytes, 2 pixels
        if (scr.swizzle) {
            for (int x = 0; x < LW; x += 2) {
                const uint32_t a = line[x], b = line[x + 1];
                *w++ = (b | (b << 8) | (a << 16) | (a << 24)) | sb;
            }
        } else {
            for (int x = 0; x < LW; x += 2) {
                const uint32_t a = line[x], b = line[x + 1];
                *w++ = (a | (a << 8) | (b << 16) | (b << 24)) | sb;
            }
        }
    } else {
        if (scr.swizzle) {
            for (int x = 0; x < LW; x += 4)
                *w++ = (line[x + 2] | (line[x + 3] << 8) | (line[x] << 16) | ((uint32_t) line[x + 1] << 24)) | sb;
        } else {
            for (int x = 0; x < LW; x += 4)
                *w++ = (line[x] | (line[x + 1] << 8) | (line[x + 2] << 16) | ((uint32_t) line[x + 3] << 24)) | sb;
        }
    }
}
