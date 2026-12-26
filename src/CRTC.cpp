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

#include "CPCESP.h"
#include "CRTC.h"
#include "MemESP.h"
#include "Video.h"
#include "Z80_JLS/z80.h"
#include "cpuESP.h"
#include "OSDMain.h"


// Block reordering: the Xtensa GCC leaves it off at every -O level, and then each
// "if (rare) { ... }" is a taken branch in the common case, about 5 cycles on the
// LX6 (cycle model of the bench). With it on, likely() and
// unlikely() move the rare bodies out of line
#pragma GCC optimize("O3", "reorder-blocks")
#ifndef likely
#define likely(x)   __builtin_expect(!!(x), 1)
#endif
#ifndef unlikely
#define unlikely(x) __builtin_expect(!!(x), 0)
#endif

// Reasons that force the per character path in Step()
// (bit 0x01 was SLOW_DRAWOFS: a line drawn with an odd offset, monitor model.
// The fast path handles the half character at each edge now, see Step320)
#define SLOW_HSYNC   0x02   // HSYNC in progress (C3l counting, GA phases)
#define SLOW_DEPEND  0x04   // Skewed display enable change pending (R8, type 0)

// Sync edges seen by the Gate Array on the current character
#define EV_HS_ON  0x01
#define EV_HS_OFF 0x02
#define EV_VS_ON  0x04

// Monitor horizontal AFC: a sync within this phase error (ga_counter units,
// half characters) locks at once, a farther one waits for the end of the line
#define MON_WINDOW 8

// The GA has taken a new video mode: switch to its pixel LUT (one per mode)
template <bool W640> IRAM_ATTR static inline void remakeLookup() {
  CPCESP::gate_array_chip.selectMode();
}

#define STEP_PROBE
#define STEP_PROBE_FAST
#define STEP_PROBE_TAIL
#define STEP_PROBE_SLOW
#define SP_MARK(f)

// Global pointers for faster access (avoids indirection through class statics)
#define g_look8bpp (CPCESP::gate_array_chip.look8bpp)  // LUT of the present mode
static uint32_t* g_brd = nullptr;  // Pointer to VIDEO::brd
static uint32_t** g_vgabuf = nullptr;  // Cached pointer to gb_buffer_vga32

CRTC::CRTC() {

  type = CRTC_TYPE_0;
  plTarget = PL_TARGET;

  Reset();

}

void CRTC::Reset() {

  regs[0]=63;
  regs[1]=40;
  regs[2]=46;
  regs[3]=0x8e;
  regs[4]=38;
  regs[5]=0;
  regs[6]=25;
  regs[7]=30;
  regs[8]=0;
  regs[9]=7;
  regs[10]=0;
  regs[11]=0;
  regs[12]=0x30;
  regs[13]=0;
  regs[14]=0;
  regs[15]=0;

  for (int i = 16; i < 32; i++) {
    regs[i] = 0;
  }

  crtcS = 0;

  // Counters
  hcc = 0;
  vcc = 0;
  vlc = 0;
  vlc_2048 = 0;
  hsc = 0;
  vsl = 0;
  lc = 0;

  // Video pointer
  mc = mc_next = mc_precalc = (regs[12] & 0x3f) << 8;

  updateRlimit();
  slow = 0;

  // Lazy Step: nothing deferred
  lzAcc = 0;
  lzRoom = -1;

  // Blind frames: off
  blind = false;
  shadowChars = -1;

  hsQuiet = 0;

  // Display enable: border until the first frame starts
  hdisp = true;
  vdisp = false;
  r6Final = false;
  deQn = 0;
  r0From1 = false;
  r1At = 255;
  prevR1At = 255;
  prevLen = 64;
  prevR0Half = false;
  updateR8();

  // Syncs
  hsyncOn = false;
  vsyncOn = false;
  vsMid = false;
  vsBlocked = false;
  vsAllow = false;
  output_VSync = 0;
  ev = 0;

  // Vertical counting
  lastLine = false;
  adjArm = false;
  adj = false;
  adjLocked = false;
  adjC4done = false;
  c9mgmt = false;
  frozenC4done = false;
  adjFromC4Zero = false;
  rfdVma = false;
  rfdStuck = false;
  parityEven = false;
  ivmOn = false;
  ivmFixed = false;

  status = 0;

  // Gate Array / monitor
  hsyncc = 0xe;
  monCand = false;
  monCandDelta = 0;
  hsLen = 0;
  hsNear = true;
  hsFar = 0;
  hsErr = 0;
  monPh = 0;
  monPos = 0;
  monDrawn = 0;
  monPrevT = monPrevPos = 0;
  monShift = 0;
  monPendRow[0] = monPendRow[1] = -1;
  monPendS[0] = monPendS[1] = 0;
  hsLastDst = nullptr;
  hsPrevDst = nullptr;
  hsJit = false;
  hsreg3ofs = -4;
  ga_counter = 0;
  gaHsDelay = 0;
  reg2_prev = 46;
  reg2Osc = false;
  draw_offset = false;
  linedone = 0;
  monLines = 0;
  monTopT = 0;
  monTops = 0;
  plValid = false;

  vrealline = 0;
  dest_pixel = nullptr;
  brdChange = 2;

  updateDE();

  // TO DO: change this to set according to the video mode
  switch (OSD::scrW) {
  case 400:
      topline = TOPLINE_400x300;
      botline = BOTLINE_400x300;
      bufline = BUFLINE_400x300;
      break;
    default:
      topline = TOPLINE_384x288;
      botline = BOTLINE_384x288;
      bufline = BUFLINE_384x288;
  }

  // Initialize global pointers
  g_brd = &VIDEO::brd;
  g_vgabuf = VIDEO::gb_buffer_vga32;

  Step = &CRTC::Step320;

  // Width of the frame buffer line (words: 4 px; ga_counter units are one word
  // at 320, two at 640) and where the GA counter restarts after the HSYNC, which
  // sets where the picture falls in it. Every mode draws its whole line
  ga_right_limit = 96;
  ga_cnt_resetpos = -14;

  switch (OSD::scrW) {
  case 384:
    // 48 us: 32 px of border each side with the standard R2
    ga_right_limit = 96;  // 384 pixels
    ga_cnt_resetpos = -14;
    Step = &CRTC::Step320;
    break;
  case 400:
    // 50 us, half a microsecond (2 GA units) more each side than the 384 one. The
    // last word is never drawn and stays black: on the left the standard R2 puts
    // the GA's HSYNC black in the first 4 px, so the picture is symmetric
    ga_right_limit = 99;  // 396 of the 400 pixels
    ga_cnt_resetpos = -12;
    Step = &CRTC::Step320;
    break;
  case 720:
    // The whole line, 45 us centred on the 768 window's 48 (1.5 us, 3 GA units,
    // in from each side): 40 px of border each side with the standard R2
    ga_right_limit = 180; // 720 pixels
    ga_cnt_resetpos = -17;
    Step = &CRTC::Step640;
    break;
  case 768:
    ga_right_limit = 192; // 768 pixels
    ga_cnt_resetpos = -14;
    Step = &CRTC::Step640;
    break;
  }

}

void CRTC::SetType(uint8_t newType) {

  type = newType ? CRTC_TYPE_1 : CRTC_TYPE_0;

  updateR8();
  deRecalc();

}

//=======================================================================================
// REGISTER ACCESS
//=======================================================================================

IRAM_ATTR void CRTC::Write(uint8_t value) {

  int a = crtcS;

  if (a > 15) return;

  // The quiet HSYNC characters and the room of the lazy pile were counted with
  // the old registers (snapshots write them directly, not through ioStep)
  hsQuiet = 0;
  lzRoom = -1;

  if (a < 10) brdChange = 2;

  switch(a) {

    case 0:
    case 1:
    case 2:

      // Type 0, R0 from 1 to more on C0=1 with C9=R9: the C0=R0 test of this
      // character is done with the old 1, the C0 increment with the new value.
      // C4 goes on from C0=2 without C0 or C9 going back to 0 (chapter 13.7.2)
      if (a == 0 && type == CRTC_TYPE_0 && regs[0] == 1 && value > 1 && hcc == 1 && vlc == regs[9]) r0From1 = true;

      regs[a] = value;

      updateRlimit();

      // R2.JIT: R2 written with C0 on the microsecond of C0. The comparison
      // for this character has already been done with the old value, but the
      // HSYNC still starts, slightly late (chapter 14.7.1)
      if (a == 2 && !hsyncOn && hcc == value && (regs[3] & 0x0f)) {
        hsyncOn = true;
        hsc = 0;
        hsLen = 0;
        slow |= SLOW_HSYNC;
        gaHsyncRise();
      }

      break;

    case 3: {

      regs[3] = value;
      hsyncc = regs[3] & 0x0f;

      // R3.JIT: R3l written with the current C3l stops the HSYNC. On type 1,
      // R3l=0 cancels a HSYNC in progress (chapters 14.5.2 and 14.5.4). The
      // HSYNC ends on the next transition. On a real CRTC R3.JIT ends it 0.25 us
      // into this character, its normal end plus a quarter (14.5.1), but on its
      // first us with 0 at once (14.5.4): the GA black and the monitor take the
      // other 0.75 us back at the end (hsJit)
      if (hsyncOn && (hsyncc == hsc || (type == CRTC_TYPE_1 && !hsyncc))) {
        hsJit = hsyncc == hsc && hsc;
        hsc = (hsyncc - 1) & 0x0f;
      }

      break;

    }

    case 4:
      regs[4] = value & 0x7f;
      break;

    case 5:
      // Type 1, R5 going from 0 to another value on C0=R0: Rupture For Dummies
      // (chapter 11.6). VMA takes R12/R13 at the start of every line until the
      // C9=R9 test on C0=R1 passes, and in a frame of even parity it never
      // passes, so the address can change on every line.
      // Assumption, not in the compendium: after an IVM ON/OFF in the same frame
      // the update triggers it on any C0. DSC 4 (Logon, 2025) pulses R5 on C0=10
      // right after its IVM ON/OFF and shows its picture this way on a real
      // CRTC 1, while Pinball Dreams sets R5 near C0=R0 for the vertical adjust
      // and must not trigger it
      if (type == CRTC_TYPE_1 && !regs[5] && (value & 0x1f) && (hcc == regs[0] || ivmFixed)) {
        rfdVma = true;
        rfdStuck = parityEven;
      }
      regs[5] = value & 0x1f;
      break;

    case 6:

      regs[6] = value & 0x7f;

      // C4=R6 is considered immediately (chapter 18.2)
      if (type == CRTC_TYPE_0 && !vcc && !vlc && !r6Final) {
        // Type 0, first line of the frame: R6=0 is a conflict that can still
        // be cancelled until C0 reaches R1 (chapter 18.3.2)
        vdisp = (regs[6] != 0);
      } else if (vcc == regs[6]) {
        vdisp = false;
      }

      updateDE();

      break;

    case 7:

      regs[7] = value & 0x7f;

      // R7.JIT: C4=R7 is evaluated on any C0 (chapter 16.4). An update during
      // VSYNC is ignored (chapter 16.3). Type 0 blocks the VSYNC if R7 reaches
      // C4 on C0<2.
      if (!vsyncOn) vsyncEval(type != CRTC_TYPE_0 || hcc >= 2, true);

      break;

    case 8:
      // IVM ON/OFF with an odd R9 sets an even frame parity (chapter 11.6.2)
      if (ivmOn && (value & 3) != 3 && (regs[9] & 1)) parityEven = ivmFixed = true;
      ivmOn = ((value & 3) == 3);
      regs[8] = value;
      updateR8();
      // The skew counts from now on, also for the characters already behind
      // (chapter 19.2.5: the border byte between two lines combined or cancelled)
      deRecalc();
      break;

    case 9:
      regs[9] = value & 0x1f;
      break;

    case 10:
      regs[10] = value & 0x7f;
      break;

    case 11:
      regs[11] = value & 0x1f;
      break;

    case 12:
    case 13:

      regs[a] = (a == 12) ? (value & 0x3f) : value;
      mc_precalc = (regs[12] << 8) | regs[13];

      // Type 1 reloads VMA from R12/R13 on C0=0 while C4=0, late enough to
      // take an update made on that very microsecond (chapter 20.3.2)
      if (type == CRTC_TYPE_1 && !hcc && (!vcc || rfdVma || (adj && adjFromC4Zero && vcc == 1)))
        mc = mc_precalc;

      break;

    case 14:
      regs[14] = value & 0x3f;
      break;

    default:
      regs[a] = value;
      break;

  }

}

