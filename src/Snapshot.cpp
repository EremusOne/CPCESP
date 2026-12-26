/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

Copyright (c) 2024-25 Víctor Iborra [Eremus]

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

#include "Snapshot.h"
#include "Cartridge.h"
#include "FileUtils.h"
#include "Config.h"
#include "cpuESP.h"
#include "Video.h"
#include "MemESP.h"
#include "CPCESP.h"
#include "Ports.h"
#include "messages.h"
#include "OSDMain.h"
#include "Tape.h"
#include "pwm_audio.h"
#include "Z80_JLS/z80.h"
#include "Config.h"
#include "Tape.h"
#include "pwm_audio.h"
#include "ZXKeyb.h"
#include "input_rem.h"
#include "Config.h"
#include "gate_array.hpp"

#include <sys/unistd.h>
#include <sys/stat.h>
#include <stdio.h>
#include <inttypes.h>
#include <string>

using namespace std;

bool FileSNA::load(string sna_fn, string force_arch, string force_romset) {

    FILE *file = fopen(sna_fn.c_str(), "rb");
    if (file == NULL) {
        OSD::osdCenteredMsg(SNA_ERR_LOAD[LANG], LEVEL_ERROR);
        return false;
    }

    return load(file, sna_fn, force_arch, force_romset);

}

// A snapshot in memory (the credits' easter egg): read as a file, through fmemopen
bool FileSNA::load(const uint8_t* data, size_t len, string sna_fn) {

    FILE *file = fmemopen((void*) data, len, "rb");
    if (file == NULL) {
        OSD::osdCenteredMsg(SNA_ERR_LOAD[LANG], LEVEL_ERROR);
        return false;
    }

    return load(file, sna_fn, "", "");

}

