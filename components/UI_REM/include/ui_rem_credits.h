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

UI_REM, the user interface shared by the RETROESPMachine emulators

Credits: the release's closing titles. A window of 85% of the screen opens as
a CRT does; pictures fade in and out (wireframes of the machines); the emulator's
logo comes in split in its three guns (red, green, blue), misconverged, until they
meet, on the place of a plate in the last picture, which the camera then flies into;
the logo bursts into its pixels, which fly past as a warp starfield, and the credits
roll over the stars, cinema style, to end with the music.

The engine (CreditsEngine) knows nothing about the ESP32: it draws into frame
buffer rows it is given. UI_REM::credits() is the ESP32 side: the frame pacing, the keys, the
memory and the emulator's music hooks.

What is shown comes from a data blob made from a
script, the Patreon list and PNG pictures: fonts, styles, pictures, the logo,
the intro's slides, the rollup's items and a module. Every emulator has its own.

Time is counted in ticks of 1/50 s. The host can hand the engine a clock of its own
(setClock): the music's, so that what is seen follows what is heard even if the
frames come at another rate (the 60 Hz modes) or the sound drifts. Without it, a
frame is a tick.

The engine's memory (stars, particles, pictures, the screen it covers) is
taken when the credits start and given back when they end: closed, they cost
nothing.

*/

#pragma once

#include <stdint.h>
#include <stddef.h>

// ---------------------------------------------------------------------------
// The data blob. Little endian, offsets from its start.
// ---------------------------------------------------------------------------

#define CRD_MAGIC 0x31445243u   // "CRD1"
#define CRD_VERSION 5
#define CRD_LANGS 5             // 0 EN 1 ES 2 PT 3 IT 4 FR, as in every emulator
#define CRD_NONE 0xFFFF
#define CRD_TRANSPARENT 0xFF    // Picture pixel that lets what is behind show

// crd_header_t.flags
#define CRD_FLAG_STAY 0x0001    // `length` does not close the run: it stays on its last screen, silent, until a key

// A text reference: with bit 31 set, the offset of one zero terminated string
// (a name, the same in every language); without it, the offset of CRD_LANGS
// string offsets, one per language. Strings are in the font's codepage.
#define CRD_PLAIN 0x80000000u

// Item types of the rollup
enum : uint8_t {
    CRD_SPACE = 0,  // a: rows
    CRD_TEXT,       // style; align; t1: text
    CRD_PAIR,       // style (role), style2 (name); t1: role, t2: name, either side of the centre
    CRD_NAMES,      // style; a: names; b: most columns (0 any); t1: offset of a texts refs
    CRD_IMAGE,      // a: picture
    CRD_RULE,       // a: rows; b: width in % of the window
    CRD_HOLD,       // a: frames the roll stops with the next item centred
    CRD_END,        // The roll stops with the item before it centred, for good
};

#define CRD_ALIGN_CENTER 0
#define CRD_ALIGN_LEFT 1
#define CRD_ALIGN_RIGHT 2

// Style effects
#define CRD_FX_SHIMMER 0x01     // A glint runs across the letters
#define CRD_FX_CYCLE 0x02       // The gradient flows down the letters
#define CRD_FX_WAVE 0x04        // The rows sway
#define CRD_FX_PROP 0x08        // Variable width, from each glyph's pixels

#pragma pack(push, 1)