// &BF00 (chapter 21.2)
IRAM_ATTR uint8_t CRTC::Read() {

  uint8_t r = crtcS;

  if (type == CRTC_TYPE_0)
    return (r >= 12 && r <= 17) ? regs[r] : 0;

  if (r >= 14 && r <= 17) return regs[r];

  return (r == 31) ? 0xff : 0;

}

// &BE00 (chapter 21.3)
IRAM_ATTR uint8_t CRTC::ReadStatus() {

  // Type 1: bit 5 = BORDER R6 state, evaluated on C0=R0
  if (type == CRTC_TYPE_1) return status;

  // Type 0 has no status register
  return 0xff;

}

//=======================================================================================
// CRTC STATE MACHINE
//=======================================================================================

void CRTC::updateR8() {

  if (type == CRTC_TYPE_0) {
    // DISPTMG skew (chapter 19.2): 1 or 2 characters, 3 = no output
    uint8_t s = (regs[8] >> 4) & 0x03;
    r8Off = (s == 3);
    deSkew = r8Off ? 0 : s;
  } else {
    r8Off = false;
    deSkew = 0;
  }

}

IRAM_ATTR inline void CRTC::updateDE() {

  // Type 1 shows BORDER while R6=0, whatever C4 is (chapter 18.2.3)
  output_DE = hdisp && vdisp && !r8Off && !(type == CRTC_TYPE_1 && !regs[6]);

}

IRAM_ATTR void CRTC::startFrame() {

  vcc = 0;
  vlc = 0;
  lc = 0;

  lastLine = false;
  adjArm = false;
  adj = false;
  adjLocked = false;
  adjC4done = false;
  adjFromC4Zero = false;

  // Type 1: an RFD lasts until the frame ends, and the IVM frame parity
  // switches on every new frame while R9 is odd (chapter 11.6.1)
  rfdVma = false;
  rfdStuck = false;
  ivmFixed = false;
  if (regs[9] & 1) parityEven = !parityEven;

  // Type 0 loads VMA' and VMA, type 1 only VMA (chapter 17.4)
  mc = mc_precalc;
  if (type == CRTC_TYPE_0) mc_next = mc_precalc;

}

// Type 0 samples its vertical state at the end of C0=0, 1 and 2 (chapter 13.2.1)
IRAM_ATTR void CRTC::crtc0Eval(uint8_t c0) {

  switch (c0) {

    case 0:

      if (!adj) {
        lastLine = (vcc == regs[4] && vlc == regs[9]);
        // A last line engages the vertical adjust by default
        if (lastLine) adjArm = true;
      }

      break;

    case 1:

      c9mgmt = true;
      frozenC4done = false;

      if (!adj) {
        bool ll = (vcc == regs[4] && vlc == regs[9]);
        if (lastLine && !ll) {
          // R4 or R9 changed on C0=1 of a last line: this line becomes the
          // first additional line (chapter 10.3.1.2)
          lastLine = false;
          adjArm = false;
          adj = true;
          adjLocked = false;
        } else if (ll) {
          lastLine = true;
          adjArm = true;
        }
      }

      // R0 enlarged from 1 on this C0=1 with C9=R9 (Write): C4 overflows from
      // C0=2, C9 stays. On the last line of the frame (C4=R4) the additional
      // lines stay on, C9 counting up to R5 (13.7.2.2); otherwise that is all
      // (13.7.2.1), the line ends with the C9=R9 of any line
      if (r0From1) {
        r0From1 = false;
        const bool last = (vcc == regs[4]);
        vcc = (vcc + 1) & 0x7f;
        if (last) {
          lastLine = false;
          adjArm = false;
          adj = true;
          adjLocked = true;
          adjC4done = true;
        }
      }

      break;

    case 2:

      // C4=R7 can start a VSYNC on the next C0=0 (chapter 13.2.2)
      vsAllow = true;

      if (adjArm) {
        // The default adjust is dropped if there are no additional lines,
        // otherwise it is confirmed and C9 counts against R5
        adjArm = false;
        if (!(lastLine && !regs[5])) {
          adj = true;
          adjLocked = true;
          lastLine = false;
        }
      } else if (adj) {
        adjLocked = true;
      }

      break;

  }

}

// Type 0: counters for the new line (chapters 10.3.1, 11.2.2, 12.2, 13.2)
IRAM_ATTR void CRTC::crtc0LineEnd() {

  bool frame = false;

  if (!c9mgmt) {

    // C0 did not reach 1 (R0=0): C9 is frozen, C4 moves only once
    if (!frozenC4done) {
      frozenC4done = true;
      if (vlc == regs[9]) {
        vcc = (vcc + 1) & 0x7f;
        if (lastLine) {
          lastLine = false;
          adjArm = false;
          adj = true;
          adjLocked = false;
          adjC4done = true;
        }
      }
    }

  } else {

    // C0 did not reach 2: the default adjust stays engaged, even with R5=0
    if (adjArm) {
      adjArm = false;
      adj = true;
      adjLocked = false;
      lastLine = false;
    }

    if (adj) {

      if (!adjC4done && vcc == regs[4] && vlc == regs[9]) {
        // End of the last row: C4 goes past R4, once. The new C9 is 0, so an
        // adjust confirmed on C0=2 whose R5 went to 0 later in the line has
        // already reached R5 and the next line is a new frame (chapter 13.2.4;
        // One Screen Colonies 4, the clouds at the top of the parallax)
        if (adjLocked && !regs[5]) frame = true;
        else {
          vlc = 0;
          vcc = (vcc + 1) & 0x7f;
          adjC4done = true;
        }
      } else if (adjLocked && vcc == regs[4]) {
        // Still on the last row (R9 changed on it): C9 counts against R9
        if (vlc == regs[9]) {
          vlc = 0;
          vcc = (vcc + 1) & 0x7f;
        } else vlc = (vlc + 1) & 0x1f;
      } else {
        // Additional lines: C9 is no longer zeroed by R9, the adjust ends when
        // the new C9 reaches R5 (with R0<2 the unconfirmed adjust still wraps C9 on R9)
        uint8_t nv = (!adjLocked && vlc == regs[9]) ? 0 : ((vlc + 1) & 0x1f);
        if (nv == regs[5]) frame = true; else vlc = nv;
      }

    } else if (lastLine) {

      frame = true;

    } else if (vlc == regs[9]) {

      vlc = 0;
      vcc = (vcc + 1) & 0x7f;

    } else vlc = (vlc + 1) & 0x1f;

  }

  c9mgmt = false;

  if (frame) startFrame(); else mc = mc_next;

}

// Type 1: counters for the new line (chapters 10.3.2, 11.2.4, 11.3.2, 12.3)
IRAM_ATTR void CRTC::crtc1LineEnd() {

  bool c9eq = (vlc == regs[9]);

  if (adj) {

    // C5 counts the additional lines, C4 moves on every C9=R9
    lc = (lc + 1) & 0x1f;

    if (regs[5] && lc == regs[5]) {
      startFrame();
    } else if (c9eq) {
      vlc = 0;
      // With R5 set to 0 during the adjust the state is never left, but C4
      // still goes to 0 on C4=R4 (chapter 11.3.2)
      vcc = (!regs[5] && vcc == regs[4]) ? 0 : ((vcc + 1) & 0x7f);
    } else vlc = (vlc + 1) & 0x1f;

  } else if (c9eq) {

    vlc = 0;

    if (vcc == regs[4]) {
      if (regs[5]) {
        adj = true;
        lc = 0;
        adjFromC4Zero = !vcc;
        vcc = (vcc + 1) & 0x7f;
      } else startFrame();
    } else vcc = (vcc + 1) & 0x7f;

  } else vlc = (vlc + 1) & 0x1f;

  // VMA is loaded from R12/R13 on every line while C4=0 (chapter 20.3.2),
  // and while C4=1 if the adjust started from C4=0 (chapter 11.2.4), or after
  // an RFD (chapter 11.6). With R1>R0, C9=R9 alone ends the RFD state
  if (rfdVma && c9eq && !rfdStuck && regs[1] > regs[0]) rfdVma = false;
  if (!vcc || rfdVma || (adj && adjFromC4Zero && vcc == 1)) mc = mc_precalc; else mc = mc_next;

}

#define MON_FIRST_LINE 20   // Monitor lines shown (rowStart), the rest of the
#define MON_LAST_LINE 304   // window is always black

// From the VSYNC start the GA shows black for 26 lines (V26, chapter 16.2.1). The
// rows in it are cleared once and left alone (dest_pixel nullptr): nothing per
// character. A row that starts with V26 at 1 is not: its line ends with the 26th
// HSYNC, whose end stops the black, and what comes before that is the HSYNC's own
// black. Without it the lines between the VSYNC and the top of the picture showed
// what the program does in the VSYNC (VSYNC FLASH: a colour change at the bottom)
template <bool W640> IRAM_ATTR inline void CRTC::rowStart() {
  if ((vrealline >= topline) && (vrealline < botline)) {
    dest_pixel = &g_vgabuf[vrealline - bufline][0];
    #ifdef MON_INERTIA
    monRow(vrealline - bufline);
    #endif
    // Nor the row that starts on the line before the monitor restarts the
    // picture (monLines 1): the restart cuts it (newLine), and with two VSYNCs
    // in a frame (Usagi Yojimbo) it is the first row of the play area, drawn by
    // the next pass, that the black would have blanked until then
    // And the first and last two rows of the window (monitor lines 18, 19, 304
    // and 305): a 312 line frame has 286 lines between the GA's 26 black ones,
    // from line 18 of the window to 303, so the last two are the start of the
    // next VSYNC's black. Always black, and the top two too so the picture stays
    // centred: the window shows 284 lines (a CTM shows some 272 of them)
    if (unlikely(vrealline < MON_FIRST_LINE || vrealline >= MON_LAST_LINE) || (unlikely(CPCESP::vsync > 1) && monLines != 1)) {
      gaBlackFrom<W640>(0);
      dest_pixel = nullptr;
    }
  } else {
    dest_pixel = nullptr;
    #ifdef MON_INERTIA
    monRow(-1);
    #endif
  }
}

// The pull of a C-HSYNC far from the monitor phase, which does not sync it
// (1/256 us, right if positive):
// - One in the middle of the line, 24 to 32.6 us after the sync, pulls left,
//   by its width past its first 13/16 us (shorter ones it hardly sees) and by
//   its distance to 32.6 us: 8/153 of a 1/256 us per half us and per 1/16 us,
//   at most 3/4 us. Fitted on Amspirit's grabs of Shaker AY, which match the
//   real-CPC photos: a pulse 29 us after the sync moves the picture 12 pixels
//   M2 left with 4 us of C-HSYNC, 8 with 3.1 and 6 with 2.3.
// - Any other, half a us right. One Screen Colonies has its mode change pulse
//   35 us after the sync and gives R3=5 (half a us right) to the lines without
//   it, with a 4 us pulse (scroller part) and with a 2 us one (astronaut): the
//   width does not count there. The same when the sync moves with R2 while the
//   monitor locks to it (PHX, One Screen Colonies scroller).
IRAM_ATTR static inline int monFarPull(int err, int len4) {
  const int at = err & 127;                     // Half us after the sync
  if (at < 48 || 10 * at >= 652) return 128;
  // C-HSYNC, 1/16 us: from the 3rd us of the HSYNC (len4 in quarter us) to
  // at most 4 us (chapter 14.4)
  const int w = len4 >= 24 ? 64 : (len4 - 8) * 4 + 1;
  const int p = (w - 13) * (10 * at - 652) * 8 / 153;
  return p < -192 ? -192 : p;
}

#ifdef MON_INERTIA
// Monitor inertia, at the end of an HSYNC the monitor syncs on: the picture
// shift `t` (1/256 us: half a us per us the HSYNC lacks, and the pull of the
// far pulses since the last sync, hsFar) is drawn at once to the nearest half
// us (`drawn`), but the monitor's PLL moves 3/8 of the way there per line (as
// the box edges in Shakerland's AY photos of a real CPC). The row is moved by
// the difference (monRow): a short HSYNC on one line (Total Eclipse, R3=5)
// gives a ripple over 3 or 4 lines instead of a jagged half a us. Both causes
// go through the same filter: One Screen Colonies gives R3=5 to the lines
// without the far pulse so that every line moves the same, and its picture
// stays straight. The filter takes the mean of this line and the one before:
// what switches every line (R3 or R3.JIT in Logon's 1 pixel mode 1 scroll)
// gives a straight picture at the mean
template <bool W640> IRAM_ATTR inline void CRTC::monInertia(int t, int drawn) {
  const int e = ((t + monPrevT) >> 1) - monPh;
  monPrevT = t;
  monPh += (e * 3 + (e >= 0 ? 4 : -4)) / 8;
  monDrawn = drawn;
  monSetShift<W640>();
  // With the GA HSYNC over, its fall has already started the row this sync
  // shifts (rowStart): that row's shift. Otherwise the C-HSYNC ends it now
  // (gaMonitorSync below) and the row it starts takes monShift
  if (!(gaHsDelay && (CPCESP::controlLines & kRVMCPCGAHSync)) && monPendRow[1] >= 0)
    monPendS[1] = monShift;
}

