///////////////////////////////////////////////////////////////////////////////
//
// z80cpp - Z80 emulator core
//
// Copyright (c) 2017, 2018, 2019, 2020 jsanchezv - https://github.com/jsanchezv
//
// Heretic optimizations and minor adaptations
// Copyright (c) 2021 dcrespo3d - https://github.com/dcrespo3d
//
// Some optimizations and code
// Copyright (c) 2023-25 Víctor Iborra [Eremus] - https://github.com/EremusOne
//
// License: GNU General Public License v3 (see LICENSE)
//

// Converted to C++ from Java at
//... https://github.com/jsanchezv/Z80Core
//... commit c4f267e3564fa89bd88fd2d1d322f4d6b0069dbd
//... GPL 3
//... v1.0.0 (13/02/2017)
//    quick & dirty conversion by dddddd (AKA deesix)

#include <stdio.h>
#include <algorithm>

#include "Z80_JLS/z80.h"
#include "Ports.h"
#include "Video.h"
#include "MemESP.h"
#include "cpuESP.h"
#include "Tape.h"
#include "Config.h"
#include "FileUtils.h"
#include "OSDMain.h"
#include "messages.h"

// Block reordering: the Xtensa GCC leaves it off at every -O level (branch ranges
// are only known to the assembler), so the blocks go in source order and a rare
// "if" body is jumped over in the common case. A taken branch costs ~5 cycles on
// the LX6 (cycle model of the bench); with reordering, __builtin_expect puts the
// rare blocks out of line
#pragma GCC optimize("O3", "reorder-blocks")

///////////////////////////////////////////////////////////////////////////////
// miembros estáticos

uint8_t Z80::opCode;
uint8_t Z80::prefixOpcode = { 0x00 };
uint8_t Z80::regA;
uint8_t Z80::sz5h3pnFlags;
bool Z80::carryFlag;
RegisterPair Z80::regBC, Z80::regBCx, Z80::regDE, Z80::regDEx, Z80::regHL, Z80::regHLx;
bool Z80::flagQ;
bool Z80::lastFlagQ;
RegisterPair Z80::regAFx;
RegisterPair Z80::regPC;
RegisterPair Z80::regIX;
RegisterPair Z80::regIY;
RegisterPair Z80::regSP;
uint8_t Z80::regI;
uint8_t Z80::regR;
bool Z80::regRbit7;
uint8_t Z80::ffIFF1 = 0;
uint8_t Z80::ffIFF2 = 0;
int Z80::EI_issued = 0;
uint8_t Z80::intCheck = 1;
bool Z80::activeNMI = false;
Z80::IntMode Z80::modeINT = Z80::IntMode::IM0;
bool Z80::halted = false;
bool Z80::pinReset = false;
RegisterPair Z80::memptr;

uint8_t Z80::sz53n_addTable[256];
uint8_t Z80::sz53pn_addTable[256];
uint8_t Z80::sz53n_subTable[256];
uint8_t Z80::sz53pn_subTable[256];

///////////////////////////////////////////////////////////////////////////////

int Z80::iCycleCount;
bool Z80::iWSAdjust;

#define Oa 8
#define Oa_ 4
#define Ia 8
#define Ia_ 4

/*DRAM_ATTR*/ const uint8_t cc_op[256] = {
    4, 12,  8,  8,  4,  4,  8,  4,  4, 12,  8,  8,  4,  4,  8,  4,
   12, 12,  8,  8,  4,  4,  8,  4, 12, 12,  8,  8,  4,  4,  8,  4,
    8, 12, 20,  8,  4,  4,  8,  4,  8, 12, 20,  8,  4,  4,  8,  4,
    8, 12, 16,  8, 12, 12, 12,  4,  8, 12, 16,  8,  4,  4,  8,  4,
    4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,
    4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,
    4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,
    8,  8,  8,  8,  8,  8,  4,  8,  4,  4,  4,  4,  4,  4,  8,  4,
    4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,
    4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,
    4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,
    4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,
    8, 12, 12, 12, 12, 16,  8, 16,  8, 12, 12,  4, 12, 20,  8, 16,
    8, 12, 12, Oa, 12, 16,  8, 16,  8,  4, 12, Ia, 12,  4,  8, 16,
    8, 12, 12, 24, 12, 16,  8, 16,  8,  4, 12,  4, 12,  4,  8, 16,
    8, 12, 12,  4, 12, 16,  8, 16,  8,  8, 12,  4, 12,  4,  8, 16
};

DRAM_ATTR const uint8_t cc_cb[256] = {
    4,  4,  4,  4,  4,  4, 12,  4,  4,  4,  4,  4,  4,  4, 12,  4,
    4,  4,  4,  4,  4,  4, 12,  4,  4,  4,  4,  4,  4,  4, 12,  4,
    4,  4,  4,  4,  4,  4, 12,  4,  4,  4,  4,  4,  4,  4, 12,  4,
    4,  4,  4,  4,  4,  4, 12,  4,  4,  4,  4,  4,  4,  4, 12,  4,
    4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,
    4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,
    4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,
    4,  4,  4,  4,  4,  4,  8,  4,  4,  4,  4,  4,  4,  4,  8,  4,
    4,  4,  4,  4,  4,  4, 12,  4,  4,  4,  4,  4,  4,  4, 12,  4,
    4,  4,  4,  4,  4,  4, 12,  4,  4,  4,  4,  4,  4,  4, 12,  4,
    4,  4,  4,  4,  4,  4, 12,  4,  4,  4,  4,  4,  4,  4, 12,  4,
    4,  4,  4,  4,  4,  4, 12,  4,  4,  4,  4,  4,  4,  4, 12,  4,
    4,  4,  4,  4,  4,  4, 12,  4,  4,  4,  4,  4,  4,  4, 12,  4,
    4,  4,  4,  4,  4,  4, 12,  4,  4,  4,  4,  4,  4,  4, 12,  4,
    4,  4,  4,  4,  4,  4, 12,  4,  4,  4,  4,  4,  4,  4, 12,  4,
    4,  4,  4,  4,  4,  4, 12,  4,  4,  4,  4,  4,  4,  4, 12,  4
};

#define Ox 4
#define Ox_ 8
#define Oy 12
#define Oy_ 4
#define Ix 8
#define Ix_ 4
#define Iy 8
#define Iy_ 8

DRAM_ATTR const uint8_t cc_ed[256] = {
    4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,
    4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,
    4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,
    4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,
   Ix, Ox, 12, 20,  4, 12,  4,  8, Ix, Ox, 12, 20,  4, 12,  4,  8,
   Ix, Ox, 12, 20,  4, 12,  4,  8, Ix, Ox, 12, 20,  4, 12,  4,  8,
   Ix, Ox, 12, 20,  4, 12,  4, 16, Ix, Ox, 12, 20,  4, 12,  4, 16,
   Ix, Ox, 12, 20,  4, 12,  4,  4, Ix, Ox, 12, 20,  4, 12,  4,  4,
    4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,
    4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,
   16, 12, Iy, Oy,  4,  4,  4,  4, 16, 12, Iy, Oy,  4,  4,  4,  4,
   16, 12, Iy, Oy,  4,  4,  4,  4, 16, 12, Iy, Oy,  4,  4,  4,  4,
    4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,
    4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,
    4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,
    4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4,  4
};

DRAM_ATTR const uint8_t cc_xy[256] = {
    4, 12,  8,  8,  4,  4,  8,  4,  4, 12,  8,  8,  4,  4,  8,  4,
   12, 12,  8,  8,  4,  4,  8,  4, 12, 12,  8,  8,  4,  4,  8,  4,
    8, 12, 20,  8,  4,  4,  8,  4,  8, 12, 20,  8,  4,  4,  8,  4,
    8, 12, 16,  8, 20, 20, 20,  4,  8, 12, 16,  8,  4,  4,  8,  4,
    4,  4,  4,  4,  4,  4, 16,  4,  4,  4,  4,  4,  4,  4, 16,  4,
    4,  4,  4,  4,  4,  4, 16,  4,  4,  4,  4,  4,  4,  4, 16,  4,
    4,  4,  4,  4,  4,  4, 16,  4,  4,  4,  4,  4,  4,  4, 16,  4,
   16, 16, 16, 16, 16, 16,  4, 16,  4,  4,  4,  4,  4,  4, 16,  4,
    4,  4,  4,  4,  4,  4, 16,  4,  4,  4,  4,  4,  4,  4, 16,  4,
    4,  4,  4,  4,  4,  4, 16,  4,  4,  4,  4,  4,  4,  4, 16,  4,
    4,  4,  4,  4,  4,  4, 16,  4,  4,  4,  4,  4,  4,  4, 16,  4,
    4,  4,  4,  4,  4,  4, 16,  4,  4,  4,  4,  4,  4,  4, 16,  4,
    8, 12, 12, 12, 12, 16,  8, 16,  8, 12, 12,  4, 12, 20,  8, 16,
    8, 12, 12, Oa, 12, 16,  8, 16,  8,  4, 12, Ia, 12,  4,  8, 16,
    8, 12, 12, 24, 12, 16,  8, 16,  8,  4, 12,  4, 12,  /*0*/ 4,  8, 16,
    8, 12, 12,  4, 12, 16,  8, 16,  8,  8, 12,  4, 12,  4,  8, 16
};

DRAM_ATTR const uint8_t cc_xycb[256] = {
   20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
   20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
   20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
   20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
   16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16,
   16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16,
   16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16,
   16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16,
   20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
   20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
   20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
   20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
   20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
   20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
   20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
   20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20
};

/*DRAM_ATTR*/ const uint8_t cc_ex[256] = {
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    4,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    4,  0,  0,  0,  0,  0,  0,  0,  4,  0,  0,  0,  0,  0,  0,  0,
    4,  0,  0,  0,  0,  0,  0,  0,  4,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    4,  8,  4,  4,  0,  0,  0,  0,  4,  8,  4,  4,  0,  0,  0,  0,
    8,  0,  0,  0,  8,  0,  0,  0,  8,  0,  0,  0,  8,  0,  0,  0,
    8,  0,  0,  0,  8,  0,  0,  0,  8,  0,  0,  0,  8,  0,  0,  0,
    8,  0,  0,  0,  8,  0,  0,  0,  8,  0,  0,  0,  8,  0,  0,  0,
    8,  0,  0,  0,  8,  0,  0,  0,  8,  0,  0,  0,  8,  0,  0,  0
};

// Constructor de la clase
void Z80::create() {

    bool evenBits;

    for (uint32_t idx = 0; idx < 256; idx++) {
		sz53n_addTable[idx] = 0;
		sz53pn_addTable[idx] = 0;
		sz53n_subTable[idx] = 0;
		sz53pn_subTable[idx] = 0;

		if (idx > 0x7f) {
            sz53n_addTable[idx] |= SIGN_MASK;
        }

        evenBits = true;
        for (uint8_t mask = 0x01; mask != 0; mask <<= 1) {
            if ((idx & mask) != 0) {
                evenBits = !evenBits;
            }
        }

        sz53n_addTable[idx] |= (idx & FLAG_53_MASK);
        sz53n_subTable[idx] = sz53n_addTable[idx] | ADDSUB_MASK;

        if (evenBits) {
            sz53pn_addTable[idx] = sz53n_addTable[idx] | PARITY_MASK;
            sz53pn_subTable[idx] = sz53n_subTable[idx] | PARITY_MASK;
        } else {
            sz53pn_addTable[idx] = sz53n_addTable[idx];
            sz53pn_subTable[idx] = sz53n_subTable[idx];
        }
    }

    sz53n_addTable[0] |= ZERO_MASK;
    sz53pn_addTable[0] |= ZERO_MASK;
    sz53n_subTable[0] |= ZERO_MASK;
    sz53pn_subTable[0] |= ZERO_MASK;

}

// Reset
/* Según el documento de Sean Young, que se encuentra en
 * [http://www.myquest.com/z80undocumented], la mejor manera de emular el
 * reset es poniendo PC, IFF1, IFF2, R e IM0 a 0 y todos los demás registros
 * a 0xFFFF.
 *
 * 29/05/2011: cuando la CPU recibe alimentación por primera vez, los
 *             registros PC e IR se inicializan a cero y el resto a 0xFF.
 *             Si se produce un reset a través de la patilla correspondiente,
 *             los registros PC e IR se inicializan a 0 y el resto se preservan.
 *             En cualquier caso, todo parece depender bastante del modelo
 *             concreto de Z80, así que se escoge el comportamiento del
 *             modelo Zilog Z8400APS. Z80A CPU.
 *             http://www.worldofspectrum.org/forums/showthread.php?t=34574
 */
void Z80::reset(void) {
    if (pinReset) {
        pinReset = false;
    } else {
        regA = 0xff;

        setFlags(0xfd); // The only one flag reset at cold start is the add/sub flag

        REG_AFx = 0xffff;
        REG_BC = REG_BCx = 0xffff;
        REG_DE = REG_DEx = 0xffff;
        REG_HL = REG_HLx = 0xffff;

        REG_IX = REG_IY = 0xffff;

        REG_SP = 0xffff;

        REG_WZ = 0xffff;
    }

    REG_PC = 0;
    regI = regR = 0;
    regRbit7 = false;
    ffIFF1 = 0;
    ffIFF2 = 0;
    EI_issued = 0;
    Z80Ops::setIntReq(false);
    activeNMI = false;
    halted = false;
    setIM(IntMode::IM0);
    lastFlagQ = false;
    prefixOpcode = 0x00;

    iCycleCount = 0;
    iWSAdjust = false;

}

inline uint8_t peek8(uint16_t address) {
    return MemESP::read_ram[address >> 14][address & 0x3fff];
}

// A write to the VRAM row on display (CRTC::vramRow) is seen by the Gate Array
// from the character of its own microsecond on (compendium, chapter 8): the
// deferred characters (lazy Step) and those of this instruction before that
// microsecond read the byte as it was. The Z80's writes are the last memory
// cycles of the instruction: after is how many microseconds of it come after
// this write's (0 for its last write; LDI/LDD and EX (SP),rr have internal
// T-states after theirs). A blind frame reads none
static inline __attribute__((always_inline)) void syncBeforeWrite(uint16_t address, int after) {
    CRTC& crtc = CPCESP::crtc_jc;
    if (!crtc.vramRow(address) || crtc.blind) return;
    const int k = (Z80::iCycleCount >> 2) - 1 - after;
    if (crtc.lzAcc || k > 0) crtc.syncWrite(k, address);
}

// Write byte to RAM
inline void poke8(uint16_t address, uint8_t value, int after = 0) {
    syncBeforeWrite(address, after);
    MemESP::write_ram[address >> 14][address & 0x3fff]=value;
}

// Read word from RAM
inline uint16_t peek16(uint16_t address) {

    uint8_t lsb = MemESP::read_ram[address >> 14][address & 0x3fff];
    uint8_t msb = MemESP::read_ram[++address >> 14][address & 0x3fff];

    return (msb << 8) | lsb;

}

// Write word to RAM
inline void poke16(uint16_t address, RegisterPair word) {

    // Order matters, first write lsb, then write msb, don't "optimize"
    syncBeforeWrite(address, 1);
    MemESP::write_ram[address >> 14][address & 0x3fff]=word.byte8.lo;
    ++address;
    syncBeforeWrite(address, 0);
    MemESP::write_ram[address >> 14][address & 0x3fff]=word.byte8.hi;
}

// Rota a la izquierda el valor del argumento
// El bit 0 y el flag C toman el valor del bit 7 antes de la operación
void Z80::rlc(uint8_t &oper8) {
    carryFlag = (oper8 > 0x7f);
    oper8 <<= 1;
    if (carryFlag) {
        oper8 |= CARRY_MASK;
    }
    sz5h3pnFlags = sz53pn_addTable[oper8];
    flagQ = true;
}
// Rota a la izquierda el valor del argumento
// El bit 7 va al carry flag
// El bit 0 toma el valor del flag C antes de la operación
void Z80::rl(uint8_t &oper8) {
    bool carry = carryFlag;
    carryFlag = (oper8 > 0x7f);
    oper8 <<= 1;
    if (carry) {
        oper8 |= CARRY_MASK;
    }
    sz5h3pnFlags = sz53pn_addTable[oper8];
    flagQ = true;
}

// Rota a la izquierda el valor del argumento
// El bit 7 va al carry flag
// El bit 0 toma el valor 0
void Z80::sla(uint8_t &oper8) {
    carryFlag = (oper8 > 0x7f);
    oper8 <<= 1;
    sz5h3pnFlags = sz53pn_addTable[oper8];
    flagQ = true;
}

// Rota a la izquierda el valor del argumento (como sla salvo por el bit 0)
// El bit 7 va al carry flag
// El bit 0 toma el valor 1
// Instrucción indocumentada
void Z80::sll(uint8_t &oper8) {
    carryFlag = (oper8 > 0x7f);
    oper8 <<= 1;
    oper8 |= CARRY_MASK;
    sz5h3pnFlags = sz53pn_addTable[oper8];
    flagQ = true;
}

// Rota a la derecha el valor del argumento
// El bit 7 y el flag C toman el valor del bit 0 antes de la operación
void Z80::rrc(uint8_t &oper8) {
    carryFlag = (oper8 & CARRY_MASK) != 0;
    oper8 >>= 1;
    if (carryFlag) {
        oper8 |= SIGN_MASK;
    }
    sz5h3pnFlags = sz53pn_addTable[oper8];
    flagQ = true;
}

// Rota a la derecha el valor del argumento
// El bit 0 va al carry flag
// El bit 7 toma el valor del flag C antes de la operación
void Z80::rr(uint8_t &oper8) {
    bool carry = carryFlag;
    carryFlag = (oper8 & CARRY_MASK) != 0;
    oper8 >>= 1;
    if (carry) {
        oper8 |= SIGN_MASK;
    }
    sz5h3pnFlags = sz53pn_addTable[oper8];
    flagQ = true;
}

// Rota a la derecha 1 bit el valor del argumento
// El bit 0 pasa al carry.
// El bit 7 conserva el valor que tenga
void Z80::sra(uint8_t &oper8) {
    uint8_t sign = oper8 & SIGN_MASK;
    carryFlag = (oper8 & CARRY_MASK) != 0;
    oper8 = (oper8 >> 1) | sign;
    sz5h3pnFlags = sz53pn_addTable[oper8];
    flagQ = true;
}

// Rota a la derecha 1 bit el valor del argumento
// El bit 0 pasa al carry.
// El bit 7 toma el valor 0
void Z80::srl(uint8_t &oper8) {
    carryFlag = (oper8 & CARRY_MASK) != 0;
    oper8 >>= 1;
    sz5h3pnFlags = sz53pn_addTable[oper8];
    flagQ = true;
}

/*
 * Half-carry flag:
 *
 * FLAG = (A ^ B ^ RESULT) & 0x10  for any operation
 *
 * Overflow flag:
 *
 * FLAG = ~(A ^ B) & (B ^ RESULT) & 0x80 for addition [ADD/ADC]
 * FLAG = (A ^ B) & (A ^ RESULT) &0x80 for subtraction [SUB/SBC]
 *
 * For INC/DEC, you can use following simplifications:
 *
 * INC:
 * H_FLAG = (RESULT & 0x0F) == 0x00
 * V_FLAG = RESULT == 0x80
 *
 * DEC:
 * H_FLAG = (RESULT & 0x0F) == 0x0F
 * V_FLAG = RESULT == 0x7F
 */
// Incrementa un valor de 8 bits modificando los flags oportunos
void Z80::inc8(uint8_t &oper8) {
    oper8++;

    sz5h3pnFlags = sz53n_addTable[oper8];

    if ((oper8 & 0x0f) == 0) {
        sz5h3pnFlags |= HALFCARRY_MASK;
    }

    if (oper8 == 0x80) {
        sz5h3pnFlags |= OVERFLOW_MASK;
    }

    flagQ = true;
    return;
}

// Decrementa un valor de 8 bits modificando los flags oportunos
void Z80::dec8(uint8_t &oper8) {
    oper8--;

    sz5h3pnFlags = sz53n_subTable[oper8];

    if ((oper8 & 0x0f) == 0x0f) {
        sz5h3pnFlags |= HALFCARRY_MASK;
    }

    if (oper8 == 0x7f) {
        sz5h3pnFlags |= OVERFLOW_MASK;
    }

    flagQ = true;
    return;
}

// Suma de 8 bits afectando a los flags
void Z80::add(uint8_t oper8) {
    uint16_t res = regA + oper8;

    carryFlag = res > 0xff;
    res &= 0xff;
    sz5h3pnFlags = sz53n_addTable[res];

    /* El módulo 16 del resultado será menor que el módulo 16 del registro A
     * si ha habido HalfCarry. Sucede lo mismo para todos los métodos suma
     * SIN carry */
    if ((res & 0x0f) < (regA & 0x0f)) {
        sz5h3pnFlags |= HALFCARRY_MASK;
    }

    if (((regA ^ ~oper8) & (regA ^ res)) > 0x7f) {
        sz5h3pnFlags |= OVERFLOW_MASK;
    }

    regA = res;
    flagQ = true;
}

