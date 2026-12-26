/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

Copyright (c) 2024-25 Víctor Iborra [Eremus]

Based on code of Retro Virtual Machine by Juan Carlos González Amestoy
https://www.retrovirtualmachine.org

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

#ifndef CRTC_H
#define CRTC_H

#include <stdint.h>

// CRTC 6845 emulation, types 0 (HD6845S / UM6845) and 1 (UM6845R).
//
// The behaviour of both types follows "The Amstrad CPC CRTC Compendium"
// (Logon System, v1.11). Chapter numbers in the comments refer to it.
//
// Timing model: Step() is called with the T-states of the Z80 instruction
// that has just run and processes one CRTC character per microsecond. For
// each character it first draws it and then performs the transition to the
// next one. Every comparison the CRTC makes "at C0=x" is done in the
// transition that leaves character x, so a register written during the
// microsecond of character x (the I/O microsecond of the OUT) is already
// seen by that comparison, as the compendium chronograms show.

// Z80 core and Ports defer the fast path Steps, see lzAcc

#define CRTC_TYPE_0 0
#define CRTC_TYPE_1 1

// Frame phase lock (CRTC::phaseLockStep): the T-state of the frame where the
// picture should start, in the modes paced by the VGA vsync
#define PL_TARGET 1024

class CRTC {

  public:

    typedef void (CRTC::*StepFunc)();

    CRTC();

    void Reset();
    void SetType(uint8_t newType);

    void Step320();
    void Step640();

    uint8_t Read();         // &BF00
    uint8_t ReadStatus();   // &BE00
    void Write(uint8_t value);

    // Redraws the second byte of the last character after an ink or border
    // change, which the GA shows from the middle of the character
    void PenRetro();

    // SNA v3: the CRTC and GA state of the standard header (0xA4, 0xA9-0xB4).
    // Load after the registers: the CRTC runs on its own to that state
    void snaSave(uint8_t* h);
    void snaLoad(const uint8_t* h);

    // Current Step implementation, chosen by screen width in Reset()
    StepFunc Step;

    // Lazy Step. The Z80 core does not call Step for an instruction whose
    // characters would all go by the fast path: it adds them to lzAcc, and
    // Sync() draws the whole pile later in a single fast batch. The fast path
    // has no events, so one batch gives the same result as the separate Steps.
    // The only thing that can tell them apart is when the VRAM is read, so the
    // pile is drawn before: a Step for an I/O access, a write to the VRAM row
    // being displayed (C9, any bank) and the end of the frame.
    int lzAcc;              // Characters of the deferred Steps
    int lzRoom;             // Characters that can still be deferred, -1 to recompute

    // Characters a pile can hold from the present state: the fast path limits
    // (blind frames: up to the next character the Z80 can notice)
    inline int lazyRoom() {
      if (blind) return blindRoom();
      return fastRoom();
    }
    inline int fastRoom() const {
      if (slow) return 0;
      int r = rlimit - hcc - 1;
      const int g = (0x7f - ga_counter) >> 1;
      if (g < r) r = g;
      return r < 0 ? 0 : r;
    }
    inline void Sync() { if (lzAcc) syncLazy(); }
    void syncLazy();
    // Before a write to the VRAM row on display: the pile, and the first k
    // characters of the instruction in progress (Z80_JLS.cpp, syncBeforeWrite)
    void syncWrite(int k, uint16_t address);

    // Runs the CRTC up to an I/O access, for the cycles of the instruction in
    // iCycleCount. When they fit the pile they join it; with draw, the pile is then
    // drawn (the access changes what the CRTC shows or reads its state), without
    // it the pile is left for later (the access only matters at a CRTC event)
    void ioStep(bool draw);
    // Does a write to this Z80 address fall in the VRAM row (C9) being displayed?
    inline bool vramRow(uint16_t address) const { return (address & 0x3800) == vlc_2048; }

    // Blind frames: frames not shown (fast load) run with nothing drawn, and the
    // lazy pile goes on past the CRTC events, up to the next character the Z80
    // can notice: a GA interrupt request or a change of VSYNC (PPI port B). How
    // far that is, a copy of the CRTC works out ahead, event by event
    // (blindRoom); when the pile gets there the CRTC takes the copy's state, the
    // one it would have reached itself, and before then it runs the pile itself,
    // event by event too (blindRun). What changes the CRTC (its registers, the GA
    // mode and interrupt reset, the interrupt acknowledge) catches it up first.
    bool blind;
    void blindStart();      // Before a frame not shown
    void blindEnd();        // After it
    // A pen write: the CRTC drawn up to it, but in a blind frame (only the
    // picture depends on it)
    inline void penStep() { ioStep(!blind); }
    // A GA mode and ROM write (data): the mode is taken at the HSYNC, so only a
    // blind frame catches up, if the mode or the interrupt counter changes
    void modeStep(uint8_t data);
    // Catch up and forget the room (the interrupt acknowledge, blind frames)
    inline void syncAll() { Sync(); lzRoom = -1; }