struct crd_header_t {
    uint32_t magic;
    uint16_t version;
    uint16_t flags;
    uint16_t n_fonts, n_styles, n_images, n_items;
    uint32_t off_fonts;         // n_fonts x 2048 bytes: 256 glyphs of 8x8, MSB left
    uint32_t off_styles;        // crd_style_t[n_styles]
    uint32_t off_images;        // crd_image_t[n_images]
    uint32_t off_items;         // crd_item_t[n_items]
    uint16_t logo;              // Picture of the intro, CRD_NONE for none
    uint8_t  subtitle_style;
    uint8_t  speed16;           // Roll speed, 1/16 pixel per tick; 0: the one that ends with `length`
    uint32_t subtitle;          // Text typed under the logo; 0 none
    uint32_t off_music;         // AY module (PT3, PSG...); 0 none
    uint32_t len_music;
    uint32_t music_clock;       // The clock the module was written for
    uint8_t  n_star_colors;
    uint8_t  star_colors[15];   // Tints of the stars (RGB222)
    uint8_t  frame_color;       // The window's frame
    uint8_t  n_rule_colors;
    uint8_t  rule_colors[14];   // Running along the rules
    // Version 3: the intro's slides and the timeline. Ticks of 1/50 s from the start; 0: the
    // engine's own (the logo alone, as it was)
    uint16_t n_slides;
    uint16_t tail;              // The roll rests this long on its last item before the CRT closes
    uint32_t off_slides;        // crd_slide_t[n_slides]
    uint32_t length;            // The run's length, the music's; 0 none (the roll's end and ESC close it). CRD_FLAG_STAY: the roll is paced by it, and the run goes on
    uint16_t t_meet;            // The logo's three guns meet
    uint16_t t_zoom0, t_zoom1;  // The camera's first and last key, of the slide with a plate: the logo is whole after
    uint16_t t_burst;           // The logo bursts
    uint16_t n_models, pad0, pad1, pad2;
    uint32_t off_models;        // crd_model_t[n_models]
    uint32_t len_music_raw;     // Not 0: the module is zlib packed (len_music bytes), and this long unpacked
};

struct crd_style_t {
    uint8_t font;               // Font index
    uint8_t sx, sy;             // Scale of a font pixel, in logical pixels
    uint8_t fx;                 // CRD_FX_*
    uint8_t shadow;             // Colour of the shadow, CRD_TRANSPARENT for none
    uint8_t gap;                // Rows under each line
    uint8_t spacing;            // Pixels between glyphs (variable width)
    uint8_t n_grad;             // Colours of the gradient, top to bottom (1-16)
    uint8_t grad[16];
};

// A picture: at off, h offsets (uint16, from off) of its rows, then the rows, each one's RLE on
// its own (c < 0x80: c + 1 bytes follow; else the next byte, c - 0x7F times). A row is decoded
// when it is drawn: pictures take no memory
struct crd_image_t {
    uint16_t w, h;              // In logical pixels
    uint32_t off, len;
};

// A wire model: vertices, edges and the planes of the faces they belong to. The engine draws it
// as vectors through a camera of its own, hiding the faces that look away; there is no picture
// of it. Units: 1/10 mm for the vertices; the faces' planes are n . p = d in mm, n outwards
struct crd_model_t {
    uint16_t n_verts, n_edges, n_faces, pad;
    uint32_t off_verts;         // crd_wvert_t[n_verts]
    uint32_t off_edges;         // crd_wedge_t[n_edges]
    uint32_t off_faces;         // crd_wface_t[n_faces]
};
struct crd_wvert_t { int16_t x, y, z; };
#define CRD_NOFACE 0xFFFF
struct crd_wedge_t {
    uint16_t a, b;              // Vertices
    uint16_t fa, fb;            // Faces it belongs to (fb: CRD_NOFACE); it is drawn if one looks at the camera
    uint8_t  col, lod;          // RGB222; drawn from this scale up (1/10 pixel a mm), 0: always
};
struct crd_wface_t { float nx, ny, nz, d; };

// A key of a camera: at tick t it looks at (x, y, z) (1/10 mm) from an elevation of `pitch` (1/10
// degree, 900 looking straight down), with `scale` pixels a mm (x 1000) at the point it looks at
struct crd_wkey {
    uint16_t t;
    int16_t  x, y, z;
    uint16_t scale;
    int16_t  pitch;
};
#define CRD_MAX_KEYS 6

// A model of the intro on show: in from t0 to t1 and out from t2 to t3 (it fades in dither). Its
// camera goes from key to key, easing at each one (a stop at every key): it holds the first until its
// time, the last after it. The plate is where the logo comes together (a point of the model and its
// width, 1/10 mm); the logo is drawn as wide as the plate looks, wherever the camera has it.
// dist is the camera's distance from what it looks at, mm: the perspective
struct crd_slide_t {
    uint16_t model;
    uint16_t t0, t1, t2, t3;
    uint16_t dist, bw;          // bw 0: no plate, the logo is not placed on it
    int16_t  plate[3];
    uint8_t  nk, pad;
    crd_wkey k[CRD_MAX_KEYS];
};

struct crd_item_t {
    uint8_t  type, style, style2, align;
    uint16_t a, b;
    uint32_t t1, t2;
};

#pragma pack(pop)

// ---------------------------------------------------------------------------
// The engine
// ---------------------------------------------------------------------------