// The same filter for the sync position when R2 switches every line: the
// average of the two is drawn, `p` is where this line's sync is from it (1/256
// us, right if positive). With the mean of two lines the switching itself
// only its start and end move the picture. Called before the row the sync
// starts (rowStart), whether monInertia comes before it (C-HSYNC of 3 to 5
// characters) or after
template <bool W640> IRAM_ATTR inline void CRTC::monPosFollow(int p) {
  const int e = ((p + monPrevPos) >> 1) - monPos;
  monPrevPos = p;
  monPos += (e * 3 + (e >= 0 ? 4 : -4)) / 8;
  monSetShift<W640>();
}

// What the monitor lacks from the picture drawn, in pixels: 16 per us at
// 720/768, 8 at 384/400
template <bool W640> IRAM_ATTR inline void CRTC::monSetShift() {
  const int d = monPh + monPos - monDrawn;
  int s = W640 ? (d + (d >= 0 ? 8 : -8)) / 16 : (d + (d >= 0 ? 16 : -16)) / 32;
  if (s > 16) s = 16; else if (s < -16) s = -16;
  monShift = s;
}

// Moves a frame buffer row s pixels, right if positive; what comes in is a copy
// of the edge pixel. Pixels are bytes, four to a word in the order 2 3 0 1: with
// the halves swapped (nat) a word has them in order, and a shift by bytes across
// two neighbouring words moves them. Two pixels (b 16, the 1/8 us steps of
// Logon's scroll at 720/768) need no swapping: a word takes a half of each
// neighbour as they are stored. The edge words are done apart, so the loops
// have no bound checks
IRAM_ATTR __attribute__((noinline)) static void shiftRow(uint32_t* row, int words, int s) {
  auto nat = [](uint32_t v) { return (v >> 16) | (v << 16); };   // Its own inverse
  if (s > 0) {
    const int q = s >> 2, b = (s & 3) << 3;
    const uint32_t fill = (nat(row[0]) & 0xff) * 0x01010101u;
    int w = words - 1;
    if (b == 16) {
      for (; w > q; w--) row[w] = (row[w - q - 1] << 16) | (row[w - q] >> 16);
      row[w--] = (fill << 16) | (row[0] >> 16);
    } else if (b) {
      for (; w > q; w--) row[w] = nat((nat(row[w - q]) << b) | (nat(row[w - q - 1]) >> (32 - b)));
      row[w--] = nat((nat(row[0]) << b) | (fill >> (32 - b)));
    } else {
      for (; w >= q; w--) row[w] = row[w - q];
    }
    for (; w >= 0; w--) row[w] = fill;
  } else if (s < 0) {
    s = -s;
    const int q = s >> 2, b = (s & 3) << 3;
    const uint32_t fill = (nat(row[words - 1]) >> 24) * 0x01010101u;
    const int last = words - 1 - q;   // Takes the last word of the row
    int w = 0;
    if (b == 16) {
      for (; w < last; w++) row[w] = (row[w + q] << 16) | (row[w + q + 1] >> 16);
      row[w++] = (row[words - 1] << 16) | (fill >> 16);
    } else if (b) {
      for (; w < last; w++) row[w] = nat((nat(row[w + q]) >> b) | (nat(row[w + q + 1]) << (32 - b)));
      row[w++] = nat((nat(row[words - 1]) >> b) | (fill << (32 - b)));
    } else {
      for (; w <= last; w++) row[w] = row[w + q];
    }
    for (; w < words; w++) row[w] = fill;
  }
}

// The shift each frame buffer row has in it now
static int8_t monApplied[320];

// A row starts (-1: none in the frame buffer). The row started two before is
// drawn whole now (the end of an HSYNC still writes in the row it ends, a line
// on: hsLastDst): it takes its shift. The new one gets back where it is drawn:
// the border is only redrawn when it changes, so what the last frame moved
// would stay moved
IRAM_ATTR __attribute__((noinline)) void CRTC::monRow(int row) {
  if (monPendS[0]) {
    shiftRow(g_vgabuf[monPendRow[0]], ga_right_limit, monPendS[0]);
    monApplied[monPendRow[0]] = monPendS[0];
  }
  monPendRow[0] = monPendRow[1];
  monPendS[0] = monPendS[1];
  monPendRow[1] = row;
  monPendS[1] = 0;
  if (row < 0) return;
  if (monApplied[row]) {
    shiftRow(g_vgabuf[row], ga_right_limit, -monApplied[row]);
    monApplied[row] = 0;
  }
  monPendS[1] = monShift;
}
#endif

// Black from word `from` of the row to its end, as the drawing functions bound it
template <bool W640> IRAM_ATTR void CRTC::gaBlackFrom(int from) {
  const uint32_t black = VIDEO::border32[0x14];
  const int end = ga_right_limit;
  for (int i = from < 0 ? 0 : from; i < end; i++) dest_pixel[i] = black;
}

// C0 goes back to 0
IRAM_ATTR void CRTC::newLine() {

  if (type == CRTC_TYPE_0) r0Border();
  prevLen = regs[0] + 1;
  prevR1At = r1At;
  prevR0Half = (type == CRTC_TYPE_0 && r1At == 255);
  r1At = 255;

  linedone = 0;

  // The last sync of the line was far from the monitor phase: lock to it now
  if (monCand) {
    monCand = false;
    ga_counter += monCandDelta;
    // That far pulse was the new sync, not one pulling the monitor between
    // two (monFarPull): the next line half a us right, as before
    hsFar = 128;
    if (ga_counter >= 0x80) {
      // The phase jumped forward past the end of the monitor line: the monitor
      // retraces there, so that line counts like any other GA line wrap. Not
      // counting it lost a line whenever a far sync pulled the phase across the
      // wrap (One Screen Colonies scroller: the logo went up one line)
      ga_counter -= 0x80;
      if (!linedone) {
        vrealline++;
        if (Step == &CRTC::Step640) rowStart<true>(); else rowStart<false>();
        linedone++;
      }
    }
    draw_offset = (ga_counter & 0x01) || (hsreg3ofs != -4);
  }

  // Monitor vertical reference, counted on line starts so it does not move
  // with the HSYNC width: with R3<6 the GA line advance comes later in the
  // line and an HSYNC based reference makes the picture jump one line
  if (monLines && !--monLines) {
    // A border redraw request lasts whole monitor frames: a VSYNC moved in the
    // middle of a frame (R7 rewritten, M5VIEW) must not use it up on a few
    // lines, or the old picture stays in the border
    if (brdChange && vrealline >= botline) brdChange--;
    vrealline = 0;
    // The beam is going back up: the rest of this line no longer lands on the
    // row it was drawing. With two VSYNCs in a frame (Usagi Yojimbo) the second
    // one restarts the picture half way through the screen, and the rest of that
    // line blanked the first row of the play area until it was redrawn
    dest_pixel = (vrealline >= topline && vrealline < botline) ? &g_vgabuf[vrealline - bufline][0] : nullptr;
    // For the frame phase lock: when, timed as an interrupt is (gaRaiseInt)
    monTopT = CPU::tstates - ((Z80::iCycleCount - 1) << 2);
    monTops++;
  }

  if (type == CRTC_TYPE_0) crtc0LineEnd(); else crtc1LineEnd();

  // Only C9 bits 0-2 take part in the VRAM address (chapter 20.2)
  vlc_2048 = (vlc & 7) << 11;

  // Display enable (chapters 17, 18 and 19.2)
  deRecalc();

  if (!vcc && !vlc) {
    vdisp = true;
    r6Final = false;
  }
  if (vcc == regs[6]) vdisp = false;

  // Type 1 status: BORDER R6 state for the new line (chapter 21.3.3)
  if (type == CRTC_TYPE_1 && !vlc) {
    if (vcc == regs[6]) status = 0x20;
    else if (!vcc) status = 0;
  }

  // VSYNC width: R3h on type 0 (0 = 16 lines), always 16 on type 1
  if (vsyncOn) {
    if (vsMid) {
      // Type 0 VSYNC started mid line: the counter starts on this line
      vsMid = false;
    } else {
      vsl = (vsl + 1) & 0x0f;
      if (vsl == (type == CRTC_TYPE_0 ? (regs[3] >> 4) : 0)) {
        vsyncOn = false;
        output_VSync = 0;
      }
    }
  }

  // C4 may have changed. Type 0 only starts a VSYNC here if C0 reached 2 on
  // the previous line (chapter 16.4.1.2)
  vsyncEval(type != CRTC_TYPE_0 || vsAllow, false);
  vsAllow = false;

  updateDE();

}

// VSYNC condition C4=R7 (chapter 16)
IRAM_ATTR void CRTC::vsyncEval(bool allow, bool fromWrite) {

  // The protection is lifted when C4=R7 stops being true
  if (vcc != regs[7]) {
    vsBlocked = false;
    return;
  }

  // No new VSYNC during a VSYNC. If C4=R7 became true again during it, the
  // VSYNC restarts when it ends
  if (vsBlocked || vsyncOn) return;

  vsBlocked = true;

  if (!allow) return;   // Type 0 blocked VSYNC

  vsyncOn = true;
  vsl = 0;
  output_VSync = 1;

  if (fromWrite) {
    // Mid line start. Type 0 counts the lines from the next one, type 1
    // counts this one as the first (chapters 16.4.1.1 and 16.4.2)
    vsMid = (type == CRTC_TYPE_0);
    gaVsyncRise();
  } else {
    vsMid = false;
    ev |= EV_VS_ON;
  }

}

// The CRTC's own display in character c of this line, or of the last one for c < 0
// (counted back from its end): 0 off, 1 on, 2 its C0=R0 half character of border
IRAM_ATTR inline int CRTC::deInternal(int c) {

  if (c >= 0) return r1At <= c ? 0 : 1;
  c += prevLen;
  if (c < 0) return 1;      // Lines shorter than the skew (R0=0, skew 2)
  if (prevR1At <= c) return 0;
  return (c == prevLen - 1 && prevR0Half) ? 2 : 1;

}

// hdisp of the character about to be drawn (C0) and the two after it, with the
// skew in force: the CRTC's display skew characters before; the half character of
// C0=R0 comes as a whole character of border then (chapter 19.2.4). What is not
// the same for the three goes to the queue tick takes it from
IRAM_ATTR void CRTC::deRecalc() {

  const int s = deSkew;

  // No skew (type 1, and type 0 nearly always): the CRTC's own display, which only
  // changes on the events that call this, so nothing to queue
  if (!s) {
    hdisp = r1At > hcc;
    if (deQn) {
      deQn = 0;
      slow &= ~SLOW_DEPEND;
    }
    updateDE();
    return;
  }

  bool o[3];
  for (int k = 0; k < 3; k++) {
    const int v = deInternal(hcc + k - s);
    o[k] = s ? v == 1 : v != 0;
  }

  hdisp = o[0];
  if (o[1] != o[0] || o[2] != o[1]) {
    deQ[0] = o[1];
    deQ[1] = o[2];
    deQn = 2;
    slow |= SLOW_DEPEND;
  } else if (deQn) {
    deQn = 0;
    slow &= ~SLOW_DEPEND;
  }
  updateDE();

}

// C0 reaches R0 with no C0=R1 in the line (R1 > R0), type 0 (chapters 17.6.2 and
// 19.2.4): C0=R0 stands for C0=R1. With no skew the CRTC, ahead of the GA, sends
// BORDER half a microsecond after C0=R0 and lifts it on the next character: the
// second byte of the character C0=R0, just drawn, is border. With a DISPTMG skew
// the border comes as C0=R1's would, the skew's characters later: the character
// C0=skew-1 of the next line, before the display the skew brings back at C0=skew
IRAM_ATTR inline void CRTC::r0Border() {

  // With a skew it is a whole character, later: deRecalc, from prevR0Half
  if (r1At != 255 || deSkew || r8Off) return;

  if (!dest_pixel || hsyncOn || !output_DE) return;
  const uint32_t brd = *g_brd;
  if (Step == &CRTC::Step640) {
    const int cnt = ((ga_counter + hsreg3ofs) << 1) + 2;
    if (cnt >= 0 && cnt + 1 < ga_right_limit) { dest_pixel[cnt] = brd; dest_pixel[cnt + 1] = brd; }
  } else {
    const int cnt = ga_counter + hsreg3ofs + 1;
    if (cnt >= 0 && cnt < ga_right_limit) dest_pixel[cnt] = brd;
  }

}

