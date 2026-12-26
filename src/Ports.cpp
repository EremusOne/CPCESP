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

#include "Ports.h"
#include "Config.h"
#include "CPCESP.h"
#include "Z80_JLS/z80.h"
#include "MemESP.h"
#include "Video.h"
#include "Tape.h"
#include "cpuESP.h"
#include "CRTC.h"
#include "OSDMain.h"
#include "AudioIn.h"
#include "CPCMouse.h"
#include "Cartridge.h"

#include "upd765/upd765Controller.h"

#pragma GCC optimize("O3")

// The disk turned up to now, before an access to the FDC's ports (components/UPD765_REM): what is
// left of a byte of the disk stays in tstates_diff for the next one
static inline __attribute__((always_inline)) void fdcStep() {
    CPU::tstates_diff = rvmUpd765Port(&CPCESP::upd765FDC._fdc, CPU::tstates_diff + CPU::tstates - CPU::prev_tstates);
    CPU::prev_tstates = CPU::tstates;
}

// The CRTC has to be up to date before an I/O access that depends on it or
// changes it: the characters deferred by the lazy Step are drawn first (see
// lzAcc in CRTC.h), then the cycles of the instruction up to the access
static inline __attribute__((always_inline)) void stepIO() {
    CPCESP::crtc_jc.ioStep(true);
}

uint8_t Ports::ppiA;
uint8_t Ports::ppiB;
uint8_t Ports::ppiC;
uint8_t Ports::ppiControl;
uint8_t Ports::psgmode;
uint8_t Ports::keyboardLine;

IRAM_ATTR uint8_t Ports::input(uint16_t address) {

    // PPI
    if(!(address & 0x0800)) {

        switch(address & 0x0300) {

        case 0: // A

            if((ppiControl & 0x70) == 0x10)
                ppiA = CPCESP::AY_chip.getRegisterData();

            return ppiA;

        case 0x100:

            if((ppiControl & 0x6)==0x2) { // B input mode 0
                // The lazy Step's pile is left for later: it holds no CRTC
                // event, so VSYNC is as the last Step left it, and the read
                // touches no VRAM (a loader or a VSYNC wait reads this every
                // few characters: drawing the pile each time cost ~1100 cycles
                // a read). The clock goes on all the same.
                CPCESP::crtc_jc.ioStep(false);
                // Bit 7: the cassette, worked out now that the clock is up to date.
                // A tape file playing, or else real audio in with no tape file in
                // (A.2.6: the file wins), at this T-state of the frame
                // Bits 1-4 the links (Amstrad, 50 Hz), 6 the printer's BUSY: 1
                // with no printer (Shaker A4 reads &5E/&5F, as a CPC does)
                if (__builtin_expect(Tape::tapeStatus == TAPE_LOADING, 0)) {
                    Tape::tapeReads++;
                    return 0x5e | CPCESP::crtc_jc.output_VSync | Tape::earBit();
                }
                if (__builtin_expect(AudioIn::Status == AUDIOIN_PLAY, 0) && Tape::tapeFileType == TAPE_FTYPE_EMPTY)
                    return 0x5e | CPCESP::crtc_jc.output_VSync | (AudioIn::level(CPU::tstates) << 7);
                return 0x5e | CPCESP::crtc_jc.output_VSync;
            } else
                return ppiB;

            break;

        case 0x200:

            return ppiC;

        default:

            return 0xff;

        }

    }

    // FDC
    if (CPCESP::model) { // Model > 464 ?

        if((address & 0x0581) == 0x100) { // &FB7E, main status register
            fdcStep();
            return CPCESP::upd765FDC._fdc.status;
        }

        if((address & 0x581) == 0x101) { // &FB7F, data register
            fdcStep();
            return CPCESP::upd765FDC.ReturnOutput();
        }
    }

    // CRTC
    if (!(address & 0x4000)) {

        switch (address & 0x0300) {

            case 0x0200:

                // Only type 1 has a status register, and it changes on C0=R0
                if (CPCESP::crtc_jc.type == CRTC_TYPE_1)
                    stepIO();

                return CPCESP::crtc_jc.ReadStatus();

            case 0x0300:

                return CPCESP::crtc_jc.Read();

        }

    }

    // SYMBiFACE II mouse (CPCMouse): the one port nothing else answers
    if (__builtin_expect(CPCMouse::sf2, 0)) return CPCMouse::sf2Read(address);

    return 0xff;

}

void amstradCPC464IOWritePPICLow(uint8_t v) {

    Ports::ppiC = (Ports::ppiC & 0xf0) | (v & 0xf);

    // The AMX Mouse takes its next mickeys when line 9 is deselected
    if (__builtin_expect(CPCMouse::amx, 0) && Ports::keyboardLine == 9 && (v & 0xf) != 9) CPCMouse::amxDeselect();

    Ports::keyboardLine = v & 0xf;

}