    uint8_t type;           // CRTC_TYPE_0 or CRTC_TYPE_1

    uint8_t regs[32];
    uint8_t crtcS;          // Selected register

    uint8_t output_VSync;   // VSYNC pin, read through PPI port B bit 0

    uint8_t brdChange;      // Frames left to redraw the border

    // Monitor / frame buffer position
    uint16_t vrealline;
    uint32_t* dest_pixel;
    uint16_t topline;
    uint16_t botline;
    uint16_t bufline;
    int ga_right_limit;
    int ga_cnt_resetpos;

    // CRTC counters
    uint8_t hcc;            // C0: character in the line
    uint8_t vlc;            // C9: raster line in the character row (5 bits)
    uint8_t vcc;            // C4: character row (7 bits)
    uint8_t hsc;            // C3l: HSYNC width counter (4 bits)
    uint8_t vsl;            // C3h: VSYNC width counter (4 bits)
    uint8_t lc;             // C5: vertical adjust line counter (type 1)

    // Frame phase lock (CPCESP::loop, the modes paced by the VGA vsync): the
    // T-state at which the monitor started the picture in this frame and how many
    // times it did, and the T-states to take off the next frame to bring that
    // start near the beginning of the frame
    uint32_t monTopT;
    uint8_t monTops;
    uint32_t phaseLockStep();
    uint32_t plTarget;      // Where the picture should start in the frame (PL_TARGET)

  private:

    uint32_t plTop;         // Phase lock: the previous frame's picture start
    uint32_t plStep;        // and the correction taken off after it
    bool plValid;           // Both are of the previous frame

    // Per character state machine, shared by both Step implementations
    inline void tick();
    template <bool W640> inline void gaEvents();

    void newLine();
    void crtc0Eval(uint8_t c0);
    void crtc0LineEnd();
    void crtc1LineEnd();
    void startFrame();
    void r1Event();
    inline void r0Border();
    inline int deInternal(int c);
    void deRecalc();
    void vsyncEval(bool allow, bool midLine);
    void gaHsyncRise();
    void gaVsyncRise();
    // The monitor syncs on the GA HSYNC falling edge, adv units before a full pulse's
    template <bool W640> inline void gaMonitorSync(int adv);
    // A monitor line starts: its frame buffer row (dest_pixel), black during the
    // GA's VSYNC (gaBlackFrom: from a word of the row to its end)
    template <bool W640> inline void rowStart();
    template <bool W640> inline void monInertia(int t, int drawn);
    template <bool W640> inline void monPosFollow(int p);
    template <bool W640> inline void monSetShift();
    void monRow(int row);
    template <bool W640> void gaBlackFrom(int from);
    inline void updateDE();
    inline void updateRlimit();
    void updateR8();

    void drawCharacter();
    void drawCharacter_noOffset();
    void drawCharacter_640();
    void drawCharacter_noOffset_640();
    void drawHsync320();
    void drawHsync640();

    // HSYNC characters in which nothing happens: only drawn black and counted
    inline int hsyncQuietRoom() const;
    template <bool W640> void hsyncQuiet(int n);

    // Blind frames
    int shadowChars;        // Characters the copy went ahead (blindRoom), -1 for none
    int blindRoom();
    void blindSync();
    template <bool W640> int blindRun(int n, bool stop);
    template <bool W640> inline void blindChar();
    inline bool blindCandidate() const;
    uint16_t blindTop, blindBot;    // topline and botline of the frame

    // Video pointer
    uint16_t mc;            // VMA at the start of the line
    uint16_t mc_next;       // VMA': loaded with VMA when C0=R1 and C9=R9
    uint16_t mc_precalc;    // R12/R13
    uint16_t vlc_2048;      // (C9 & 7) << 11, C9 part of the VRAM address

    // Fast path
    uint8_t rlimit;         // First character a fast batch must stay before, see updateRlimit()
    uint8_t slow;           // Reasons that force the per character path