// From an open file, which it closes. sna_fn: its name, for the log and for F7
bool FileSNA::load(FILE* file, string sna_fn, string force_arch, string force_romset) {

    const char snap_magic8[]="MV - SNA";
    uint8_t header[256];

    printf("===================\nLoad SNA Begin\n===================\n");
    printf("File: %s\n",sna_fn.c_str());

    if ((fread(header, 1, 0x100, file) != 0x100) || (memcmp(snap_magic8, header, 8) != 0)) {
        printf("ERROR!!! Not a SNA file\n");
        OSD::osdCenteredMsg(SNA_ERR_LOAD[LANG], LEVEL_ERROR);
        fclose(file);
        return false;
    }

	int dumpsize = (header[0x6C] << 8) | header[0x6B];

    printf("SNA RAM size: %dK\n", dumpsize);

	// 64K to 576K snapshots (the RAM expansion's sizes)
    if (dumpsize > 576 || dumpsize & 0x0f) {
		// improper memory length!
        printf("ERROR!!! Improper memory length!\n");
        OSD::osdCenteredMsg(SNA_ERR_LOAD[LANG], LEVEL_ERROR);
        fclose(file);
        return false;
    }
	if (dumpsize && dumpsize < 64) dumpsize = 64; // avoid bugs with very old snapshots!

    uint8_t aVer= header[0x10];
    printf("SNA Version: %d\n",aVer); //version

    // Version 2 and 3 have model byte
    string arch = Config::arch;
    string romset = Config::romSet;
    uint8_t aModel = 0; // Default to 0 (CPC464)
    if (aVer != 1) {
        aModel= header[0x6d];
        printf("Model: ");
        switch (aModel) {
        case 0: printf("CPC464");
                arch = "464";
                romset = "464";
                break;
        case 1: printf("CPC664");
                arch = "664";
                romset = "664";
                break;
        case 2: printf("CPC6128");
                arch = "6128";
                romset = "6128";
                break;
        default:    printf("ERROR!!! Model %d not supported\n", aModel);
                    OSD::osdCenteredMsg(SNA_ERR_LOAD[LANG], LEVEL_ERROR);
                    fclose(file);
                    return false;
        }
        printf("\n");
    }

    // 64K blocks beyond the first that the memory of the snapshot has: its dump, or the
    // highest MEMn chunk of a v3 with no dump
    int extraBlocks = dumpsize ? (dumpsize - 1) / 64 : 0;

    // Check SNA v3 with no memory dump for how many blocks of memory it has
    if (dumpsize == 0 && aVer == 3) {
        uint8_t chunk[4];
        int chunkSize;
        while (1) {
            int readsize = fread(chunk, 1, 4, file);
            if (readsize <= 3) break; // feof or corrupted?
            chunkSize = fgetc(file) | (fgetc(file) << 8) | (fgetc(file) << 16) | (fgetc(file) << 24); // Read chunk size
            if (chunkSize <= 0) break; // feof or corrupted?
            if (memcmp(chunk, "MEM", 3) == 0 && chunk[3] >= '1' && chunk[3] <= '8') {
                if (chunk[3] - '0' > extraBlocks) extraBlocks = chunk[3] - '0';
            }
            fseek(file,chunkSize,SEEK_CUR); // skip the block
        }
        fseek(file, 0x100, SEEK_SET); // Go back to end of header position
    }

    if (arch != Config::arch) {
        Config::arch = arch;
        Config::romSet = romset;
        Config::save("arch");
        Config::save("romSet");
        Config::requestMachine(arch, romset);
    }

    // The RAM expansion the memory of the snapshot needs (the 6128 has its second 64K already):
    // raised for this session, not saved, and never lowered
    if (extraBlocks > (arch == "6128" ? 1 : 0)) {
        const uint8_t need = extraBlocks <= 1 ? 1 : extraBlocks <= 4 ? 2 : 3;
        if (Config::ramExp < need) Config::ramExp = need;
    }

    CPCESP::reset();

    if (MemESP::ramExpShort) { // Less than the snapshot needs: the size that fitted
        const uint8_t size = MemESP::ramExpBlocks >= 8 ? 3 : MemESP::ramExpBlocks >= 4 ? 2 : MemESP::ramExpBlocks;
        OSD::osdCenteredMsg(string(MSG_RAMEXP_SHORT[LANG]) + MENU_RAMEXP_SHORT[LANG][size], LEVEL_WARN, 2500);
    }

    Z80::setRegAF(header[0x11] | (header[0x12] << 8));
    Z80::setRegBC(header[0x13] | (header[0x14] << 8));
    Z80::setRegDE(header[0x15] | (header[0x16] << 8));
    Z80::setRegHL(header[0x17] | (header[0x18] << 8));
    Z80::setRegR(header[0x19]);
    Z80::setRegI(header[0x1A]);
    if (header[0x1B] & 0x01) {
        Z80::setIFF1(true);
    }
    if (header[0x1C] & 0x01) {
        Z80::setIFF2(true);
    }
    Z80::setRegIX(header[0x1D] | (header[0x1E] << 8));
    Z80::setRegIY(header[0x1F] | (header[0x20] << 8));
    Z80::setRegSP(header[0x21] | (header[0x22] << 8));
    Z80::setRegPC(header[0x23] | (header[0x24] << 8));
    Z80::setIM(Z80::IntMode (header[0x25] & 0x03));
    Z80::setRegAFx(header[0x26] | (header[0x27] << 8));
    Z80::setRegBCx(header[0x28] | (header[0x29] << 8));
    Z80::setRegDEx(header[0x2A] | (header[0x2B] << 8));
    Z80::setRegHLx(header[0x2C] | (header[0x2D] << 8));

    CPCESP::gaInterrupt = 0;

	// GA: index of selected pen
    CPCESP::gate_array_chip.palentry = header[0x2E] & 0x1f;

    // GA: current palette
    for (int i=0;i<16;i++)
        CPCESP::gate_array_chip.gapal[i]= header[0x2F+i] & 0x1f;
    CPCESP::gate_array_chip.gaborder = header[0x3F] & 0x1f; // Border color
    VIDEO::brd = VIDEO::border32[CPCESP::gate_array_chip.gaborder];
    CPCESP::crtc_jc.brdChange = 2;

    // GA: multi configuration
    Cartridge::snapshotLoaded(); // The snapshot is the whole memory: no cartridge over it
    Ports::output(0x7fff, 0x80 | (header[0x40] & 0x1f)); // Video mode selection

    // current RAM configuration
    printf("RAM config: %02X\n", header[0x41]);
    if (MemESP::ramExpBlocks) {
        CPCESP::gate_array_chip.ramExpWrite(header[0x41]); // Configuration in bits 0-2, bank in 3-5
    } else {
        CPCESP::gate_array_chip.ramconfig = header[0x41]; // RAM configuration
        CPCESP::gate_array_chip.updaterambanking(); //Recargo bancos
    }

    for (int i=0;i<18;i++) {
        CPCESP::crtc_jc.crtcS = i;
        CPCESP::crtc_jc.Write(header[0x43 + i]);
    }
    CPCESP::crtc_jc.crtcS = header[0x42]; // CRTC register select

    MemESP::curhrom = header[0x55] & 0x0F; // Current ROM id

    Ports::ppiA = header[0x56]; // PPI PORTA
    Ports::ppiB = header[0x57]; // PPI PORTB
    Ports::ppiC = header[0x58]; // PPI PORTC
    Ports::ppiControl = header[0x59] | 0x80; // PPI control port

    // PSG

    for (int i = 0; i < 0x10; i++) {
        CPCESP::AY_chip.selectedRegister = i;
        CPCESP::AY_chip.setRegisterData(header[0x5B+i]); // PSG: register data
    }
    CPCESP::AY_chip.selectedRegister = header[0x5A]; // PSG: index of selected register

    int readrest = dumpsize ? dumpsize << 10 : 0;
    int readsize = 0;
    int j = 0;
    uint8_t *mem_ram = MemESP::ram_array[0];
    for (int blk = 0; readrest > 0; blk++) { // 64K at a time
        const int blkSize = readrest > 0x10000 ? 0x10000 : readrest;
        if (blk < MemESP::ramBlocks) {
            mem_ram = MemESP::ram_array[blk];
            for (int off = 0; off < blkSize; off += 0x4000) {
                readsize = (blkSize - off > 0x4000) ? 0x4000 : blkSize - off;
                readBlockFile(file, mem_ram + off, readsize);
            }
        } else
            fseek(file, blkSize, SEEK_CUR); // The memory gave no such block (ramExpShort)
        readrest -= blkSize;
        j += blkSize; // Increase total read size
    }

    printf("Read %d bytes of memory\n", j);

    uint8_t chunk[4];
    int chunkSize;
    while (1) {

        readsize = fread(chunk, 1, 4, file);
        if (readsize <= 3) break; // feof or corrupted?
        chunkSize = fgetc(file) | (fgetc(file) << 8) | (fgetc(file) << 16) | (fgetc(file) << 24); // Read chunk size
        if (chunkSize <= 0) break; // feof or corrupted?
        if (memcmp(chunk, "MEM", 3) == 0 && chunk[3] >= '0' && chunk[3] <= '8' && chunk[3] - '0' < MemESP::ramBlocks) {
            printf("Found MEM%c chunk, reading %d bytes...\n", chunk[3], chunkSize);
            mem_ram = MemESP::ram_array[chunk[3] - '0'];
        } else {
            fseek(file,chunkSize,SEEK_CUR); // skip unknown block
            continue;
        }

        j = 0; // Reset index for current memory block
        if (chunkSize < 0x10000) { // compressed, expand!
            int k = 0;
            while (k < chunkSize) {
                int m = fgetc(file);
                k++;
                if (m == 0xE5) { // RLE marker
                    int n = fgetc(file);
                    k++;
                    if (n == 0) {
                        mem_ram[j++] = 0xE5; // If n is 0, just store the marker
                    } else {
                        if (j + n > 0x10000) {
                            printf("ERROR!!! Memory overrun!\n");
                            fclose(file);
                            return false; // memory overrun!
                        }
                        m = fgetc(file); // Read the byte to repeat
                        k++;
                        for (; n > 0; n--) mem_ram[j++] = m;
                    }
                } else {
                    if (j >= 0x10000) {
                        printf("ERROR!!! Memory overrun!\n");
                        fclose(file);
                        return false; // memory overrun!
                    }
                    mem_ram[j++] = m;
                }
            }
        } else if (chunkSize == 0x10000) {
            readBlockFile(file, mem_ram, 0x4000);
            readBlockFile(file, mem_ram + 0x4000, 0x4000);
            readBlockFile(file, mem_ram + 0x8000, 0x4000);
            readBlockFile(file, mem_ram + 0xc000, 0x4000);
        } else {
            printf("ERROR!!! Improperly sized snapshot!\n");
            fclose(file);
            return false; // improperly sized snapshot!
        }
    }

    // Reset keys
    INPUT_REM::releaseAll();
    for (int i = 0; i <= 0x10; i++) CPCESP::cpckeys[i] = 0xff;

    if (OSD::scrW >= 720)
      CPCESP::gate_array_chip.remakelookup_640();
    else
      CPCESP::gate_array_chip.remakelookup_320();

    CPCESP::gaIntLine &= 0x1f;

    // CRTC and GA counters (v3): a program that counts cycles from one sync goes
    // on in step with the CRTC
    if (aVer >= 3) CPCESP::crtc_jc.snaLoad(header);

    printf("===================\nLoad SNA End\n===================\n\n");

    fclose(file);

    OSD::quickSnapLoaded(sna_fn); // The name F7 offers

    return true;


}