// Suma con acarreo de 8 bits
void Z80::adc(uint8_t oper8) {
    uint16_t res = regA + oper8;

    if (carryFlag) {
        res++;
    }

    carryFlag = res > 0xff;
    res &= 0xff;
    sz5h3pnFlags = sz53n_addTable[res];

    if (((regA ^ oper8 ^ res) & 0x10) != 0) {
        sz5h3pnFlags |= HALFCARRY_MASK;
    }

    if (((regA ^ ~oper8) & (regA ^ res)) > 0x7f) {
        sz5h3pnFlags |= OVERFLOW_MASK;
    }

    regA = res;
    flagQ = true;
}

// Suma dos operandos de 16 bits sin carry afectando a los flags
void Z80::add16(RegisterPair &reg16, uint16_t oper16) {
    uint32_t tmp = oper16 + reg16.word;

    REG_WZ = reg16.word + 1;
    carryFlag = tmp > 0xffff;
    reg16.word = tmp;
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZP_MASK) | ((reg16.word >> 8) & FLAG_53_MASK);

    if ((reg16.word & 0x0fff) < (oper16 & 0x0fff)) {
        sz5h3pnFlags |= HALFCARRY_MASK;
    }

    flagQ = true;
    return;
}

// Suma con acarreo de 16 bits
void Z80::adc16(uint16_t reg16) {
    uint16_t tmpHL = REG_HL;
    REG_WZ = REG_HL + 1;

    uint32_t res = REG_HL + reg16;
    if (carryFlag) {
        res++;
    }

    carryFlag = res > 0xffff;
    res &= 0xffff;
    REG_HL = (uint16_t) res;

    sz5h3pnFlags = sz53n_addTable[REG_H];
    if (res != 0) {
        sz5h3pnFlags &= ~ZERO_MASK;
    }

    if (((res ^ tmpHL ^ reg16) & 0x1000) != 0) {
        sz5h3pnFlags |= HALFCARRY_MASK;
    }

    if (((tmpHL ^ ~reg16) & (tmpHL ^ res)) > 0x7fff) {
        sz5h3pnFlags |= OVERFLOW_MASK;
    }

    flagQ = true;
}

// Resta de 8 bits
void Z80::sub(uint8_t oper8) {
    int16_t res = regA - oper8;

    carryFlag = res < 0;
    res &= 0xff;
    sz5h3pnFlags = sz53n_subTable[res];

    /* El módulo 16 del resultado será mayor que el módulo 16 del registro A
     * si ha habido HalfCarry. Sucede lo mismo para todos los métodos resta
     * SIN carry, incluido cp */
    if ((res & 0x0f) > (regA & 0x0f)) {
        sz5h3pnFlags |= HALFCARRY_MASK;
    }

    if (((regA ^ oper8) & (regA ^ res)) > 0x7f) {
        sz5h3pnFlags |= OVERFLOW_MASK;
    }

    regA = res;
    flagQ = true;
}

// Resta con acarreo de 8 bits
void Z80::sbc(uint8_t oper8) {
    int16_t res = regA - oper8;

    if (carryFlag) {
        res--;
    }

    carryFlag = res < 0;
    res &= 0xff;
    sz5h3pnFlags = sz53n_subTable[res];

    if (((regA ^ oper8 ^ res) & 0x10) != 0) {
        sz5h3pnFlags |= HALFCARRY_MASK;
    }

    if (((regA ^ oper8) & (regA ^ res)) > 0x7f) {
        sz5h3pnFlags |= OVERFLOW_MASK;
    }

    regA = res;
    flagQ = true;
}

// Resta con acarreo de 16 bits
void Z80::sbc16(uint16_t reg16) {
    uint16_t tmpHL = REG_HL;
    REG_WZ = REG_HL + 1;

    int32_t res = REG_HL - reg16;
    if (carryFlag) {
        res--;
    }

    carryFlag = res < 0;
    res &= 0xffff;
    REG_HL = (uint16_t) res;

    sz5h3pnFlags = sz53n_subTable[REG_H];
    if (res != 0) {
        sz5h3pnFlags &= ~ZERO_MASK;
    }

    if (((res ^ tmpHL ^ reg16) & 0x1000) != 0) {
        sz5h3pnFlags |= HALFCARRY_MASK;
    }

    if (((tmpHL ^ reg16) & (tmpHL ^ res)) > 0x7fff) {
        sz5h3pnFlags |= OVERFLOW_MASK;
    }
    flagQ = true;
}

// Operación AND lógica
void Z80::and_(uint8_t oper8) {
    regA &= oper8;
    carryFlag = false;
    sz5h3pnFlags = sz53pn_addTable[regA] | HALFCARRY_MASK;
    flagQ = true;
}

// Operación XOR lógica
void Z80::xor_(uint8_t oper8) {
    regA ^= oper8;
    carryFlag = false;
    sz5h3pnFlags = sz53pn_addTable[regA];
    flagQ = true;
}

// Operación OR lógica
void Z80::or_(uint8_t oper8) {
    regA |= oper8;
    carryFlag = false;
    sz5h3pnFlags = sz53pn_addTable[regA];
    flagQ = true;
}

// Operación de comparación con el registro A
// es como SUB, pero solo afecta a los flags
// Los flags SIGN y ZERO se calculan a partir del resultado
// Los flags 3 y 5 se copian desde el operando (sigh!)
void Z80::cp(uint8_t oper8) {
    int16_t res = regA - oper8;

    carryFlag = res < 0;
    res &= 0xff;

    sz5h3pnFlags = (sz53n_addTable[oper8] & FLAG_53_MASK)
            | // No necesito preservar H, pero está a 0 en la tabla de todas formas
            (sz53n_subTable[res] & FLAG_SZHN_MASK);

    if ((res & 0x0f) > (regA & 0x0f)) {
        sz5h3pnFlags |= HALFCARRY_MASK;
    }

    if (((regA ^ oper8) & (regA ^ res)) > 0x7f) {
        sz5h3pnFlags |= OVERFLOW_MASK;
    }

    flagQ = true;
}

// DAA
void Z80::daa(void) {
    uint8_t suma = 0;
    bool carry = carryFlag;

    if ((sz5h3pnFlags & HALFCARRY_MASK) != 0 || (regA & 0x0f) > 0x09) {
        suma = 6;
    }

    if (carry || (regA > 0x99)) {
        suma |= 0x60;
    }

    if (regA > 0x99) {
        carry = true;
    }

    if ((sz5h3pnFlags & ADDSUB_MASK) != 0) {
        sub(suma);
        sz5h3pnFlags = (sz5h3pnFlags & HALFCARRY_MASK) | sz53pn_subTable[regA];
    } else {
        add(suma);
        sz5h3pnFlags = (sz5h3pnFlags & HALFCARRY_MASK) | sz53pn_addTable[regA];
    }

    carryFlag = carry;
    // Los add/sub ya ponen el resto de los flags
    flagQ = true;
}

// POP
uint16_t Z80::pop(void) {
    uint16_t word = peek16(REG_SP);
    REG_SP = REG_SP + 2;
    return word;
}

// PUSH
void Z80::push(uint16_t word) {
    poke8(--REG_SP, word >> 8, 1);
    poke8(--REG_SP, word);
}

// LDI
IRAM_ATTR void Z80::ldi(void) {

    uint8_t work8 = peek8(REG_HL);

    poke8(REG_DE, work8, 1); // 2 T-states after the write: in the next microsecond
    REG_HL++;
    REG_DE++;
    REG_BC--;
    work8 += regA;

    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZ_MASK) | (work8 & BIT3_MASK);

    if ((work8 & ADDSUB_MASK) != 0) {
        sz5h3pnFlags |= BIT5_MASK;
    }

    if (REG_BC != 0) {
        sz5h3pnFlags |= PARITY_MASK;
    }
    flagQ = true;
}

// LDD
IRAM_ATTR void Z80::ldd(void) {

    uint8_t work8 = peek8(REG_HL);

    poke8(REG_DE, work8, 1); // 2 T-states after the write: in the next microsecond
    REG_HL--;
    REG_DE--;
    REG_BC--;
    work8 += regA;

    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZ_MASK) | (work8 & BIT3_MASK);

    if ((work8 & ADDSUB_MASK) != 0) {
        sz5h3pnFlags |= BIT5_MASK;
    }

    if (REG_BC != 0) {
        sz5h3pnFlags |= PARITY_MASK;
    }
    flagQ = true;
}

// CPI
IRAM_ATTR void Z80::cpi(void) {

    uint8_t memHL = peek8(REG_HL);

    bool carry = carryFlag; // lo guardo porque cp lo toca
    cp(memHL);
    carryFlag = carry;
    REG_HL++;
    REG_BC--;
    memHL = regA - memHL - ((sz5h3pnFlags & HALFCARRY_MASK) != 0 ? 1 : 0);
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZHN_MASK) | (memHL & BIT3_MASK);

    if ((memHL & ADDSUB_MASK) != 0) {
        sz5h3pnFlags |= BIT5_MASK;
    }

    if (REG_BC != 0) {
        sz5h3pnFlags |= PARITY_MASK;
    }

    REG_WZ++;
    flagQ = true;
}

// CPD
IRAM_ATTR void Z80::cpd(void) {

    uint8_t memHL = peek8(REG_HL);

    bool carry = carryFlag; // lo guardo porque cp lo toca
    cp(memHL);
    carryFlag = carry;
    REG_HL--;
    REG_BC--;
    memHL = regA - memHL - ((sz5h3pnFlags & HALFCARRY_MASK) != 0 ? 1 : 0);
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZHN_MASK) | (memHL & BIT3_MASK);

    if ((memHL & ADDSUB_MASK) != 0) {
        sz5h3pnFlags |= BIT5_MASK;
    }

    if (REG_BC != 0) {
        sz5h3pnFlags |= PARITY_MASK;
    }

    REG_WZ--;
    flagQ = true;
}

// INI
IRAM_ATTR void Z80::ini(void) {
    REG_WZ = REG_BC;
    uint8_t work8 = Ports::input(REG_WZ++);
    iCycleCount += Iy_;
    poke8(REG_HL, work8);

    REG_B--;
    REG_HL++;

    sz5h3pnFlags = sz53pn_addTable[REG_B];
    if (work8 > 0x7f) {
        sz5h3pnFlags |= ADDSUB_MASK;
    }

    carryFlag = false;
    uint16_t tmp = work8 + ((REG_C + 1) & 255);
    if (tmp > 0xff) {
        sz5h3pnFlags |= HALFCARRY_MASK;
        carryFlag = true;
    }

    if ((sz53pn_addTable[((tmp & 0x07) ^ REG_B)]
            & PARITY_MASK) == PARITY_MASK) {
        sz5h3pnFlags |= PARITY_MASK;
    } else {
        sz5h3pnFlags &= ~PARITY_MASK;
    }
    flagQ = true;
}

// IND
IRAM_ATTR void Z80::ind(void) {
    REG_WZ = REG_BC;
    uint8_t work8 = Ports::input(REG_WZ--);
    iCycleCount += Iy_;
    poke8(REG_HL, work8);

    REG_B--;
    REG_HL--;

    sz5h3pnFlags = sz53pn_addTable[REG_B];
    if (work8 > 0x7f) {
        sz5h3pnFlags |= ADDSUB_MASK;
    }

    carryFlag = false;
    uint16_t tmp = work8 + ((REG_C - 1) & 255);
    if (tmp > 0xff) {
        sz5h3pnFlags |= HALFCARRY_MASK;
        carryFlag = true;
    }

    if ((sz53pn_addTable[((tmp & 0x07) ^ REG_B)]
            & PARITY_MASK) == PARITY_MASK) {
        sz5h3pnFlags |= PARITY_MASK;
    } else {
        sz5h3pnFlags &= ~PARITY_MASK;
    }
    flagQ = true;
}

// OUTI
IRAM_ATTR void Z80::outi(void) {

    REG_B--;
    REG_WZ = REG_BC;

    uint8_t work8 = peek8(REG_HL);

    Ports::output(REG_WZ++, work8);
    iCycleCount += Oy_;

    REG_HL++;

    carryFlag = false;
    if (work8 > 0x7f) {
        sz5h3pnFlags = sz53n_subTable[REG_B];
    } else {
        sz5h3pnFlags = sz53n_addTable[REG_B];
    }

    if ((REG_L + work8) > 0xff) {
        sz5h3pnFlags |= HALFCARRY_MASK;
        carryFlag = true;
    }

    if ((sz53pn_addTable[(((REG_L + work8) & 0x07) ^ REG_B)]
            & PARITY_MASK) == PARITY_MASK) {
        sz5h3pnFlags |= PARITY_MASK;
    }
    flagQ = true;
}

// OUTD
IRAM_ATTR void Z80::outd(void) {

    REG_B--;
    REG_WZ = REG_BC;

    uint8_t work8 = peek8(REG_HL);

    Ports::output(REG_WZ--, work8);
    iCycleCount += Oy_;

    REG_HL--;

    carryFlag = false;
    if (work8 > 0x7f) {
        sz5h3pnFlags = sz53n_subTable[REG_B];
    } else {
        sz5h3pnFlags = sz53n_addTable[REG_B];
    }

    if ((REG_L + work8) > 0xff) {
        sz5h3pnFlags |= HALFCARRY_MASK;
        carryFlag = true;
    }

    if ((sz53pn_addTable[(((REG_L + work8) & 0x07) ^ REG_B)]
            & PARITY_MASK) == PARITY_MASK) {
        sz5h3pnFlags |= PARITY_MASK;
    }
    flagQ = true;
}

// Pone a 1 el Flag Z si el bit b del registro
// r es igual a 0
/*
 * En contra de lo que afirma el Z80-Undocumented, los bits 3 y 5 toman
 * SIEMPRE el valor de los bits correspondientes del valor a comparar para
 * las instrucciones BIT n,r. Para BIT n,(HL) toman el valor del registro
 * escondido (REG_WZ), y para las BIT n, (IX/IY+n) toman el valor de los
 * bits superiores de la dirección indicada por IX/IY+n.
 *
 * 04/12/08 Confirmado el comentario anterior:
 *          http://scratchpad.wikia.com/wiki/Z80
 */
void Z80::bitTest(uint8_t mask, uint8_t reg) {
    bool zeroFlag = (mask & reg) == 0;

    sz5h3pnFlags = (sz53n_addTable[reg] & ~FLAG_SZP_MASK) | HALFCARRY_MASK;

    if (zeroFlag) {
        sz5h3pnFlags |= (PARITY_MASK | ZERO_MASK);
    }

    if (mask == SIGN_MASK && !zeroFlag) {
        sz5h3pnFlags |= SIGN_MASK;
    }
    flagQ = true;
}

//Interrupción
/* Desglose de la interrupción, según el modo:
 * IM0:
 *      M1: 7 T-Estados -> reconocer INT y decSP
 *      M2: 3 T-Estados -> escribir byte alto y decSP
 *      M3: 3 T-Estados -> escribir byte bajo y salto a N
 * IM1:
 *      M1: 7 T-Estados -> reconocer INT y decSP
 *      M2: 3 T-Estados -> escribir byte alto PC y decSP
 *      M3: 3 T-Estados -> escribir byte bajo PC y PC=0x0038
 * IM2:
 *      M1: 7 T-Estados -> reconocer INT y decSP
 *      M2: 3 T-Estados -> escribir byte alto y decSP
 *      M3: 3 T-Estados -> escribir byte bajo
 *      M4: 3 T-Estados -> leer byte bajo del vector de INT
 *      M5: 3 T-Estados -> leer byte alto y saltar a la rutina de INT
 */

IRAM_ATTR void Z80::interrupt(void) {

    regR++;

    ffIFF1 = ffIFF2 = 0;

    // A blind pile may hold HSYNC ends, which count GA lines: they go before
    if (CPCESP::crtc_jc.blind) CPCESP::crtc_jc.syncAll();
    CPCESP::Ack();

    lastFlagQ = false;

    halted = false;

    push(REG_PC); // el push añadirá 6 t-estados (+contended si toca)

    if (modeINT == IntMode::IM2) {

        iCycleCount = 28;
        if (iWSAdjust) {
            iCycleCount -= 4;
        }

        REG_PC = peek16((regI << 8) | 0xff); // +6 t-estados

    } else {

        iCycleCount = 20;
        if (iWSAdjust) {
            iCycleCount -= 4;
        }

        REG_PC = 0x0038;

    }

    REG_WZ = REG_PC;

}

// Runs the CRTC for the cycles in iCycleCount, or defers them when they would
// all go by the fast path (lazy Step, see lzAcc in CRTC.h)
static inline __attribute__((always_inline)) void stepCRTC() {

    CRTC& crtc = CPCESP::crtc_jc;

    const int n = Z80::iCycleCount >> 2;

    // An instruction is never shorter than a character (n >= 1), so a room still
    // to compute (lzRoom < 0) also fails this test: one test for the common case.
    // Written as a sign test: bltz reaches the out of line block, a blt between two
    // registers only reaches 128 bytes and the assembler turns it into bge + j
    int left = crtc.lzRoom - n;
    if (__builtin_expect(left < 0, 0)) {
        if (crtc.lzRoom < 0) crtc.lzRoom = crtc.lazyRoom();
        left = crtc.lzRoom - n;
        if (left < 0) {
            // The characters before the limit fit a fast batch too: they join the
            // pile, and only the rest needs the per character path. That rest ends
            // at the same T-state, so its interrupt timing does not change
            const int r = crtc.lzRoom;
            CPU::tstates += r << 2;
            Z80::iCycleCount -= r << 2;
            crtc.lzAcc += r;
            crtc.Sync();
            (crtc.*crtc.Step)();
            crtc.lzRoom = -1;
            return;
        }
    }

    CPU::tstates += Z80::iCycleCount;
    Z80::iCycleCount = 0;
    crtc.lzAcc += n;
    crtc.lzRoom = left;

}

IRAM_ATTR void Z80::checkINT() {

    if (EI_issued) { // EI 'delay' in effect?
        if (--EI_issued == 0) {
            ffIFF1 = ffIFF2 = 1; // 0x04; // set interrupt flip-flops
            if (CPCESP::gaInterrupt && (int32_t)(CPU::tstates - CPCESP::gaIntTS) > 0) {
                interrupt();
                stepCRTC();
            }
        }
    } else if (ffIFF1 && CPCESP::gaInterrupt && (int32_t)(CPU::tstates - CPCESP::gaIntTS) > 0) { // any interrupts pending?
        // INT raised by the Gate Array at the very end of the instruction (the last
        // HSYNC end transition processed by Step) arrives too late for it: the
        // interrupt is taken after the next instruction (CRTC Compendium 27.6)
        interrupt();
        stepCRTC();
    };

    iWSAdjust = false;

    // Still pending: the EI delay, or an interrupt not taken yet (not enabled,
    // or raised too late in the last instruction)
    intCheck = EI_issued || (ffIFF1 && CPCESP::gaInterrupt);

}