// C0 reaches R1
IRAM_ATTR void CRTC::r1Event() {

  r1At = hcc;
  deRecalc();

  // VMA' is loaded with VMA on the last line of a character row (chapter 17.1).
  // After an RFD in an even-parity frame this test fails: VMA' keeps its value
  // and VMA stays on R12/R13 (chapter 11.6.1)
  if (vlc == regs[9] && !rfdStuck) {
    mc_next = (mc + hcc) & 0x3fff;
    rfdVma = false;
  }

  // Type 0: R6=0 on the first line becomes final on C0=R1 (chapter 18.3.2)
  if (type == CRTC_TYPE_0 && !vcc && !vlc && !regs[6]) r6Final = true;

  updateDE();

}

// The fast path may draw a batch of characters in one go as long as C0 does not
// meet R0, R1 or R2 inside it: those are the only comparisons that change what
// the CRTC does. So the limit is the nearest of them still ahead of C0, and not
// the smallest of the three: once C0 is past R1 and R2 the rest of the line (the
// border and the retrace) has nothing to decide and can go in batches too. R1
// and R2 act when C0 becomes equal to them, R0 when C0 leaves it, hence the
// different comparisons. 255 when none is ahead.
IRAM_ATTR inline void CRTC::updateRlimit() {

  uint8_t r = 255;
  if (regs[0] >= hcc && regs[0] < r) r = regs[0];
  if (regs[1] > hcc && regs[1] < r) r = regs[1];
  if (regs[2] > hcc && regs[2] < r) r = regs[2];
  rlimit = r;

}

// Transition from the current character to the next one
IRAM_ATTR inline void CRTC::tick() {

  // Display enable of the next character, as deRecalc queued it (R8 skew)
  if (unlikely(deQn)) {
    hdisp = deQ[0];
    deQ[0] = deQ[1];
    if (!--deQn) slow &= ~SLOW_DEPEND;
    updateDE();
  }

  uint8_t c0 = hcc;

  if (unlikely(c0 < 3) && type == CRTC_TYPE_0) crtc0Eval(c0);

  if (unlikely(c0 == regs[0])) {
    hcc = 0;
    newLine();
    updateRlimit();   // R1 and R2 are ahead again
  } else {
    hcc = ++c0;
    // C0 overflowed past 255: not a new line, but VMA keeps counting
    if (unlikely(!c0)) { mc += 256; updateRlimit(); }
  }

  if (unlikely(hcc == regs[1])) r1Event();

  // HSYNC (chapters 14 and 15). C0=R2 is not considered during a HSYNC.
  if (hsyncOn) {
    hsLen++;
    hsc = (hsc + 1) & 0x0f;
    if (unlikely(hsc == (regs[3] & 0x0f))) {
      if (type == CRTC_TYPE_1 && hcc == regs[2]) {
        // Type 1: C3l overflows and the HSYNC goes on, but the GA sees a
        // short end and a new start (chapter 15.3.4)
        ev |= EV_HS_OFF | EV_HS_ON;
      } else {
        hsyncOn = false;
        slow &= ~SLOW_HSYNC;
        ev |= EV_HS_OFF;
      }
    }
  } else if (unlikely(hcc == regs[2]) && (regs[3] & 0x0f)) {
    // R3l=0: no HSYNC on types 0 and 1 (chapter 14.6)
    hsyncOn = true;
    hsc = 0;
    hsLen = 0;
    slow |= SLOW_HSYNC;
    ev |= EV_HS_ON;
  }

  // A boundary was reached: the next one is the limit of the fast batches
  if (unlikely(hcc >= rlimit)) updateRlimit();

}

//=======================================================================================
// GATE ARRAY
//=======================================================================================

IRAM_ATTR void CRTC::gaHsyncRise() {

  CPCESP::controlLines |= kRVMCPCCRTCHSyncActive;
  gaHsDelay = 2;

}


IRAM_ATTR void CRTC::gaVsyncRise() {

  CPCESP::controlLines |= (kRVMCPCGAVSyncDelay | kRVMCPCGAVSync);
  CPCESP::vsync = 26;
  reg2_prev = regs[2];  // Reset R2 tracking al inicio del frame

  // The GA's black starts in the middle of the character before the VSYNC one,
  // as it shows the characters a microsecond late (chapter 16.2.1): the rest of
  // this row (rowStart does the next ones)
  if (dest_pixel) {
    if (Step == &CRTC::Step640) gaBlackFrom<true>(((ga_counter + hsreg3ofs) << 1) + 2);
    else gaBlackFrom<false>(ga_counter + hsreg3ofs + 1);
    dest_pixel = nullptr;
  }

  // Monitor: the picture starts 8 lines after the VSYNC starts, whatever the
  // CRTC VSYNC width (R3h on type 0, 16 lines on type 1)
  monLines = 8;

}

// Frame phase lock. In the modes paced by the VGA vsync the loop hands each frame
// to the VGA as it scans, and the picture starts wherever the program's VSYNC
// falls against the loop's cut at 79872 T-states: well into the frame, the VGA
// beam catches the drawing up and the picture tears, at the same row every frame
// (Teclipse: the picture starts at line 184 of the frame and tears half way down).
// The loop can shorten the next frame, which moves the picture start forward, so
// it is taken up to PL_STEP a frame towards plTarget, near the frame start, as in
// ESPectrum, where T-state 0 is the top of the picture. Only with a steady
// picture: one start a frame, moving only by the correction (312 line frames).
// Programs with longer or shorter frames, or several VSYNCs, are left as ever.
#define PL_DEAD   256       // Within a line past it, the picture is where it should be
#define PL_STEP   512       // 2 lines a frame at most: a lap in about 3 seconds

uint32_t CRTC::phaseLockStep() {

  const uint8_t tops = monTops;
  monTops = 0;
  if (tops != 1) { plValid = false; return 0; }

  const int32_t top = (int32_t) monTopT;
  uint32_t step = 0;

  if (plValid) {
    // How far the start moved by itself from the previous frame
    int32_t drift = top - (int32_t) plTop - (int32_t) plStep;
    drift %= 79872;
    if (drift > 39936) drift -= 79872; else if (drift <= -39936) drift += 79872;
    if (drift >= -4 && drift <= 4) {
      int32_t past = (top - (int32_t) plTarget) % 79872;
      if (past < 0) past += 79872;
      if (past >= PL_DEAD) {
        const int32_t ahead = 79872 - past;     // the start can only move forward
        step = (uint32_t) (ahead < PL_STEP ? ahead : PL_STEP) & ~3u;
      }
    }
  }

  plValid = true;
  plTop = (uint32_t) top;
  plStep = step;
  return step;

}

// GA interrupt requests so far: blindRun sees with it whether a character made one
static uint32_t gaRaises = 0;

static inline void gaRaiseInt() {

  gaRaises++;
  CPCESP::gaInterrupt = 1;
  Z80::intCheck = 1;
  // End of the character being processed: an interrupt raised on the last
  // microsecond of an instruction is taken after the next one (chapter 27.6)
  CPCESP::gaIntTS = CPU::tstates - ((Z80::iCycleCount - 1) << 2);

}

// The monitor syncs on the GA's HSYNC falling edge (gaEvents). adv: GA units
// the edge comes before the end of a full 4 us pulse (a short C-HSYNC), so the
// phase is taken as that end gives it
template <bool W640> IRAM_ATTR inline void CRTC::gaMonitorSync(int adv) {

  const int resetpos = ga_cnt_resetpos - adv;

  // Phase error of this sync against the line the monitor is sweeping
  const int err = ((ga_counter - resetpos + 64) & 127) - 64;

  if (err > MON_WINDOW || err < -MON_WINDOW) {

    // Far from the locked phase: a second HSYNC in the line (One Screen
    // Colonies) or a big R2 jump. The monitor only follows it if no other
    // sync comes in this CRTC line, the last sync of the line wins.
    monCand = true;
    monCandDelta = -err;
    return;

  }

  monCand = false;

  ga_counter = resetpos;

  if (!linedone) {

    // R2 switching by 1 or 2 from one line to the next (Batman Forever
    // "Mode R", Logon's 1 pixel mode 1 scroll): the monitor syncs between the
    // two positions (chapter 14.4), drawn at their average; with inertia the
    // lines oscillate a little around it (monPosFollow). A single R2 step, or
    // R2 coming back from a far value, is followed at once (PHX, One Screen
    // Colonies)
    int diff = regs[2] - reg2_prev;
    reg2_prev = regs[2];
    bool small = diff && diff >= -2 && diff <= 2;
    #ifdef MON_INERTIA
    int pos = 0;
    #endif
    if (small && reg2Osc) {
      // Half the step earlier than this sync (a GA unit is half a us)
      ga_counter = resetpos + diff;
      draw_offset = (ga_counter & 0x01) || (hsreg3ofs != -4);
      #ifdef MON_INERTIA
      pos = -diff * 128;
      #endif
    }
    reg2Osc = small;
    #ifdef MON_INERTIA
    if (pos | monPos | monPrevPos) monPosFollow<W640>(pos);
    #endif

    vrealline++;
    rowStart<W640>();

    linedone++;

  }

}