bool FileSNA::save(string sna_file) {

        return FileSNA::save(sna_file, true);

}

// A 64K block as the SNA v3 chunk "MEMn": RLE-compressed, E5 n b being a run of n bytes b and
// E5 00 a lone E5. The chunk size is filled in once the block is written, so no buffer holds it;
// a block that would not get under 64K is stored as it is (size 0x10000)
static bool writeMemChunk(FILE *file, int n, const uint8_t *m) {

    uint8_t head[8] = { 'M', 'E', 'M', (uint8_t) ('0' + n), 0, 0, 0, 0 };
    const long sizePos = ftell(file) + 4;
    if (fwrite(head, 1, 8, file) != 8) return false;

    uint8_t buf[256];
    int nb = 0;
    uint32_t total = 0;
    bool fits = true;
    for (int i = 0; i < 0x10000 && fits; ) {
        const uint8_t v = m[i];
        int r = 1;
        while (r < 255 && i + r < 0x10000 && m[i + r] == v) r++;
        i += r;
        if (nb > (int) sizeof(buf) - 3) {
            if (fwrite(buf, 1, nb, file) != (size_t) nb) return false;
            nb = 0;
        }
        if (r >= (v == 0xE5 ? 2 : 4)) { // A run
            buf[nb++] = 0xE5; buf[nb++] = r; buf[nb++] = v;
            total += 3;
        } else {
            for (; r > 0; r--) {
                buf[nb++] = v;
                total++;
                if (v == 0xE5) { buf[nb++] = 0; total++; }
            }
        }
        if (total > 0xFFF0) fits = false;
    }

    uint32_t size = total;
    if (fits) {
        if (nb && fwrite(buf, 1, nb, file) != (size_t) nb) return false;
    } else { // Stored: over the compressed bytes written
        size = 0x10000;
        if (fseek(file, sizePos + 4, SEEK_SET) != 0) return false;
        if (fwrite(m, 1, 0x10000, file) != 0x10000) return false;
    }

    const long end = ftell(file);
    const uint8_t sz[4] = { (uint8_t) size, (uint8_t) (size >> 8), (uint8_t) (size >> 16), (uint8_t) (size >> 24) };
    if (fseek(file, sizePos, SEEK_SET) != 0 || fwrite(sz, 1, 4, file) != 4) return false;
    return fseek(file, end, SEEK_SET) == 0;

}