// Where it draws. Rows are the frame buffer's, bytes of RGB222 with the sync
// bits on top.
struct crd_screen_t {
    uint8_t** lines;            // Frame buffer rows
    int scrW, scrH;             // Frame buffer size
    int hscale;                 // 2 in the modes whose pixels are half as wide (720, 768)
    uint8_t sbits;              // Sync bits, ORed into every byte
    bool swizzle;               // Bytes in 16 bit pairs swapped (ESP32 I2S): x ^ 2
    int winX, winY, winW, winH; // The window; winW 0: 85% of the screen, centred
    uint32_t (*clockUs)();      // Optional: microseconds, for profile()
    // Optional: a second core. Runs rows(ctx, 0, 2) here and rows(ctx, 1, 2) on the other
    // core at the same time (the even rows and the odd ones), and returns when both are done
    void (*split)(void (*rows)(void* ctx, int first, int step), void* ctx);
};

#define CRD_MAX_LW 400          // Widest window, logical pixels (the line buffers on the stack)
#define CRD_MAX_H 300           // Tallest window, rows
#define CRD_MAX_BLOCKS 12
#define CRD_MAX_SLIDES 6

// Keys the engine understands
enum : uint8_t {
    CRD_KEY_EXIT = 0,           // Close: the CRT goes off
    CRD_KEY_FAST,               // Held: the roll runs 4 times as fast
    CRD_KEY_BACK,               // Held: the roll goes back
};

struct crd_alloc_t {
    void* (*alloc)(size_t bytes);   // nullptr when there is no room
    void  (*release)(void* p);      // Of either
    // Optional: internal RAM, for what is read on every row; nullptr when it cannot
    // be spared (the engine then takes alloc's)
    void* (*allocFast)(size_t bytes);
};

// What UI_REM::credits() needs from the emulator
struct ui_credits_t {
    const uint8_t* data = nullptr;  // The blob
    int hscale = 1;                 // 2 in the modes whose pixels are half as wide
    // Returns at the start of a frame, the beam just past the bottom of the picture
    void (*waitFrame)() = nullptr;
    // The music, on the machine's own AY: start it (false: no music), a frame
    // of it at a volume of 0-16 (false: none was made, the sound had no room: the song
    // waits), and the machine's sound back as it was
    bool (*musicStart)(const uint8_t* module, uint32_t len, uint32_t clock) = nullptr;
    // For a packed module: inflates the zlib stream src (srcLen bytes) to dst, which is dstLen long,
    // and says whether it came out whole. The emulator's (miniz, as it uses it for its tapes): the
    // engine only needs it if the data have packed music. Without it, there is no music
    bool (*inflate)(const uint8_t* src, uint32_t srcLen, uint8_t* dst, uint32_t dstLen) = nullptr;
    bool (*musicFrame)(uint8_t volume) = nullptr;
    void (*musicStop)() = nullptr;
    // An easter egg: a word (capital letters) that, typed on the last screen once the roll has
    // stopped there, closes the credits with *secretTyped set. Its letters do not close them as
    // other keys do, nor do the shift keys; a wrong one does
    const char* secret = nullptr;
    bool* secretTyped = nullptr;
};

class CreditsEngine {

public:

    // false: the blob is not valid or there is no memory (nothing is left taken)
    bool begin(const uint8_t* blob, const crd_screen_t& screen, uint8_t lang, const crd_alloc_t& mem);

    // A frame: call it right after the vertical sync. The rows prepared last time go
    // to the frame buffer first, top to bottom and faster than the beam (on two cores
    // with split); then the next frame is prepared (the scene moves on, the stars are
    // projected), with the beam away from the window. false once it has closed.
    bool frame();

    // The time, in ticks of 1/50 s, for the next frame: the music's (frames of it made).
    // Never called: each frame is a tick
    void setClock(uint32_t ticks) { extClk = ticks; extSet = true; }

    void key(uint8_t k, bool down);

    // The roll has stopped for good, at its `end`
    bool atEnd() const { return endScroll16 >= 0 && scroll16 == endScroll16; }

    // The screen back as it was, the memory given back
    void end();

    // The music: the module, the clock it is for, and its volume now (0-16:
    // it fades out as the window closes)
    const uint8_t* music(uint32_t& len, uint32_t& clock) const;
    uint8_t volume() const;
    uint32_t musicRawLen() const { return hdr->len_music_raw; }     // Not 0: the music is packed