void amstradCPC464IOWritePPICHigh(uint8_t v) {

    Ports::psgmode = (v & 0xc0) >> 6;

    if((Ports::ppiC & 0xc0)!=(v & 0xc0)) {

        if(Ports::psgmode == 1 && (Ports::ppiControl&0x10))
            Ports::ppiA = CPCESP::AY_chip.getRegisterData();
        else if(Ports::psgmode == 2) {
            CPCESP::AYGetSample();
            if (__builtin_expect(Tape::motorOn, 0)) Tape::psgWrite(CPCESP::AY_chip.selectedRegister, Ports::ppiA);
            CPCESP::AY_chip.setRegisterData(Ports::ppiA);
        } else if(Ports::psgmode == 3) {
            CPCESP::AY_chip.selectedRegister = Ports::ppiA;
        }

    }

    // Mic signal

    // Tape motor: every write that turns it on, keeps it on or turns it off.
    // The firmware's cassette routines are caught here (Tape::motorWrite).
    // Against the tape's own motor state, not ppiC: a PPI mode write clears
    // ppiC before it gets here, and that turns the motor off too.
    if (__builtin_expect((v & 0x10) | Tape::motorOn, 0)) v = Tape::motorWrite(v);

    Ports::ppiC = (Ports::ppiC & 0xf) | (v & 0xf0);

}

void amstradCPC464IOWritePPIA(uint8_t v) {

    if(Ports::psgmode == 0x2) {
        CPCESP::AYGetSample();
        if (__builtin_expect(Tape::motorOn, 0)) Tape::psgWrite(CPCESP::AY_chip.selectedRegister, Ports::ppiA);
        CPCESP::AY_chip.setRegisterData(Ports::ppiA);
    } else if (Ports::psgmode == 0x3)
        CPCESP::AY_chip.selectedRegister = v & 0xf;

}



#define PP_BEGIN
#define PP_MARK(c)
#define PP_STEP()    stepIO();
#define PP_STEP_LAZY() CPCESP::crtc_jc.ioStep(false);
#define PP_STEP_PEN() CPCESP::crtc_jc.penStep();
#define PP_STEP_MODE(d) CPCESP::crtc_jc.modeStep(d);
#define PP_MARK_REG(r)
#define PP_END