IRAM_ATTR void Z80::execute() {


    void (*dcOpcode[256])() = {
        &decodeOpcode00, &decodeOpcode01, &decodeOpcode02, &decodeOpcode03,
        &decodeOpcode04, &decodeOpcode05, &decodeOpcode06, &decodeOpcode07,
        &decodeOpcode08, &decodeOpcode09, &decodeOpcode0a, &decodeOpcode0b,
        &decodeOpcode0c, &decodeOpcode0d, &decodeOpcode0e, &decodeOpcode0f,

        &decodeOpcode10, &decodeOpcode11, &decodeOpcode12, &decodeOpcode13,
        &decodeOpcode14, &decodeOpcode15, &decodeOpcode16, &decodeOpcode17,
        &decodeOpcode18, &decodeOpcode19, &decodeOpcode1a, &decodeOpcode1b,
        &decodeOpcode1c, &decodeOpcode1d, &decodeOpcode1e, &decodeOpcode1f,

        &decodeOpcode20, &decodeOpcode21, &decodeOpcode22, &decodeOpcode23,
        &decodeOpcode24, &decodeOpcode25, &decodeOpcode26, &decodeOpcode27,
        &decodeOpcode28, &decodeOpcode29, &decodeOpcode2a, &decodeOpcode2b,
        &decodeOpcode2c, &decodeOpcode2d, &decodeOpcode2e, &decodeOpcode2f,

        &decodeOpcode30, &decodeOpcode31, &decodeOpcode32, &decodeOpcode33,
        &decodeOpcode34, &decodeOpcode35, &decodeOpcode36, &decodeOpcode37,
        &decodeOpcode38, &decodeOpcode39, &decodeOpcode3a, &decodeOpcode3b,
        &decodeOpcode3c, &decodeOpcode3d, &decodeOpcode3e, &decodeOpcode3f,

        &decodeOpcode40, &decodeOpcode41, &decodeOpcode42, &decodeOpcode43,
        &decodeOpcode44, &decodeOpcode45, &decodeOpcode46, &decodeOpcode47,
        &decodeOpcode48, &decodeOpcode49, &decodeOpcode4a, &decodeOpcode4b,
        &decodeOpcode4c, &decodeOpcode4d, &decodeOpcode4e, &decodeOpcode4f,

        &decodeOpcode50, &decodeOpcode51, &decodeOpcode52, &decodeOpcode53,
        &decodeOpcode54, &decodeOpcode55, &decodeOpcode56, &decodeOpcode57,
        &decodeOpcode58, &decodeOpcode59, &decodeOpcode5a, &decodeOpcode5b,
        &decodeOpcode5c, &decodeOpcode5d, &decodeOpcode5e, &decodeOpcode5f,

        &decodeOpcode60, &decodeOpcode61, &decodeOpcode62, &decodeOpcode63,
        &decodeOpcode64, &decodeOpcode65, &decodeOpcode66, &decodeOpcode67,
        &decodeOpcode68, &decodeOpcode69, &decodeOpcode6a, &decodeOpcode6b,
        &decodeOpcode6c, &decodeOpcode6d, &decodeOpcode6e, &decodeOpcode6f,

        &decodeOpcode70, &decodeOpcode71, &decodeOpcode72, &decodeOpcode73,
        &decodeOpcode74, &decodeOpcode75, &decodeOpcode76, &decodeOpcode77,
        &decodeOpcode78, &decodeOpcode79, &decodeOpcode7a, &decodeOpcode7b,
        &decodeOpcode7c, &decodeOpcode7d, &decodeOpcode7e, &decodeOpcode7f,

        &decodeOpcode80, &decodeOpcode81, &decodeOpcode82, &decodeOpcode83,
        &decodeOpcode84, &decodeOpcode85, &decodeOpcode86, &decodeOpcode87,
        &decodeOpcode88, &decodeOpcode89, &decodeOpcode8a, &decodeOpcode8b,
        &decodeOpcode8c, &decodeOpcode8d, &decodeOpcode8e, &decodeOpcode8f,

        &decodeOpcode90, &decodeOpcode91, &decodeOpcode92, &decodeOpcode93,
        &decodeOpcode94, &decodeOpcode95, &decodeOpcode96, &decodeOpcode97,
        &decodeOpcode98, &decodeOpcode99, &decodeOpcode9a, &decodeOpcode9b,
        &decodeOpcode9c, &decodeOpcode9d, &decodeOpcode9e, &decodeOpcode9f,

        &decodeOpcodea0, &decodeOpcodea1, &decodeOpcodea2, &decodeOpcodea3,
        &decodeOpcodea4, &decodeOpcodea5, &decodeOpcodea6, &decodeOpcodea7,
        &decodeOpcodea8, &decodeOpcodea9, &decodeOpcodeaa, &decodeOpcodeab,
        &decodeOpcodeac, &decodeOpcodead, &decodeOpcodeae, &decodeOpcodeaf,

        &decodeOpcodeb0, &decodeOpcodeb1, &decodeOpcodeb2, &decodeOpcodeb3,
        &decodeOpcodeb4, &decodeOpcodeb5, &decodeOpcodeb6, &decodeOpcodeb7,
        &decodeOpcodeb8, &decodeOpcodeb9, &decodeOpcodeba, &decodeOpcodebb,
        &decodeOpcodebc, &decodeOpcodebd, &decodeOpcodebe, &decodeOpcodebf,

        &decodeOpcodec0, &decodeOpcodec1, &decodeOpcodec2, &decodeOpcodec3,
        &decodeOpcodec4, &decodeOpcodec5, &decodeOpcodec6, &decodeOpcodec7,
        &decodeOpcodec8, &decodeOpcodec9, &decodeOpcodeca, &decodeOpcodecb,
        &decodeOpcodecc, &decodeOpcodecd, &decodeOpcodece, &decodeOpcodecf,

        &decodeOpcoded0, &decodeOpcoded1, &decodeOpcoded2, &decodeOpcoded3,
        &decodeOpcoded4, &decodeOpcoded5, &decodeOpcoded6, &decodeOpcoded7,
        &decodeOpcoded8, &decodeOpcoded9, &decodeOpcodeda, &decodeOpcodedb,
        &decodeOpcodedc, &decodeOpcodedd, &decodeOpcodede, &decodeOpcodedf,

        &decodeOpcodee0, &decodeOpcodee1, &decodeOpcodee2, &decodeOpcodee3,
        &decodeOpcodee4, &decodeOpcodee5, &decodeOpcodee6, &decodeOpcodee7,
        &decodeOpcodee8, &decodeOpcodee9, &decodeOpcodeea, &decodeOpcodeeb,
        &decodeOpcodeec, &decodeOpcodeed, &decodeOpcodeee, &decodeOpcodeef,

        &decodeOpcodef0, &decodeOpcodef1, &decodeOpcodef2, &decodeOpcodef3,
        &decodeOpcodef4, &decodeOpcodef5, &decodeOpcodef6, &decodeOpcodef7,
        &decodeOpcodef8, &decodeOpcodef9, &decodeOpcodefa, &decodeOpcodefb,
        &decodeOpcodefc, &decodeOpcodefd, &decodeOpcodefe, &decodeOpcodeff

    };

    // The table above is what the loop dispatches by, and a copy for this frame: a cartridge
    // (Cartridge.cpp) that waits for a RET arms it through execTable, and it stays armed over the
    // frames (cartRetArmed). Once per frame, nothing per instruction
    execTable = dcOpcode;
    if (__builtin_expect(cartRetArmed, 0)) dcOpcode[0xC9] = &cartRetOp;

    intCheck = 1;

    // A frame always has instructions left to run here (tstates is what the last
    // instruction of the previous frame overran), so the test can go at the end
    if (CPU::tstates < 79872) do {

        regR++;


        if (__builtin_expect(!halted, 1)) {

            uint8_t pg = REG_PC >> 14;
            opCode = MemESP::read_ram[pg][REG_PC & 0x3FFF];

            REG_PC++;

            flagQ = false;
            dcOpcode[opCode]();
            lastFlagQ = flagQ;

        } else {

            // HALT: the CPU runs NOPs, one per microsecond. With nothing that can
            // interrupt it (intCheck clear), none can until the next CRTC event, so
            // all of them up to it (the room of the lazy pile) or up to the end of
            // the frame go in one iteration: the same R increments, T-states and
            // characters as that many iterations
            int k = 1;
            if (!intCheck) {
                CRTC& crtc = CPCESP::crtc_jc;
                if (crtc.lzRoom < 0) crtc.lzRoom = crtc.lazyRoom();
                const int left = (79872 - (int) CPU::tstates + 3) >> 2;
                k = crtc.lzRoom < left ? crtc.lzRoom : left;
                if (k < 1) k = 1;
                regR += k - 1;
            }
            iCycleCount = k << 2;

        }


        stepCRTC();


        // checkINT only does something with an EI in effect or an interrupt that
        // can be taken (intCheck); otherwise all it does is clear iWSAdjust
        if (__builtin_expect(intCheck, 0)) checkINT(); else {
            iWSAdjust = false;
        }


    } while (CPU::tstates < 79872);


    execTable = nullptr; // The table was this frame's, on the stack

    // Draw the deferred characters before the frame is handed over (OSD, video
    // settings and snapshots change the CRTC between frames)
    CPCESP::crtc_jc.Sync();
    CPCESP::crtc_jc.lzRoom = -1;

    // The disk turned to the end of the frame (../UPD765_REM)
    CPU::tstates_diff = CPCESP::upd765FDC.Step(CPU::tstates_diff + CPU::tstates - CPU::prev_tstates);

    CPU::tstates -= 79872;
    CPU::global_tstates += 79872; // global_tstates + tstates: a clock that never goes back (the tape's)

    CPCESP::gaIntTS -= 79872;

    CPU::prev_tstates = CPU::tstates;

}

#define INC_ICYCLES(num) iCycleCount = cc_op[num];


void Z80::decodeOpcode00() { /* NOP */

    INC_ICYCLES(0x00)

}

void Z80::decodeOpcode01() { /* LD BC,nn */

    INC_ICYCLES(0x01)

    REG_BC = peek16(REG_PC);
    REG_PC = REG_PC + 2;

}

void Z80::decodeOpcode02() { /* LD (BC),A */

    INC_ICYCLES(0x02)

    poke8(REG_BC, regA);
    REG_W = regA;
    REG_Z = REG_C + 1;

}

void Z80::decodeOpcode03() { /* INC BC */

    INC_ICYCLES(0x03)

    REG_BC++;

    iWSAdjust=true;

}

void Z80::decodeOpcode04() { /* INC B */

    INC_ICYCLES(0x04)

    inc8(REG_B);

}

void Z80::decodeOpcode05() { /* DEC B */

    INC_ICYCLES(0x05)

    dec8(REG_B);

}

void Z80::decodeOpcode06() { /* LD B,n */

    INC_ICYCLES(0x06)

    REG_B = peek8(REG_PC);
    REG_PC++;

}

void Z80::decodeOpcode07() { /* RLCA */

    INC_ICYCLES(0x07)

    carryFlag = (regA > 0x7f);
    regA <<= 1;
    if (carryFlag) {
        regA |= CARRY_MASK;
    }
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZP_MASK) | (regA & FLAG_53_MASK);
    flagQ = true;
}

void Z80::decodeOpcode08() { /* EX AF,AF' */

    INC_ICYCLES(0x08)

    uint8_t work8 = regA;
    regA = REG_Ax;
    REG_Ax = work8;

    work8 = getFlags();
    setFlags(REG_Fx);
    REG_Fx = work8;
}

void Z80::decodeOpcode09() { /* ADD HL,BC */

    INC_ICYCLES(0x09)

    add16(regHL, REG_BC);
}

void Z80::decodeOpcode0a() { /* LD A,(BC) */

    INC_ICYCLES(0x0a)

    regA = peek8(REG_BC);
    REG_WZ = REG_BC + 1;
}

void Z80::decodeOpcode0b() { /* DEC BC */

    INC_ICYCLES(0x0b)

    REG_BC--;
    iWSAdjust=true;

}

void Z80::decodeOpcode0c() { /* INC C */

    INC_ICYCLES(0x0c)

    inc8(REG_C);

}

void Z80::decodeOpcode0d() { /* DEC C */

    INC_ICYCLES(0x0d)

    dec8(REG_C);

}

void Z80::decodeOpcode0e() { /* LD C,n */
    INC_ICYCLES(0x0e)

    REG_C = peek8(REG_PC);
    REG_PC++;
}

void Z80::decodeOpcode0f() { /* RRCA */

    INC_ICYCLES(0x0f)

    carryFlag = (regA & CARRY_MASK) != 0;
    regA >>= 1;
    if (carryFlag) {
        regA |= SIGN_MASK;
    }
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZP_MASK) | (regA & FLAG_53_MASK);
    flagQ = true;
}

void Z80::decodeOpcode10() { /* DJNZ e */

    INC_ICYCLES(0x10)

    int8_t offset = peek8(REG_PC);
    if (--REG_B != 0) {

        iCycleCount += cc_ex[0x10];

        REG_PC = REG_WZ = REG_PC + offset + 1;
    } else {
        REG_PC++;
    }
}

void Z80::decodeOpcode11() { /* LD DE,nn */

    INC_ICYCLES(0x11)

    REG_DE = peek16(REG_PC);
    REG_PC = REG_PC + 2;

}

void Z80::decodeOpcode12() { /* LD (DE),A */

    INC_ICYCLES(0x12)

    poke8(REG_DE, regA);
    REG_W = regA;
    REG_Z = REG_E + 1;

}

void Z80::decodeOpcode13() { /* INC DE */

    INC_ICYCLES(0x13)

    REG_DE++;

    iWSAdjust=true;

}

void Z80::decodeOpcode14() { /* INC D */

    INC_ICYCLES(0x14)

    inc8(REG_D);

}

void Z80::decodeOpcode15() { /* DEC D */

    INC_ICYCLES(0x15)

    dec8(REG_D);

}

void Z80::decodeOpcode16() { /* LD D,n */

    INC_ICYCLES(0x16)

    REG_D = peek8(REG_PC);

    REG_PC++;
}

void Z80::decodeOpcode17() { /* RLA */

    INC_ICYCLES(0x17)

    bool oldCarry = carryFlag;
    carryFlag = regA > 0x7f;
    regA <<= 1;
    if (oldCarry) {
        regA |= CARRY_MASK;
    }
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZP_MASK) | (regA & FLAG_53_MASK);
    flagQ = true;
}

void Z80::decodeOpcode18() { /* JR e */

    INC_ICYCLES(0x18)

    int8_t offset = peek8(REG_PC);

    REG_PC = REG_WZ = REG_PC + offset + 1;

}

void Z80::decodeOpcode19() { /* ADD HL,DE */

    INC_ICYCLES(0x19)

    add16(regHL, REG_DE);

}

void Z80::decodeOpcode1a() { /* LD A,(DE) */

    INC_ICYCLES(0x1a)

    regA = peek8(REG_DE);
    REG_WZ = REG_DE + 1;
}

void Z80::decodeOpcode1b() { /* DEC DE */

    INC_ICYCLES(0x1b)

    REG_DE--;

    iWSAdjust=true;

}

void Z80::decodeOpcode1c() { /* INC E */

    INC_ICYCLES(0x1c)

    inc8(REG_E);
}

void Z80::decodeOpcode1d() { /* DEC E */

    INC_ICYCLES(0x1d)

    dec8(REG_E);

}

void Z80::decodeOpcode1e() { /* LD E,n */

    INC_ICYCLES(0x1e)

    REG_E = peek8(REG_PC);
    REG_PC++;

}

void Z80::decodeOpcode1f() { /* RRA */

    INC_ICYCLES(0x1f)

    bool oldCarry = carryFlag;
    carryFlag = (regA & CARRY_MASK) != 0;
    regA >>= 1;
    if (oldCarry) {
        regA |= SIGN_MASK;
    }
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZP_MASK) | (regA & FLAG_53_MASK);
    flagQ = true;

}

void Z80::decodeOpcode20() { /* JR NZ,e */

    INC_ICYCLES(0x20)

    int8_t offset = peek8(REG_PC);
    if ((sz5h3pnFlags & ZERO_MASK) == 0) {

        iCycleCount += cc_ex[0x20];

        REG_PC += offset + 1;
        REG_WZ = REG_PC;
    } else {
        REG_PC++;
    }
}

void Z80::decodeOpcode21() { /* LD HL,nn */

    INC_ICYCLES(0x21)

    REG_HL = peek16(REG_PC);
    REG_PC = REG_PC + 2;
}

void Z80::decodeOpcode22() { /* LD (nn),HL */

    INC_ICYCLES(0x22)

    REG_WZ = peek16(REG_PC);
    poke16(REG_WZ, regHL);
    REG_WZ++;
    REG_PC = REG_PC + 2;
}

void Z80::decodeOpcode23() { /* INC HL */

    INC_ICYCLES(0x23)

    REG_HL++;

    iWSAdjust=true;

}

void Z80::decodeOpcode24() { /* INC H */

    INC_ICYCLES(0x24)

    inc8(REG_H);
}

void Z80::decodeOpcode25() { /* DEC H */

    INC_ICYCLES(0x25)

    dec8(REG_H);
}

void Z80::decodeOpcode26() { /* LD H,n */

    INC_ICYCLES(0x26)

    REG_H = peek8(REG_PC);
    REG_PC++;
}

void Z80::decodeOpcode27() { /* DAA */

    INC_ICYCLES(0x27)

    daa();
}

void Z80::decodeOpcode28() { /* JR Z,e */

    INC_ICYCLES(0x28)

    int8_t offset = peek8(REG_PC);

    if ((sz5h3pnFlags & ZERO_MASK) != 0) {

        iCycleCount += cc_ex[0x28];

        REG_PC += offset + 1;
        REG_WZ = REG_PC;
    } else {
        REG_PC++;
    }
}

void Z80::decodeOpcode29() { /* ADD HL,HL */
    INC_ICYCLES(0x29)
    add16(regHL, REG_HL);
}

void Z80::decodeOpcode2a() { /* LD HL,(nn) */

    INC_ICYCLES(0x2a)

    REG_WZ = peek16(REG_PC);
    REG_HL = peek16(REG_WZ);
    REG_WZ++;
    REG_PC = REG_PC + 2;
}

void Z80::decodeOpcode2b() { /* DEC HL */

    INC_ICYCLES(0x2b)

    REG_HL--;

    iWSAdjust=true;

}

void Z80::decodeOpcode2c() { /* INC L */

    INC_ICYCLES(0x2c)

    inc8(REG_L);
}

void Z80::decodeOpcode2d() { /* DEC L */

    INC_ICYCLES(0x2d)

    dec8(REG_L);
}

void Z80::decodeOpcode2e() { /* LD L,n */

    INC_ICYCLES(0x2e)

    REG_L = peek8(REG_PC);
    REG_PC++;
}

void Z80::decodeOpcode2f() { /* CPL */

    INC_ICYCLES(0x2f)

    regA ^= 0xff;
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZP_MASK) | HALFCARRY_MASK
            | (regA & FLAG_53_MASK) | ADDSUB_MASK;
    flagQ = true;
}

void Z80::decodeOpcode30() { /* JR NC,e */

    INC_ICYCLES(0x30)

    int8_t offset = peek8(REG_PC);

    if (!carryFlag) {

        iCycleCount += cc_ex[0x30];

        REG_PC += offset + 1;
        REG_WZ = REG_PC;
    } else {
        REG_PC++;
    }
}

void Z80::decodeOpcode31() { /* LD SP,nn */

    INC_ICYCLES(0x31)

    REG_SP = peek16(REG_PC);
    REG_PC = REG_PC + 2;
}

void Z80::decodeOpcode32() { /* LD (nn),A */

    INC_ICYCLES(0x32)

    REG_WZ = peek16(REG_PC);
    poke8(REG_WZ, regA);
    REG_WZ = (regA << 8) | ((REG_WZ + 1) & 0xff);
    REG_PC = REG_PC + 2;
}

void Z80::decodeOpcode33() { /* INC SP */

    INC_ICYCLES(0x33)

    REG_SP++;

    iWSAdjust=true;

}

void Z80::decodeOpcode34() { /* INC (HL) */

    INC_ICYCLES(0x34)

    uint8_t work8 = peek8(REG_HL);
    inc8(work8);
    poke8(REG_HL, work8);
}

void Z80::decodeOpcode35() { /* DEC (HL) */

    INC_ICYCLES(0x35)

    uint8_t work8 = peek8(REG_HL);
    dec8(work8);
    poke8(REG_HL, work8);
}

void Z80::decodeOpcode36() { /* LD (HL),n */

    INC_ICYCLES(0x36)

    poke8(REG_HL, peek8(REG_PC));

    REG_PC++;

}

void Z80::decodeOpcode37() { /* SCF */

    INC_ICYCLES(0x37)

    uint8_t regQ = lastFlagQ ? sz5h3pnFlags : 0;
    carryFlag = true;
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZP_MASK) | (((regQ ^ sz5h3pnFlags) | regA) & FLAG_53_MASK);
    flagQ = true;
}

void Z80::decodeOpcode38() { /* JR C,e */

    INC_ICYCLES(0x38)

    int8_t offset = peek8(REG_PC);

    if (carryFlag) {

        iCycleCount += cc_ex[0x38];

        REG_PC += offset + 1;
        REG_WZ = REG_PC;

    } else {
        REG_PC++;
    }

}

void Z80::decodeOpcode39() { /* ADD HL,SP */

    INC_ICYCLES(0x39)

    add16(regHL, REG_SP);
}

void Z80::decodeOpcode3a() { /* LD A,(nn) */

    INC_ICYCLES(0x3a)

    REG_WZ = peek16(REG_PC);
    regA = peek8(REG_WZ);
    REG_WZ++;
    REG_PC = REG_PC + 2;
}

void Z80::decodeOpcode3b() { /* DEC SP */

    INC_ICYCLES(0x3b)

    REG_SP--;

    iWSAdjust=true;

}

void Z80::decodeOpcode3c() { /* INC A */
    INC_ICYCLES(0x3c)
    inc8(regA);
}

void Z80::decodeOpcode3d() { /* DEC A */
    INC_ICYCLES(0x3d)
    dec8(regA);
}

void Z80::decodeOpcode3e() { /* LD A,n */
    INC_ICYCLES(0x3e)
    regA = peek8(REG_PC);
    REG_PC++;
}

void Z80::decodeOpcode3f() { /* CCF */

    INC_ICYCLES(0x3f)

    uint8_t regQ = lastFlagQ ? sz5h3pnFlags : 0;
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZP_MASK) | (((regQ ^ sz5h3pnFlags) | regA) & FLAG_53_MASK);
    if (carryFlag) {
        sz5h3pnFlags |= HALFCARRY_MASK;
    }
    carryFlag = !carryFlag;
    flagQ = true;
}

void Z80::decodeOpcode40() { /* LD B,B */

    INC_ICYCLES(0x40)

}

void Z80::decodeOpcode41() { /* LD B,C */
    INC_ICYCLES(0x41)
    REG_B = REG_C;
}

void Z80::decodeOpcode42() { /* LD B,D */
    INC_ICYCLES(0x42)
    REG_B = REG_D;
}

void Z80::decodeOpcode43() { /* LD B,E */
    INC_ICYCLES(0x43)
    REG_B = REG_E;
}