    uint32_t frames() const { return t; }
    uint32_t ticks() const { return clk; }

    // What the timeline came to: ticks of 1/50 s, to check against the music
    struct Timing { uint32_t length, burst, rollStart, rollEnd, closeAt, holdTicks; int32_t rollRows; float pixelsPerSecond; bool fits; };
    const Timing& timing() const { return tim; }

    // With clockUs: the slowest frame of each scene (open, logo, burst, roll), and in it
    // the rows' part (right after the sync) and the next frame's preparation (the stars
    // and particles), in microseconds
    // last: the frame just drawn, and when it started and ended (clockUs)
    struct Profile { uint32_t worst[4], points[4], rows[4], nextMax[4], last, lastStart, lastEnd, wireEntries, wireNow; bool fastLists, twoCores; };
    const Profile& profile() const { return prof; }

private:

    // What lives in PSRAM and is written as the frames go (the points, the rows' lists) is made
    // of 32 bit words only. On an ESP32 rev1 (the PSRAM cache errata; the workaround is off) byte
    // and halfword stores into PSRAM, in a loop that also reads it, now and then store wrong
    // values (Tape.cpp found it first); word stores do not.
    // A star or a particle, in 1/256 of a unit; kind 1: a particle of the logo
    struct Point { int32_t x, y, z, vx, vy, px, py; uint32_t col, kind; };
    // w pixels of a row from x, colour col: x in bits 0-8, w in 9-16, col in 17-22
    struct Entry { uint32_t xwc; int32_t next; };
    // An item on the strip. Widths are measured once, here: w1, w2 (TEXT: w1 at sx, the
    // style's scale narrowed until it fits; PAIR: both sides); NAMES: each name's in
    // widths[wIdx...]
    struct Layout { int32_t y, stop; uint16_t h; uint8_t cols, rowH; uint16_t colW; int16_t w1, w2; uint8_t sx, pad; uint32_t wIdx; };

    void prepare();
    void advance();
    void introState();
    void decodeRow(const crd_image_t& im, int row, uint8_t* dst) const;
    struct WCam { float c[3], d[3], u[3], f, scale; };
    void slideCam(int i, WCam& w) const;
    bool wproject(const WCam& w, const float* p, float& x, float& y) const;
    void buildWire(int i);
    void wireProject(int part);
    void wireEdges(int part);
    static void wireProjectPart(void* e, int part, int) { ((CreditsEngine*) e)->wireProject(part); }
    static void wireEdgesPart(void* e, int part, int) { ((CreditsEngine*) e)->wireEdges(part); }
    void wireLine(int part, float ax, float ay, float bx, float by, uint8_t col, int fade);
    void wirePlot(int part, int x, int y, int w, uint8_t col);
    void drawRows(int first, int step);
    static void rowsPart(void* e, int first, int step) { ((CreditsEngine*) e)->drawRows(first, step); }
    void buildParticles();
    void composeRow(int y, uint8_t* line);
    void drawFrame(int y, int top, int bot, uint8_t* line);
    void drawLogoRow(int y, uint8_t* line);
    void drawSubtitleRow(int y, uint8_t* line);
    void drawRollRow(int y, uint8_t* line);
    void drawText(uint8_t* line, int x, const uint8_t* s, int n, const crd_style_t& st, int row, int y, int fade);
    int  textWidth(const uint8_t* s, int n, const crd_style_t& st) const;
    void drawImageRow(uint8_t* line, int x, int img, int row, int y, int fade);
    void layoutTimeline();
    void outputRow(int y, const uint8_t* line);