    // Display enable
    bool output_DE;
    bool hdisp;             // Horizontal display (C0=0 on, C0=R1 off)
    bool vdisp;             // Vertical display (new frame on, C4=R6 off)
    bool r6Final;           // Type 0: R6=0 border on the first line is final
    bool r8Off;             // Type 0: R8 DISPTMG "no output"
    uint8_t deSkew;         // Type 0: R8 DISPTMG skew, 0..2 characters
    // DISPTMG skew (type 0, chapter 19.2): what the GA sees in a character is the
    // CRTC's own display of skew characters before, with the skew in force at that
    // character. The CRTC's own display only changes at C0=0, C0=R1 and C0=R0 (the
    // half character of r0Border), so it is kept as those events in this line and
    // the last one, and deRecalc works the next characters out from them (on a new
    // line, on C0=R1, on an R8 write)
    uint8_t deQn;           // Characters queued in deQ
    bool deQ[2];            // hdisp of the characters after the current one
    uint8_t r1At;           // C0 where C0=R1 came in this line, 255 none
    uint8_t prevR1At;       // and in the last line
    uint8_t prevLen;        // Characters of the last line (its R0 + 1)
    bool prevR0Half;        // Its C0=R0 had the half character of border (type 0, no C0=R1)

    // Syncs
    bool hsyncOn;
    uint8_t hsQuiet;        // HSYNC characters ahead with no event (hsyncQuietRoom)
    bool vsyncOn;
    bool vsMid;             // Type 0: VSYNC started mid line, count from next line
    bool vsBlocked;         // VSYNC protection: C4=R7 already handled
    bool vsAllow;           // Type 0: C0 reached 2 on this line
    uint8_t ev;             // Sync edges for the Gate Array on this character

    // Vertical counting (type 0, chapters 10 to 13)
    bool lastLine;          // C4=R4 and C9=R9 seen on C0=0 or C0=1
    bool adjArm;            // Vertical adjust engaged by default on a last line
    bool adj;               // Vertical adjust (additional lines) active
    bool adjLocked;         // Adjust confirmed on C0=2: C9 counts against R5
    bool adjC4done;         // C4 already incremented once in this adjust
    bool c9mgmt;            // C0 reached 1: C9 is managed on this line
    bool frozenC4done;      // R0=0: the one C4 increment has been done
    bool r0From1;           // R0 taken from 1 to more on C0=1 with C9=R9 (chapter 13.7.2)

    // Vertical counting (type 1)
    bool adjFromC4Zero;     // Adjust started with C4=0: R12/R13 while C4=1
    bool rfdVma;            // RFD: VMA reloaded from R12/R13 on every line (chapter 11.6)
    bool rfdStuck;          // RFD in an even-parity frame: the C9=R9 test on C0=R1 fails
    bool parityEven;        // Frame parity of the IVM C9=R9 test (chapter 11.6.2)
    bool ivmOn;             // R8 holds the IVM mode, for IVM ON/OFF
    bool ivmFixed;          // An IVM ON/OFF fixed the parity in this frame

    uint8_t status;         // Type 1 status register (&BE00)

    // Gate Array / monitor
    int ga_counter;
    uint8_t gaHsDelay;      // Gate Array HSYNC phase counter
    uint8_t reg2_prev;      // R2 at the previous GA HSYNC (monitor model)
    bool reg2Osc;           // R2 moved by 1 or 2 at the previous GA HSYNC too
    int hsreg3ofs;
    uint8_t hsyncc;         // R3l
    uint8_t hsLen;          // Characters of the HSYNC in progress (monitor model)
    bool hsNear;            // That HSYNC started close to the monitor phase
    int8_t hsErr;           // Where that HSYNC started against the monitor phase (half us)
    int16_t hsFar;          // The pull of the last C-HSYNC far from the phase since the
                            // last sync, 1/256 us (monFarPull)
    int16_t monPh;          // Monitor inertia (MON_INERTIA): the picture's HSYNC length
                            // shift as the monitor follows it, 1/256 us
    int16_t monPos;         // the sync position as it follows an R2 switching every line
                            // (the average is drawn), 1/256 us
    int16_t monDrawn;       // the shift drawn (hsreg3ofs), 1/256 us
    int16_t monPrevT;       // The previous line's inputs of both, 1/256 us: the
    int16_t monPrevPos;     // filters take the mean of the last two lines
    int8_t monShift;        // and what it lacks from the one drawn, pixels: the rows
                            // started from now on
    int16_t monPendRow[2];  // The last two rows started (frame buffer, -1 none) and
    int8_t monPendS[2];     // their shifts, applied when the next but one starts
    uint32_t* hsLastDst;    // Second byte of the last HSYNC character drawn (black)
    uint16_t hsLastAddr;    // and its VRAM address, display state and C0
    bool hsLastDE;
    uint8_t hsLastHcc;
    uint32_t* hsPrevDst;    // The same for the HSYNC character before it (R3.JIT)
    uint16_t hsPrevAddr;
    bool hsPrevDE;
    bool hsJit;             // R3.JIT: the HSYNC ends 0.25 us into its last character
    bool draw_offset;
    uint8_t linedone;
    uint8_t monLines;       // Line starts left until the monitor vertical reference
    bool monCand;           // A sync far from the monitor phase is pending
    int monCandDelta;       // Phase correction it would apply

};

#endif