template <bool W640> IRAM_ATTR inline void CRTC::gaEvents() {

  if (likely(!(ev | gaHsDelay))) return;

  if (gaHsDelay && !--gaHsDelay) {

    if (!(CPCESP::controlLines & kRVMCPCGAHSync)) {

      // GA HSYNC rising edge
      CPCESP::controlLines |= kRVMCPCGAHSync;
      gaHsDelay = 4;

    } else {

      // GA HSYNC falling edge
      CPCESP::controlLines &= ~kRVMCPCGAHSync;
      gaMonitorSync<W640>(0);

      // End of the GA HSYNC period: the GA takes the requested mode (9.3.2)
      if (CPCESP::videoMode != (CPCESP::gateArray & 0x3)) {
        CPCESP::videoMode = CPCESP::gateArray & 0x3;
        remakeLookup<W640>();
      }

    }

  }

  if (ev & EV_HS_OFF) {

    // A CRTC HSYNC ending before the GA HSYNC period also sets the mode, if it
    // lasted 2 us at least (chapter 9.3.4)
    if (gaHsDelay && hsLen >= 2 && CPCESP::videoMode != (CPCESP::gateArray & 0x3)) {
      CPCESP::videoMode = CPCESP::gateArray & 0x3;
      remakeLookup<W640>();
    }

    // The display comes back in the middle of the last HSYNC character, shown
    // a microsecond later by the GA: its second byte is drawn again, in the
    // mode now in use
    if (hsLastDst && hsLastHcc == (uint8_t) (hcc - 1)) {
      const uint8_t b = VIDEO::videomem[hsLastAddr];
      if (W640) {
        hsLastDst[0] = hsLastDE ? g_look8bpp[b][0] : *g_brd;
        hsLastDst[1] = hsLastDE ? g_look8bpp[b][1] : *g_brd;
      } else hsLastDst[0] = hsLastDE ? ((uint32_t *) g_look8bpp)[b] : *g_brd;
      // R3.JIT: the HSYNC ended 0.25 us into the last character, so the black a
      // quarter us into the second byte of the one before: the first byte of the
      // last one, and that second byte after its first quarter us, drawn again
      // (with the one before on screen, the first byte of the last is too)
      if (unlikely(hsJit) && hsPrevDst) {
        const uint8_t a = VIDEO::videomem[hsLastAddr - 1];
        const uint8_t p = VIDEO::videomem[hsPrevAddr];
        if (W640) {
          hsLastDst[-2] = hsLastDE ? g_look8bpp[a][0] : *g_brd;
          hsLastDst[-1] = hsLastDE ? g_look8bpp[a][1] : *g_brd;
          hsPrevDst[1] = hsPrevDE ? g_look8bpp[p][1] : *g_brd;
        } else {
          hsLastDst[-1] = hsLastDE ? ((uint32_t *) g_look8bpp)[a] : *g_brd;
          // Pixels in the order 2 3 0 1: the first two (the upper half) black
          const uint32_t c = hsPrevDE ? ((uint32_t *) g_look8bpp)[p] : *g_brd;
          hsPrevDst[0] = (c & 0x0000ffff) | (VIDEO::border32[0x14] & 0xffff0000);
        }
      }
    }
    hsLastDst = nullptr;
    hsPrevDst = nullptr;
    // The C-HSYNC's length in quarter us (R3.JIT: 0.75 us less)
    const int len4 = (hsLen << 2) - (hsJit ? 3 : 0);
    hsJit = false;

    // Monitor: the picture follows the length of the HSYNC that synced it. A
    // C-HSYNC shorter than 4 us (HSYNC of 3 to 5 characters) moves the picture
    // right half a microsecond per missing microsecond (chapter 14.4). Shorter
    // pulses are not seen by the monitor, which keeps its previous phase.
    // A pulse far from the phase (a mid-line HSYNC used to change the mode)
    // doesn't sync the monitor but pulls it (chapter 15.1, monFarPull). The
    // last one counts: after a far R2 move the sync itself is far for a
    // while (One Screen Colonies scroller), and those don't add up
    if (len4 >= 12 && !hsNear) hsFar = monFarPull(hsErr, len4);
    if (len4 >= 12 && hsNear) {
      // In 1/256 us: half a us per us the C-HSYNC lacks, and the far pulses'
      // pull; drawn to the nearest half us
      const int t = (len4 < 24 ? 24 - len4 : 0) * 32 + hsFar;
      hsreg3ofs = -4 + ((t + 64) >> 7);
      #ifdef MON_INERTIA
      monInertia<W640>(t, (hsreg3ofs + 4) << 7);
      #endif
      hsFar = 0;
      draw_offset = (ga_counter & 0x01) || (hsreg3ofs != -4);
    }

    // A C-HSYNC of 3 to 5 characters ends the GA's HSYNC with it, before its
    // 4 us: the monitor syncs on that falling edge now. Without it the line
    // went on to the GA counter's wrap, whose place depends on the window
    // (ga_cnt_resetpos): at 720 it fell on C0=0 and lines were lost (Total
    // Eclipse, R3 5 and 6 on alternate lines). The phase is the one the full
    // pulse gives, gaHsDelay characters on: the shift is hsreg3ofs's
    if (hsLen >= 3 && gaHsDelay && (CPCESP::controlLines & kRVMCPCGAHSync))
      gaMonitorSync<W640>(gaHsDelay << 1);

    hsLen = 0;

    gaHsDelay = 0;
    CPCESP::controlLines &= ~(kRVMCPCCRTCHSyncActive | kRVMCPCGAHSync);

    // GA VSYNC: counts HSYNC ends (chapter 16.2.3)
    if (CPCESP::vsync) {
      CPCESP::vsync--;
      if (CPCESP::vsync == 24) CPCESP::controlLines &= ~kRVMCPCGAVSync;
    }

    CPCESP::gaIntLine++;

    if (CPCESP::gaIntDelay) {
      CPCESP::gaIntDelay--;
      if (!CPCESP::gaIntDelay) {
        if (CPCESP::gaIntLine >= 32) gaRaiseInt();
        CPCESP::gaIntLine = 0;
      }
    } else {
      if (CPCESP::gaIntLine == 52) {
        gaRaiseInt();
        CPCESP::gaIntLine = 0;
      }
    }

    if (CPCESP::controlLines & kRVMCPCGAVSyncDelay) {
      CPCESP::gaIntDelay = 1;
      CPCESP::controlLines &= ~kRVMCPCGAVSyncDelay;
    }

  }

  if (ev & EV_HS_ON) {
    // A locked HSYNC starts 6 characters (12 units) before the GA falling edge
    const int err = ((ga_counter + 12 - ga_cnt_resetpos + 64) & 127) - 64;
    hsNear = err >= -MON_WINDOW && err <= MON_WINDOW;
    hsErr = err;
    gaHsyncRise();
    hsLastDst = nullptr;
    // The GA reacts to the HSYNC a microsecond before the CRTC character is
    // displayed: the black starts in the middle of the character just drawn
    if (dest_pixel) {
      const uint32_t black = VIDEO::border32[0x14];
      if (W640) {
        int cnt = ((ga_counter + hsreg3ofs) << 1) + 2;
        if (cnt >= 0 && cnt + 1 < ga_right_limit) { dest_pixel[cnt] = black; dest_pixel[cnt + 1] = black; brdChange = 2; }
      } else {
        int cnt = ga_counter + hsreg3ofs + 1;
        if (cnt >= 0 && cnt < ga_right_limit) { dest_pixel[cnt] = black; brdChange = 2; }
      }
    }
  }

  if (ev & EV_VS_ON) gaVsyncRise();

  ev = 0;

}

//=======================================================================================
// STEP
//=======================================================================================

// HSYNC characters ahead in which nothing happens: C0 stays before R0, R1 and R2
// (rlimit), C3l does not reach R3l, the GA HSYNC phase counter does not run out
// and the GA line counter does not wrap. No skewed display change pending, and
// not at C0=0..2 on type 0. In those characters tick() and gaEvents() only count.
IRAM_ATTR inline int CRTC::hsyncQuietRoom() const {

  if (slow != SLOW_HSYNC || deQn || (hcc < 3 && type == CRTC_TYPE_0)) return 0;

  int r = rlimit - hcc - 1;
  const int s = (regs[3] - hsc - 1) & 0x0f;   // Characters before C3l reaches R3l
  if (s < r) r = s;
  if (gaHsDelay && gaHsDelay - 1 < r) r = gaHsDelay - 1;
  const int g = (0x7f - ga_counter) >> 1;
  if (g < r) r = g;

  return r < 0 ? 0 : r;

}

// n quiet HSYNC characters (hsyncQuietRoom): what the slow path does for each
template <bool W640> IRAM_ATTR void CRTC::hsyncQuiet(int n) {


  do {
    if (dest_pixel) { if (W640) drawHsync640(); else drawHsync320(); }
    hcc++;
    hsLen++;
    hsc = (hsc + 1) & 0x0f;
    if (gaHsDelay) gaHsDelay--;
    ga_counter += 2;
  } while (--n);

}

#define CRTC_WITH_FASTPATH

// Draws cyclestodo characters (two VRAM bytes each, one LUT word per byte) of a
// display line, the first one at word cnt_dest, which may be negative or odd,
// clipped to the limit words of the line (96 or 100). With an odd offset (monitor
// model) a character straddles an edge: only its second byte shows on the left,
// only its first on the right.
IRAM_ATTR static inline __attribute__((always_inline))
void drawRun320(uint32_t* dest_pixel, int cnt_dest, uint16_t ma, int cyclestodo, const uint8_t* vmem, int limit) {

    uint32_t* looktable = (uint32_t *) g_look8bpp;
    uint32_t* dst = dest_pixel + cnt_dest;

    // 1. CLIPPING (Recorte) - Igual que antes, para limpiar el bucle
    // With an odd offset (monitor model) a character straddles the edge: only
    // its second byte is visible on the left, only its first on the right
    // Si estamos fuera por la izquierda
    if (cnt_dest < 0) {
        int skip = -cnt_dest;      // Cuantos indices de dst saltar
        int cycles_skip = skip / 2; // Cuantos ciclos de CPU saltar

        if (cycles_skip >= cyclestodo) return;    // Todo fuera de pantalla, nos vamos

        ma += cycles_skip;
        cyclestodo -= cycles_skip;
        dst += skip; // dst avanza acorde (nota: dst es uint32_t*)
        cnt_dest = 0;

        if (skip & 1) {
            dst[0] = ((uint32_t *) g_look8bpp)[vmem[(((ma & 0x3ff) << 1) + ((ma & 0x3000) << 2)) + 1]];
            ma++;
            dst++;
            cnt_dest = 1;
            cyclestodo--;
        }
    }

    // Si nos salimos por la derecha (> limit)
    int max_pixels = limit - cnt_dest;
    int max_cycles = max_pixels / 2;
    bool right_half = false;
    uint16_t ma_edge = ma + max_cycles;   // Character straddling the right edge
    if (max_cycles < cyclestodo) {
        if (max_pixels <= 0) return;
        right_half = max_pixels & 1;
        cyclestodo = max_cycles;
    }

    // 2. OPTIMIZACIÓN DE PUNTERO LINEAL
    // La fórmula original es: ((ma & 0x3ff) << 1) + vlc_off + ((ma & 0x3000) << 2)
    // El término ((ma & 0x3000) << 2) SOLO cambia cada 4096 direcciones.
    // El término ((ma & 0x3ff) << 1) se resetea cada 1024 direcciones.

    uint16_t ma_offset = ma & 0x3FF; // Parte baja (0-1023)

    // ¿Podemos ir rápido? Si no cruzamos el borde de 1024 bytes en este lote
    if ((ma_offset + cyclestodo) < 0x400) {

        // --- CAMINO RÁPIDO (99% de las veces) ---
        // Calculamos el puntero de origen INICIAL una sola vez
        const uint8_t* src_ptr = vmem + (((ma & 0x3000) << 2) + (ma_offset << 1));

        #if defined(__XTENSA__)

        // Necesitamos más registros temporales para el "malabarismo" de datos
        uint32_t p_ab, p_cd;    // Para guardar 4 píxeles crudos (2 cargas de 16 bits)
        uint32_t idx, addr;     // Para cálculos
        uint32_t c1, c2;        // Para guardar 2 colores simultáneos

        __asm__ __volatile__ (
            // Check inicial
            "    movi    %[idx], 2\n"
            "    blt     %[cycles], %[idx], single_loop_%=\n"

        "unrolled_loop_%=:\n"
            // -----------------------------------------------------------------
            // PIPELINE OPTIMIZADO: Carga -> Cálculo -> Carga -> Guardado cruzado
            // -----------------------------------------------------------------

            // 1. CARGA DE DATOS (Traemos 4 píxeles de VRAM de golpe)
            //    Al hacer las dos cargas seguidas, el hardware de memoria optimiza el acceso
            "    l16ui   %[p_ab], %[src], 0\n"       // Cargar Pixels 0 y 1
            "    l16ui   %[p_cd], %[src], 2\n"       // Cargar Pixels 2 y 3 (PRE-FETCH)

            // 2. PROCESAR PIXEL 0
            "    extui   %[idx],  %[p_ab], 0, 8\n"   // Extraer Byte 0
            "    addx4   %[addr], %[idx],  %[lut]\n" // Calcular Dirección LUT 0
            "    l32i    %[c1],   %[addr], 0\n"      // Cargar Color 0 (Latencia inicia aquí...)

            // 3. PROCESAR PIXEL 1 (Mientras Color 0 viaja)
            "    extui   %[idx],  %[p_ab], 8, 8\n"   // Extraer Byte 1
            "    addx4   %[addr], %[idx],  %[lut]\n" // Calcular Dirección LUT 1
            "    l32i    %[c2],   %[addr], 0\n"      // Cargar Color 1

            // 4. GUARDAR PIXEL 0 (Ahora Color 0 ya debería estar listo)
            "    s32i    %[c1],   %[dst],  0\n"      // Guardar en dst[0]

            // 5. PROCESAR PIXEL 2 (Usamos c1 para el nuevo color)
            "    extui   %[idx],  %[p_cd], 0, 8\n"   // Extraer Byte 2
            "    addx4   %[addr], %[idx],  %[lut]\n"
            "    l32i    %[c1],   %[addr], 0\n"      // Cargar Color 2

            // 6. GUARDAR PIXEL 1 (Latencia oculta por el trabajo del Pixel 2)
            "    s32i    %[c2],   %[dst],  4\n"      // Guardar en dst[1]

            // 7. PROCESAR PIXEL 3 (Usamos c2 para el nuevo color)
            "    extui   %[idx],  %[p_cd], 8, 8\n"   // Extraer Byte 3
            "    addx4   %[addr], %[idx],  %[lut]\n"
            "    l32i    %[c2],   %[addr], 0\n"      // Cargar Color 3

            // 8. GUARDAR PIXELS 2 y 3
            "    s32i    %[c1],   %[dst],  8\n"      // Guardar en dst[2]
            "    s32i    %[c2],   %[dst],  12\n"     // Guardar en dst[3]

            // -----------------------------------------------------------------
            // ACTUALIZACIÓN DE BUCLE
            "    addi    %[src],    %[src],    4\n"
            "    addi    %[dst],    %[dst],    16\n"
            "    addi    %[cycles], %[cycles], -2\n"

            "    movi    %[idx], 2\n"
            "    bge     %[cycles], %[idx], unrolled_loop_%=\n"

        "single_loop_%=:\n"
            // --- RESIDUO (Sin cambios, es trivial) ---
            "    beqz    %[cycles], end_asm_%=\n"
            "    l16ui   %[p_ab], %[src], 0\n"

            "    extui   %[idx],  %[p_ab], 0, 8\n"
            "    addx4   %[addr], %[idx],  %[lut]\n"
            "    l32i    %[c1],   %[addr], 0\n"
            "    s32i    %[c1],   %[dst],  0\n"

            "    extui   %[idx],  %[p_ab], 8, 8\n"
            "    addx4   %[addr], %[idx],  %[lut]\n"
            "    l32i    %[c1],   %[addr], 0\n"
            "    s32i    %[c1],   %[dst],  4\n"

            "    addi    %[src],    %[src],    2\n"
            "    addi    %[dst],    %[dst],    8\n"
            "    addi    %[cycles], %[cycles], -1\n"

        "end_asm_%=:\n"

            : [src] "+r"(src_ptr),
              [dst] "+r"(dst),
              [cycles] "+r"(cyclestodo),
              [p_ab] "=&r"(p_ab),    // Pixels 0-1
              [p_cd] "=&r"(p_cd),    // Pixels 2-3
              [idx]  "=&r"(idx),     // Indice temporal
              [addr] "=&r"(addr),    // Direccion LUT temporal
              [c1]   "=&r"(c1),      // Color A
              [c2]   "=&r"(c2)       // Color B
            : [lut] "r"(looktable)
            : "memory"
        );

        #else

        // Portable version of the loop above (host builds)
        while (cyclestodo--) {
            dst[0] = looktable[src_ptr[0]];
            dst[1] = looktable[src_ptr[1]];
            src_ptr += 2;
            dst += 2;
        }

        #endif

    } else {
        // --- CAMINO LENTO (Solo cuando ma cruza 1024) ---
        // Usamos tu lógica original para manejar el wrap-around correctamente
        while (cyclestodo--) {
          const uint32_t addr = ((ma & 0x3ff) << 1) + ((ma & 0x3000) << 2);
          const uint8_t* src = vmem + addr; // No podemos usar l16ui seguro aqui por si salta de banco
          dst[0] = looktable[src[0]];
          dst[1] = looktable[src[1]];
          ma++;
          dst += 2;
        }
    }

    if (right_half) dst[0] = ((uint32_t *) g_look8bpp)[vmem[((ma_edge & 0x3ff) << 1) + ((ma_edge & 0x3000) << 2)]];

}