    void layout();
    int  itemHeight(const crd_item_t& it, Layout& l);
    void setScene(uint8_t s);
    void stepScene();
    void stepRoll();
    void stepPoints(int part);
    static void pointsPart(void* e, int part, int) { ((CreditsEngine*) e)->stepPoints(part); }
    void startBurst();
    uint8_t blockColour(int bx, int by) const;
    void plot(int part, int x, int y, uint8_t col, int w);
    void respawnStar(Point& p, bool far, uint32_t& sd);
    uint32_t rnd() { return rndOf(seed); }
    static uint32_t rndOf(uint32_t& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float frnd() { return (rnd() & 0xFFFFFF) * (1.0f / 16777216.0f); }

    const uint8_t* text(uint32_t ref) const;
    const crd_style_t& style(int i) const { return styles[i < hdr->n_styles ? i : 0]; }
    int  fadeLevel(int y) const;

    void* take(size_t bytes);
    void  releaseAll();
    void* blocks[CRD_MAX_BLOCKS];
    int   nblocks;

    const uint8_t* blob;
    const crd_header_t* hdr;
    const crd_style_t* styles;
    const crd_image_t* images;
    const crd_item_t* items;
    const uint8_t* fonts;
    crd_screen_t scr;
    crd_alloc_t mem;
    uint8_t lang;

    int LW, H;                  // The window, in logical pixels and rows
    int X0, Y0;                 // Its frame buffer position

    uint8_t* saved;             // The whole screen as it was
    uint8_t* logoPix;           // The logo, unpacked: its particles and its guns read it all the time
    const crd_slide_t* slides;
    const crd_model_t* models;
    int      nSlides, nModels, badgeSlide;
    float*   wproj;             // The projected vertices of a model: x, y
    uint32_t* wvis;             // Which of its faces look at the camera
    WCam     wcam;              // What the model on show is seen with, and how it fades and how fine it is
    int      wslide, wfade, wlod;
    int8_t*  metrics;           // Per font: 256 x (first column, width)
    Layout*  lay;
    int32_t* widths;            // Of every name of the NAMES items
    int32_t  total;             // Rows of the whole roll
    int      firstItem;         // The first item that reaches the window this frame
    Profile  prof;
    Point*   pts;
    int      npts, nstars;
    int      base[2], alive[2]; // The two halves of the points (one a core): where each
                                // starts, and its points in use (particles go, stars come back)
    uint32_t pseed[2];          // Each half's random numbers
    uint32_t recip[1025];       // FOCAL * 256 / z, for z 1 to ZFAR
    Entry*   ents;
    int      nents[2], entCap, entHalf;   // Each half's lists take their half of ents
    int32_t  head[2][CRD_MAX_H]; // Each half's first entry of each row, -1 none (read on every row: here, not in PSRAM)

    uint32_t t;                 // Frames since the start
    uint32_t clk, extClk;       // Ticks of 1/50 s: the time of what is drawn; the host's clock
    uint32_t dclk;              // Ticks since the last frame
    bool     extSet;
    uint8_t  scene;
    uint32_t sceneT, sceneStart;    // Ticks since the scene began, and when it did
    uint32_t seed;
    Timing   tim;

    // Intro
    uint32_t tMeet, tZoom0, tZoom1, tType, tGlint, tBurst;
    int logoX, logoY;           // Logo's top left, window coordinates, once the camera has got to it
    int scrCX, scrCY;           // The camera's centre on the window: where the logo ends up
    int ch[3][2];               // Each gun's offset
    int flash;                  // Whitening, 0-3
    int glint;                  // Glint's diagonal, -1 none
    int subLen, subX, subY;     // Subtitle
    int typed;                  // Its characters typed
    int subFade;                // Dissolving at the burst, 16 shown
    bool logoOn;                // The guns have started
    int  logoDX, logoDY, logoDW, logoDH;    // The logo now: its place and size on the window
    int32_t logoInv;            // Logo pixels a window pixel, 16.16
    uint8_t slideFade[CRD_MAX_SLIDES];      // 0-16

    // Burst and stars
    float speed;                // Camera speed, units a frame
    float focal;
    int32_t rotC, rotS;         // The starfield's slow turn, cos and sin x 65536
    uint32_t burstT0;           // The frame the logo broke: the turn starts there
    bool  prepared, finished;

    // Roll
    int32_t  scroll16;          // In 1/16 pixel; the roll's row = scroll + window row - H
    int32_t  endScroll16;       // Where it stops for good, -1: it goes round
    int      fadeRows;          // Rows of the fades at the window's edges: none once it has stopped there
    int32_t  rollRate, rollAcc; // 1/16 pixel a tick, 16 bits more; what is left over
    int      holdNext, holdLeft;
    bool     fast, back;
    bool     rolling;

    // Opening and closing
    int openW, openH;           // The CRT's lit area, logical
    bool closing;
    int closeT;
    uint8_t vol;

    uint8_t dim[64];            // A colour at half
    uint8_t white[4][64];       // A colour lifted to a grey level, 0-3
};