void Z80::decodeOpcode44() { /* LD B,H */
    INC_ICYCLES(0x44)
    REG_B = REG_H;
}

void Z80::decodeOpcode45() { /* LD B,L */
    INC_ICYCLES(0x45)
    REG_B = REG_L;
}

void Z80::decodeOpcode46() { /* LD B,(HL) */
    INC_ICYCLES(0x46)
    REG_B = peek8(REG_HL);
}

void Z80::decodeOpcode47() { /* LD B,A */
    INC_ICYCLES(0x47)
    REG_B = regA;
}

void Z80::decodeOpcode48() { /* LD C,B */
    INC_ICYCLES(0x48)
    REG_C = REG_B;
}

void Z80::decodeOpcode49() {
    INC_ICYCLES(0x49)
}

void Z80::decodeOpcode4a() { /* LD C,D */
    INC_ICYCLES(0x4a)
    REG_C = REG_D;
}

void Z80::decodeOpcode4b() { /* LD C,E */
    INC_ICYCLES(0x4b)
    REG_C = REG_E;
}

void Z80::decodeOpcode4c() { /* LD C,H */
    INC_ICYCLES(0x4c)
    REG_C = REG_H;
}

void Z80::decodeOpcode4d() { /* LD C,L */
    INC_ICYCLES(0x4d)
    REG_C = REG_L;
}

void Z80::decodeOpcode4e() { /* LD C,(HL) */
    INC_ICYCLES(0x4e)
    REG_C = peek8(REG_HL);
}

void Z80::decodeOpcode4f() { /* LD C,A */
    INC_ICYCLES(0x4f)
    REG_C = regA;
}

void Z80::decodeOpcode50() { /* LD D,B */
    INC_ICYCLES(0x50)
    REG_D = REG_B;
}

void Z80::decodeOpcode51() { /* LD D,C */
    INC_ICYCLES(0x51)
    REG_D = REG_C;
}

void Z80::decodeOpcode52() {
    INC_ICYCLES(0x52)
}

void Z80::decodeOpcode53() { /* LD D,E */
    INC_ICYCLES(0x53)
    REG_D = REG_E;
}


void Z80::decodeOpcode54() { /* LD D,H */
    INC_ICYCLES(0x54)
    REG_D = REG_H;
}


void Z80::decodeOpcode55() { /* LD D,L */
    INC_ICYCLES(0x55)
    REG_D = REG_L;
}


void Z80::decodeOpcode56() { /* LD D,(HL) */
    INC_ICYCLES(0x56)
    REG_D = peek8(REG_HL);
}


void Z80::decodeOpcode57() { /* LD D,A */
    INC_ICYCLES(0x57)
    REG_D = regA;
}

void Z80::decodeOpcode58() { /* LD E,B */
    INC_ICYCLES(0x58)
    REG_E = REG_B;
}

void Z80::decodeOpcode59() { /* LD E,C */
    INC_ICYCLES(0x59)
    REG_E = REG_C;
}

void Z80::decodeOpcode5a() { /* LD E,D */
    INC_ICYCLES(0x5a)
    REG_E = REG_D;
}

void Z80::decodeOpcode5b() {
    INC_ICYCLES(0x5b)
}

void Z80::decodeOpcode5c() { /* LD E,H */
    INC_ICYCLES(0x5c)
    REG_E = REG_H;
}

void Z80::decodeOpcode5d() { /* LD E,L */
    INC_ICYCLES(0x5d)
    REG_E = REG_L;
}

void Z80::decodeOpcode5e() { /* LD E,(HL) */
    INC_ICYCLES(0x5e)
    REG_E = peek8(REG_HL);
}

void Z80::decodeOpcode5f() { /* LD E,A */
    INC_ICYCLES(0x5f)
    REG_E = regA;
}

void Z80::decodeOpcode60() { /* LD H,B */
    INC_ICYCLES(0x60)
    REG_H = REG_B;
}

void Z80::decodeOpcode61() { /* LD H,C */
    INC_ICYCLES(0x61)
    REG_H = REG_C;
}

void Z80::decodeOpcode62() { /* LD H,D */
    INC_ICYCLES(0x62)
    REG_H = REG_D;
}

void Z80::decodeOpcode63() { /* LD H,E */
    INC_ICYCLES(0x63)
    REG_H = REG_E;
}

void Z80::decodeOpcode64() {
    INC_ICYCLES(0x64)
}

void Z80::decodeOpcode65() { /* LD H,L */
    INC_ICYCLES(0x65)
    REG_H = REG_L;
}

void Z80::decodeOpcode66() { /* LD H,(HL) */
    INC_ICYCLES(0x66)
    REG_H = peek8(REG_HL);
}

void Z80::decodeOpcode67() { /* LD H,A */
    INC_ICYCLES(0x67)
    REG_H = regA;
}

void Z80::decodeOpcode68() { /* LD L,B */
    INC_ICYCLES(0x68)
    REG_L = REG_B;
}

void Z80::decodeOpcode69() { /* LD L,C */
    INC_ICYCLES(0x69)
    REG_L = REG_C;
}

void Z80::decodeOpcode6a() { /* LD L,D */
    INC_ICYCLES(0x6a)
    REG_L = REG_D;
}

void Z80::decodeOpcode6b() { /* LD L,E */
    INC_ICYCLES(0x6b)
    REG_L = REG_E;
}

void Z80::decodeOpcode6c() { /* LD L,H */
    INC_ICYCLES(0x6c)
    REG_L = REG_H;
}

void Z80::decodeOpcode6d() {
    INC_ICYCLES(0x6d)
}

void Z80::decodeOpcode6e() { /* LD L,(HL) */
    INC_ICYCLES(0x6e)
    REG_L = peek8(REG_HL);
}

void Z80::decodeOpcode6f() { /* LD L,A */
    INC_ICYCLES(0x6f)
    REG_L = regA;
}

void Z80::decodeOpcode70() { /* LD (HL),B */
    INC_ICYCLES(0x70)
    poke8(REG_HL, REG_B);
}

void Z80::decodeOpcode71() { /* LD (HL),C */
    INC_ICYCLES(0x71)
    poke8(REG_HL, REG_C);
}

void Z80::decodeOpcode72() { /* LD (HL),D */
    INC_ICYCLES(0x72)
    poke8(REG_HL, REG_D);
}

void Z80::decodeOpcode73() { /* LD (HL),E */
    INC_ICYCLES(0x73)
    poke8(REG_HL, REG_E);
}

void Z80::decodeOpcode74() { /* LD (HL),H */
    INC_ICYCLES(0x74)
    poke8(REG_HL, REG_H);
}

void Z80::decodeOpcode75() { /* LD (HL),L */
    INC_ICYCLES(0x75)
    poke8(REG_HL, REG_L);
}

void Z80::decodeOpcode76() { /* HALT */
    INC_ICYCLES(0x76)
    halted = true;
}

void Z80::decodeOpcode77() { /* LD (HL),A */
    INC_ICYCLES(0x77)
    poke8(REG_HL, regA);
}

void Z80::decodeOpcode78() { /* LD A,B */
    INC_ICYCLES(0x78)
    regA = REG_B;
}

void Z80::decodeOpcode79() { /* LD A,C */
    INC_ICYCLES(0x79)
    regA = REG_C;
}

void Z80::decodeOpcode7a() { /* LD A,D */
    INC_ICYCLES(0x7a)
    regA = REG_D;
}

void Z80::decodeOpcode7b() { /* LD A,E */
    INC_ICYCLES(0x7b)
    regA = REG_E;
}

void Z80::decodeOpcode7c() { /* LD A,H */
    INC_ICYCLES(0x7c)
    regA = REG_H;
}

void Z80::decodeOpcode7d() { /* LD A,L */
    INC_ICYCLES(0x7d)
    regA = REG_L;
}

void Z80::decodeOpcode7e() { /* LD A,(HL) */
    INC_ICYCLES(0x7e)
    regA = peek8(REG_HL);
}

void Z80::decodeOpcode7f() {
    INC_ICYCLES(0x7f)
}

void Z80::decodeOpcode80() { /* ADD A,B */
    INC_ICYCLES(0x80)
    add(REG_B);
}
void Z80::decodeOpcode81() { /* ADD A,C */
    INC_ICYCLES(0x81)
    add(REG_C);
}
void Z80::decodeOpcode82() { /* ADD A,D */
    INC_ICYCLES(0x82)
    add(REG_D);

}
void Z80::decodeOpcode83() { /* ADD A,E */
    INC_ICYCLES(0x83)
    add(REG_E);

}
void Z80::decodeOpcode84() { /* ADD A,H */
    INC_ICYCLES(0x84)
    add(REG_H);

}
void Z80::decodeOpcode85() { /* ADD A,L */
    INC_ICYCLES(0x85)
    add(REG_L);

}
void Z80::decodeOpcode86() { /* ADD A,(HL) */
    INC_ICYCLES(0x86)

    add(peek8(REG_HL));

}
void Z80::decodeOpcode87() { /* ADD A,A */
    INC_ICYCLES(0x87)
    add(regA);
}

void Z80::decodeOpcode88() { /* ADC A,B */
    INC_ICYCLES(0x88)
    adc(REG_B);
}

void Z80::decodeOpcode89() { /* ADC A,C */
    INC_ICYCLES(0x89)
    adc(REG_C);
}

void Z80::decodeOpcode8a() { /* ADC A,D */
    INC_ICYCLES(0x8a)
    adc(REG_D);
}

void Z80::decodeOpcode8b() { /* ADC A,E */
    INC_ICYCLES(0x8b)
    adc(REG_E);
}

void Z80::decodeOpcode8c() { /* ADC A,H */
    INC_ICYCLES(0x8c)
    adc(REG_H);
}

void Z80::decodeOpcode8d() { /* ADC A,L */
    INC_ICYCLES(0x8d)
    adc(REG_L);
}

void Z80::decodeOpcode8e() { /* ADC A,(HL) */
    INC_ICYCLES(0x8e)

    adc(peek8(REG_HL));

}
void Z80::decodeOpcode8f() { /* ADC A,A */
    INC_ICYCLES(0x8f)
    adc(regA);
}

void Z80::decodeOpcode90() { /* SUB B */
    INC_ICYCLES(0x90)
    sub(REG_B);
}

void Z80::decodeOpcode91() { /* SUB C */
    INC_ICYCLES(0x91)
    sub(REG_C);
}

void Z80::decodeOpcode92() { /* SUB D */
    INC_ICYCLES(0x92)
    sub(REG_D);
}

void Z80::decodeOpcode93() { /* SUB E */
    INC_ICYCLES(0x93)
    sub(REG_E);
}

void Z80::decodeOpcode94() { /* SUB H */
    INC_ICYCLES(0x94)
    sub(REG_H);
}

void Z80::decodeOpcode95() { /* SUB L */
    INC_ICYCLES(0x95)
    sub(REG_L);
}

void Z80::decodeOpcode96() { /* SUB (HL) */
    INC_ICYCLES(0x96)

    sub(peek8(REG_HL));

}

void Z80::decodeOpcode97() { /* SUB A */
    INC_ICYCLES(0x97)
    sub(regA);
}

void Z80::decodeOpcode98() { /* SBC A,B */
    INC_ICYCLES(0x98)
    sbc(REG_B);
}

void Z80::decodeOpcode99() { /* SBC A,C */
    INC_ICYCLES(0x99)
    sbc(REG_C);
}

void Z80::decodeOpcode9a() { /* SBC A,D */
    INC_ICYCLES(0x9a)
    sbc(REG_D);
}

void Z80::decodeOpcode9b() { /* SBC A,E */
    INC_ICYCLES(0x9b)
    sbc(REG_E);
}

void Z80::decodeOpcode9c() { /* SBC A,H */
    INC_ICYCLES(0x9c)
    sbc(REG_H);
}

void Z80::decodeOpcode9d() { /* SBC A,L */
    INC_ICYCLES(0x9d)
    sbc(REG_L);
}

void Z80::decodeOpcode9e() { /* SBC A,(HL) */
    INC_ICYCLES(0x9e)

    sbc(peek8(REG_HL));

}

void Z80::decodeOpcode9f() { /* SBC A,A */
    INC_ICYCLES(0x9f)
    sbc(regA);
}

void Z80::decodeOpcodea0() { /* AND B */
    INC_ICYCLES(0xa0)
    and_(REG_B);
}

void Z80::decodeOpcodea1() { /* AND C */
    INC_ICYCLES(0xa1)
    and_(REG_C);
}

void Z80::decodeOpcodea2() { /* AND D */
    INC_ICYCLES(0xa2)
    and_(REG_D);
}

void Z80::decodeOpcodea3() { /* AND E */
    INC_ICYCLES(0xa3)
    and_(REG_E);
}

void Z80::decodeOpcodea4() { /* AND H */
    INC_ICYCLES(0xa4)
    and_(REG_H);
}

void Z80::decodeOpcodea5() { /* AND L */
    INC_ICYCLES(0xa5)
    and_(REG_L);
}

void Z80::decodeOpcodea6() { /* AND (HL) */
    INC_ICYCLES(0xa6)

    and_(peek8(REG_HL));

}

void Z80::decodeOpcodea7() { /* AND A */
    INC_ICYCLES(0xa7)
    and_(regA);
}

void Z80::decodeOpcodea8() { /* XOR B */
    INC_ICYCLES(0xa8)
    xor_(REG_B);
}

void Z80::decodeOpcodea9() { /* XOR C */
    INC_ICYCLES(0xa9)
    xor_(REG_C);
}

void Z80::decodeOpcodeaa() { /* XOR D */
    INC_ICYCLES(0xaa)
    xor_(REG_D);
}

void Z80::decodeOpcodeab() { /* XOR E */
    INC_ICYCLES(0xab)
    xor_(REG_E);
}

void Z80::decodeOpcodeac() { /* XOR H */
    INC_ICYCLES(0xac)
    xor_(REG_H);
}

void Z80::decodeOpcodead() { /* XOR L */
    INC_ICYCLES(0xad)
    xor_(REG_L);
}

void Z80::decodeOpcodeae() { /* XOR (HL) */
    INC_ICYCLES(0xae)

    xor_(peek8(REG_HL));

}

void Z80::decodeOpcodeaf() { /* XOR A */
    INC_ICYCLES(0xaf)
    xor_(regA);
}

void Z80::decodeOpcodeb0() { /* OR B */
    INC_ICYCLES(0xb0)
    or_(REG_B);
}

void Z80::decodeOpcodeb1() { /* OR C */
    INC_ICYCLES(0xb1)
    or_(REG_C);
}

void Z80::decodeOpcodeb2() { /* OR D */
    INC_ICYCLES(0xb2)
    or_(REG_D);
}

void Z80::decodeOpcodeb3() { /* OR E */
    INC_ICYCLES(0xb3)
    or_(REG_E);
}

void Z80::decodeOpcodeb4() { /* OR H */
    INC_ICYCLES(0xb4)
    or_(REG_H);
}

void Z80::decodeOpcodeb5() { /* OR L */
    INC_ICYCLES(0xb5)
    or_(REG_L);
}

void Z80::decodeOpcodeb6() { /* OR (HL) */
    INC_ICYCLES(0xb6)

    or_(peek8(REG_HL));

}

void Z80::decodeOpcodeb7() { /* OR A */
    INC_ICYCLES(0xb7)
    or_(regA);

}

void Z80::decodeOpcodeb8() { /* CP B */
    INC_ICYCLES(0xb8)
    cp(REG_B);

}

void Z80::decodeOpcodeb9() { /* CP C */
    INC_ICYCLES(0xb9)

    cp(REG_C);

}

void Z80::decodeOpcodeba() { /* CP D */
    INC_ICYCLES(0xba)

    cp(REG_D);

}

void Z80::decodeOpcodebb() { /* CP E */
    INC_ICYCLES(0xbb)

    cp(REG_E);

}

void Z80::decodeOpcodebc() { /* CP H */
    INC_ICYCLES(0xbc)

    cp(REG_H);

}

void Z80::decodeOpcodebd() { /* CP L */
    INC_ICYCLES(0xbd)

    cp(REG_L);

}

void Z80::decodeOpcodebe() { /* CP (HL) */
    INC_ICYCLES(0xbe)

    cp(peek8(REG_HL));

}

/*IRAM_ATTR*/ void Z80::decodeOpcodebf() { /* CP A */
    INC_ICYCLES(0xbf)

    cp(regA);

}

void Z80::decodeOpcodec0() { /* RET NZ */
    INC_ICYCLES(0xc0)

    if ((sz5h3pnFlags & ZERO_MASK) == 0) {

        iCycleCount += cc_ex[0xc0];

        REG_PC = REG_WZ = pop();

    } else iWSAdjust=true;

}

void Z80::decodeOpcodec1() { /* POP BC */
    INC_ICYCLES(0xc1)
    REG_BC = pop();

}

void Z80::decodeOpcodec2() { /* JP NZ,nn */
    INC_ICYCLES(0xc2)

    REG_WZ = peek16(REG_PC);
    if ((sz5h3pnFlags & ZERO_MASK) == 0) {
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }
}

void Z80::decodeOpcodec3() { /* JP nn */
    INC_ICYCLES(0xc3)
    REG_WZ = REG_PC = peek16(REG_PC);
}

void Z80::decodeOpcodec4() { /* CALL NZ,nn */
    INC_ICYCLES(0xc4)
    REG_WZ = peek16(REG_PC);
    if ((sz5h3pnFlags & ZERO_MASK) == 0) {

        iCycleCount += cc_ex[0xc4];

        push(REG_PC + 2);
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }
}

void Z80::decodeOpcodec5() { /* PUSH BC */
    INC_ICYCLES(0xc5)
    push(REG_BC);
}

void Z80::decodeOpcodec6() { /* ADD A,n */
    INC_ICYCLES(0xc6)

    add(peek8(REG_PC));

    REG_PC++;

}

void Z80::decodeOpcodec7() { /* RST 00H */
    INC_ICYCLES(0xc7)
    push(REG_PC);
    REG_PC = REG_WZ = 0x00;
}

void Z80::decodeOpcodec8() { /* RET Z */
    INC_ICYCLES(0xc8)

    if ((sz5h3pnFlags & ZERO_MASK) != 0) {

        iCycleCount += cc_ex[0xc8];

        REG_PC = REG_WZ = pop();

    } else iWSAdjust=true;

}

void Z80::decodeOpcodec9() { /* RET */
    INC_ICYCLES(0xc9)
    REG_PC = REG_WZ = pop();
}

void Z80::decodeOpcodeca() { /* JP Z,nn */
    INC_ICYCLES(0xca)
    REG_WZ = peek16(REG_PC);
    if ((sz5h3pnFlags & ZERO_MASK) != 0) {
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }
}

void Z80::decodeOpcodecb() { /* Subconjunto de instrucciones */

    INC_ICYCLES(0xcb)

    uint8_t pg = REG_PC >> 14;

    opCode = MemESP::read_ram[pg][REG_PC & 0x3FFF];

    iCycleCount += cc_cb[opCode];

    REG_PC++;
    regR++;

    dcCB[opCode]();

}

void Z80::decodeOpcodecc() { /* CALL Z,nn */
    INC_ICYCLES(0xcc)

    REG_WZ = peek16(REG_PC);
    if ((sz5h3pnFlags & ZERO_MASK) != 0) {

        iCycleCount += cc_ex[0xcc];

        push(REG_PC + 2);
        REG_PC = REG_WZ;
        return;
    }
    REG_PC = REG_PC + 2;
}

void Z80::decodeOpcodecd() { /* CALL nn */
    INC_ICYCLES(0xcd)

    REG_WZ = peek16(REG_PC);
    push(REG_PC + 2);
    REG_PC = REG_WZ;
}

void Z80::decodeOpcodece() { /* ADC A,n */
    INC_ICYCLES(0xce)

    adc(peek8(REG_PC));
    REG_PC++;
}

void Z80::decodeOpcodecf() { /* RST 08H */
    INC_ICYCLES(0xcf)

    push(REG_PC);
    REG_PC = REG_WZ = 0x08;
}

void Z80::decodeOpcoded0() { /* RET NC */
    INC_ICYCLES(0xd0)

    if (!carryFlag) {

        iCycleCount += cc_ex[0xd0];

        REG_PC = REG_WZ = pop();

    } else iWSAdjust=true;
}

void Z80::decodeOpcoded1() { /* POP DE */
    INC_ICYCLES(0xd1)
    REG_DE = pop();
}

void Z80::decodeOpcoded2() { /* JP NC,nn */
    INC_ICYCLES(0xd2)

    REG_WZ = peek16(REG_PC);
    if (!carryFlag) {
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }
}

void Z80::decodeOpcoded3() { /* OUT (n),A */
    INC_ICYCLES(0xd3)

    uint8_t work8 = peek8(REG_PC);
    REG_PC++;
    REG_WZ = regA << 8;
    Ports::output(REG_WZ | work8, regA);
    iCycleCount += Oa_;
    REG_WZ |= (work8 + 1);
}