bool FileSNA::save(string sna_file, bool blockMode) {

    const char snap_magic8[]="MV - SNA";
    const char snap_signature[]="CPCESP" EMU_VERSION;
    char header[256];

    FILE *file;

    file = fopen(sna_file.c_str(), "wb");
    if (file==NULL)
    {
        printf("FileSNA: Error opening %s for writing",sna_file.c_str());
        return false;
    }

    memset(header, 0, sizeof(header));
    strcpy(header,snap_magic8);
    strcpy(header + 0xE0, snap_signature);

    header[0x10] = 0x3; // Snapshot version 3: the memory in compressed chunks

    uint8_t aModel = 0; // Default to 0 (CPC464)
    int dumpK = 64; // Memory dump: the base 64K and the blocks of the second 64K and of the RAM expansion
    if (Config::arch == "664")
        aModel = 1;
    else if (Config::arch == "6128") {
        aModel = 2;
        dumpK = 128;
    }
    if (MemESP::ramExpBlocks) dumpK = 64 + 64 * MemESP::ramExpBlocks; // 128K, 320K or 576K
    // header[0x6b] and [0x6c], the size of the dump, stay 0: the chunks have the memory
    header[0x6d] = aModel; // CPC model

    RegisterPair reg;

    reg.word = Z80::getRegAF();
    header[0x11] = reg.byte8.lo;
    header[0x12] = reg.byte8.hi;
    reg.word = Z80::getRegBC();
    header[0x13] = reg.byte8.lo;
    header[0x14] = reg.byte8.hi;
    reg.word = Z80::getRegDE();
    header[0x15] = reg.byte8.lo;
    header[0x16] = reg.byte8.hi;
    reg.word = Z80::getRegHL();
    header[0x17] = reg.byte8.lo;
    header[0x18] = reg.byte8.hi;
    header[0x19] = Z80::getRegR();
    header[0x1A] = Z80::getRegI();
    header[0x1B] = Z80::isIFF1() ? 0x01 : 0x00; // IFF1 flag
    header[0x1C] = Z80::isIFF2() ? 0x01 : 0x00; // IFF2 flag
    reg.word = Z80::getRegIX();
    header[0x1D] = reg.byte8.lo;
    header[0x1E] = reg.byte8.hi;
    reg.word = Z80::getRegIY();
    header[0x1F] = reg.byte8.lo;
    header[0x20] = reg.byte8.hi;
    reg.word = Z80::getRegSP();
    header[0x21] = reg.byte8.lo;
    header[0x22] = reg.byte8.hi;
    reg.word = Z80::getRegPC();
    header[0x23] = reg.byte8.lo;
    header[0x24] = reg.byte8.hi;
    header[0x25] = Z80::getIM();
    reg.word = Z80::getRegAFx();
    header[0x26] = reg.byte8.lo;
    header[0x27] = reg.byte8.hi;
    reg.word = Z80::getRegBCx();
    header[0x28] = reg.byte8.lo;
    header[0x29] = reg.byte8.hi;
    reg.word = Z80::getRegDEx();
    header[0x2A] = reg.byte8.lo;
    header[0x2B] = reg.byte8.hi;
    reg.word = Z80::getRegHLx();
    header[0x2C] = reg.byte8.lo;
    header[0x2D] = reg.byte8.hi;

	// GA: index of selected pen
    header[0x2E] = CPCESP::gate_array_chip.palentry & 0x1f;

    // GA: current palette
    for (int i=0;i<16;i++)
        header[0x2F+i] = CPCESP::gate_array_chip.gapal[i] & 0x1f;
    header[0x3F] = CPCESP::gate_array_chip.gaborder & 0x1f; // Border color

    // GA: multi configuration
    header[0x40] = 0x80 | (!MemESP::hiromena << 3) | (!MemESP::loromena << 2) | (CPCESP::videoMode & 0x03);

    header[0x41] = MemESP::ramExpBlocks ? (CPCESP::gate_array_chip.ramBank << 3) | (CPCESP::gate_array_chip.ramconfig & 7)
                                        : CPCESP::gate_array_chip.ramconfig;

    header[0x42] = CPCESP::crtc_jc.crtcS;

    for (int i=0;i<18;i++)
        header[0x43+i] = CPCESP::crtc_jc.regs[i]; // CRTC register data(0..17)

    header[0x55] = MemESP::curhrom & 0x0F; // Current ROM id

    header[0x56] = Ports::ppiA; // PPI PORTA
    header[0x57] = Ports::ppiB; // PPI PORTB
    header[0x58] = Ports::ppiC; // PPI PORTC
    header[0x59] = Ports::ppiControl | 0x80; // PPI control port

    // PSG
    header[0x5A] = CPCESP::AY_chip.selectedRegister; // PSG: index of selected register
    for (int i = 0; i < 0x10; i++) {
        CPCESP::AY_chip.selectedRegister = i;
        header[0x5B + i] = CPCESP::AY_chip.getRegisterData(); // PSG: register data
    }
    CPCESP::AY_chip.selectedRegister = header[0x5A]; // Recover selected register

    // CRTC and GA counters (v3)
    CPCESP::crtc_jc.snaSave((uint8_t*) header);

    // Write header
    fwrite(header,0x100,1,file);

    for (int blk = 0; blk < dumpK / 64; blk++) {
        if (!writeMemChunk(file, blk, MemESP::ram_array[blk])) {
            printf("FileSNA: Error writing MEM%d\n", blk);
            fclose(file);
            return false;
        }
    }

    fclose(file);

    return true;

}