// Draws cyclestodo characters of a display line at 640 (two LUT words per VRAM
// byte, four per character), the first one at word cnt_dest, clipped to the
// limit words of the line as Step640 did character by character. cnt_dest and
// limit are even, so a character is drawn whole, only its second byte (starting
// at -2, straddling the left edge), only its first (ending right on the limit)
// or not at all. The clipping is worked out once, and the characters in between
// read the VRAM through a pointer, cut where the address wraps at 1024.
IRAM_ATTR static inline __attribute__((always_inline))
void drawRun640(uint32_t* dest_pixel, int cnt_dest, uint16_t ma, int n, const uint8_t* vmem, int limit) {

    uint32_t (*lut)[2] = g_look8bpp;

    // Characters entirely left of the line
    if (cnt_dest < -2) {
        const int skip = (-2 - cnt_dest + 3) >> 2;
        if (skip >= n) return;
        n -= skip;
        ma += skip;
        cnt_dest += skip << 2;
    }

    // Straddling the left edge: its second byte only
    if (cnt_dest == -2) {
        const uint8_t b = vmem[((ma & 0x3ff) << 1) + ((ma & 0x3000) << 2) + 1];
        dest_pixel[0] = lut[b][0];
        dest_pixel[1] = lut[b][1];
        n--;
        ma++;
        cnt_dest = 2;
    }

    // Whole characters
    int full = (limit - cnt_dest) >> 2;
    if (full > n) full = n;
    uint32_t* dst = dest_pixel + cnt_dest;
    while (full > 0) {
        int seg = 0x400 - (ma & 0x3ff);
        if (seg > full) seg = full;
        const uint8_t* src = vmem + ((ma & 0x3ff) << 1) + ((ma & 0x3000) << 2);
        full -= seg;
        n -= seg;
        ma += seg;
        cnt_dest += seg << 2;
        #if defined(__XTENSA__)
        // The loop below in assembly, 13 instructions per character instead of 16:
        // addx8 indexes the LUT in one instruction, two characters per turn, and
        // no load is used by the instruction right after it (a one cycle stall)
        uint32_t a, b, c0, c1;
        const int pairs = seg >> 1;
        __asm__ __volatile__ (
            // An odd count draws one character first
            "    bbci    %[seg], 0, 1f\n"
            "    l8ui    %[a], %[src], 0\n"
            "    l8ui    %[b], %[src], 1\n"
            "    addx8   %[a], %[a], %[lut]\n"
            "    addx8   %[b], %[b], %[lut]\n"
            "    l32i    %[c0], %[a], 0\n"
            "    l32i    %[c1], %[a], 4\n"
            "    addi    %[src], %[src], 2\n"
            "    s32i    %[c0], %[dst], 0\n"
            "    l32i    %[c0], %[b], 0\n"
            "    s32i    %[c1], %[dst], 4\n"
            "    l32i    %[c1], %[b], 4\n"
            "    s32i    %[c0], %[dst], 8\n"
            "    s32i    %[c1], %[dst], 12\n"
            "    addi    %[dst], %[dst], 16\n"
            "1:\n"
            "    loopnez %[pairs], 2f\n"
            "    l8ui    %[a], %[src], 0\n"
            "    l8ui    %[b], %[src], 1\n"
            "    addx8   %[a], %[a], %[lut]\n"
            "    addx8   %[b], %[b], %[lut]\n"
            "    l32i    %[c0], %[a], 0\n"
            "    l32i    %[c1], %[a], 4\n"
            "    l8ui    %[a], %[src], 2\n"
            "    s32i    %[c0], %[dst], 0\n"
            "    l32i    %[c0], %[b], 0\n"
            "    s32i    %[c1], %[dst], 4\n"
            "    l32i    %[c1], %[b], 4\n"
            "    l8ui    %[b], %[src], 3\n"
            "    s32i    %[c0], %[dst], 8\n"
            "    addx8   %[a], %[a], %[lut]\n"
            "    s32i    %[c1], %[dst], 12\n"
            "    addx8   %[b], %[b], %[lut]\n"
            "    l32i    %[c0], %[a], 0\n"
            "    l32i    %[c1], %[a], 4\n"
            "    addi    %[src], %[src], 4\n"
            "    s32i    %[c0], %[dst], 16\n"
            "    l32i    %[c0], %[b], 0\n"
            "    s32i    %[c1], %[dst], 20\n"
            "    l32i    %[c1], %[b], 4\n"
            "    s32i    %[c0], %[dst], 24\n"
            "    s32i    %[c1], %[dst], 28\n"
            "    addi    %[dst], %[dst], 32\n"
            "2:\n"
            : [src] "+r"(src), [dst] "+r"(dst),
              [a] "=&r"(a), [b] "=&r"(b), [c0] "=&r"(c0), [c1] "=&r"(c1)
            : [seg] "r"(seg), [pairs] "r"(pairs), [lut] "r"(lut)
            : "memory"
        );
        #else
        do {
            const uint8_t a = src[0], b = src[1];
            dst[0] = lut[a][0];
            dst[1] = lut[a][1];
            dst[2] = lut[b][0];
            dst[3] = lut[b][1];
            src += 2;
            dst += 4;
        } while (--seg);
        #endif
    }

    // Ending right on the limit: its first byte only
    if (n > 0 && cnt_dest + 2 == limit) {
        const uint8_t a = vmem[((ma & 0x3ff) << 1) + ((ma & 0x3000) << 2)];
        dst[0] = lut[a][0];
        dst[1] = lut[a][1];
    }

}

// Lazy Step (see lzAcc in CRTC.h): draws the deferred characters. They fit a
// fast batch by construction (lazyRoom), so this goes by the fast path of Step.
// Their T-states were already counted by the Z80 core, and Step adds them.
IRAM_ATTR void CRTC::syncLazy() {

  if (blind) { blindSync(); return; }


  const int pending = Z80::iCycleCount;   // Cycles of the instruction in progress
  Z80::iCycleCount = lzAcc << 2;
  CPU::tstates -= Z80::iCycleCount;
  lzAcc = 0;
  (this->*Step)();
  Z80::iCycleCount = pending;

}

IRAM_ATTR void CRTC::syncWrite(int k, uint16_t address) {

  // Nothing to do if none of the characters before the write reads the byte: the
  // pile and those k, when they fit it (otherwise they reach a CRTC event, and go
  // as below). Their VMA run, without a carry out of its 10 low bits, against the
  // VMA the address is read with (bits 1-10 and 14-15; the row, bits 11-13, is
  // the displayed one: vramRow)
  if (lzRoom < 0) lzRoom = lazyRoom();      // Only with the pile empty
  const int kk = k > 0 ? k : 0;
  if (kk <= lzRoom) {
    const int n = lzAcc + kk;
    const uint16_t s = (mc + hcc) & 0x33ff;
    if ((s & 0x3ff) + n <= 0x400) {
      const uint16_t j = ((address >> 1) & 0x3ff) | ((address >> 2) & 0x3000);
      if ((j & 0x3000) != (s & 0x3000) || ((j - s) & 0x3ff) >= n) return;
    }
  }

  // Those k characters join the pile as far as it has room (as stepCRTC piles
  // them, T-states included), so one Step draws them all, as before the write
  // timing
  if (k > 0) {
    if (lzRoom < 0) lzRoom = lazyRoom();    // Only with the pile empty
    const int j = k < lzRoom ? k : lzRoom;
    lzAcc += j;
    lzRoom -= j;
    CPU::tstates += j << 2;
    Z80::iCycleCount -= j << 2;
    k -= j;
  }

  if (lzAcc) syncLazy();
  if (k <= 0) return;

  // The rest up to the write, per character (Step adds their T-states); what
  // is left of the instruction goes on in stepCRTC
  const int pending = Z80::iCycleCount;
  Z80::iCycleCount = k << 2;
  (this->*Step)();
  Z80::iCycleCount = pending - (k << 2);
  lzRoom = -1;

}

IRAM_ATTR void CRTC::ioStep(bool draw) {

  if (lzRoom < 0) lzRoom = lazyRoom();

  const int n = Z80::iCycleCount >> 2;

  if (n <= lzRoom) {
    CPU::tstates += Z80::iCycleCount;
    Z80::iCycleCount = 0;
    lzAcc += n;
    lzRoom -= n;
    if (!draw) return;      // Nothing changes for the CRTC: the room stays valid
    Sync();
  } else {
    // As in the Z80 core: the characters before the limit join the pile
    const int r = lzRoom;
    CPU::tstates += r << 2;
    Z80::iCycleCount -= r << 2;
    lzAcc += r;
    Sync();
    (this->*Step)();
  }

  lzRoom = -1;

}

//=======================================================================================
// BLIND FRAMES (see blind in CRTC.h)
//=======================================================================================

// The GA lines the CRTC moves on its own (the interrupt counter and the syncs),
// and, around a character that may request an interrupt, the request too
struct GaLines { uint32_t controlLines; uint8_t vsync, intLine, intDelay; };
struct GaRequest { uint8_t interrupt, intCheck; uint32_t intTS; };
static inline void gaGet(GaLines& g) { g.controlLines = CPCESP::controlLines; g.vsync = CPCESP::vsync; g.intLine = CPCESP::gaIntLine; g.intDelay = CPCESP::gaIntDelay; }
static inline void gaPut(const GaLines& g) { CPCESP::controlLines = g.controlLines; CPCESP::vsync = g.vsync; CPCESP::gaIntLine = g.intLine; CPCESP::gaIntDelay = g.intDelay; }

// The copy that goes ahead (blindRoom), with its GA lines, and the state before
// a character that may be the one the Z80 notices
alignas(CRTC) static uint8_t shadowMem[sizeof(CRTC)];
alignas(CRTC) static uint8_t candMem[sizeof(CRTC)];
static GaLines shadowGa;

#define BLIND_STAT(i, n)

void CRTC::blindStart() {

  syncAll();
  blind = true;
  shadowChars = -1;
  // No line falls between topline and botline: none is drawn
  blindTop = topline;
  blindBot = botline;
  botline = topline;
  dest_pixel = nullptr;
  hsLastDst = nullptr;

}

void CRTC::blindEnd() {

  syncAll();
  blind = false;
  shadowChars = -1;
  topline = blindTop;
  botline = blindBot;
  brdChange = 2;    // The border drawn whole again

}

IRAM_ATTR void CRTC::modeStep(uint8_t data) {

  ioStep(blind && (((data ^ CPCESP::gateArray) & 3) || (data & 0x10)));

}