void Z80::decodeOpcoded4() { /* CALL NC,nn */
    INC_ICYCLES(0xd4)

    REG_WZ = peek16(REG_PC);
    if (!carryFlag) {

        iCycleCount += cc_ex[0xd4];

        push(REG_PC + 2);
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }
}

void Z80::decodeOpcoded5() { /* PUSH DE */
    INC_ICYCLES(0xd5)

    push(REG_DE);
}

void Z80::decodeOpcoded6() { /* SUB n */
    INC_ICYCLES(0xd6)

    sub(peek8(REG_PC));
    REG_PC++;

}

void Z80::decodeOpcoded7() { /* RST 10H */
    INC_ICYCLES(0xd7)

    push(REG_PC);
    REG_PC = REG_WZ = 0x10;
}

void Z80::decodeOpcoded8() { /* RET C */
    INC_ICYCLES(0xd8)

    if (carryFlag) {

        iCycleCount += cc_ex[0xd8];

        REG_PC = REG_WZ = pop();

    } else iWSAdjust=true;

}

void Z80::decodeOpcoded9() { /* EXX */
    INC_ICYCLES(0xd9)

    uint16_t tmp;
    tmp = REG_BC;
    REG_BC = REG_BCx;
    REG_BCx = tmp;

    tmp = REG_DE;
    REG_DE = REG_DEx;
    REG_DEx = tmp;

    tmp = REG_HL;
    REG_HL = REG_HLx;
    REG_HLx = tmp;

}

void Z80::decodeOpcodeda() { /* JP C,nn */
    INC_ICYCLES(0xda)

    REG_WZ = peek16(REG_PC);
    if (carryFlag) {
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }
}

void Z80::decodeOpcodedb() { /* IN A,(n) */
    INC_ICYCLES(0xdb)

    REG_W = regA;
    REG_Z = peek8(REG_PC);
    REG_PC++;
    regA = Ports::input(REG_WZ);
    iCycleCount += Ia_;
    REG_WZ++;
}

void Z80::decodeOpcodedc() { /* CALL C,nn */
    INC_ICYCLES(0xdc)

    REG_WZ = peek16(REG_PC);
    if (carryFlag) {

        iCycleCount += cc_ex[0xdc];

        push(REG_PC + 2);
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }
}

void Z80::decodeOpcodedd() { /* Subconjunto de instrucciones */
    INC_ICYCLES(0xdd)

    decodeDDFD(regIX);
}

void Z80::decodeOpcodede() { /* SBC A,n */
    INC_ICYCLES(0xde)

    sbc(peek8(REG_PC));
    REG_PC++;
}

void Z80::decodeOpcodedf() { /* RST 18H */
    INC_ICYCLES(0xdf)

    push(REG_PC);
    REG_PC = REG_WZ = 0x18;
}

void Z80::decodeOpcodee0() /* RET PO */ {
    INC_ICYCLES(0xe0)

    if ((sz5h3pnFlags & PARITY_MASK) == 0) {

        iCycleCount += cc_ex[0xe0];

        REG_PC = REG_WZ = pop();

    } else iWSAdjust=true;
}

void Z80::decodeOpcodee1() /* POP HL */ {
    INC_ICYCLES(0xe1)

    REG_HL = pop();
}

void Z80::decodeOpcodee2() /* JP PO,nn */ {
    INC_ICYCLES(0xe2)

    REG_WZ = peek16(REG_PC);
    if ((sz5h3pnFlags & PARITY_MASK) == 0) {
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }
}

void Z80::decodeOpcodee3() { /* EX (SP),HL */
    INC_ICYCLES(0xe3)

    // Instrucción de ejecución sutil.
    RegisterPair work = regHL;
    REG_HL = peek16(REG_SP);

    // No se usa poke16 porque el Z80 escribe los bytes AL REVES. 2 T-states
    // after the second write: a microsecond with no access ends it
    poke8(REG_SP + 1, work.byte8.hi, 2);
    poke8(REG_SP, work.byte8.lo, 1);

    REG_WZ = REG_HL;

    iWSAdjust=true;

}

void Z80::decodeOpcodee4() /* CALL PO,nn */ {
    INC_ICYCLES(0xe4)

    REG_WZ = peek16(REG_PC);
    if ((sz5h3pnFlags & PARITY_MASK) == 0) {

        iCycleCount += cc_ex[0xe4];

        push(REG_PC + 2);
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }
}

void Z80::decodeOpcodee5() { /* PUSH HL */
    INC_ICYCLES(0xe5)

    push(REG_HL);
}

void Z80::decodeOpcodee6() { /* AND n */
    INC_ICYCLES(0xe6)

    and_(peek8(REG_PC));
    REG_PC++;
}

void Z80::decodeOpcodee7() { /* RST 20H */
    INC_ICYCLES(0xe7)

    push(REG_PC);
    REG_PC = REG_WZ = 0x20;
}

void Z80::decodeOpcodee8() { /* RET PE */
    INC_ICYCLES(0xe8)

    if ((sz5h3pnFlags & PARITY_MASK) != 0) {

        iCycleCount += cc_ex[0xe8];

        REG_PC = REG_WZ = pop();

    } else iWSAdjust=true;
}

void Z80::decodeOpcodee9() { /* JP (HL) */
    INC_ICYCLES(0xe9)

    REG_PC = REG_HL;
}

void Z80::decodeOpcodeea() { /* JP PE,nn */

    INC_ICYCLES(0xea)

    REG_WZ = peek16(REG_PC);
    if ((sz5h3pnFlags & PARITY_MASK) != 0) {
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }

}

void Z80::decodeOpcodeeb() { /* EX DE,HL */

    INC_ICYCLES(0xeb)

    uint16_t tmp = REG_HL;
    REG_HL = REG_DE;
    REG_DE = tmp;
}

void Z80::decodeOpcodeec() { /* CALL PE,nn */

    INC_ICYCLES(0xec)

    REG_WZ = peek16(REG_PC);
    if ((sz5h3pnFlags & PARITY_MASK) != 0) {

        iCycleCount += cc_ex[0xec];

        push(REG_PC + 2);
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }
}

void Z80::decodeOpcodeed() { /*Subconjunto de instrucciones*/

    INC_ICYCLES(0xed)

    decodeED();

}

void Z80::decodeOpcodeee() { /* XOR n */

    INC_ICYCLES(0xee)

    xor_(peek8(REG_PC));
    REG_PC++;

}

void Z80::decodeOpcodeef() { /* RST 28H */

    INC_ICYCLES(0xef)

    push(REG_PC);
    REG_PC = REG_WZ = 0x28;
}

void Z80::decodeOpcodef0() { /* RET P */

    INC_ICYCLES(0xf0)

    if (sz5h3pnFlags < SIGN_MASK) {

        iCycleCount += cc_ex[0xf0];

        REG_PC = REG_WZ = pop();

    } else iWSAdjust=true;
}

void Z80::decodeOpcodef1() { /* POP AF */
    INC_ICYCLES(0xf1)

    setRegAF(pop());
}

void Z80::decodeOpcodef2() { /* JP P,nn */
    INC_ICYCLES(0xf2)

    REG_WZ = peek16(REG_PC);
    if (sz5h3pnFlags < SIGN_MASK) {
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }
}

void Z80::decodeOpcodef3() { /* DI */

    INC_ICYCLES(0xf3)

    ffIFF1 = ffIFF2 = 0;
    EI_issued = 0;
}

void Z80::decodeOpcodef4() { /* CALL P,nn */

    INC_ICYCLES(0xf4)

    REG_WZ = peek16(REG_PC);
    if (sz5h3pnFlags < SIGN_MASK) {

        iCycleCount += cc_ex[0xf4];

        push(REG_PC + 2);
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }

}

void Z80::decodeOpcodef5() { /* PUSH AF */
    INC_ICYCLES(0xf5)

    push(getRegAF());
}

void Z80::decodeOpcodef6() { /* OR n */

    INC_ICYCLES(0xf6)

    or_(peek8(REG_PC));
    REG_PC++;
}

void Z80::decodeOpcodef7() { /* RST 30H */

    INC_ICYCLES(0xf7)

    push(REG_PC);
    REG_PC = REG_WZ = 0x30;
}

void Z80::decodeOpcodef8() { /* RET M */

    INC_ICYCLES(0xf8)

    if (sz5h3pnFlags > 0x7f) {

        iCycleCount += cc_ex[0xf8];

        REG_PC = REG_WZ = pop();

    } else iWSAdjust=true;
}

void Z80::decodeOpcodef9() { /* LD SP,HL */

    INC_ICYCLES(0xf9)

    REG_SP = REG_HL;

    iWSAdjust=true;

}

void Z80::decodeOpcodefa() { /* JP M,nn */

    INC_ICYCLES(0xfa)

    REG_WZ = peek16(REG_PC);
    if (sz5h3pnFlags > 0x7f) {
        REG_PC = REG_WZ;
    } else {
        REG_PC = REG_PC + 2;
    }
}

void Z80::decodeOpcodefb() { /* EI */

    INC_ICYCLES(0xfb)

    EI_issued = 2;
    intCheck = 1;
}

void Z80::decodeOpcodefc() { /* CALL M,nn */

    INC_ICYCLES(0xfc)

    REG_WZ = peek16(REG_PC);

    if (sz5h3pnFlags > 0x7f) {

        iCycleCount += cc_ex[0xfc];

        push(REG_PC + 2);
        REG_PC = REG_WZ;

    } else {

        REG_PC = REG_PC + 2;

    }

}

void Z80::decodeOpcodefd() { /* Subconjunto de instrucciones */

    INC_ICYCLES(0xfd)

    decodeDDFD(regIY);

}

void Z80::decodeOpcodefe() { /* CP n */

    INC_ICYCLES(0xfe)

    cp(peek8(REG_PC));

    REG_PC++;
}

void Z80::decodeOpcodeff() { /* RST 38H */

    INC_ICYCLES(0xff)

    push(REG_PC);
    REG_PC = REG_WZ = 0x38;

}

DRAM_ATTR void (*Z80::dcOpcode[256])() = {
    &decodeOpcode00, &decodeOpcode01, &decodeOpcode02, &decodeOpcode03,
    &decodeOpcode04, &decodeOpcode05, &decodeOpcode06, &decodeOpcode07,
    &decodeOpcode08, &decodeOpcode09, &decodeOpcode0a, &decodeOpcode0b,
    &decodeOpcode0c, &decodeOpcode0d, &decodeOpcode0e, &decodeOpcode0f,

    &decodeOpcode10, &decodeOpcode11, &decodeOpcode12, &decodeOpcode13,
    &decodeOpcode14, &decodeOpcode15, &decodeOpcode16, &decodeOpcode17,
    &decodeOpcode18, &decodeOpcode19, &decodeOpcode1a, &decodeOpcode1b,
    &decodeOpcode1c, &decodeOpcode1d, &decodeOpcode1e, &decodeOpcode1f,

    &decodeOpcode20, &decodeOpcode21, &decodeOpcode22, &decodeOpcode23,
    &decodeOpcode24, &decodeOpcode25, &decodeOpcode26, &decodeOpcode27,
    &decodeOpcode28, &decodeOpcode29, &decodeOpcode2a, &decodeOpcode2b,
    &decodeOpcode2c, &decodeOpcode2d, &decodeOpcode2e, &decodeOpcode2f,

    &decodeOpcode30, &decodeOpcode31, &decodeOpcode32, &decodeOpcode33,
    &decodeOpcode34, &decodeOpcode35, &decodeOpcode36, &decodeOpcode37,
    &decodeOpcode38, &decodeOpcode39, &decodeOpcode3a, &decodeOpcode3b,
    &decodeOpcode3c, &decodeOpcode3d, &decodeOpcode3e, &decodeOpcode3f,

    &decodeOpcode40, &decodeOpcode41, &decodeOpcode42, &decodeOpcode43,
    &decodeOpcode44, &decodeOpcode45, &decodeOpcode46, &decodeOpcode47,
    &decodeOpcode48, &decodeOpcode49, &decodeOpcode4a, &decodeOpcode4b,
    &decodeOpcode4c, &decodeOpcode4d, &decodeOpcode4e, &decodeOpcode4f,

    &decodeOpcode50, &decodeOpcode51, &decodeOpcode52, &decodeOpcode53,
    &decodeOpcode54, &decodeOpcode55, &decodeOpcode56, &decodeOpcode57,
    &decodeOpcode58, &decodeOpcode59, &decodeOpcode5a, &decodeOpcode5b,
    &decodeOpcode5c, &decodeOpcode5d, &decodeOpcode5e, &decodeOpcode5f,

    &decodeOpcode60, &decodeOpcode61, &decodeOpcode62, &decodeOpcode63,
    &decodeOpcode64, &decodeOpcode65, &decodeOpcode66, &decodeOpcode67,
    &decodeOpcode68, &decodeOpcode69, &decodeOpcode6a, &decodeOpcode6b,
    &decodeOpcode6c, &decodeOpcode6d, &decodeOpcode6e, &decodeOpcode6f,

    &decodeOpcode70, &decodeOpcode71, &decodeOpcode72, &decodeOpcode73,
    &decodeOpcode74, &decodeOpcode75, &decodeOpcode76, &decodeOpcode77,
    &decodeOpcode78, &decodeOpcode79, &decodeOpcode7a, &decodeOpcode7b,
    &decodeOpcode7c, &decodeOpcode7d, &decodeOpcode7e, &decodeOpcode7f,

    &decodeOpcode80, &decodeOpcode81, &decodeOpcode82, &decodeOpcode83,
    &decodeOpcode84, &decodeOpcode85, &decodeOpcode86, &decodeOpcode87,
    &decodeOpcode88, &decodeOpcode89, &decodeOpcode8a, &decodeOpcode8b,
    &decodeOpcode8c, &decodeOpcode8d, &decodeOpcode8e, &decodeOpcode8f,

    &decodeOpcode90, &decodeOpcode91, &decodeOpcode92, &decodeOpcode93,
    &decodeOpcode94, &decodeOpcode95, &decodeOpcode96, &decodeOpcode97,
    &decodeOpcode98, &decodeOpcode99, &decodeOpcode9a, &decodeOpcode9b,
    &decodeOpcode9c, &decodeOpcode9d, &decodeOpcode9e, &decodeOpcode9f,

    &decodeOpcodea0, &decodeOpcodea1, &decodeOpcodea2, &decodeOpcodea3,
    &decodeOpcodea4, &decodeOpcodea5, &decodeOpcodea6, &decodeOpcodea7,
    &decodeOpcodea8, &decodeOpcodea9, &decodeOpcodeaa, &decodeOpcodeab,
    &decodeOpcodeac, &decodeOpcodead, &decodeOpcodeae, &decodeOpcodeaf,

    &decodeOpcodeb0, &decodeOpcodeb1, &decodeOpcodeb2, &decodeOpcodeb3,
    &decodeOpcodeb4, &decodeOpcodeb5, &decodeOpcodeb6, &decodeOpcodeb7,
    &decodeOpcodeb8, &decodeOpcodeb9, &decodeOpcodeba, &decodeOpcodebb,
    &decodeOpcodebc, &decodeOpcodebd, &decodeOpcodebe, &decodeOpcodebf,

    &decodeOpcodec0, &decodeOpcodec1, &decodeOpcodec2, &decodeOpcodec3,
    &decodeOpcodec4, &decodeOpcodec5, &decodeOpcodec6, &decodeOpcodec7,
    &decodeOpcodec8, &decodeOpcodec9, &decodeOpcodeca, &decodeOpcodecb,
    &decodeOpcodecc, &decodeOpcodecd, &decodeOpcodece, &decodeOpcodecf,

    &decodeOpcoded0, &decodeOpcoded1, &decodeOpcoded2, &decodeOpcoded3,
    &decodeOpcoded4, &decodeOpcoded5, &decodeOpcoded6, &decodeOpcoded7,
    &decodeOpcoded8, &decodeOpcoded9, &decodeOpcodeda, &decodeOpcodedb,
    &decodeOpcodedc, &decodeOpcodedd, &decodeOpcodede, &decodeOpcodedf,

    &decodeOpcodee0, &decodeOpcodee1, &decodeOpcodee2, &decodeOpcodee3,
    &decodeOpcodee4, &decodeOpcodee5, &decodeOpcodee6, &decodeOpcodee7,
    &decodeOpcodee8, &decodeOpcodee9, &decodeOpcodeea, &decodeOpcodeeb,
    &decodeOpcodeec, &decodeOpcodeed, &decodeOpcodeee, &decodeOpcodeef,

    &decodeOpcodef0, &decodeOpcodef1, &decodeOpcodef2, &decodeOpcodef3,
    &decodeOpcodef4, &decodeOpcodef5, &decodeOpcodef6, &decodeOpcodef7,
    &decodeOpcodef8, &decodeOpcodef9, &decodeOpcodefa, &decodeOpcodefb,
    &decodeOpcodefc, &decodeOpcodefd, &decodeOpcodefe, &decodeOpcodeff

};

//Subconjunto de instrucciones 0xCB