IRAM_ATTR void Ports::output(uint16_t address, uint8_t data) {

    PP_BEGIN
    PP_MARK(PP_ENTRY)


    //PPI
    if(!(address & 0x0800)) {

        switch(address & 0x0300) {
        case 0: // A
            if((ppiControl & 0x70)==0x0) {
                ppiA = data;
                amstradCPC464IOWritePPIA(data);
            }
            break;
        case 0x100:
            ppiB=data;
            break;
        case 0x200:
            if(!(ppiControl & 0x5)) {
                amstradCPC464IOWritePPICLow(data);
            }
            if(!(ppiControl & 0x68)) {
                amstradCPC464IOWritePPICHigh(data);
            }
            break;
        case 0x300:

            if(data & 0x80) {

                ppiControl=data;
                ppiA=ppiC=ppiB=0;

                if(ppiControl&0x10) {
                    if(Ports::psgmode == 1)
                        ppiA = CPCESP::AY_chip.getRegisterData();
                    else
                        ppiA = 0xff;
                } else
                    amstradCPC464IOWritePPIA(ppiA);

                if((ppiControl & 0x1)==0x1)
                    ppiC|=0x7;
                else
                    amstradCPC464IOWritePPICLow(ppiC);

                if((ppiControl & 0x68)==0x8)
                    ppiC|=0xf0;
                else
                    amstradCPC464IOWritePPICHigh(ppiC);

            } else {

                uint8_t b = (data & 0xe) >> 1;
                uint8_t mm = 0x1 << b;
                uint8_t vv = (data&0x1) ? ppiC | mm : ppiC & ~mm;

                if ( b < 4 && !(ppiControl & 0x1)) {
                    amstradCPC464IOWritePPICLow(vv);
                } else if(b>=4 && !(ppiControl & 0x08)) {
                    amstradCPC464IOWritePPICHigh(vv);
                }

            }

            break;

        }

    }

    PP_MARK(PP_PPI)

    // GATE ARRAY
    if ((address & 0xc000) == 0x4000) {

        bool penRetro = false;

        switch (data & 0xc0) {

        case 0x00: { //Pen selection

            CPCESP::gate_array_chip.palentry = data & 0x1f;

            PP_MARK(PP_PENSEL)

            break;

        }

        case 0x40: { //Pen set

            int new_pen = data & 0x1f;

            if (CPCESP::gate_array_chip.palentry & 0x10) {

                if (CPCESP::gate_array_chip.gaborder != new_pen) {
                    PP_STEP_PEN()
                    penRetro = true;
                    CPCESP::gate_array_chip.gaborder = new_pen;
                    VIDEO::brd = VIDEO::border32[CPCESP::gate_array_chip.gaborder];
                    CPCESP::crtc_jc.brdChange = 2; // Force border redraw
                }

            } else if (CPCESP::gate_array_chip.gapal[CPCESP::gate_array_chip.palentry] != new_pen) {

                PP_STEP_PEN()
                penRetro = true;

                CPCESP::gate_array_chip.gapal[CPCESP::gate_array_chip.palentry] = new_pen;

                    CPCESP::gate_array_chip.penChanged(CPCESP::gate_array_chip.palentry);

            }

            PP_MARK(PP_PENSET)

            break;

        }

        case 0x80: { //Screen mode and ROM configuration

                // The GA takes the mode at the HSYNC: the CRTC only has to be
                // caught up if a CRTC event comes before this write (or, in a
                // blind frame, if this write changes something, see modeStep)
                PP_STEP_MODE(data)

                CPCESP::gateArray = data;

                MemESP::loromena = !(data & 4);

                MemESP::hiromena = !(data & 8);

                if (data & 0x10) {

                    CPCESP::gaIntLine = 0;
                    CPCESP::gaInterrupt = 0;

                }

                if (MemESP::ramExpBlocks) {

                    CPCESP::gate_array_chip.mrerExp(); // RAM expansion: its own paging

                } else {

                    if (data & 4) {
                            if (CPCESP::gate_array_chip.ramconfig == 2) {
                                    MemESP::read_ram[0]= MemESP::ram_array[1];  //ram+0x10000;
                            } else {
                                    MemESP::read_ram[0]= MemESP::ram_array[0]; //ram;
                            }
                    } else
                            MemESP::read_ram[0]=MemESP::lorom;

                    if (data & 8) {
                            if (CPCESP::gate_array_chip.ramconfig && CPCESP::gate_array_chip.ramconfig < 4) {
                                    MemESP::read_ram[3]= MemESP::ram_array[1] + 0xc000;//ram+0x10000;
                            } else {
                                    MemESP::read_ram[3]= MemESP::ram_array[0] + 0xc000; //ram;
                            }
                    } else {

                        if (MemESP::hirom[MemESP::curhrom] != NULL) {
                                MemESP::read_ram[3]=MemESP::hirom[MemESP::curhrom];
                        } else {
                            MemESP::read_ram[3]= MemESP::hirom[0];
                        }

                    }

                    CPCESP::gate_array_chip.updaterambanking();

                }

                if (Cartridge::on) Cartridge::remap(); // The cartridge over the new map

                PP_MARK(PP_GAMODE)

                break;

            }


        case 0xC0: { //RAM banking

                PP_STEP_LAZY()

                if (MemESP::ramExpBlocks) CPCESP::gate_array_chip.ramExpWrite(data); // RAM expansion, in the 464 and 664 too
                else {
                    CPCESP::gate_array_chip.ramconfig = CPCESP::model < 2 ? 0 : data & 7;
                    CPCESP::gate_array_chip.updaterambanking();
                }
                if (Cartridge::on) Cartridge::remap();
                PP_MARK(PP_GARAM)
                break;
            }


        }

        // The new colour already shows in the middle of the last character
        PP_MARK(PP_DISPATCH)
        if (penRetro) CPCESP::crtc_jc.PenRetro();
        PP_MARK(PP_PENRETRO)

    }

    // CRTC
    if (!(address & 0x4000)) {

        switch (address & 0x0300) {
        case 0x0000:

            CPCESP::crtc_jc.crtcS = data & 0x1f;
            PP_MARK(PP_CRTCSEL)
            break;

        case 0x0100:

            PP_STEP()
            CPCESP::crtc_jc.Write(data);
            PP_MARK_REG(CPCESP::crtc_jc.crtcS)

        }

    }

    PP_MARK(PP_DISPATCH)

    if (!(address&0x2000)) {
        MemESP::curhrom = data & 15;
        if (MemESP::hiromena) {
            if (MemESP::hirom[MemESP::curhrom] != NULL) { //JJ flash rom
                MemESP::read_ram[3]=MemESP::hirom[MemESP::curhrom]; // - 0xC000;
            } else {
                MemESP::read_ram[3]= MemESP::hirom[0]; // - 0xC000; //fuerzo a rom existente 0
            }
            if (Cartridge::on) Cartridge::remap();
        }
    }

    PP_MARK(PP_ROM)

    // FDC
    if (CPCESP::model) {
        if((address & 0x0580) == 0x0) { // &FA7E, the drives' motor
            fdcStep();
            CPCESP::upd765FDC.SetMotor(data & 1);
        }
        if((address & 0x0581) == 0x101) { // &FB7F, data register
            fdcStep();
            rvmUpd765WriteData(&CPCESP::upd765FDC._fdc, data);
        }
    }

    // SYMBiFACE II (CPCMouse): its clock, which SymbOS checks before it uses the mouse
    if (__builtin_expect(CPCMouse::sf2, 0)) CPCMouse::sf2Write(address, data);

    PP_MARK(PP_FDC)
    PP_END

    // The cycles after the I/O are added by each OUT instruction

}