// A character that may change what the Z80 sees: a new line (VSYNC starts or
// ends there) with VSYNC on or C4 next to R7, or an HSYNC character with the GA
// line counter about to request an interrupt. Generous: only these are tried
inline bool CRTC::blindCandidate() const {

  if (hcc == regs[0] && (vsyncOn || regs[7] == vcc || regs[7] == ((vcc + 1) & 0x7f) || !regs[7])) return true;
  return hsyncOn && (CPCESP::gaIntDelay || CPCESP::gaIntLine >= 51);

}

// One character, as the slow path of Step does it, but drawing nothing
template <bool W640> IRAM_ATTR inline void CRTC::blindChar() {

  tick();
  gaEvents<W640>();
  ga_counter += 2;
  if (unlikely(ga_counter >= 0x80)) {
    ga_counter -= 0x80;
    if (!linedone) {
      vrealline++;      // dest_pixel stays null: no line is drawn
      linedone++;
    }
  }

}

// n characters with nothing drawn: the stretches in which nothing happens (the
// fast path's and the quiet HSYNC's) in one go, the rest character by character.
// With stop, it stops before the first character the Z80 would notice, and
// returns how many it ran. In flash (a template is not placed in IRAM): it
// runs long loops in one call, so only its entry misses the cache.
template <bool W640> int CRTC::blindRun(int n, bool stop) {

  int done = 0;

  while (done < n) {

    int q;
    if (!slow) {
      q = rlimit - hcc - 1;
      const int g = (0x7f - ga_counter) >> 1;
      if (g < q) q = g;
    } else q = hsyncQuietRoom();

    if (q > 0) {
      if (q > n - done) q = n - done;
      if (!slow) {
        if (hcc < 3 && type == CRTC_TYPE_0) {
          const int last = hcc + q - 1;
          for (int c = hcc; c <= last && c < 3; c++) crtc0Eval(c);
        }
      } else {
        hsLen += q;
        hsc = (hsc + q) & 0x0f;
        if (gaHsDelay) gaHsDelay -= q;
      }
      hcc += q;
      ga_counter += q << 1;
      done += q;
      continue;
    }

    if (stop && blindCandidate()) {
      // Tried on a copy: if the Z80 would notice it, back to before it
      BLIND_STAT(4, 1)
      memcpy(candMem, (void*) this, sizeof(CRTC));
      GaLines g;
      gaGet(g);
      const GaRequest r = { CPCESP::gaInterrupt, Z80::intCheck, CPCESP::gaIntTS };
      const uint32_t raises = gaRaises;
      const uint8_t vs = output_VSync;
      blindChar<W640>();
      if (gaRaises != raises || output_VSync != vs) {
        BLIND_STAT(5, 1)
        memcpy((void*) this, candMem, sizeof(CRTC));
        gaPut(g);
        CPCESP::gaInterrupt = r.interrupt;
        Z80::intCheck = r.intCheck;
        CPCESP::gaIntTS = r.intTS;
        break;
      }
    } else blindChar<W640>();

    done++;

  }

  hsQuiet = 0;    // Worked out again by Step

  return done;

}

// The room of a blind pile: a copy of the CRTC runs ahead to the next character
// the Z80 would notice, or to the end of the frame, and is kept for blindSync.
// A GA mode change waiting for the HSYNC (rare) keeps to the fast path's room.
IRAM_ATTR int CRTC::blindRoom() {

  shadowChars = -1;

  if (CPCESP::videoMode != (CPCESP::gateArray & 3)) return fastRoom();

  int h = (79872 - (int) CPU::tstates) >> 2;
  if (h < 1) h = 1;

  memcpy(shadowMem, (void*) this, sizeof(CRTC));
  GaLines real;
  gaGet(real);
  CRTC* s = (CRTC*) shadowMem;
  const int n = (Step == &CRTC::Step640) ? s->blindRun<true>(h, true) : s->blindRun<false>(h, true);
  gaGet(shadowGa);
  gaPut(real);

  shadowChars = n;
  BLIND_STAT(0, 1)
  BLIND_STAT(3, n)
  return n;

}

// The pile of a blind frame: the copy's state if it ends where the copy
// stopped, otherwise run here
IRAM_ATTR void CRTC::blindSync() {

  if (lzAcc == shadowChars) {
    BLIND_STAT(1, 1)
    // What is written from outside between the copy and now stays
    const uint8_t sel = crtcS, brd = brdChange;
    const int room = lzRoom;
    memcpy((void*) this, shadowMem, sizeof(CRTC));
    crtcS = sel;
    brdChange = brd;
    lzRoom = room;
    gaPut(shadowGa);
  } else {
    BLIND_STAT(2, 1)
    if (Step == &CRTC::Step640) blindRun<true>(lzAcc, false);
    else blindRun<false>(lzAcc, false);
  }

  lzAcc = 0;
  shadowChars = -1;

}

//=======================================================================================
// SNAPSHOTS (SNA v3)
//=======================================================================================

// The state at the instruction boundary: C0 is the character of the next
// microsecond, as in CPCEC. The GA's VSYNC interrupt delay (0xB2) as CPCEC and
// WinApe count it: 1 with the VSYNC seen and two HSYNC ends to go (the
// kRVMCPCGAVSyncDelay line here), 2 with one (gaIntDelay)
void CRTC::snaSave(uint8_t* h) {

  syncAll();

  h[0xA4] = type;
  h[0xA9] = hcc;
  h[0xAB] = vcc;
  h[0xAC] = vlc;
  h[0xAD] = type == CRTC_TYPE_1 ? lc : 0;
  h[0xAE] = hsc;
  h[0xAF] = vsl;
  h[0xB0] = (vsyncOn ? 0x01 : 0) | (hsyncOn ? 0x02 : 0) | (hdisp ? 0 : 0x04) | (vdisp ? 0 : 0x08) |
            (hcc == regs[0] ? 0x10 : 0) | (vcc == regs[4] ? 0x20 : 0) | (vlc == regs[9] ? 0x40 : 0);
  h[0xB1] = adj ? 0x01 : 0;
  h[0xB2] = CPCESP::gaIntDelay ? 2 : (CPCESP::controlLines & kRVMCPCGAVSyncDelay) ? 1 : 0;
  h[0xB3] = CPCESP::gaIntLine;
  h[0xB4] = CPCESP::gaInterrupt ? 1 : 0;

}

// The CRTC, with the registers already loaded, runs on its own (blind: nothing
// drawn) through a VSYNC to the counters of the snapshot. Everything that
// follows from them comes out as the registers make it: the display, the
// syncs, VMA, and the monitor's position, so a program that counts cycles from
// one sync (Logon's 1 pixel mode 1 scroll) goes on in step. Registers that
// cannot get there (a rupture: C4 past R4) get the line by running, and the
// rows set. The GA's counters are then the snapshot's
void CRTC::snaLoad(const uint8_t* h) {

  const uint8_t c0 = h[0xA9], c4 = h[0xAB] & 0x7f, c9 = h[0xAC] & 0x1f, c5 = h[0xAD] & 0x1f;
  const bool vta = h[0xB1] & 0x01;
  const bool w640 = Step == &CRTC::Step640;
  const int frame = 64 * 312;   // Characters of a standard frame

  blindStart();

  // At most four frames; through a VSYNC unless there is none in two
  bool vsSeen = false, hit = false;
  for (int n = 0; n < 4 * frame; n++) {
    if (hcc == c0 && vcc == c4 && vlc == c9 && adj == vta && (!vta || type != CRTC_TYPE_1 || lc == c5) &&
        (vsSeen || n >= 2 * frame)) { hit = true; break; }
    const uint8_t vs = output_VSync;
    if (w640) blindChar<true>(); else blindChar<false>();
    if (output_VSync && !vs) vsSeen = true;
  }

  if (!hit) {
    for (int n = 0; n < 256 && hcc != c0; n++) {
      if (w640) blindChar<true>(); else blindChar<false>();
    }
    vcc = c4;
    vlc = c9;
    vlc_2048 = (vlc & 7) << 11;
    lc = c5;
    mc = mc_next = (mc_precalc + vcc * regs[1]) & 0x3fff;
    vdisp = vcc < regs[6];
    updateDE();
    lzRoom = -1;
  }

  blindEnd();

  CPCESP::gaIntLine = h[0xB3] < 52 ? h[0xB3] : 0;
  CPCESP::gaIntDelay = h[0xB2] == 2 ? 1 : 0;
  if (h[0xB2] == 1) CPCESP::controlLines |= kRVMCPCGAVSyncDelay;
  else CPCESP::controlLines &= ~kRVMCPCGAVSyncDelay;
  CPCESP::gaInterrupt = h[0xB4] & 0x01;
  Z80::intCheck = CPCESP::gaInterrupt;
  CPCESP::gaIntTS = CPU::tstates - 4;     // Already due

}

IRAM_ATTR void CRTC::Step320() {

  CPU::tstates += Z80::iCycleCount;

  Z80::iCycleCount >>= 2;

  STEP_PROBE

  #ifdef CRTC_WITH_FASTPATH

  // Fast path: the whole batch stays before C0 reaches R0, R1 or R2, with no
  // sync or skewed display change in progress, and before the GA line counter
  // wraps (the characters after that belong to the next line)
  if (!slow && (Z80::iCycleCount + hcc) < rlimit && (ga_counter + (Z80::iCycleCount << 1)) < 0x80) {

    fastTail:

    // Type 0 evaluations at the end of C0=0, 1 and 2 covered by this batch
    if (hcc < 3 && type == CRTC_TYPE_0) {
      const int last = hcc + Z80::iCycleCount - 1;
      for (int c = hcc; c <= last && c < 3; c++) crtc0Eval(c);
    }

    if (dest_pixel) {

      if (output_DE) {

        drawRun320(dest_pixel, ga_counter + hsreg3ofs, mc + hcc, Z80::iCycleCount, VIDEO::videomem + vlc_2048, ga_right_limit);

      } else if (brdChange) {

        int cyclestodo = Z80::iCycleCount;
        int cnt_dest = ga_counter + hsreg3ofs;
        uint32_t cnt_dest_end = cnt_dest + 1;
        uint32_t* dst = dest_pixel + cnt_dest;
        const uint32_t brd = *g_brd;
        const uint32_t lim = ga_right_limit;
        while (cyclestodo) {
          if (cnt_dest_end <= lim) {
            if (cnt_dest >= 0) dst[0] = brd;
            if (cnt_dest_end < lim) dst[1] = brd;
          }
          dst += 2;
          cnt_dest += 2;
          cnt_dest_end += 2;
          cyclestodo--;
        }

      }

    }

    endfast:

    hcc += Z80::iCycleCount;

    ga_counter += (Z80::iCycleCount << 1);

    if (ga_counter >= 0x80) {

      ga_counter -= 0x80;

      if (!linedone) {
        vrealline++;
        rowStart<false>();
        linedone++;
      }

    }

    Z80::iCycleCount = 0;

    STEP_PROBE_FAST

    return;

  }

  #endif

  // SLOW PATH: Events pending, need per-cycle processing
  while (Z80::iCycleCount) {

      // HSYNC characters with no event (hsyncQuietRoom): drawn and counted in one go
      if (unlikely(hsQuiet)) {
        const int n = hsQuiet < Z80::iCycleCount ? hsQuiet : Z80::iCycleCount;
        hsQuiet -= n;
        Z80::iCycleCount -= n;
        hsyncQuiet<false>(n);
        continue;
      }

      STEP_PROBE_SLOW

      if (likely(dest_pixel != nullptr)) {
        if (hsyncOn)
          drawHsync320();
        else if (draw_offset)
          drawCharacter();
        else
          drawCharacter_noOffset();
      }

      SP_MARK(slowDraw)

      tick();

      SP_MARK(slowTick)

      gaEvents<false>();

      SP_MARK(slowGa)

      Z80::iCycleCount--;

      ga_counter += 2;

      // Line advance on counter1 wrap (proven compatible behavior)
      if (unlikely(ga_counter >= 0x80)) {

        ga_counter -= 0x80;

        if (!linedone) {
          vrealline++;
          rowStart<false>();
          linedone++;
        }

      }

      if (hsyncOn) hsQuiet = hsyncQuietRoom();
      else if (!slow && Z80::iCycleCount && (Z80::iCycleCount + hcc) < rlimit && (ga_counter + (Z80::iCycleCount << 1)) < 0x80) {
        // Fast tail: the event is behind and nothing is pending, so the rest of
        // the instruction meets the fast path condition, as a Step of its own
        // would find it. It goes as one batch in this same call
        STEP_PROBE_TAIL
        goto fastTail;
      }

    }

}