void Z80::dcCB00()
{ /* RLC B */
    rlc(REG_B);

}
void Z80::dcCB01()
{ /* RLC C */
    rlc(REG_C);

}
void Z80::dcCB02()
{ /* RLC D */
    rlc(REG_D);

}
void Z80::dcCB03()
{ /* RLC E */
    rlc(REG_E);

}
void Z80::dcCB04()
{ /* RLC H */
    rlc(REG_H);

}
void Z80::dcCB05()
{ /* RLC L */
    rlc(REG_L);

}
void Z80::dcCB06()
{ /* RLC (HL) */
    uint8_t work8 = peek8(REG_HL);
    rlc(work8);
    poke8(REG_HL, work8);

}
void Z80::dcCB07()
{ /* RLC A */
    rlc(regA);

}
void Z80::dcCB08()
{ /* RRC B */
    rrc(REG_B);

}
void Z80::dcCB09()
{ /* RRC C */
    rrc(REG_C);

}
void Z80::dcCB0A()
{ /* RRC D */
    rrc(REG_D);
}
void Z80::dcCB0B()
{ /* RRC E */
    rrc(REG_E);

}
void Z80::dcCB0C()
{ /* RRC H */
    rrc(REG_H);

}
void Z80::dcCB0D()
{ /* RRC L */
    rrc(REG_L);

}
void Z80::dcCB0E()
{ /* RRC (HL) */
    uint8_t work8 = peek8(REG_HL);
    rrc(work8);
    poke8(REG_HL, work8);

}
void Z80::dcCB0F()
{ /* RRC A */
    rrc(regA);

}
void Z80::dcCB10()
{ /* RL B */
    rl(REG_B);

}
void Z80::dcCB11()
{ /* RL C */
    rl(REG_C);

}
void Z80::dcCB12()
{ /* RL D */
    rl(REG_D);

}
void Z80::dcCB13()
{ /* RL E */
    rl(REG_E);

}
void Z80::dcCB14()
{ /* RL H */
    rl(REG_H);

}
void Z80::dcCB15()
{ /* RL L */
    rl(REG_L);

}
void Z80::dcCB16()
{ /* RL (HL) */
    uint8_t work8 = peek8(REG_HL);
    rl(work8);
    poke8(REG_HL, work8);

}
void Z80::dcCB17()
{ /* RL A */
    rl(regA);

}
void Z80::dcCB18()
{ /* RR B */
    rr(REG_B);

}
void Z80::dcCB19()
{ /* RR C */
    rr(REG_C);

}
void Z80::dcCB1A()
{ /* RR D */
    rr(REG_D);

}
void Z80::dcCB1B()
{ /* RR E */
    rr(REG_E);

}
void Z80::dcCB1C()
{ /*RR H*/
    rr(REG_H);

}
void Z80::dcCB1D()
{ /* RR L */
    rr(REG_L);

}
void Z80::dcCB1E()
{ /* RR (HL) */
    uint8_t work8 = peek8(REG_HL);
    rr(work8);
    poke8(REG_HL, work8);

}
void Z80::dcCB1F()
{ /* RR A */
    rr(regA);

}
void Z80::dcCB20()
{ /* SLA B */
    sla(REG_B);

}
void Z80::dcCB21()
{ /* SLA C */
    sla(REG_C);

}
void Z80::dcCB22()
{ /* SLA D */
    sla(REG_D);

}
void Z80::dcCB23()
{ /* SLA E */
    sla(REG_E);

}
void Z80::dcCB24()
{ /* SLA H */
    sla(REG_H);

}
void Z80::dcCB25()
{ /* SLA L */
    sla(REG_L);

}
void Z80::dcCB26()
{ /* SLA (HL) */
    uint8_t work8 = peek8(REG_HL);
    sla(work8);
    poke8(REG_HL, work8);

}
void Z80::dcCB27()
{ /* SLA A */
    sla(regA);

}
void Z80::dcCB28()
{ /* SRA B */
    sra(REG_B);

}
void Z80::dcCB29()
{ /* SRA C */
    sra(REG_C);

}
void Z80::dcCB2A()
{ /* SRA D */
    sra(REG_D);

}
void Z80::dcCB2B()
{ /* SRA E */
    sra(REG_E);

}
void Z80::dcCB2C()
{ /* SRA H */
    sra(REG_H);

}
void Z80::dcCB2D()
{ /* SRA L */
    sra(REG_L);

}
void Z80::dcCB2E()
{ /* SRA (HL) */
    uint8_t work8 = peek8(REG_HL);
    sra(work8);
    poke8(REG_HL, work8);

}
void Z80::dcCB2F()
{ /* SRA A */
    sra(regA);

}
void Z80::dcCB30()
{ /* SLL B */
    sll(REG_B);

}
void Z80::dcCB31()
{ /* SLL C */
    sll(REG_C);

}
void Z80::dcCB32()
{ /* SLL D */
    sll(REG_D);

}
void Z80::dcCB33()
{ /* SLL E */
    sll(REG_E);

}
void Z80::dcCB34()
{ /* SLL H */
    sll(REG_H);

}
void Z80::dcCB35()
{ /* SLL L */
    sll(REG_L);

}
void Z80::dcCB36()
{ /* SLL (HL) */
    uint8_t work8 = peek8(REG_HL);
    sll(work8);
    poke8(REG_HL, work8);

}
void Z80::dcCB37()
{ /* SLL A */
    sll(regA);

}
void Z80::dcCB38()
{ /* SRL B */
    srl(REG_B);

}
void Z80::dcCB39()
{ /* SRL C */
    srl(REG_C);

}
void Z80::dcCB3A()
{ /* SRL D */
    srl(REG_D);

}
void Z80::dcCB3B()
{ /* SRL E */
    srl(REG_E);

}
void Z80::dcCB3C()
{ /* SRL H */
    srl(REG_H);

}
void Z80::dcCB3D()
{ /* SRL L */
    srl(REG_L);

}
void Z80::dcCB3E()
{ /* SRL (HL) */
    uint8_t work8 = peek8(REG_HL);
    srl(work8);
    poke8(REG_HL, work8);

}
void Z80::dcCB3F()
{ /* SRL A */
    srl(regA);

}
void Z80::dcCB40()
{ /* BIT 0,B */
    bitTest(0x01, REG_B);

}
void Z80::dcCB41()
{ /* BIT 0,C */
    bitTest(0x01, REG_C);

}
void Z80::dcCB42()
{ /* BIT 0,D */
    bitTest(0x01, REG_D);

}
void Z80::dcCB43()
{ /* BIT 0,E */
    bitTest(0x01, REG_E);

}
void Z80::dcCB44()
{ /* BIT 0,H */
    bitTest(0x01, REG_H);

}
void Z80::dcCB45()
{ /* BIT 0,L */
    bitTest(0x01, REG_L);

}
void Z80::dcCB46()
{ /* BIT 0,(HL) */
    bitTest(0x01, peek8(REG_HL));
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZHP_MASK) | (REG_W & FLAG_53_MASK);
}
void Z80::dcCB47()
{ /* BIT 0,A */
    bitTest(0x01, regA);

}
void Z80::dcCB48()
{ /* BIT 1,B */
    bitTest(0x02, REG_B);

}
void Z80::dcCB49()
{ /* BIT 1,C */
    bitTest(0x02, REG_C);

}
void Z80::dcCB4A()
{ /* BIT 1,D */
    bitTest(0x02, REG_D);

}
void Z80::dcCB4B()
{ /* BIT 1,E */
    bitTest(0x02, REG_E);

}
void Z80::dcCB4C()
{ /* BIT 1,H */
    bitTest(0x02, REG_H);

}
void Z80::dcCB4D()
{ /* BIT 1,L */
    bitTest(0x02, REG_L);

}
void Z80::dcCB4E()
{ /* BIT 1,(HL) */
    bitTest(0x02, peek8(REG_HL));
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZHP_MASK) | (REG_W & FLAG_53_MASK);
}
void Z80::dcCB4F()
{ /* BIT 1,A */
    bitTest(0x02, regA);

}
void Z80::dcCB50()
{ /* BIT 2,B */
    bitTest(0x04, REG_B);

}
void Z80::dcCB51()
{ /* BIT 2,C */
    bitTest(0x04, REG_C);

}
void Z80::dcCB52()
{ /* BIT 2,D */
    bitTest(0x04, REG_D);

}
void Z80::dcCB53()
{ /* BIT 2,E */
    bitTest(0x04, REG_E);

}
void Z80::dcCB54()
{ /* BIT 2,H */
    bitTest(0x04, REG_H);

}
void Z80::dcCB55()
{ /* BIT 2,L */
    bitTest(0x04, REG_L);

}
void Z80::dcCB56()
{ /* BIT 2,(HL) */
    bitTest(0x04, peek8(REG_HL));
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZHP_MASK) | (REG_W & FLAG_53_MASK);
}
void Z80::dcCB57()
{ /* BIT 2,A */
    bitTest(0x04, regA);

}
void Z80::dcCB58()
{ /* BIT 3,B */
    bitTest(0x08, REG_B);

}
void Z80::dcCB59()
{ /* BIT 3,C */
    bitTest(0x08, REG_C);

}
void Z80::dcCB5A()
{ /* BIT 3,D */
    bitTest(0x08, REG_D);

}
void Z80::dcCB5B()
{ /* BIT 3,E */
    bitTest(0x08, REG_E);

}
void Z80::dcCB5C()
{ /* BIT 3,H */
    bitTest(0x08, REG_H);

}
void Z80::dcCB5D()
{ /* BIT 3,L */
    bitTest(0x08, REG_L);

}
void Z80::dcCB5E()
{ /* BIT 3,(HL) */
    bitTest(0x08, peek8(REG_HL));
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZHP_MASK) | (REG_W & FLAG_53_MASK);
}
void Z80::dcCB5F()
{ /* BIT 3,A */
    bitTest(0x08, regA);

}
void Z80::dcCB60()
{ /* BIT 4,B */
    bitTest(0x10, REG_B);

}
void Z80::dcCB61()
{ /* BIT 4,C */
    bitTest(0x10, REG_C);

}
void Z80::dcCB62()
{ /* BIT 4,D */
    bitTest(0x10, REG_D);

}
void Z80::dcCB63()
{ /* BIT 4,E */
    bitTest(0x10, REG_E);

}
void Z80::dcCB64()
{ /* BIT 4,H */
    bitTest(0x10, REG_H);

}
void Z80::dcCB65()
{ /* BIT 4,L */
    bitTest(0x10, REG_L);

}
void Z80::dcCB66()
{ /* BIT 4,(HL) */
    bitTest(0x10, peek8(REG_HL));
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZHP_MASK) | (REG_W & FLAG_53_MASK);
}
void Z80::dcCB67()
{ /* BIT 4,A */
    bitTest(0x10, regA);

}
void Z80::dcCB68()
{ /* BIT 5,B */
    bitTest(0x20, REG_B);

}
void Z80::dcCB69()
{ /* BIT 5,C */
    bitTest(0x20, REG_C);

}
void Z80::dcCB6A()
{ /* BIT 5,D */
    bitTest(0x20, REG_D);

}
void Z80::dcCB6B()
{ /* BIT 5,E */
    bitTest(0x20, REG_E);

}
void Z80::dcCB6C()
{ /* BIT 5,H */
    bitTest(0x20, REG_H);

}
void Z80::dcCB6D()
{ /* BIT 5,L */
    bitTest(0x20, REG_L);

}
void Z80::dcCB6E()
{ /* BIT 5,(HL) */
    bitTest(0x20, peek8(REG_HL));
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZHP_MASK) | (REG_W & FLAG_53_MASK);
}
void Z80::dcCB6F()
{ /* BIT 5,A */
    bitTest(0x20, regA);

}
void Z80::dcCB70()
{ /* BIT 6,B */
    bitTest(0x40, REG_B);

}
void Z80::dcCB71()
{ /* BIT 6,C */
    bitTest(0x40, REG_C);

}
void Z80::dcCB72()
{ /* BIT 6,D */
    bitTest(0x40, REG_D);

}
void Z80::dcCB73()
{ /* BIT 6,E */
    bitTest(0x40, REG_E);

}
void Z80::dcCB74()
{ /* BIT 6,H */
    bitTest(0x40, REG_H);

}
void Z80::dcCB75()
{ /* BIT 6,L */
    bitTest(0x40, REG_L);

}
void Z80::dcCB76()
{ /* BIT 6,(HL) */
    bitTest(0x40, peek8(REG_HL));
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZHP_MASK) | (REG_W & FLAG_53_MASK);
}
void Z80::dcCB77()
{ /* BIT 6,A */
    bitTest(0x40, regA);

}
void Z80::dcCB78()
{ /* BIT 7,B */
    bitTest(0x80, REG_B);

}
void Z80::dcCB79()
{ /* BIT 7,C */
    bitTest(0x80, REG_C);

}
void Z80::dcCB7A()
{ /* BIT 7,D */
    bitTest(0x80, REG_D);

}
void Z80::dcCB7B()
{ /* BIT 7,E */
    bitTest(0x80, REG_E);

}
void Z80::dcCB7C()
{ /* BIT 7,H */
    bitTest(0x80, REG_H);

}
void Z80::dcCB7D()
{ /* BIT 7,L */
    bitTest(0x80, REG_L);

}
void Z80::dcCB7E()
{ /* BIT 7,(HL) */
    bitTest(0x80, peek8(REG_HL));
    sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZHP_MASK) | (REG_W & FLAG_53_MASK);

}
void Z80::dcCB7F()
{ /* BIT 7,A */
    bitTest(0x80, regA);

}
void Z80::dcCB80()
{ /* RES 0,B */
    REG_B &= 0xFE;

}
void Z80::dcCB81()
{ /* RES 0,C */
    REG_C &= 0xFE;

}
void Z80::dcCB82()
{ /* RES 0,D */
    REG_D &= 0xFE;

}
void Z80::dcCB83()
{ /* RES 0,E */
    REG_E &= 0xFE;

}
void Z80::dcCB84()
{ /* RES 0,H */
    REG_H &= 0xFE;

}
void Z80::dcCB85()
{ /* RES 0,L */
    REG_L &= 0xFE;

}
void Z80::dcCB86()
{ /* RES 0,(HL) */
    uint8_t work8 = peek8(REG_HL) & 0xFE;
    poke8(REG_HL, work8);

}
void Z80::dcCB87()
{ /* RES 0,A */
    regA &= 0xFE;

}
void Z80::dcCB88()
{ /* RES 1,B */
    REG_B &= 0xFD;

}
void Z80::dcCB89()
{ /* RES 1,C */
    REG_C &= 0xFD;

}
void Z80::dcCB8A()
{ /* RES 1,D */
    REG_D &= 0xFD;

}
void Z80::dcCB8B()
{ /* RES 1,E */
    REG_E &= 0xFD;

}
void Z80::dcCB8C()
{ /* RES 1,H */
    REG_H &= 0xFD;

}
void Z80::dcCB8D()
{ /* RES 1,L */
    REG_L &= 0xFD;

}
void Z80::dcCB8E()
{ /* RES 1,(HL) */
    uint8_t work8 = peek8(REG_HL) & 0xFD;
    poke8(REG_HL, work8);

}
void Z80::dcCB8F()
{ /* RES 1,A */
    regA &= 0xFD;

}
void Z80::dcCB90()
{ /* RES 2,B */
    REG_B &= 0xFB;

}
void Z80::dcCB91()
{ /* RES 2,C */
    REG_C &= 0xFB;

}
void Z80::dcCB92()
{ /* RES 2,D */
    REG_D &= 0xFB;

}
void Z80::dcCB93()
{ /* RES 2,E */
    REG_E &= 0xFB;

}
void Z80::dcCB94()
{ /* RES 2,H */
    REG_H &= 0xFB;

}
void Z80::dcCB95()
{ /* RES 2,L */
    REG_L &= 0xFB;

}
void Z80::dcCB96()
{ /* RES 2,(HL) */
    uint8_t work8 = peek8(REG_HL) & 0xFB;
    poke8(REG_HL, work8);

}
void Z80::dcCB97()
{ /* RES 2,A */
    regA &= 0xFB;

}
void Z80::dcCB98()
{ /* RES 3,B */
    REG_B &= 0xF7;

}
void Z80::dcCB99()
{ /* RES 3,C */
    REG_C &= 0xF7;

}
void Z80::dcCB9A()
{ /* RES 3,D */
    REG_D &= 0xF7;

}
void Z80::dcCB9B()
{ /* RES 3,E */
    REG_E &= 0xF7;

}
void Z80::dcCB9C()
{ /* RES 3,H */
    REG_H &= 0xF7;

}
void Z80::dcCB9D()
{ /* RES 3,L */
    REG_L &= 0xF7;

}
void Z80::dcCB9E()
{ /* RES 3,(HL) */
    uint8_t work8 = peek8(REG_HL) & 0xF7;
    poke8(REG_HL, work8);

}
void Z80::dcCB9F()
{ /* RES 3,A */
    regA &= 0xF7;

}
void Z80::dcCBA0()
{ /* RES 4,B */
    REG_B &= 0xEF;

}
void Z80::dcCBA1()
{ /* RES 4,C */
    REG_C &= 0xEF;

}
void Z80::dcCBA2()
{ /* RES 4,D */
    REG_D &= 0xEF;

}
void Z80::dcCBA3()
{ /* RES 4,E */
    REG_E &= 0xEF;

}
void Z80::dcCBA4()
{ /* RES 4,H */
    REG_H &= 0xEF;

}
void Z80::dcCBA5()
{ /* RES 4,L */
    REG_L &= 0xEF;

}
void Z80::dcCBA6()
{ /* RES 4,(HL) */
    uint8_t work8 = peek8(REG_HL) & 0xEF;
    poke8(REG_HL, work8);

}
void Z80::dcCBA7()
{ /* RES 4,A */
    regA &= 0xEF;

}
void Z80::dcCBA8()
{ /* RES 5,B */
    REG_B &= 0xDF;

}
void Z80::dcCBA9()
{ /* RES 5,C */
    REG_C &= 0xDF;

}
void Z80::dcCBAA()
{ /* RES 5,D */
    REG_D &= 0xDF;

}
void Z80::dcCBAB()
{ /* RES 5,E */
    REG_E &= 0xDF;

}
void Z80::dcCBAC()
{ /* RES 5,H */
    REG_H &= 0xDF;

}
void Z80::dcCBAD()
{ /* RES 5,L */
    REG_L &= 0xDF;

}
void Z80::dcCBAE()
{ /* RES 5,(HL) */
    uint8_t work8 = peek8(REG_HL) & 0xDF;
    poke8(REG_HL, work8);

}
void Z80::dcCBAF()
{ /* RES 5,A */
    regA &= 0xDF;

}
void Z80::dcCBB0()
{ /* RES 6,B */
    REG_B &= 0xBF;

}
void Z80::dcCBB1()
{ /* RES 6,C */
    REG_C &= 0xBF;

}
void Z80::dcCBB2()
{ /* RES 6,D */
    REG_D &= 0xBF;

}
void Z80::dcCBB3()
{ /* RES 6,E */
    REG_E &= 0xBF;

}
void Z80::dcCBB4()
{ /* RES 6,H */
    REG_H &= 0xBF;

}
void Z80::dcCBB5()
{ /* RES 6,L */
    REG_L &= 0xBF;

}
void Z80::dcCBB6()
{ /* RES 6,(HL) */
    uint8_t work8 = peek8(REG_HL) & 0xBF;
    poke8(REG_HL, work8);

}
void Z80::dcCBB7()
{ /* RES 6,A */
    regA &= 0xBF;

}
void Z80::dcCBB8()
{ /* RES 7,B */
    REG_B &= 0x7F;

}
void Z80::dcCBB9()
{ /* RES 7,C */
    REG_C &= 0x7F;

}
void Z80::dcCBBA()
{ /* RES 7,D */
    REG_D &= 0x7F;

}
void Z80::dcCBBB()
{ /* RES 7,E */
    REG_E &= 0x7F;

}
void Z80::dcCBBC()
{ /* RES 7,H */
    REG_H &= 0x7F;

}
void Z80::dcCBBD()
{ /* RES 7,L */
    REG_L &= 0x7F;

}
void Z80::dcCBBE()
{ /* RES 7,(HL) */
    uint8_t work8 = peek8(REG_HL) & 0x7F;
    poke8(REG_HL, work8);

}
void Z80::dcCBBF()
{ /* RES 7,A */
    regA &= 0x7F;

}
void Z80::dcCBC0()
{ /* SET 0,B */
    REG_B |= 0x01;

}
void Z80::dcCBC1()
{ /* SET 0,C */
    REG_C |= 0x01;

}
void Z80::dcCBC2()
{ /* SET 0,D */
    REG_D |= 0x01;

}
void Z80::dcCBC3()
{ /* SET 0,E */
    REG_E |= 0x01;

}
void Z80::dcCBC4()
{ /* SET 0,H */
    REG_H |= 0x01;

}
void Z80::dcCBC5()
{ /* SET 0,L */
    REG_L |= 0x01;

}
void Z80::dcCBC6()
{ /* SET 0,(HL) */
    uint8_t work8 = peek8(REG_HL) | 0x01;
    poke8(REG_HL, work8);

}
void Z80::dcCBC7()
{ /* SET 0,A */
    regA |= 0x01;

}
void Z80::dcCBC8()
{ /* SET 1,B */
    REG_B |= 0x02;

}
void Z80::dcCBC9()
{ /* SET 1,C */
    REG_C |= 0x02;

}
void Z80::dcCBCA()
{ /* SET 1,D */
    REG_D |= 0x02;

}
void Z80::dcCBCB()
{ /* SET 1,E */
    REG_E |= 0x02;

}
void Z80::dcCBCC()
{ /* SET 1,H */
    REG_H |= 0x02;

}
void Z80::dcCBCD()
{ /* SET 1,L */
    REG_L |= 0x02;

}
void Z80::dcCBCE()
{ /* SET 1,(HL) */
    uint8_t work8 = peek8(REG_HL) | 0x02;
    poke8(REG_HL, work8);

}
void Z80::dcCBCF()
{ /* SET 1,A */
    regA |= 0x02;

}
void Z80::dcCBD0()
{ /* SET 2,B */
    REG_B |= 0x04;

}
void Z80::dcCBD1()
{ /* SET 2,C */
    REG_C |= 0x04;

}
void Z80::dcCBD2()
{ /* SET 2,D */
    REG_D |= 0x04;

}
void Z80::dcCBD3()
{ /* SET 2,E */
    REG_E |= 0x04;

}
void Z80::dcCBD4()
{ /* SET 2,H */
    REG_H |= 0x04;

}
void Z80::dcCBD5()
{ /* SET 2,L */
    REG_L |= 0x04;

}
void Z80::dcCBD6()
{ /* SET 2,(HL) */
    uint8_t work8 = peek8(REG_HL) | 0x04;
    poke8(REG_HL, work8);

}
void Z80::dcCBD7()
{ /* SET 2,A */
    regA |= 0x04;

}
void Z80::dcCBD8()
{ /* SET 3,B */
    REG_B |= 0x08;

}
void Z80::dcCBD9()
{ /* SET 3,C */
    REG_C |= 0x08;

}
void Z80::dcCBDA()
{ /* SET 3,D */
    REG_D |= 0x08;

}
void Z80::dcCBDB()
{ /* SET 3,E */
    REG_E |= 0x08;

}
void Z80::dcCBDC()
{ /* SET 3,H */
    REG_H |= 0x08;

}
void Z80::dcCBDD()
{ /* SET 3,L */
    REG_L |= 0x08;

}
void Z80::dcCBDE()
{ /* SET 3,(HL) */
    uint8_t work8 = peek8(REG_HL) | 0x08;
    poke8(REG_HL, work8);

}
void Z80::dcCBDF()
{ /* SET 3,A */
    regA |= 0x08;

}
void Z80::dcCBE0()
{ /* SET 4,B */
    REG_B |= 0x10;

}
void Z80::dcCBE1()
{ /* SET 4,C */
    REG_C |= 0x10;

}
void Z80::dcCBE2()
{ /* SET 4,D */
    REG_D |= 0x10;

}
void Z80::dcCBE3()
{ /* SET 4,E */
    REG_E |= 0x10;

}
void Z80::dcCBE4()
{ /* SET 4,H */
    REG_H |= 0x10;

}
void Z80::dcCBE5()
{ /* SET 4,L */
    REG_L |= 0x10;

}
void Z80::dcCBE6()
{ /* SET 4,(HL) */
    uint8_t work8 = peek8(REG_HL) | 0x10;
    poke8(REG_HL, work8);

}
void Z80::dcCBE7()
{ /* SET 4,A */
    regA |= 0x10;

}
void Z80::dcCBE8()
{ /* SET 5,B */
    REG_B |= 0x20;

}
void Z80::dcCBE9()
{ /* SET 5,C */
    REG_C |= 0x20;

}
void Z80::dcCBEA()
{ /* SET 5,D */
    REG_D |= 0x20;

}
void Z80::dcCBEB()
{ /* SET 5,E */
    REG_E |= 0x20;

}
void Z80::dcCBEC()
{ /* SET 5,H */
    REG_H |= 0x20;

}
void Z80::dcCBED()
{ /* SET 5,L */
    REG_L |= 0x20;

}
void Z80::dcCBEE()
{ /* SET 5,(HL) */
    uint8_t work8 = peek8(REG_HL) | 0x20;
    poke8(REG_HL, work8);

}
void Z80::dcCBEF()
{ /* SET 5,A */
    regA |= 0x20;

}
void Z80::dcCBF0()
{ /* SET 6,B */
    REG_B |= 0x40;

}
void Z80::dcCBF1()
{ /* SET 6,C */
    REG_C |= 0x40;

}
void Z80::dcCBF2()
{ /* SET 6,D */
    REG_D |= 0x40;

}
void Z80::dcCBF3()
{ /* SET 6,E */
    REG_E |= 0x40;

}
void Z80::dcCBF4()
{ /* SET 6,H */
    REG_H |= 0x40;

}
void Z80::dcCBF5()
{ /* SET 6,L */
    REG_L |= 0x40;

}
void Z80::dcCBF6()
{ /* SET 6,(HL) */
    uint8_t work8 = peek8(REG_HL) | 0x40;
    poke8(REG_HL, work8);

}
void Z80::dcCBF7()
{ /* SET 6,A */
    regA |= 0x40;

}
void Z80::dcCBF8()
{ /* SET 7,B */
    REG_B |= 0x80;

}
void Z80::dcCBF9()
{ /* SET 7,C */
    REG_C |= 0x80;

}
void Z80::dcCBFA()
{ /* SET 7,D */
    REG_D |= 0x80;

}
void Z80::dcCBFB()
{ /* SET 7,E */
    REG_E |= 0x80;

}
void Z80::dcCBFC()
{ /* SET 7,H */
    REG_H |= 0x80;

}
void Z80::dcCBFD()
{ /* SET 7,L */
    REG_L |= 0x80;

}
void Z80::dcCBFE()
{ /* SET 7,(HL) */
    uint8_t work8 = peek8(REG_HL) | 0x80;
    poke8(REG_HL, work8);

}
void Z80::dcCBFF()
{ /* SET 7,A */
    regA |= 0x80;

}

DRAM_ATTR void (*Z80::dcCB[256])() = {
    &dcCB00, &dcCB01, &dcCB02, &dcCB03,
    &dcCB04, &dcCB05, &dcCB06, &dcCB07,
    &dcCB08, &dcCB09, &dcCB0A, &dcCB0B,
    &dcCB0C, &dcCB0D, &dcCB0E, &dcCB0F,

    &dcCB10, &dcCB11, &dcCB12, &dcCB13,
    &dcCB14, &dcCB15, &dcCB16, &dcCB17,
    &dcCB18, &dcCB19, &dcCB1A, &dcCB1B,
    &dcCB1C, &dcCB1D, &dcCB1E, &dcCB1F,

    &dcCB20, &dcCB21, &dcCB22, &dcCB23,
    &dcCB24, &dcCB25, &dcCB26, &dcCB27,
    &dcCB28, &dcCB29, &dcCB2A, &dcCB2B,
    &dcCB2C, &dcCB2D, &dcCB2E, &dcCB2F,

    &dcCB30, &dcCB31, &dcCB32, &dcCB33,
    &dcCB34, &dcCB35, &dcCB36, &dcCB37,
    &dcCB38, &dcCB39, &dcCB3A, &dcCB3B,
    &dcCB3C, &dcCB3D, &dcCB3E, &dcCB3F,

    &dcCB40, &dcCB41, &dcCB42, &dcCB43,
    &dcCB44, &dcCB45, &dcCB46, &dcCB47,
    &dcCB48, &dcCB49, &dcCB4A, &dcCB4B,
    &dcCB4C, &dcCB4D, &dcCB4E, &dcCB4F,

    &dcCB50, &dcCB51, &dcCB52, &dcCB53,
    &dcCB54, &dcCB55, &dcCB56, &dcCB57,
    &dcCB58, &dcCB59, &dcCB5A, &dcCB5B,
    &dcCB5C, &dcCB5D, &dcCB5E, &dcCB5F,

    &dcCB60, &dcCB61, &dcCB62, &dcCB63,
    &dcCB64, &dcCB65, &dcCB66, &dcCB67,
    &dcCB68, &dcCB69, &dcCB6A, &dcCB6B,
    &dcCB6C, &dcCB6D, &dcCB6E, &dcCB6F,

    &dcCB70, &dcCB71, &dcCB72, &dcCB73,
    &dcCB74, &dcCB75, &dcCB76, &dcCB77,
    &dcCB78, &dcCB79, &dcCB7A, &dcCB7B,
    &dcCB7C, &dcCB7D, &dcCB7E, &dcCB7F,

    &dcCB80, &dcCB81, &dcCB82, &dcCB83,
    &dcCB84, &dcCB85, &dcCB86, &dcCB87,
    &dcCB88, &dcCB89, &dcCB8A, &dcCB8B,
    &dcCB8C, &dcCB8D, &dcCB8E, &dcCB8F,

    &dcCB90, &dcCB91, &dcCB92, &dcCB93,
    &dcCB94, &dcCB95, &dcCB96, &dcCB97,
    &dcCB98, &dcCB99, &dcCB9A, &dcCB9B,
    &dcCB9C, &dcCB9D, &dcCB9E, &dcCB9F,

    &dcCBA0, &dcCBA1, &dcCBA2, &dcCBA3,
    &dcCBA4, &dcCBA5, &dcCBA6, &dcCBA7,
    &dcCBA8, &dcCBA9, &dcCBAA, &dcCBAB,
    &dcCBAC, &dcCBAD, &dcCBAE, &dcCBAF,

    &dcCBB0, &dcCBB1, &dcCBB2, &dcCBB3,
    &dcCBB4, &dcCBB5, &dcCBB6, &dcCBB7,
    &dcCBB8, &dcCBB9, &dcCBBA, &dcCBBB,
    &dcCBBC, &dcCBBD, &dcCBBE, &dcCBBF,

    &dcCBC0, &dcCBC1, &dcCBC2, &dcCBC3,
    &dcCBC4, &dcCBC5, &dcCBC6, &dcCBC7,
    &dcCBC8, &dcCBC9, &dcCBCA, &dcCBCB,
    &dcCBCC, &dcCBCD, &dcCBCE, &dcCBCF,

    &dcCBD0, &dcCBD1, &dcCBD2, &dcCBD3,
    &dcCBD4, &dcCBD5, &dcCBD6, &dcCBD7,
    &dcCBD8, &dcCBD9, &dcCBDA, &dcCBDB,
    &dcCBDC, &dcCBDD, &dcCBDE, &dcCBDF,

    &dcCBE0, &dcCBE1, &dcCBE2, &dcCBE3,
    &dcCBE4, &dcCBE5, &dcCBE6, &dcCBE7,
    &dcCBE8, &dcCBE9, &dcCBEA, &dcCBEB,
    &dcCBEC, &dcCBED, &dcCBEE, &dcCBEF,

    &dcCBF0, &dcCBF1, &dcCBF2, &dcCBF3,
    &dcCBF4, &dcCBF5, &dcCBF6, &dcCBF7,
    &dcCBF8, &dcCBF9, &dcCBFA, &dcCBFB,
    &dcCBFC, &dcCBFD, &dcCBFE, &dcCBFF

};

//Subconjunto de instrucciones 0xDD / 0xFD
/*
 * Hay que tener en cuenta el manejo de secuencias códigos DD/FD que no
 * hacen nada. Según el apartado 3.7 del documento
 * [http://www.myquest.nl/z80undocumented/z80-documented-v0.91.pdf]
 * secuencias de códigos como FD DD 00 21 00 10 NOP NOP NOP LD HL,1000h
 * activan IY con el primer FD, IX con el segundo DD y vuelven al
 * registro HL con el código NOP. Es decir, si detrás del código DD/FD no
 * viene una instrucción que maneje el registro HL, el código DD/FD
 * "se olvida" y hay que procesar la instrucción como si nunca se
 * hubiera visto el prefijo (salvo por los 4 t-estados que ha costado).
 * Naturalmente, en una serie repetida de DDFD no hay que comprobar las
 * interrupciones entre cada prefijo.
 */
// The cartridge in the expansion port (Cartridge.cpp)
void (*Z80::cartCommand)(uint8_t, uint8_t) = nullptr;
void (*Z80::cartRet)() = nullptr;
bool Z80::cartRetArmed = false;
void (**Z80::execTable)() = nullptr;

// Two FD have been seen and a cartridge listens. Three or more FD and then LD (IY+d),B/C/A is
// its command: it acts when the instruction has run, as the CPLD takes the byte on the write
// (and the instruction's own bytes are read as before). The opcodes are read straight from
// the memory map, with no timing
void __attribute__((noinline)) Z80::decodeFDCart() {

    const uint16_t pc = REG_PC;
    const uint16_t pc1 = pc + 1;
    const uint8_t b0 = MemESP::read_ram[pc >> 14][pc & 0x3FFF];
    const uint8_t b1 = MemESP::read_ram[pc1 >> 14][pc1 & 0x3FFF];

    decodeDDFD(regIY);

    if (b0 == 0xFD && (b1 == 0x70 || b1 == 0x71 || b1 == 0x77))
        cartCommand(b1, b1 == 0x70 ? REG_B : b1 == 0x71 ? REG_C : regA);

}

// A RET the cartridge is waiting for: it acts first, then the RET goes on
void Z80::cartRetOp() { if (cartRet) cartRet(); decodeOpcodec9(); }
void Z80::cartRetCB() { if (cartRet) cartRet(); dcCBC9(); }

void Z80::cartArmRet(bool on) {
    cartRetArmed = on;
    dcOpcode[0xC9] = on ? &cartRetOp : &decodeOpcodec9;
    if (execTable) execTable[0xC9] = on ? &cartRetOp : &decodeOpcodec9; // The frame running, which has its own copy
    dcCB[0xC9] = on ? &cartRetCB : &dcCBC9;
}

IRAM_ATTR void Z80::decodeDDFD(RegisterPair& regIXY) {

    uint8_t pg = REG_PC >> 14;

    int opCode = MemESP::read_ram[pg][REG_PC & 0x3FFF];

    iCycleCount += cc_xy[opCode];

    REG_PC++;
    regR++;

    switch (opCode) {
        case 0x09:
        { /* ADD IX,BC */
            add16(regIXY, REG_BC);
            break;
        }
        case 0x19:
        { /* ADD IX,DE */
            add16(regIXY, REG_DE);
            break;
        }
        case 0x21:
        { /* LD IX,nn */
            regIXY.word = peek16(REG_PC);
            REG_PC = REG_PC + 2;
            break;
        }
        case 0x22:
        { /* LD (nn),IX */
            REG_WZ = peek16(REG_PC);
            poke16(REG_WZ++, regIXY);
            REG_PC = REG_PC + 2;
            break;
        }
        case 0x23:
        { /* INC IX */
            regIXY.word++;

            iWSAdjust=true;

            break;
        }
        case 0x24:
        { /* INC IXh */
            inc8(regIXY.byte8.hi);
            break;
        }
        case 0x25:
        { /* DEC IXh */
            dec8(regIXY.byte8.hi);
            break;
        }
        case 0x26:
        { /* LD IXh,n */
            regIXY.byte8.hi = peek8(REG_PC);
            REG_PC++;
            break;
        }
        case 0x29:
        { /* ADD IX,IX */
            add16(regIXY, regIXY.word);
            break;
        }
        case 0x2A:
        { /* LD IX,(nn) */
            REG_WZ = peek16(REG_PC);
            regIXY.word = peek16(REG_WZ++);
            REG_PC = REG_PC + 2;
            break;
        }
        case 0x2B:
        { /* DEC IX */
            regIXY.word--;

            iWSAdjust=true;

            break;
        }
        case 0x2C:
        { /* INC IXl */
            inc8(regIXY.byte8.lo);
            break;
        }
        case 0x2D:
        { /* DEC IXl */
            dec8(regIXY.byte8.lo);
            break;
        }
        case 0x2E:
        { /* LD IXl,n */
            regIXY.byte8.lo = peek8(REG_PC);
            REG_PC++;
            break;
        }
        case 0x34:
        { /* INC (IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            uint8_t work8 = peek8(REG_WZ);
            inc8(work8);
            poke8(REG_WZ, work8);
            break;
        }
        case 0x35:
        { /* DEC (IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            uint8_t work8 = peek8(REG_WZ);
            dec8(work8);
            poke8(REG_WZ, work8);
            break;
        }
        case 0x36:
        { /* LD (IX+d),n */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            uint8_t work8 = peek8(REG_PC);
            REG_PC++;
            poke8(REG_WZ, work8);
            break;
        }
        case 0x39:
        { /* ADD IX,SP */
            add16(regIXY, REG_SP);
            break;
        }
        case 0x44:
        { /* LD B,IXh */
            REG_B = regIXY.byte8.hi;
            break;
        }
        case 0x45:
        { /* LD B,IXl */
            REG_B = regIXY.byte8.lo;
            break;
        }
        case 0x46:
        { /* LD B,(IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            REG_B = peek8(REG_WZ);
            break;
        }
        case 0x4C:
        { /* LD C,IXh */
            REG_C = regIXY.byte8.hi;
            break;
        }
        case 0x4D:
        { /* LD C,IXl */
            REG_C = regIXY.byte8.lo;
            break;
        }
        case 0x4E:
        { /* LD C,(IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            REG_C = peek8(REG_WZ);
            break;
        }
        case 0x54:
        { /* LD D,IXh */
            REG_D = regIXY.byte8.hi;
            break;
        }
        case 0x55:
        { /* LD D,IXl */
            REG_D = regIXY.byte8.lo;
            break;
        }
        case 0x56:
        { /* LD D,(IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            REG_D = peek8(REG_WZ);
            break;
        }
        case 0x5C:
        { /* LD E,IXh */
            REG_E = regIXY.byte8.hi;
            break;
        }
        case 0x5D:
        { /* LD E,IXl */
            REG_E = regIXY.byte8.lo;
            break;
        }
        case 0x5E:
        { /* LD E,(IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            REG_E = peek8(REG_WZ);
            break;
        }
        case 0x60:
        { /* LD IXh,B */
            regIXY.byte8.hi = REG_B;
            break;
        }
        case 0x61:
        { /* LD IXh,C */
            regIXY.byte8.hi = REG_C;
            break;
        }
        case 0x62:
        { /* LD IXh,D */
            regIXY.byte8.hi = REG_D;
            break;
        }
        case 0x63:
        { /* LD IXh,E */
            regIXY.byte8.hi = REG_E;
            break;
        }
        case 0x64:
        { /* LD IXh,IXh */
            break;
        }
        case 0x65:
        { /* LD IXh,IXl */
            regIXY.byte8.hi = regIXY.byte8.lo;
            break;
        }
        case 0x66:
        { /* LD H,(IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            REG_H = peek8(REG_WZ);
            break;
        }
        case 0x67:
        { /* LD IXh,A */
            regIXY.byte8.hi = regA;
            break;
        }
        case 0x68:
        { /* LD IXl,B */
            regIXY.byte8.lo = REG_B;
            break;
        }
        case 0x69:
        { /* LD IXl,C */
            regIXY.byte8.lo = REG_C;
            break;
        }
        case 0x6A:
        { /* LD IXl,D */
            regIXY.byte8.lo = REG_D;
            break;
        }
        case 0x6B:
        { /* LD IXl,E */
            regIXY.byte8.lo = REG_E;
            break;
        }
        case 0x6C:
        { /* LD IXl,IXh */
            regIXY.byte8.lo = regIXY.byte8.hi;
            break;
        }
        case 0x6D:
        { /* LD IXl,IXl */
            break;
        }
        case 0x6E:
        { /* LD L,(IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            REG_L = peek8(REG_WZ);
            break;
        }
        case 0x6F:
        { /* LD IXl,A */
            regIXY.byte8.lo = regA;
            break;
        }
        case 0x70:
        { /* LD (IX+d),B */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            poke8(REG_WZ, REG_B);
            break;
        }
        case 0x71:
        { /* LD (IX+d),C */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            poke8(REG_WZ, REG_C);
            break;
        }
        case 0x72:
        { /* LD (IX+d),D */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            poke8(REG_WZ, REG_D);
            break;
        }
        case 0x73:
        { /* LD (IX+d),E */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            poke8(REG_WZ, REG_E);
            break;
        }
        case 0x74:
        { /* LD (IX+d),H */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            poke8(REG_WZ, REG_H);
            break;
        }
        case 0x75:
        { /* LD (IX+d),L */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            poke8(REG_WZ, REG_L);
            break;
        }
        case 0x77:
        { /* LD (IX+d),A */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            poke8(REG_WZ, regA);
            break;
        }
        case 0x7C:
        { /* LD A,IXh */
            regA = regIXY.byte8.hi;
            break;
        }
        case 0x7D:
        { /* LD A,IXl */
            regA = regIXY.byte8.lo;
            break;
        }
        case 0x7E:
        { /* LD A,(IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            regA = peek8(REG_WZ);
            break;
        }
        case 0x84:
        { /* ADD A,IXh */
            add(regIXY.byte8.hi);
            break;
        }
        case 0x85:
        { /* ADD A,IXl */
            add(regIXY.byte8.lo);
            break;
        }
        case 0x86:
        { /* ADD A,(IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            add(peek8(REG_WZ));
            break;
        }
        case 0x8C:
        { /* ADC A,IXh */
            adc(regIXY.byte8.hi);
            break;
        }
        case 0x8D:
        { /* ADC A,IXl */
            adc(regIXY.byte8.lo);
            break;
        }
        case 0x8E:
        { /* ADC A,(IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            adc(peek8(REG_WZ));
            break;
        }
        case 0x94:
        { /* SUB IXh */
            sub(regIXY.byte8.hi);
            break;
        }
        case 0x95:
        { /* SUB IXl */
            sub(regIXY.byte8.lo);
            break;
        }
        case 0x96:
        { /* SUB (IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            sub(peek8(REG_WZ));
            break;
        }
        case 0x9C:
        { /* SBC A,IXh */
            sbc(regIXY.byte8.hi);
            break;
        }
        case 0x9D:
        { /* SBC A,IXl */
            sbc(regIXY.byte8.lo);
            break;
        }
        case 0x9E:
        { /* SBC A,(IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            sbc(peek8(REG_WZ));
            break;
        }
        case 0xA4:
        { /* AND IXh */
            and_(regIXY.byte8.hi);
            break;
        }
        case 0xA5:
        { /* AND IXl */
            and_(regIXY.byte8.lo);
            break;
        }
        case 0xA6:
        { /* AND (IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            and_(peek8(REG_WZ));
            break;
        }
        case 0xAC:
        { /* XOR IXh */
            xor_(regIXY.byte8.hi);
            break;
        }
        case 0xAD:
        { /* XOR IXl */
            xor_(regIXY.byte8.lo);
            break;
        }
        case 0xAE:
        { /* XOR (IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            xor_(peek8(REG_WZ));
            break;
        }
        case 0xB4:
        { /* OR IXh */
            or_(regIXY.byte8.hi);
            break;
        }
        case 0xB5:
        { /* OR IXl */
            or_(regIXY.byte8.lo);
            break;
        }
        case 0xB6:
        { /* OR (IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            or_(peek8(REG_WZ));
            break;
        }
        case 0xBC:
        { /* CP IXh */
            cp(regIXY.byte8.hi);
            break;
        }
        case 0xBD:
        { /* CP IXl */
            cp(regIXY.byte8.lo);
            break;
        }
        case 0xBE:
        { /* CP (IX+d) */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            cp(peek8(REG_WZ));
            break;
        }
        case 0xCB:
        { /* Subconjunto de instrucciones */
            REG_WZ = regIXY.word + (int8_t) peek8(REG_PC);
            REG_PC++;
            decodeDDFDCB();
            break;
        }
        case 0xDD:
            decodeDDFD(regIX);
            break;
        case 0xE1:
        { /* POP IX */
            regIXY.word = pop();
            break;
        }
        case 0xE3:
        { /* EX (SP),IX */
            // Instrucción de ejecución sutil como pocas... atento al dato.
            RegisterPair work16 = regIXY;
            regIXY.word = peek16(REG_SP);
            // I can't call to poke16 from here because the Z80 do the writes in inverted order
            // Same for EX (SP), HL
            poke8(REG_SP + 1, work16.byte8.hi, 2);
            poke8(REG_SP, work16.byte8.lo, 1);
            REG_WZ = regIXY.word;

            iWSAdjust=true;

            break;
        }
        case 0xE5:
        { /* PUSH IX */
            push(regIXY.word);
            break;
        }
        case 0xE9:
        { /* JP (IX) */
            REG_PC = regIXY.word;
            break;
        }
        case 0xED:
        {

            decodeED();

            break;
        }
        case 0xF9:
        { /* LD SP,IX */
            REG_SP = regIXY.word;

            iWSAdjust=true;

            break;
        }
        case 0xFD:
        {
            if (cartCommand) { decodeFDCart(); break; }
            decodeDDFD(regIY);
            break;
        }
        default:
        {
            // Detrás de un DD/FD o varios en secuencia venía un código
            // que no correspondía con una instrucción que involucra a
            // IX o IY. Se trata como si fuera un código normal.
            // Sin esto, además de emular mal, falla el test
            // ld <bcdexya>,<bcdexya> de ZEXALL.
            dcOpcode[opCode]();
            break;
        }
    }
}