#define CRTC_WITH_FASTPATH640

IRAM_ATTR void CRTC::Step640() {

  CPU::tstates += Z80::iCycleCount;

  Z80::iCycleCount >>= 2;

  STEP_PROBE

  #ifdef CRTC_WITH_FASTPATH640

  if (!slow && (Z80::iCycleCount + hcc) < rlimit && (ga_counter + (Z80::iCycleCount << 1)) < 0x80) {

    fastTail:

    // Type 0 evaluations at the end of C0=0, 1 and 2 covered by this batch
    if (hcc < 3 && type == CRTC_TYPE_0) {
      const int last = hcc + Z80::iCycleCount - 1;
      for (int c = hcc; c <= last && c < 3; c++) crtc0Eval(c);
    }

    if (dest_pixel) {

      if (output_DE) {

        drawRun640(dest_pixel, (ga_counter + hsreg3ofs) << 1, mc + hcc, Z80::iCycleCount,
                   VIDEO::videomem + vlc_2048, ga_right_limit);

      } else if (brdChange) {

        int cyclestodo = Z80::iCycleCount;
        int cnt_dest = (ga_counter + hsreg3ofs) << 1;
        int cnt_dest_end = cnt_dest + 2;
        uint32_t* dst = dest_pixel + cnt_dest;
        const uint32_t brd = *g_brd;

        while (cyclestodo) {
          if ((cnt_dest >= -2) && (cnt_dest_end <= ga_right_limit)) {
            if (cnt_dest >= 0) { dst[0] = brd; dst[1] = brd; }
            if (cnt_dest_end < ga_right_limit) { dst[2] = brd; dst[3] = brd; }
          }
          cnt_dest += 4;
          cnt_dest_end += 4;
          dst += 4;
          cyclestodo--;
        }

      }

    }

    hcc += Z80::iCycleCount;

    ga_counter += (Z80::iCycleCount << 1);

    if (ga_counter >= 0x80) {

      ga_counter -= 0x80;

      if (!linedone) {
        vrealline++;
        rowStart<true>();
        linedone++;
      }

    }

    Z80::iCycleCount = 0;

    STEP_PROBE_FAST

    return;

  }

  #endif

  // SLOW PATH: Events pending, need per-cycle processing
  while (Z80::iCycleCount) {

      // HSYNC characters with no event (hsyncQuietRoom): drawn and counted in one go
      if (unlikely(hsQuiet)) {
        const int n = hsQuiet < Z80::iCycleCount ? hsQuiet : Z80::iCycleCount;
        hsQuiet -= n;
        Z80::iCycleCount -= n;
        hsyncQuiet<true>(n);
        continue;
      }

      STEP_PROBE_SLOW

      if (likely(dest_pixel != nullptr)) {
        if (hsyncOn)
          drawHsync640();
        else if (draw_offset)
          drawCharacter_640();
        else
          drawCharacter_noOffset_640();
      }

      SP_MARK(slowDraw)

      tick();

      SP_MARK(slowTick)

      gaEvents<true>();

      SP_MARK(slowGa)

      Z80::iCycleCount--;

      ga_counter += 2;

      // Line advance on counter1 wrap (proven compatible behavior)
      if (unlikely(ga_counter >= 0x80)) {

        ga_counter -= 0x80;

        if (!linedone) {
          vrealline++;
          rowStart<true>();
          linedone++;
        }

      }

      if (hsyncOn) hsQuiet = hsyncQuietRoom();
      else if (!slow && Z80::iCycleCount && (Z80::iCycleCount + hcc) < rlimit && (ga_counter + (Z80::iCycleCount << 1)) < 0x80) {
        // Fast tail: the event is behind and nothing is pending, so the rest of
        // the instruction meets the fast path condition, as a Step of its own
        // would find it. It goes as one batch in this same call
        STEP_PROBE_TAIL
        goto fastTail;
      }

    }

}

//=======================================================================================
// CHARACTER DRAWING
//=======================================================================================

// An ink or border change is seen by the GA in the middle of the character it
// is displaying (chapter 9.2.2): Step() has drawn the last character with the
// old colours, so its second byte is drawn again with the new ones. Called
// from the palette writes only, not on the drawing path.
IRAM_ATTR void CRTC::PenRetro() {

  // First character of a line, HSYNC black, or DE changing at that character
  if (!dest_pixel || !hcc || hsyncOn || hcc == regs[1] || deQn) return;

  const uint16_t ma = mc + hcc - 1;
  const uint8_t b = VIDEO::videomem[((ma & 0x3ff) << 1) + vlc_2048 + ((ma & 0x3000) << 2) + 1];

  if (Step == &CRTC::Step640) {
    const int cnt = ((ga_counter - 2 + hsreg3ofs) << 1) + 2;
    if (cnt < 0 || cnt + 1 >= ga_right_limit) return;
    dest_pixel[cnt] = output_DE ? g_look8bpp[b][0] : *g_brd;
    dest_pixel[cnt + 1] = output_DE ? g_look8bpp[b][1] : *g_brd;
  } else {
    const int cnt = ga_counter - 2 + hsreg3ofs + 1;
    if (cnt < 0 || cnt >= ga_right_limit) return;
    dest_pixel[cnt] = output_DE ? ((uint32_t *) g_look8bpp)[b] : *g_brd;
  }

}

// Character during HSYNC: the GA shows black, from the middle of the previous
// character to the middle of the last HSYNC character (chapters 9.3.4, 14.9).
// The second byte is remembered so the HSYNC end can show it again.
IRAM_ATTR void CRTC::drawHsync320() {

  const uint32_t black = VIDEO::border32[0x14];

  int cnt_dest = ga_counter + hsreg3ofs;
  uint32_t* dst = dest_pixel + cnt_dest;

  if (cnt_dest >= 0 && cnt_dest < ga_right_limit) dst[0] = black;

  if (cnt_dest + 1 >= 0 && cnt_dest + 1 < ga_right_limit) {
    dst[1] = black;
    const uint16_t ma = mc + hcc;
    hsPrevDst = hsLastDst; hsPrevAddr = hsLastAddr; hsPrevDE = hsLastDE;
    hsLastAddr = ((ma & 0x3ff) << 1) + vlc_2048 + ((ma & 0x3000) << 2) + 1;
    hsLastDst = dst + 1;
    hsLastDE = output_DE;
    hsLastHcc = hcc;
    // Black drawn over the border has to be undone if the HSYNC moves
    if (!output_DE) brdChange = 2;
  } else hsLastDst = nullptr;

}

IRAM_ATTR void CRTC::drawHsync640() {

  const uint32_t black = VIDEO::border32[0x14];

  int cnt_dest = (ga_counter + hsreg3ofs) << 1;
  uint32_t* dst = dest_pixel + cnt_dest;

  if (cnt_dest >= 0 && cnt_dest + 1 < ga_right_limit) { dst[0] = black; dst[1] = black; }

  if (cnt_dest + 2 >= 0 && cnt_dest + 3 < ga_right_limit) {
    dst[2] = black; dst[3] = black;
    const uint16_t ma = mc + hcc;
    hsPrevDst = hsLastDst; hsPrevAddr = hsLastAddr; hsPrevDE = hsLastDE;
    hsLastAddr = ((ma & 0x3ff) << 1) + vlc_2048 + ((ma & 0x3000) << 2) + 1;
    hsLastDst = dst + 2;
    hsLastDE = output_DE;
    hsLastHcc = hcc;
    if (!output_DE) brdChange = 2;
  } else hsLastDst = nullptr;

}

IRAM_ATTR void CRTC::drawCharacter_noOffset() {

  int cnt_dest = ga_counter - 4;
  const int lim = ga_right_limit;

  // The second byte too unless the limit cuts the character (400x300: 99)
  if ((cnt_dest >= 0) && (cnt_dest < lim)) {

      if (output_DE) {

        uint32_t* dst = dest_pixel + cnt_dest;

        const uint16_t ma = mc + hcc;
        const uint16_t final_address = ((ma & 0x3ff) << 1) + vlc_2048 + ((ma & 0x3000) << 2);
        const uint8_t *src_byte = &VIDEO::videomem[final_address];

        uint32_t* looktable = (uint32_t *) g_look8bpp;
        dst[0] = looktable[src_byte[0]];
        if (cnt_dest + 1 < lim) dst[1] = looktable[src_byte[1]];

      } else if (brdChange) {

        uint32_t* dst = dest_pixel + cnt_dest;
        const uint32_t brd = *g_brd;
        dst[0] = brd;
        if (cnt_dest + 1 < lim) dst[1] = brd;

      }

  }

}

IRAM_ATTR void CRTC::drawCharacter() {

  int cnt_dest = ga_counter + hsreg3ofs;  // hsreg3ofs is -4 when no offset needed
  uint32_t cnt_dest_end = cnt_dest + 1;
  const uint32_t lim = ga_right_limit;
  if (cnt_dest_end <= lim) {  // Combines cnt_dest >= -1 && cnt_dest < lim

    if (output_DE) {

      uint32_t* dst = dest_pixel + cnt_dest;

      const uint16_t ma = mc + hcc;
      const uint16_t final_address = ((ma & 0x3ff) << 1) + vlc_2048 + ((ma & 0x3000) << 2);
      const uint8_t *src_byte = &VIDEO::videomem[final_address];

      uint32_t* looktable = (uint32_t *) g_look8bpp;
      if (cnt_dest >= 0) dst[0] = looktable[src_byte[0]];
      if (cnt_dest_end < lim) dst[1] = looktable[src_byte[1]];

    } else if (brdChange) {

      uint32_t* dst = dest_pixel + cnt_dest;
      const uint32_t brd = *g_brd;
      if (cnt_dest >= 0) dst[0] = brd;
      if (cnt_dest_end < lim) dst[1] = brd;

    }

  }

}

// 720 MODE DRAWING FUNCTIONS
IRAM_ATTR void CRTC::drawCharacter_noOffset_640() {

  int cnt_dest = (ga_counter - 4) << 1;

  // Limit: 180 uint32_t for 720 pixels (we write 4 at a time)
  if ((cnt_dest >= 0) && (cnt_dest < ga_right_limit)) {  // 176 = 180 - 4 (room for 4 writes)

    if (output_DE) {

      uint32_t* dst = dest_pixel + cnt_dest;

      const uint16_t ma = mc + hcc;
      const uint16_t final_address = ((ma & 0x3ff) << 1) + vlc_2048 + ((ma & 0x3000) << 2);
      const uint8_t *src_byte = &VIDEO::videomem[final_address];

      uint32_t (*looktable)[2] = g_look8bpp;
      dst[0] = looktable[src_byte[0]][0];
      dst[1] = looktable[src_byte[0]][1];
      dst[2] = looktable[src_byte[1]][0];
      dst[3] = looktable[src_byte[1]][1];

    } else if (brdChange) {

      uint32_t* dst = dest_pixel + cnt_dest;
      const uint32_t brd = *g_brd;
      dst[0] = brd;
      dst[1] = brd;
      dst[2] = brd;
      dst[3] = brd;

    }

  }

}

IRAM_ATTR void CRTC::drawCharacter_640() {

  int cnt_dest = (ga_counter + hsreg3ofs) << 1;
  int cnt_dest_end = cnt_dest + 2;

  // Check bounds for 180 uint32_t buffer
  if ((cnt_dest >= -2) && (cnt_dest_end <= ga_right_limit)) {

    if (output_DE) {

      uint32_t* dst = dest_pixel + cnt_dest;

      const uint16_t ma = mc + hcc;
      const uint16_t final_address = ((ma & 0x3ff) << 1) + vlc_2048 + ((ma & 0x3000) << 2);
      const uint8_t *src_byte = &VIDEO::videomem[final_address];

      // All modes use look8bpp - each byte gives 2 uint32_t (8 pixels)
      uint32_t (*looktable)[2] = g_look8bpp;
      if (cnt_dest >= 0) {
        dst[0] = looktable[src_byte[0]][0];
        dst[1] = looktable[src_byte[0]][1];
      }
      if (cnt_dest_end < ga_right_limit) {
        dst[2] = looktable[src_byte[1]][0];
        dst[3] = looktable[src_byte[1]][1];
      }

    } else if (brdChange) {

      uint32_t* dst = dest_pixel + cnt_dest;
      const uint32_t brd = *g_brd;
      if (cnt_dest >= 0) { dst[0] = brd; dst[1] = brd; }
      if (cnt_dest_end < ga_right_limit) { dst[2] = brd; dst[3] = brd; }

    }

  }

}