IRAM_ATTR void Z80::decodeDDFDCB() {

    uint8_t work8; // Will hold the result for operations that write back

    int opCode = peek8(REG_PC);

    iCycleCount += cc_xycb[opCode];

    REG_PC++;

    uint16_t address = REG_WZ;

    uint8_t opSubGroup = (opCode >> 3) & 0x7;

    switch (opCode >> 6) {
        case 0: // 0x00-0x3F: Rotate and Shift Group
        {
            work8 = peek8(address);
            switch (opSubGroup) {
                case 0: rlc(work8); break;
                case 1: rrc(work8); break;
                case 2: rl(work8);  break;
                case 3: rr(work8);  break;
                case 4: sla(work8); break;
                case 5: sra(work8); break;
                case 6: sll(work8); break;
                case 7: srl(work8); break;
            }
            poke8(address, work8);
            break; // Break from the opGroup switch
        }
        case 1: // 0x40-0x7F: BIT Group
        {
            uint8_t bit_mask = 1 << opSubGroup;
            bitTest(bit_mask, peek8(address));
            sz5h3pnFlags = (sz5h3pnFlags & FLAG_SZHP_MASK) | ((address >> 8) & FLAG_53_MASK);
            // BIT instructions do not write back, so we return early.
            return;
        }
        case 2: // 0x80-0xBF: RES (Reset Bit) Group
        {
            uint8_t bit_mask = ~(1 << opSubGroup);
            work8 = peek8(address) & bit_mask;
            poke8(address, work8);
            break;
        }
        case 3: // 0xC0-0xFF: SET (Set Bit) Group
        {
            uint8_t bit_mask = 1 << opSubGroup;
            work8 = peek8(address) | bit_mask;
            poke8(address, work8);
            break;
        }
    }

    // This code runs for groups 0, 2, and 3.
    // It is skipped for group 1 (BIT) because of the 'return'.
    // It correctly does nothing if the register index is 6.
    switch (opCode & 0x07) {
        case 0x00: REG_B = work8; break;
        case 0x01: REG_C = work8; break;
        case 0x02: REG_D = work8; break;
        case 0x03: REG_E = work8; break;
        case 0x04: REG_H = work8; break;
        case 0x05: REG_L = work8; break;
        case 0x07: regA  = work8; break;
    }

}

//Subconjunto de instrucciones 0xED

IRAM_ATTR void Z80::decodeED(void) {

    uint8_t pg = REG_PC >> 14;

    int opCode = MemESP::read_ram[pg][REG_PC & 0x3FFF];

    iCycleCount += cc_ed[opCode];

    REG_PC++;
    regR++;

    // Dispatch by table: a switch without jump tables (ESP-IDF builds with
    // -fno-jump-tables) is a tree of compares, about 12 taken branches per ED
    // instruction here, most of them relaxed by the assembler (a short branch
    // over a j). The table holds each case's offset from ed_none, the end of the
    // switch, where the ED opcodes without a case go (they do nothing). It lives
    // in DRAM (512 bytes) so the dispatch never reads flash. The switch stays as
    // it was: the labels sit on its case lines
    #define ED(op) (int16_t) ((char*) &&ed_##op - (char*) &&ed_none)
    static const int16_t edOffset[256] DRAM_ATTR = {
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        ED(40), ED(41), ED(42), ED(43), ED(44), ED(45), ED(46), ED(47),
        ED(48), ED(49), ED(4A), ED(4B), ED(4C), ED(4D), ED(4E), ED(4F),
        ED(50), ED(51), ED(52), ED(53), ED(54), ED(55), ED(56), ED(57),
        ED(58), ED(59), ED(5A), ED(5B), ED(5C), ED(5D), ED(5E), ED(5F),
        ED(60), ED(61), ED(62), ED(63), ED(64), ED(65), ED(66), ED(67),
        ED(68), ED(69), ED(6A), ED(6B), ED(6C), ED(6D), ED(6E), ED(6F),
        ED(70), ED(71), ED(72), ED(73), ED(74), ED(75), ED(76), 0,
        ED(78), ED(79), ED(7A), ED(7B), ED(7C), ED(7D), ED(7E), 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        ED(A0), ED(A1), ED(A2), ED(A3), 0, 0, 0, 0,
        ED(A8), ED(A9), ED(AA), ED(AB), 0, 0, 0, 0,
        ED(B0), ED(B1), ED(B2), ED(B3), 0, 0, 0, 0,
        ED(B8), ED(B9), ED(BA), ED(BB), 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0
    };
    #undef ED
    goto *((char*) &&ed_none + edOffset[opCode]);

    switch (opCode) {
        case 0x40: ed_40: { /* IN B,(C) */

            REG_WZ = REG_BC;
            REG_B = Ports::input(REG_WZ);
            iCycleCount += Ix_;
            REG_WZ++;
            sz5h3pnFlags = sz53pn_addTable[REG_B];
            flagQ = true;
            break;
        }
        case 0x41: ed_41: { /* OUT (C),B */

            Ports::output(REG_BC, REG_B);
            iCycleCount += Ox_;
            REG_WZ = REG_BC + 1;

            break;
        }
        case 0x42: ed_42:
        { /* SBC HL,BC */
            sbc16(REG_BC);
            break;
        }
        case 0x43: ed_43:
        { /* LD (nn),BC */
            REG_WZ = peek16(REG_PC);
            poke16(REG_WZ, regBC);
            REG_WZ++;
            REG_PC = REG_PC + 2;
            break;
        }
        case 0x44: ed_44:
        case 0x4C: ed_4C:
        case 0x54: ed_54:
        case 0x5C: ed_5C:
        case 0x64: ed_64:
        case 0x6C: ed_6C:
        case 0x74: ed_74:
        case 0x7C: ed_7C:
        { /* NEG */
            uint8_t aux = regA;
            regA = 0;
            carryFlag = false;
            sbc(aux);
            break;
        }
        case 0x45: ed_45:
        case 0x4D: ed_4D: /* RETI */
        case 0x55: ed_55:
        case 0x5D: ed_5D:
        case 0x65: ed_65:
        case 0x6D: ed_6D:
        case 0x75: ed_75:
        case 0x7D: ed_7D:
        { /* RETN */
            ffIFF1 = ffIFF2;
            intCheck = 1;
            REG_PC = REG_WZ = pop();
            break;
        }
        case 0x46: ed_46:
        case 0x4E: ed_4E:
        case 0x66: ed_66:
        case 0x6E: ed_6E:
        { /* IM 0 */
            modeINT = IntMode::IM0;
            break;
        }
        case 0x47: ed_47:
        { /* LD I,A */
            /*
             * El par IR se pone en el bus de direcciones *antes*
             * de poner A en el registro I. Detalle importante.
             */
            regI = regA;

            iWSAdjust=true;

            break;
        }
        case 0x48: ed_48:
        { /* IN C,(C) */

            REG_WZ = REG_BC;
            REG_C = Ports::input(REG_WZ);
            iCycleCount += Ix_;
            REG_WZ++;
            sz5h3pnFlags = sz53pn_addTable[REG_C];
            flagQ = true;
            break;
        }
        case 0x49: ed_49:
        { /* OUT (C),C */

            Ports::output(REG_BC, REG_C);
            iCycleCount += Ox_;
            REG_WZ = REG_BC + 1;

            break;

        }
        case 0x4A: ed_4A:
        { /* ADC HL,BC */
            adc16(REG_BC);
            break;
        }
        case 0x4B: ed_4B:
        { /* LD BC,(nn) */
            REG_WZ = peek16(REG_PC);
            REG_BC = peek16(REG_WZ);
            REG_WZ++;
            REG_PC = REG_PC + 2;
            break;
        }
        case 0x4F: ed_4F:
        { /* LD R,A */
            /*
             * El par IR se pone en el bus de direcciones *antes*
             * de poner A en el registro R. Detalle importante.
             */

            setRegR(regA);

            iWSAdjust=true;

            break;
        }
        case 0x50: ed_50:
        { /* IN D,(C) */

            REG_WZ = REG_BC;
            REG_D = Ports::input(REG_WZ);
            iCycleCount += Ix_;
            REG_WZ++;
            sz5h3pnFlags = sz53pn_addTable[REG_D];
            flagQ = true;
            break;
        }
        case 0x51: ed_51:
        { /* OUT (C),D */

            Ports::output(REG_BC, REG_D);
            iCycleCount += Ox_;
            REG_WZ = REG_BC + 1;

            break;
        }
        case 0x52: ed_52:
        { /* SBC HL,DE */
            sbc16(REG_DE);
            break;
        }
        case 0x53: ed_53:
        { /* LD (nn),DE */
            REG_WZ = peek16(REG_PC);
            poke16(REG_WZ++, regDE);
            REG_PC = REG_PC + 2;
            break;
        }
        case 0x56: ed_56:
        case 0x76: ed_76:
        { /* IM 1 */
            modeINT = IntMode::IM1;
            break;
        }
        case 0x57: ed_57:
        { /* LD A,I */
            regA = regI;
            sz5h3pnFlags = sz53n_addTable[regA];

            if (ffIFF2 && !CPCESP::gaInterrupt /* !Z80Ops::isActiveINT() */) {
                sz5h3pnFlags |= PARITY_MASK;
            }

            flagQ = true;

            iWSAdjust=true;

            break;

        }
        case 0x58: ed_58:
        { /* IN E,(C) */

            REG_WZ = REG_BC;
            REG_E = Ports::input(REG_WZ++);
            iCycleCount += Ix_;
            sz5h3pnFlags = sz53pn_addTable[REG_E];
            flagQ = true;
            break;
        }
        case 0x59: ed_59:
        { /* OUT (C),E */

            Ports::output(REG_BC, REG_E);
            iCycleCount += Ox_;
            REG_WZ = REG_BC + 1;

            break;
        }
        case 0x5A: ed_5A:
        { /* ADC HL,DE */
            adc16(REG_DE);
            break;
        }
        case 0x5B: ed_5B:
        { /* LD DE,(nn) */
            REG_WZ = peek16(REG_PC);
            REG_DE = peek16(REG_WZ++);
            REG_PC = REG_PC + 2;
            break;
        }
        case 0x5E: ed_5E:
        case 0x7E: ed_7E:
        { /* IM 2 */
            modeINT = IntMode::IM2;
            break;
        }
        case 0x5F: ed_5F:
        { /* LD A,R */
            regA = getRegR();
            sz5h3pnFlags = sz53n_addTable[regA];

            if (ffIFF2 && !CPCESP::gaInterrupt /*!Z80Ops::isActiveINT()*/) {
                sz5h3pnFlags |= PARITY_MASK;
            }

            flagQ = true;

            iWSAdjust=true;

            break;
        }
        case 0x60: ed_60:
        { /* IN H,(C) */

            REG_WZ = REG_BC;
            REG_H = Ports::input(REG_WZ++);
            iCycleCount += Ix_;
            sz5h3pnFlags = sz53pn_addTable[REG_H];
            flagQ = true;
            break;
        }
        case 0x61: ed_61:
        { /* OUT (C),H */

            Ports::output(REG_BC, REG_H);
            iCycleCount += Ox_;
            REG_WZ = REG_BC + 1;

            break;
        }
        case 0x62: ed_62:
        { /* SBC HL,HL */
            sbc16(REG_HL);
            break;
        }
        case 0x63: ed_63:
        { /* LD (nn),HL */
            REG_WZ = peek16(REG_PC);
            poke16(REG_WZ++, regHL);
            REG_PC = REG_PC + 2;
            break;
        }
        case 0x67: ed_67:
        { /* RRD */
            // A = A7 A6 A5 A4 (HL)3 (HL)2 (HL)1 (HL)0
            // (HL) = A3 A2 A1 A0 (HL)7 (HL)6 (HL)5 (HL)4
            // Los bits 3,2,1 y 0 de (HL) se copian a los bits 3,2,1 y 0 de A.
            // Los 4 bits bajos que había en A se copian a los bits 7,6,5 y 4 de (HL).
            // Los 4 bits altos que había en (HL) se copian a los 4 bits bajos de (HL)
            // Los 4 bits superiores de A no se tocan. ¡p'habernos matao!
            uint8_t aux = regA << 4;
            REG_WZ = REG_HL;
            uint16_t memHL = peek8(REG_WZ);
            regA = (regA & 0xf0) | (memHL & 0x0f);
            poke8(REG_WZ++, (memHL >> 4) | aux);
            sz5h3pnFlags = sz53pn_addTable[regA];
            flagQ = true;
            break;
        }
        case 0x68: ed_68:
        { /* IN L,(C) */

            REG_WZ = REG_BC;
            REG_L = Ports::input(REG_WZ++);
            iCycleCount += Ix_;
            sz5h3pnFlags = sz53pn_addTable[REG_L];
            flagQ = true;
            break;
        }
        case 0x69: ed_69:
        { /* OUT (C),L */

            Ports::output(REG_BC, REG_L);
            iCycleCount += Ox_;
            REG_WZ = REG_BC + 1;

            break;
        }
        case 0x6A: ed_6A:
        { /* ADC HL,HL */
            adc16(REG_HL);
            break;
        }
        case 0x6B: ed_6B:
        { /* LD HL,(nn) */
            REG_WZ = peek16(REG_PC);
            REG_HL = peek16(REG_WZ++);
            REG_PC = REG_PC + 2;
            break;
        }
        case 0x6F: ed_6F:
        { /* RLD */
            // A = A7 A6 A5 A4 (HL)7 (HL)6 (HL)5 (HL)4
            // (HL) = (HL)3 (HL)2 (HL)1 (HL)0 A3 A2 A1 A0
            // Los 4 bits bajos que había en (HL) se copian a los bits altos de (HL).
            // Los 4 bits altos que había en (HL) se copian a los 4 bits bajos de A
            // Los bits 3,2,1 y 0 de A se copian a los bits 3,2,1 y 0 de (HL).
            // Los 4 bits superiores de A no se tocan. ¡p'habernos matao!
            uint8_t aux = regA & 0x0f;
            REG_WZ = REG_HL;
            uint16_t memHL = peek8(REG_WZ);
            regA = (regA & 0xf0) | (memHL >> 4);
            poke8(REG_WZ++, (memHL << 4) | aux);
            sz5h3pnFlags = sz53pn_addTable[regA];
            flagQ = true;
            break;
        }
        case 0x70: ed_70:
        { /* IN (C) */

            REG_WZ = REG_BC;
            uint8_t inPort = Ports::input(REG_WZ++);
            iCycleCount += Ix_;
            sz5h3pnFlags = sz53pn_addTable[inPort];
            flagQ = true;
            break;
        }
        case 0x71: ed_71:
        { /* OUT (C),0 */

            Ports::output(REG_BC, 0x00);
            iCycleCount += Ox_;
            REG_WZ = REG_BC + 1;

            break;
        }
        case 0x72: ed_72:
        { /* SBC HL,SP */
            sbc16(REG_SP);
            break;
        }
        case 0x73: ed_73:
        { /* LD (nn),SP */
            REG_WZ = peek16(REG_PC);
            poke16(REG_WZ++, regSP);
            REG_PC = REG_PC + 2;
            break;
        }
        case 0x78: ed_78:
        { /* IN A,(C) */

            REG_WZ = REG_BC;
            regA = Ports::input(REG_WZ++);
            iCycleCount += Ix_;
            sz5h3pnFlags = sz53pn_addTable[regA];
            flagQ = true;
            break;
        }
        case 0x79: ed_79:
        { /* OUT (C),A */

            Ports::output(REG_BC, regA);
            iCycleCount += Ox_;
            REG_WZ = REG_BC + 1;

            break;
        }
        case 0x7A: ed_7A:
        { /* ADC HL,SP */
            adc16(REG_SP);
            break;
        }
        case 0x7B: ed_7B:
        { /* LD SP,(nn) */
            REG_WZ = peek16(REG_PC);
            REG_SP = peek16(REG_WZ++);
            REG_PC = REG_PC + 2;
            break;
        }
        case 0xA0: ed_A0:
        { /* LDI */
            ldi();
            iWSAdjust=true;
            break;
        }
        case 0xA1: ed_A1:
        { /* CPI */
            cpi();
            break;
        }
        case 0xA2: ed_A2:
        { /* INI */

            ini();
            break;
        }
        case 0xA3: ed_A3:
        { /* OUTI */

            outi();
            break;
        }
        case 0xA8: ed_A8:
        { /* LDD */
            ldd();
            iWSAdjust=true;
            break;
        }
        case 0xA9: ed_A9:
        { /* CPD */
            cpd();
            break;
        }
        case 0xAA: ed_AA:
        { /* IND */

            ind();
            break;
        }
        case 0xAB: ed_AB:
        { /* OUTD */

            outd();
            break;
        }
        case 0xB0: ed_B0:
        { /* LDIR */
            ldi();
            if (REG_BC != 0) {
                REG_PC = REG_PC - 2;
                REG_WZ = REG_PC + 1;

                iCycleCount += cc_ex[0xb0];

                sz5h3pnFlags &= ~FLAG_53_MASK;
                sz5h3pnFlags |= (REG_PCh & FLAG_53_MASK);
            }
            iWSAdjust=true;
            break;
        }
        case 0xB1: ed_B1:
        { /* CPIR */
            cpi();
            if ((sz5h3pnFlags & PARITY_MASK) == PARITY_MASK
                    && (sz5h3pnFlags & ZERO_MASK) == 0) {
                REG_PC = REG_PC - 2;
                REG_WZ = REG_PC + 1;
                sz5h3pnFlags &= ~FLAG_53_MASK;
                sz5h3pnFlags |= (REG_PCh & FLAG_53_MASK);

                iCycleCount += cc_ex[0xb1];
                iWSAdjust=true;

            }
            break;
        }
        case 0xB2: ed_B2:
        { /* INIR */

            ini();
            if (REG_B != 0) {
                REG_PC = REG_PC - 2;
                REG_WZ = REG_PC + 1;

                iCycleCount += cc_ex[0xb2];

                SetAbortedINxR_OTxRFlags();
            }
            break;
        }
        case 0xB3: ed_B3:
        { /* OTIR */

            outi();
            if (REG_B != 0) {
                REG_PC = REG_PC - 2;
                REG_WZ = REG_PC + 1;

                iCycleCount += cc_ex[0xb3];

                SetAbortedINxR_OTxRFlags();
            }
            break;
        }
        case 0xB8: ed_B8:
        { /* LDDR */
            ldd();
            if (REG_BC != 0) {
                REG_PC = REG_PC - 2;
                REG_WZ = REG_PC + 1;

                iCycleCount += cc_ex[0xb8];

                sz5h3pnFlags &= ~FLAG_53_MASK;
                sz5h3pnFlags |= (REG_PCh & FLAG_53_MASK);
            }
            iWSAdjust=true;
            break;
        }
        case 0xB9: ed_B9:
        { /* CPDR */
            cpd();
            if ((sz5h3pnFlags & PARITY_MASK) == PARITY_MASK
                    && (sz5h3pnFlags & ZERO_MASK) == 0) {
                REG_PC = REG_PC - 2;
                REG_WZ = REG_PC + 1;

                sz5h3pnFlags &= ~FLAG_53_MASK;
                sz5h3pnFlags |= (REG_PCh & FLAG_53_MASK);

                iCycleCount += cc_ex[0xb9];
                iWSAdjust=true;

            }
            break;
        }
        case 0xBA: ed_BA:
        { /* INDR */

            ind();
            if (REG_B != 0) {
                REG_PC = REG_PC - 2;
                REG_WZ = REG_PC + 1;

                iCycleCount += cc_ex[0xba];

                SetAbortedINxR_OTxRFlags();
            }
            break;
        }
        case 0xBB: ed_BB:
        { /* OTDR */

            outd();
            if (REG_B != 0) {
                REG_PC = REG_PC - 2;
                REG_WZ = REG_PC + 1;

                iCycleCount += cc_ex[0xbb];

                SetAbortedINxR_OTxRFlags();
            }
            break;
        }
    }

    ed_none: ;
}

void Z80::SetAbortedINxR_OTxRFlags() {

    sz5h3pnFlags &= ~FLAG_53_MASK;
    sz5h3pnFlags |= (REG_PCh & FLAG_53_MASK);
    uint8_t cpyB = REG_B;
    if (carryFlag) {
        cpyB += sz5h3pnFlags & ADDSUB_MASK ? -1 : 1;
        sz5h3pnFlags = (cpyB ^ REG_B) & HALFCARRY_MASK ? sz5h3pnFlags | HALFCARRY_MASK : sz5h3pnFlags & ~HALFCARRY_MASK;
    }
    uint8_t pf = (sz5h3pnFlags & PARITY_MASK) ^ sz53pn_addTable[cpyB & 0x07] ^ PARITY_MASK;
    sz5h3pnFlags = pf & PARITY_MASK ? sz5h3pnFlags | PARITY_MASK : sz5h3pnFlags & ~PARITY_MASK;

}
