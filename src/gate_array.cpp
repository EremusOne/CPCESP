/*

CPCESP, an Amstrad CPC emulator for Espressif ESP32 SoC

Copyright (c) 2024-2026 Víctor Iborra [Eremus]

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

// gate_array.cpp
#include "CPCESP.h"
#include "Video.h"
#include "MemESP.h"
#include "gate_array.hpp"
#include "OSDMain.h"
#include "Config.h"
#include <algorithm>

#pragma GCC optimize("O3")

GateArray::GateArray() {

    ramconfig=0;
    ramBank=0;
    ramconfigBefore=255;

    // No LUT built yet
    look8bpp = lut[0];
    lutPending[0] = lutPending[1] = lutPending[2] = lutPending[3] = 0xffff;
    for (int i = 0; i < 4; i++) {
        lut1Slot[i] = i ? lut1More[i - 1] : lut[1];
        lut1Key[i] = ~0u;
        lut1Lru[i] = i;
    }

}

unsigned char ramconfigs[8][4]={
 {0,1,2,3},
 {0,1,2,7},
 {4,5,6,7},
 {0,3,2,7},
 {0,4,2,3},
 {0,5,2,3},
 {0,6,2,3},
 {0,7,2,3}
};

void GateArray::updaterambanking() { // Modo 2 bancos RAM

uint8_t idBlock;
uint32_t offsBlock = 0;

if (ramconfig == ramconfigBefore && MemESP::curhrom == MemESP::curhromBefore) return;

ramconfigBefore = ramconfig;
MemESP::curhromBefore = MemESP::curhrom;

idBlock = (ramconfigs[ramconfig & 7][0] * 0x4000) / 0x10000; //Bloque 0(0-64KB) 1(64-128KB) RAM, div 65536
// CPCESP -> ES ESTO REALMENTE NECESARIO? PROBABLEMENTE NO
offsBlock = (ramconfigs[ramconfig & 7][0] * 0x4000) % 0x10000; //offset bloque
if (!MemESP::loromena)
        MemESP::read_ram[0]= MemESP::ram_array[idBlock] + offsBlock;
else
        MemESP::read_ram[0]=MemESP::lorom;
MemESP::write_ram[0]= MemESP::ram_array[idBlock] + offsBlock;

idBlock = ((ramconfigs[ramconfig & 7][1]* 0x4000)) / 0x10000;
offsBlock = (ramconfigs[ramconfig & 7][1] * 0x4000) % 0x10000;

MemESP::read_ram[1]= MemESP::ram_array[idBlock] + offsBlock;
MemESP::write_ram[1]= MemESP::ram_array[idBlock] + offsBlock;

idBlock = ((ramconfigs[ramconfig & 7][2]* 0x4000)) / 0x10000;
offsBlock = (ramconfigs[ramconfig & 7][2] * 0x4000) % 0x10000;
MemESP::read_ram[2]= MemESP::ram_array[idBlock] + offsBlock;
MemESP::write_ram[2]= MemESP::ram_array[idBlock] + offsBlock;

idBlock = ((ramconfigs[ramconfig & 7][3]* 0x4000)) / 0x10000;
offsBlock = (ramconfigs[ramconfig & 7][3] * 0x4000) % 0x10000;
if (!MemESP::hiromena) {
    MemESP::read_ram[3]= MemESP::ram_array[idBlock] + offsBlock;
} else {
    if (MemESP::hirom[MemESP::curhrom] != NULL) {//JJ memoria Flash rom
        MemESP::read_ram[3]=MemESP::hirom[MemESP::curhrom]; //-0xC000;
    } else {
        MemESP::read_ram[3]=MemESP::hirom[0]; //-0xC000; //fuerzo a rom0
    }
}
MemESP::write_ram[3]= MemESP::ram_array[idBlock] + offsBlock;

}

// The RAM expansion (MemESP::ramExpBlocks != 0), in the paging the same as above. A page
// index of ramconfigs from 4 to 7 is page idx-4 of the expansion's block ramBank picks:
// 1 + ramBank & (ramExpBlocks - 1), so 320K repeats banks 0-3 over 4-7 and 128K has the one
static inline uint8_t* ramPageExp(uint8_t idx, uint8_t bank) {
    return idx < 4 ? MemESP::ram_array[0] + idx * 0x4000
                   : MemESP::ram_array[1 + (bank & (MemESP::ramExpBlocks - 1))] + (idx - 4) * 0x4000;
}

// ramconfigBefore holds (ramBank << 3) | ramconfig here, 255 when it has to be redone
void __attribute__((noinline)) GateArray::updaterambankingExp() {

const uint8_t key = ((ramBank & 7) << 3) | (ramconfig & 7);

if (key == ramconfigBefore && MemESP::curhrom == MemESP::curhromBefore) return;

ramconfigBefore = key;
MemESP::curhromBefore = MemESP::curhrom;

const unsigned char *cfg = ramconfigs[ramconfig & 7];

uint8_t *p = ramPageExp(cfg[0], ramBank);
MemESP::read_ram[0] = MemESP::loromena ? MemESP::lorom : p;
MemESP::write_ram[0] = p;

p = ramPageExp(cfg[1], ramBank);
MemESP::read_ram[1] = MemESP::write_ram[1] = p;

p = ramPageExp(cfg[2], ramBank);
MemESP::read_ram[2] = MemESP::write_ram[2] = p;

p = ramPageExp(cfg[3], ramBank);
if (!MemESP::hiromena)
    MemESP::read_ram[3] = p;
else
    MemESP::read_ram[3] = MemESP::hirom[MemESP::curhrom] != NULL ? MemESP::hirom[MemESP::curhrom] : MemESP::hirom[0]; // ROM 0 where the slot is empty
MemESP::write_ram[3] = p;

}

// RAM banking register (0xC0), with the expansion: configuration in bits 0-2, bank in 3-5
// (in the 464 and 664 too)
void __attribute__((noinline)) GateArray::ramExpWrite(uint8_t data) {

ramconfig = data & 7;
ramBank = (data >> 3) & 7;
updaterambankingExp();

}

// Multi-configuration register (0x80) with the expansion: loromena and hiromena are
// already the new ones, so the view of the ROMs over the RAM is redone whole
void __attribute__((noinline)) GateArray::mrerExp() {

ramconfigBefore = 255;
updaterambankingExp();

}

void GateArray::precalculate_pen_index() {

    int ndx = 0, ndx1 = 0, ndx2 = 0;

    int cnt_palchg0[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

    for (int c=0;c<256;c++) {

        // Mode 0
        uint8_t pre0 = ((c&1)<<3) | ((c&4)>>1) | ((c&0x10)>>2) | ((c&0x40)>>6);
        pal_chg_mode0[pre0][cnt_palchg0[pre0]++] = ndx;
        precalc_mode0[ndx++] = pre0;
        int e = c >> 1;
        pre0 = ((e&1)<<3) | ((e&4)>>1) | ((e&0x10)>>2) | ((e&0x40)>>6);
        pal_chg_mode0[pre0][cnt_palchg0[pre0]++] = ndx;
        precalc_mode0[ndx++] = pre0;

        // Mode 1
        precalc_mode1[ndx1++] = (((c&2)<<1)|((c&0x20)>>4))>>1;
        precalc_mode1[ndx1++] = ((c&1)<<1)|((c&0x10)>>4);
        precalc_mode1[ndx1++] = (((c&8)<<1)|((c&0x80)>>4))>>3;
        precalc_mode1[ndx1++] = (((c&4)<<1)|((c&0x40)>>4))>>2;

        // Mode 2

    }

}


// Mode 3 (unofficial): mode 0 pixel layout, the two high pen bits ignored
IRAM_ATTR void GateArray::remake_mode3_320() {

    uint16_t* look = (uint16_t *) look8bpp;

    for (int i = 0; i < 512; i++) look[i] = CPC_HW_COL16[gapal[precalc_mode0[i] & 3]];

}

IRAM_ATTR void GateArray::remake_mode3_640() {

    for (int c = 0; c < 256; c++) {
        look8bpp[c][0] = CPC_HW_COLOUR[gapal[precalc_mode0[(c << 1) + 1] & 3]] * 0x01010101u;
        look8bpp[c][1] = CPC_HW_COLOUR[gapal[precalc_mode0[c << 1] & 3]] * 0x01010101u;
    }

}

void GateArray::remakelookup_mode3() {

    if (OSD::scrW >= 720) remake_mode3_640(); else remake_mode3_320();

}

IRAM_ATTR void GateArray::remake_mode0_320() {

    uint16_t* look = (uint16_t *) look8bpp;

    // Pen 0
    uint16_t col = CPC_HW_COL16[gapal[0]];
    look[0]=col; look[1]=col; look[3]=col; look[4]=col; look[9]=col; look[11]=col; look[16]=col; look[20]=col;
    look[33]=col; look[35]=col; look[41]=col; look[43]=col; look[64]=col; look[68]=col; look[80]=col; look[84]=col;
    look[129]=col; look[131]=col; look[137]=col; look[139]=col; look[161]=col; look[163]=col; look[169]=col; look[171]=col;
    look[256]=col; look[260]=col; look[272]=col; look[276]=col; look[320]=col; look[324]=col; look[336]=col; look[340]=col;

    // Pen 1
    col = CPC_HW_COL16[gapal[1]];
    look[128]=col; look[132]=col; look[144]=col; look[148]=col; look[192]=col; look[196]=col; look[208]=col; look[212]=col;
    look[257]=col; look[259]=col; look[265]=col; look[267]=col; look[289]=col; look[291]=col; look[297]=col; look[299]=col;
    look[384]=col; look[385]=col; look[387]=col; look[388]=col; look[393]=col; look[395]=col; look[400]=col; look[404]=col;
    look[417]=col; look[419]=col; look[425]=col; look[427]=col; look[448]=col; look[452]=col; look[464]=col; look[468]=col;

    // Pen 2
    col = CPC_HW_COL16[gapal[2]];
    look[8]=col; look[12]=col; look[17]=col; look[19]=col; look[24]=col; look[25]=col; look[27]=col; look[28]=col;
    look[49]=col; look[51]=col; look[57]=col; look[59]=col; look[72]=col; look[76]=col; look[88]=col; look[92]=col;
    look[145]=col; look[147]=col; look[153]=col; look[155]=col; look[177]=col; look[179]=col; look[185]=col; look[187]=col;
    look[264]=col; look[268]=col; look[280]=col; look[284]=col; look[328]=col; look[332]=col; look[344]=col; look[348]=col;

    // Pen 3
    col = CPC_HW_COL16[gapal[3]];
    look[136]=col; look[140]=col; look[152]=col; look[156]=col; look[200]=col; look[204]=col; look[216]=col; look[220]=col;
    look[273]=col; look[275]=col; look[281]=col; look[283]=col; look[305]=col; look[307]=col; look[313]=col; look[315]=col;
    look[392]=col; look[396]=col; look[401]=col; look[403]=col; look[408]=col; look[409]=col; look[411]=col; look[412]=col;
    look[433]=col; look[435]=col; look[441]=col; look[443]=col; look[456]=col; look[460]=col; look[472]=col; look[476]=col;

    // Pen 4
    col = CPC_HW_COL16[gapal[4]];
    look[32]=col; look[36]=col; look[48]=col; look[52]=col; look[65]=col; look[67]=col; look[73]=col; look[75]=col;
    look[96]=col; look[97]=col; look[99]=col; look[100]=col; look[105]=col; look[107]=col; look[112]=col; look[116]=col;
    look[193]=col; look[195]=col; look[201]=col; look[203]=col; look[225]=col; look[227]=col; look[233]=col; look[235]=col;
    look[288]=col; look[292]=col; look[304]=col; look[308]=col; look[352]=col; look[356]=col; look[368]=col; look[372]=col;

    // Pen 5
    col = CPC_HW_COL16[gapal[5]];
    look[160]=col; look[164]=col; look[176]=col; look[180]=col; look[224]=col; look[228]=col; look[240]=col; look[244]=col;
    look[321]=col; look[323]=col; look[329]=col; look[331]=col; look[353]=col; look[355]=col; look[361]=col; look[363]=col;
    look[416]=col; look[420]=col; look[432]=col; look[436]=col; look[449]=col; look[451]=col; look[457]=col; look[459]=col;
    look[480]=col; look[481]=col; look[483]=col; look[484]=col; look[489]=col; look[491]=col; look[496]=col; look[500]=col;

    // Pen 6
    col = CPC_HW_COL16[gapal[6]];
    look[40]=col; look[44]=col; look[56]=col; look[60]=col; look[81]=col; look[83]=col; look[89]=col; look[91]=col;
    look[104]=col; look[108]=col; look[113]=col; look[115]=col; look[120]=col; look[121]=col; look[123]=col; look[124]=col;
    look[209]=col; look[211]=col; look[217]=col; look[219]=col; look[241]=col; look[243]=col; look[249]=col; look[251]=col;
    look[296]=col; look[300]=col; look[312]=col; look[316]=col; look[360]=col; look[364]=col; look[376]=col; look[380]=col;

    // Pen 7
    col = CPC_HW_COL16[gapal[7]];
    look[168]=col; look[172]=col; look[184]=col; look[188]=col; look[232]=col; look[236]=col; look[248]=col; look[252]=col;
    look[337]=col; look[339]=col; look[345]=col; look[347]=col; look[369]=col; look[371]=col; look[377]=col; look[379]=col;
    look[424]=col; look[428]=col; look[440]=col; look[444]=col; look[465]=col; look[467]=col; look[473]=col; look[475]=col;
    look[488]=col; look[492]=col; look[497]=col; look[499]=col; look[504]=col; look[505]=col; look[507]=col; look[508]=col;

    // Pen 8
    col = CPC_HW_COL16[gapal[8]];
    look[2]=col; look[5]=col; look[6]=col; look[7]=col; look[13]=col; look[15]=col; look[18]=col; look[22]=col;
    look[37]=col; look[39]=col; look[45]=col; look[47]=col; look[66]=col; look[70]=col; look[82]=col; look[86]=col;
    look[133]=col; look[135]=col; look[141]=col; look[143]=col; look[165]=col; look[167]=col; look[173]=col; look[175]=col;
    look[258]=col; look[262]=col; look[274]=col; look[278]=col; look[322]=col; look[326]=col; look[338]=col; look[342]=col;

    // Pen 9
    col = CPC_HW_COL16[gapal[9]];
    look[130]=col; look[134]=col; look[146]=col; look[150]=col; look[194]=col; look[198]=col; look[210]=col; look[214]=col;
    look[261]=col; look[263]=col; look[269]=col; look[271]=col; look[293]=col; look[295]=col; look[301]=col; look[303]=col;
    look[386]=col; look[389]=col; look[390]=col; look[391]=col; look[397]=col; look[399]=col; look[402]=col; look[406]=col;
    look[421]=col; look[423]=col; look[429]=col; look[431]=col; look[450]=col; look[454]=col; look[466]=col; look[470]=col;

    // Pen 10
    col = CPC_HW_COL16[gapal[10]];
    look[10]=col; look[14]=col; look[21]=col; look[23]=col; look[26]=col; look[29]=col; look[30]=col; look[31]=col;
    look[53]=col; look[55]=col; look[61]=col; look[63]=col; look[74]=col; look[78]=col; look[90]=col; look[94]=col;
    look[149]=col; look[151]=col; look[157]=col; look[159]=col; look[181]=col; look[183]=col; look[189]=col; look[191]=col;
    look[266]=col; look[270]=col; look[282]=col; look[286]=col; look[330]=col; look[334]=col; look[346]=col; look[350]=col;

    // Pen 11
    col = CPC_HW_COL16[gapal[11]];
    look[138]=col; look[142]=col; look[154]=col; look[158]=col; look[202]=col; look[206]=col; look[218]=col; look[222]=col;
    look[277]=col; look[279]=col; look[285]=col; look[287]=col; look[309]=col; look[311]=col; look[317]=col; look[319]=col;
    look[394]=col; look[398]=col; look[405]=col; look[407]=col; look[410]=col; look[413]=col; look[414]=col; look[415]=col;
    look[437]=col; look[439]=col; look[445]=col; look[447]=col; look[458]=col; look[462]=col; look[474]=col; look[478]=col;

    // Pen 12
    col = CPC_HW_COL16[gapal[12]];
    look[34]=col; look[38]=col; look[50]=col; look[54]=col; look[69]=col; look[71]=col; look[77]=col; look[79]=col;
    look[98]=col; look[101]=col; look[102]=col; look[103]=col; look[109]=col; look[111]=col; look[114]=col; look[118]=col;
    look[197]=col; look[199]=col; look[205]=col; look[207]=col; look[229]=col; look[231]=col; look[237]=col; look[239]=col;
    look[290]=col; look[294]=col; look[306]=col; look[310]=col; look[354]=col; look[358]=col; look[370]=col; look[374]=col;

    // Pen 13
    col = CPC_HW_COL16[gapal[13]];
    look[162]=col; look[166]=col; look[178]=col; look[182]=col; look[226]=col; look[230]=col; look[242]=col; look[246]=col;
    look[325]=col; look[327]=col; look[333]=col; look[335]=col; look[357]=col; look[359]=col; look[365]=col; look[367]=col;
    look[418]=col; look[422]=col; look[434]=col; look[438]=col; look[453]=col; look[455]=col; look[461]=col; look[463]=col;
    look[482]=col; look[485]=col; look[486]=col; look[487]=col; look[493]=col; look[495]=col; look[498]=col; look[502]=col;

    // Pen 14
    col = CPC_HW_COL16[gapal[14]];
    look[42]=col; look[46]=col; look[58]=col; look[62]=col; look[85]=col; look[87]=col; look[93]=col; look[95]=col;
    look[106]=col; look[110]=col; look[117]=col; look[119]=col; look[122]=col; look[125]=col; look[126]=col; look[127]=col;
    look[213]=col; look[215]=col; look[221]=col; look[223]=col; look[245]=col; look[247]=col; look[253]=col; look[255]=col;
    look[298]=col; look[302]=col; look[314]=col; look[318]=col; look[362]=col; look[366]=col; look[378]=col; look[382]=col;

    // Pen 15
    col = CPC_HW_COL16[gapal[15]];
    look[170]=col; look[174]=col; look[186]=col; look[190]=col; look[234]=col; look[238]=col; look[250]=col; look[254]=col;
    look[341]=col; look[343]=col; look[349]=col; look[351]=col; look[373]=col; look[375]=col; look[381]=col; look[383]=col;
    look[426]=col; look[430]=col; look[442]=col; look[446]=col; look[469]=col; look[471]=col; look[477]=col; look[479]=col;
    look[490]=col; look[494]=col; look[501]=col; look[503]=col; look[506]=col; look[509]=col; look[510]=col; look[511]=col;

}

IRAM_ATTR void GateArray::remake_mode1_320() {

    uint8_t* look = (uint8_t *) look8bpp;

    // Pen 0 (256 entries)
    uint8_t col = CPC_HW_COLOUR[gapal[0]];
    look[0]=col; look[1]=col; look[2]=col; look[3]=col; look[4]=col; look[6]=col; look[7]=col; look[9]=col;
    look[10]=col; look[11]=col; look[14]=col; look[15]=col; look[16]=col; look[17]=col; look[18]=col; look[20]=col;
    look[22]=col; look[25]=col; look[26]=col; look[30]=col; look[32]=col; look[33]=col; look[35]=col; look[36]=col;
    look[39]=col; look[41]=col; look[43]=col; look[47]=col; look[48]=col; look[49]=col; look[52]=col; look[57]=col;
    look[64]=col; look[66]=col; look[67]=col; look[68]=col; look[70]=col; look[71]=col; look[74]=col; look[75]=col;
    look[78]=col; look[79]=col; look[80]=col; look[82]=col; look[84]=col; look[86]=col; look[90]=col; look[94]=col;
    look[96]=col; look[99]=col; look[100]=col; look[103]=col; look[107]=col; look[111]=col; look[112]=col; look[116]=col;
    look[129]=col; look[130]=col; look[131]=col; look[134]=col; look[135]=col; look[137]=col; look[138]=col; look[139]=col;
    look[142]=col; look[143]=col; look[145]=col; look[146]=col; look[150]=col; look[153]=col; look[154]=col; look[158]=col;
    look[161]=col; look[163]=col; look[167]=col; look[169]=col; look[171]=col; look[175]=col; look[177]=col; look[185]=col;
    look[194]=col; look[195]=col; look[198]=col; look[199]=col; look[202]=col; look[203]=col; look[206]=col; look[207]=col;
    look[210]=col; look[214]=col; look[218]=col; look[222]=col; look[227]=col; look[231]=col; look[235]=col; look[239]=col;
    look[256]=col; look[257]=col; look[258]=col; look[260]=col; look[262]=col; look[265]=col; look[266]=col; look[270]=col;
    look[272]=col; look[273]=col; look[274]=col; look[276]=col; look[278]=col; look[281]=col; look[282]=col; look[286]=col;
    look[288]=col; look[289]=col; look[292]=col; look[297]=col; look[304]=col; look[305]=col; look[308]=col; look[313]=col;
    look[320]=col; look[322]=col; look[324]=col; look[326]=col; look[330]=col; look[334]=col; look[336]=col; look[338]=col;
    look[340]=col; look[342]=col; look[346]=col; look[350]=col; look[352]=col; look[356]=col; look[368]=col; look[372]=col;
    look[385]=col; look[386]=col; look[390]=col; look[393]=col; look[394]=col; look[398]=col; look[401]=col; look[402]=col;
    look[406]=col; look[409]=col; look[410]=col; look[414]=col; look[417]=col; look[425]=col; look[433]=col; look[441]=col;
    look[450]=col; look[454]=col; look[458]=col; look[462]=col; look[466]=col; look[470]=col; look[474]=col; look[478]=col;
    look[512]=col; look[513]=col; look[515]=col; look[516]=col; look[519]=col; look[521]=col; look[523]=col; look[527]=col;
    look[528]=col; look[529]=col; look[532]=col; look[537]=col; look[544]=col; look[545]=col; look[547]=col; look[548]=col;
    look[551]=col; look[553]=col; look[555]=col; look[559]=col; look[560]=col; look[561]=col; look[564]=col; look[569]=col;
    look[576]=col; look[579]=col; look[580]=col; look[583]=col; look[587]=col; look[591]=col; look[592]=col; look[596]=col;
    look[608]=col; look[611]=col; look[612]=col; look[615]=col; look[619]=col; look[623]=col; look[624]=col; look[628]=col;
    look[641]=col; look[643]=col; look[647]=col; look[649]=col; look[651]=col; look[655]=col; look[657]=col; look[665]=col;
    look[673]=col; look[675]=col; look[679]=col; look[681]=col; look[683]=col; look[687]=col; look[689]=col; look[697]=col;
    look[707]=col; look[711]=col; look[715]=col; look[719]=col; look[739]=col; look[743]=col; look[747]=col; look[751]=col;
    look[768]=col; look[769]=col; look[772]=col; look[777]=col; look[784]=col; look[785]=col; look[788]=col; look[793]=col;
    look[800]=col; look[801]=col; look[804]=col; look[809]=col; look[816]=col; look[817]=col; look[820]=col; look[825]=col;
    look[832]=col; look[836]=col; look[848]=col; look[852]=col; look[864]=col; look[868]=col; look[880]=col; look[884]=col;
    look[897]=col; look[905]=col; look[913]=col; look[921]=col; look[929]=col; look[937]=col; look[945]=col; look[953]=col;

    // Pen 1 (256 entries)
    col = CPC_HW_COLOUR[gapal[1]];
    look[65]=col; look[73]=col; look[81]=col; look[89]=col; look[97]=col; look[105]=col; look[113]=col; look[121]=col;
    look[128]=col; look[132]=col; look[144]=col; look[148]=col; look[160]=col; look[164]=col; look[176]=col; look[180]=col;
    look[192]=col; look[193]=col; look[196]=col; look[201]=col; look[208]=col; look[209]=col; look[212]=col; look[217]=col;
    look[224]=col; look[225]=col; look[228]=col; look[233]=col; look[240]=col; look[241]=col; look[244]=col; look[249]=col;
    look[259]=col; look[263]=col; look[267]=col; look[271]=col; look[291]=col; look[295]=col; look[299]=col; look[303]=col;
    look[321]=col; look[323]=col; look[327]=col; look[329]=col; look[331]=col; look[335]=col; look[337]=col; look[345]=col;
    look[353]=col; look[355]=col; look[359]=col; look[361]=col; look[363]=col; look[367]=col; look[369]=col; look[377]=col;
    look[384]=col; look[387]=col; look[388]=col; look[391]=col; look[395]=col; look[399]=col; look[400]=col; look[404]=col;
    look[416]=col; look[419]=col; look[420]=col; look[423]=col; look[427]=col; look[431]=col; look[432]=col; look[436]=col;
    look[448]=col; look[449]=col; look[451]=col; look[452]=col; look[455]=col; look[457]=col; look[459]=col; look[463]=col;
    look[464]=col; look[465]=col; look[468]=col; look[473]=col; look[480]=col; look[481]=col; look[483]=col; look[484]=col;
    look[487]=col; look[489]=col; look[491]=col; look[495]=col; look[496]=col; look[497]=col; look[500]=col; look[505]=col;
    look[514]=col; look[518]=col; look[522]=col; look[526]=col; look[530]=col; look[534]=col; look[538]=col; look[542]=col;
    look[577]=col; look[578]=col; look[582]=col; look[585]=col; look[586]=col; look[590]=col; look[593]=col; look[594]=col;
    look[598]=col; look[601]=col; look[602]=col; look[606]=col; look[609]=col; look[617]=col; look[625]=col; look[633]=col;
    look[640]=col; look[642]=col; look[644]=col; look[646]=col; look[650]=col; look[654]=col; look[656]=col; look[658]=col;
    look[660]=col; look[662]=col; look[666]=col; look[670]=col; look[672]=col; look[676]=col; look[688]=col; look[692]=col;
    look[704]=col; look[705]=col; look[706]=col; look[708]=col; look[710]=col; look[713]=col; look[714]=col; look[718]=col;
    look[720]=col; look[721]=col; look[722]=col; look[724]=col; look[726]=col; look[729]=col; look[730]=col; look[734]=col;
    look[736]=col; look[737]=col; look[740]=col; look[745]=col; look[752]=col; look[753]=col; look[756]=col; look[761]=col;
    look[770]=col; look[771]=col; look[774]=col; look[775]=col; look[778]=col; look[779]=col; look[782]=col; look[783]=col;
    look[786]=col; look[790]=col; look[794]=col; look[798]=col; look[803]=col; look[807]=col; look[811]=col; look[815]=col;
    look[833]=col; look[834]=col; look[835]=col; look[838]=col; look[839]=col; look[841]=col; look[842]=col; look[843]=col;
    look[846]=col; look[847]=col; look[849]=col; look[850]=col; look[854]=col; look[857]=col; look[858]=col; look[862]=col;
    look[865]=col; look[867]=col; look[871]=col; look[873]=col; look[875]=col; look[879]=col; look[881]=col; look[889]=col;
    look[896]=col; look[898]=col; look[899]=col; look[900]=col; look[902]=col; look[903]=col; look[906]=col; look[907]=col;
    look[910]=col; look[911]=col; look[912]=col; look[914]=col; look[916]=col; look[918]=col; look[922]=col; look[926]=col;
    look[928]=col; look[931]=col; look[932]=col; look[935]=col; look[939]=col; look[943]=col; look[944]=col; look[948]=col;
    look[960]=col; look[961]=col; look[962]=col; look[963]=col; look[964]=col; look[966]=col; look[967]=col; look[969]=col;
    look[970]=col; look[971]=col; look[974]=col; look[975]=col; look[976]=col; look[977]=col; look[978]=col; look[980]=col;
    look[982]=col; look[985]=col; look[986]=col; look[990]=col; look[992]=col; look[993]=col; look[995]=col; look[996]=col;
    look[999]=col; look[1001]=col; look[1003]=col; look[1007]=col; look[1008]=col; look[1009]=col; look[1012]=col; look[1017]=col;

    // Pen 2 (256 entries)
    col = CPC_HW_COLOUR[gapal[2]];
    look[5]=col; look[8]=col; look[12]=col; look[13]=col; look[19]=col; look[21]=col; look[23]=col; look[24]=col;
    look[27]=col; look[28]=col; look[29]=col; look[31]=col; look[34]=col; look[37]=col; look[38]=col; look[40]=col;
    look[42]=col; look[44]=col; look[45]=col; look[46]=col; look[50]=col; look[51]=col; look[53]=col; look[54]=col;
    look[55]=col; look[56]=col; look[58]=col; look[59]=col; look[60]=col; look[61]=col; look[62]=col; look[63]=col;
    look[72]=col; look[76]=col; look[83]=col; look[87]=col; look[88]=col; look[91]=col; look[92]=col; look[95]=col;
    look[98]=col; look[102]=col; look[104]=col; look[106]=col; look[108]=col; look[110]=col; look[114]=col; look[115]=col;
    look[118]=col; look[119]=col; look[120]=col; look[122]=col; look[123]=col; look[124]=col; look[126]=col; look[127]=col;
    look[133]=col; look[141]=col; look[147]=col; look[149]=col; look[151]=col; look[155]=col; look[157]=col; look[159]=col;
    look[162]=col; look[165]=col; look[166]=col; look[170]=col; look[173]=col; look[174]=col; look[178]=col; look[179]=col;
    look[181]=col; look[182]=col; look[183]=col; look[186]=col; look[187]=col; look[189]=col; look[190]=col; look[191]=col;
    look[211]=col; look[215]=col; look[219]=col; look[223]=col; look[226]=col; look[230]=col; look[234]=col; look[238]=col;
    look[242]=col; look[243]=col; look[246]=col; look[247]=col; look[250]=col; look[251]=col; look[254]=col; look[255]=col;
    look[261]=col; look[264]=col; look[268]=col; look[269]=col; look[277]=col; look[280]=col; look[284]=col; look[285]=col;
    look[290]=col; look[293]=col; look[294]=col; look[296]=col; look[298]=col; look[300]=col; look[301]=col; look[302]=col;
    look[306]=col; look[309]=col; look[310]=col; look[312]=col; look[314]=col; look[316]=col; look[317]=col; look[318]=col;
    look[328]=col; look[332]=col; look[344]=col; look[348]=col; look[354]=col; look[358]=col; look[360]=col; look[362]=col;
    look[364]=col; look[366]=col; look[370]=col; look[374]=col; look[376]=col; look[378]=col; look[380]=col; look[382]=col;
    look[389]=col; look[397]=col; look[405]=col; look[413]=col; look[418]=col; look[421]=col; look[422]=col; look[426]=col;
    look[429]=col; look[430]=col; look[434]=col; look[437]=col; look[438]=col; look[442]=col; look[445]=col; look[446]=col;
    look[482]=col; look[486]=col; look[490]=col; look[494]=col; look[498]=col; look[502]=col; look[506]=col; look[510]=col;
    look[517]=col; look[520]=col; look[524]=col; look[525]=col; look[531]=col; look[533]=col; look[535]=col; look[536]=col;
    look[539]=col; look[540]=col; look[541]=col; look[543]=col; look[549]=col; look[552]=col; look[556]=col; look[557]=col;
    look[563]=col; look[565]=col; look[567]=col; look[568]=col; look[571]=col; look[572]=col; look[573]=col; look[575]=col;
    look[584]=col; look[588]=col; look[595]=col; look[599]=col; look[600]=col; look[603]=col; look[604]=col; look[607]=col;
    look[616]=col; look[620]=col; look[627]=col; look[631]=col; look[632]=col; look[635]=col; look[636]=col; look[639]=col;
    look[645]=col; look[653]=col; look[659]=col; look[661]=col; look[663]=col; look[667]=col; look[669]=col; look[671]=col;
    look[677]=col; look[685]=col; look[691]=col; look[693]=col; look[695]=col; look[699]=col; look[701]=col; look[703]=col;
    look[723]=col; look[727]=col; look[731]=col; look[735]=col; look[755]=col; look[759]=col; look[763]=col; look[767]=col;
    look[773]=col; look[776]=col; look[780]=col; look[781]=col; look[789]=col; look[792]=col; look[796]=col; look[797]=col;
    look[805]=col; look[808]=col; look[812]=col; look[813]=col; look[821]=col; look[824]=col; look[828]=col; look[829]=col;
    look[840]=col; look[844]=col; look[856]=col; look[860]=col; look[872]=col; look[876]=col; look[888]=col; look[892]=col;
    look[901]=col; look[909]=col; look[917]=col; look[925]=col; look[933]=col; look[941]=col; look[949]=col; look[957]=col;

    // Pen 3 (256 entries)
    col = CPC_HW_COLOUR[gapal[3]];
    look[69]=col; look[77]=col; look[85]=col; look[93]=col; look[101]=col; look[109]=col; look[117]=col; look[125]=col;
    look[136]=col; look[140]=col; look[152]=col; look[156]=col; look[168]=col; look[172]=col; look[184]=col; look[188]=col;
    look[197]=col; look[200]=col; look[204]=col; look[205]=col; look[213]=col; look[216]=col; look[220]=col; look[221]=col;
    look[229]=col; look[232]=col; look[236]=col; look[237]=col; look[245]=col; look[248]=col; look[252]=col; look[253]=col;
    look[275]=col; look[279]=col; look[283]=col; look[287]=col; look[307]=col; look[311]=col; look[315]=col; look[319]=col;
    look[325]=col; look[333]=col; look[339]=col; look[341]=col; look[343]=col; look[347]=col; look[349]=col; look[351]=col;
    look[357]=col; look[365]=col; look[371]=col; look[373]=col; look[375]=col; look[379]=col; look[381]=col; look[383]=col;
    look[392]=col; look[396]=col; look[403]=col; look[407]=col; look[408]=col; look[411]=col; look[412]=col; look[415]=col;
    look[424]=col; look[428]=col; look[435]=col; look[439]=col; look[440]=col; look[443]=col; look[444]=col; look[447]=col;
    look[453]=col; look[456]=col; look[460]=col; look[461]=col; look[467]=col; look[469]=col; look[471]=col; look[472]=col;
    look[475]=col; look[476]=col; look[477]=col; look[479]=col; look[485]=col; look[488]=col; look[492]=col; look[493]=col;
    look[499]=col; look[501]=col; look[503]=col; look[504]=col; look[507]=col; look[508]=col; look[509]=col; look[511]=col;
    look[546]=col; look[550]=col; look[554]=col; look[558]=col; look[562]=col; look[566]=col; look[570]=col; look[574]=col;
    look[581]=col; look[589]=col; look[597]=col; look[605]=col; look[610]=col; look[613]=col; look[614]=col; look[618]=col;
    look[621]=col; look[622]=col; look[626]=col; look[629]=col; look[630]=col; look[634]=col; look[637]=col; look[638]=col;
    look[648]=col; look[652]=col; look[664]=col; look[668]=col; look[674]=col; look[678]=col; look[680]=col; look[682]=col;
    look[684]=col; look[686]=col; look[690]=col; look[694]=col; look[696]=col; look[698]=col; look[700]=col; look[702]=col;
    look[709]=col; look[712]=col; look[716]=col; look[717]=col; look[725]=col; look[728]=col; look[732]=col; look[733]=col;
    look[738]=col; look[741]=col; look[742]=col; look[744]=col; look[746]=col; look[748]=col; look[749]=col; look[750]=col;
    look[754]=col; look[757]=col; look[758]=col; look[760]=col; look[762]=col; look[764]=col; look[765]=col; look[766]=col;
    look[787]=col; look[791]=col; look[795]=col; look[799]=col; look[802]=col; look[806]=col; look[810]=col; look[814]=col;
    look[818]=col; look[819]=col; look[822]=col; look[823]=col; look[826]=col; look[827]=col; look[830]=col; look[831]=col;
    look[837]=col; look[845]=col; look[851]=col; look[853]=col; look[855]=col; look[859]=col; look[861]=col; look[863]=col;
    look[866]=col; look[869]=col; look[870]=col; look[874]=col; look[877]=col; look[878]=col; look[882]=col; look[883]=col;
    look[885]=col; look[886]=col; look[887]=col; look[890]=col; look[891]=col; look[893]=col; look[894]=col; look[895]=col;
    look[904]=col; look[908]=col; look[915]=col; look[919]=col; look[920]=col; look[923]=col; look[924]=col; look[927]=col;
    look[930]=col; look[934]=col; look[936]=col; look[938]=col; look[940]=col; look[942]=col; look[946]=col; look[947]=col;
    look[950]=col; look[951]=col; look[952]=col; look[954]=col; look[955]=col; look[956]=col; look[958]=col; look[959]=col;
    look[965]=col; look[968]=col; look[972]=col; look[973]=col; look[979]=col; look[981]=col; look[983]=col; look[984]=col;
    look[987]=col; look[988]=col; look[989]=col; look[991]=col; look[994]=col; look[997]=col; look[998]=col; look[1000]=col;
    look[1002]=col; look[1004]=col; look[1005]=col; look[1006]=col; look[1010]=col; look[1011]=col; look[1013]=col; look[1014]=col;
    look[1015]=col; look[1016]=col; look[1018]=col; look[1019]=col; look[1020]=col; look[1021]=col; look[1022]=col; look[1023]=col;

}

// Mode 2 blend (Config::mode2Blend320/640): each pair of mode 2 dots shows as one colour,
// its pen when both dots are the same and the mix of pens 0 and 1 when they differ,
// as a monitor blurs 640 dots into each other. At 384 px the pair is one pixel, and
// without the blend it shows the second dot only; at 720/768 it replaces the two dots.
// The mix is worked out per 2-bit channel (CPC levels 0, 1/2 and 1 are DAC codes 0, 1
// and 3; code 2 is taken as 3/4), rounding to the nearest code, ties upwards. The 16
// channel pairs are packed in one word: the mix of codes a and b is bits 2 (4a + b).
static inline uint8_t mode2Mix(uint8_t a, uint8_t b) {
    const uint32_t T = 0xf9e9a554;
    uint8_t m = a & 0xc0;
    for (int s = 0; s < 6; s += 2) m |= ((T >> ((((a >> s) & 3) * 4 + ((b >> s) & 3)) * 2)) & 3) << s;
    return m;
}

// Mode 2 blend LUTs, apart from remake_mode2_* so that their code without the
// blend stays as it was (the blend is one test more)
static IRAM_ATTR __attribute__((noinline)) void mode2Blend320(uint32_t* look32, uint8_t c0, uint8_t c1) {
    // Dot pairs by their two bits (first dot in the high bit): pen 0, mix, mix, pen 1
    const uint8_t cm = mode2Mix(c0, c1);
    const uint8_t pc[4] = { c0, cm, cm, c1 };
    // Byte order of a LUT word, as remake_mode2_320 samples it: bits 3-2, 1-0, 7-6, 5-4.
    // A nibble gives the low or the high half of the word.
    uint32_t h[16];
    for (int n = 0; n < 16; n++) h[n] = pc[n >> 2] | (pc[n & 3] << 8);
    for (int hi = 0; hi < 16; hi++, look32 += 16) {
        const uint32_t H = h[hi] << 16;
        for (int lo = 0; lo < 16; lo++) look32[lo] = H | h[lo];
    }
}

static IRAM_ATTR __attribute__((noinline)) void mode2Blend640(uint32_t (*look)[2], uint32_t c0, uint32_t c1) {
    // The two dots of each pair (B3 B2, B1 B0 of a nibble) as one colour, twice:
    // pen 0, mix, mix or pen 1. Byte order as in remake_mode2_640
    const uint32_t cm = mode2Mix(c0, c1);
    const uint32_t pc[4] = { c0, cm, cm, c1 };
    uint32_t p[16];
    for (int n = 0; n < 16; n++) {
        const uint32_t hi = pc[n >> 2], lo = pc[n & 3];
        p[n] = lo | (lo << 8) | (hi << 16) | (hi << 24);
    }
    for (int hi = 0; hi < 16; hi++, look += 16) {
        const uint32_t v = p[hi];
        #pragma GCC unroll 16
        for (int lo = 0; lo < 16; lo++) { look[lo][0] = v; look[lo][1] = p[lo]; }
    }
}

IRAM_ATTR inline __attribute__((always_inline)) void GateArray::remake_mode2_320() {

    if (Config::mode2Blend320) {
        mode2Blend320((uint32_t *) look8bpp, CPC_HW_COLOUR[gapal[0]], CPC_HW_COLOUR[gapal[1]]);
        return;
    }

    uint8_t* look = (uint8_t *) look8bpp;
    uint8_t col0 = CPC_HW_COLOUR[gapal[0]];
    uint8_t col1 = CPC_HW_COLOUR[gapal[1]];

    // 0
    look[0] = col0;
    look[1] = col0;
    look[2] = col0;
    look[3] = col0;

    // 4
    look[4] = col0;
    look[5] = col1;
    look[6] = col0;
    look[7] = col0;

    // 8
    look[16] = col1;
    look[17] = col0;
    look[18] = col0;
    look[19] = col0;

    // 12
    look[20] = col1;
    look[21] = col1;
    look[22] = col0;
    look[23] = col0;

    // 1
    look[64] = col0;
    look[65] = col0;
    look[66] = col0;
    look[67] = col1;

    // 5
    look[68] = col0;
    look[69] = col1;
    look[70] = col0;
    look[71] = col1;

    // 9
    look[80] = col1;
    look[81] = col0;
    look[82] = col0;
    look[83] = col1;

    // 13
    look[84] = col1;
    look[85] = col1;
    look[86] = col0;
    look[87] = col1;

    // 2
    look[256] = col0;
    look[257] = col0;
    look[258] = col1;
    look[259] = col0;
    // 6
    look[260] = col0;
    look[261] = col1;
    look[262] = col1;
    look[263] = col0;

    // 10
    look[272] = col1;
    look[273] = col0;
    look[274] = col1;
    look[275] = col0;

    // 14
    look[276] = col1;
    look[277] = col1;
    look[278] = col1;
    look[279] = col0;

    // 3
    look[320] = col0;
    look[321] = col0;
    look[322] = col1;
    look[323] = col1;

    // 7
    look[324] = col0;
    look[325] = col1;
    look[326] = col1;
    look[327] = col1;

    // 11
    look[336] = col1;
    look[337] = col0;
    look[338] = col1;
    look[339] = col1;

    // 15
    look[340] = col1;
    look[341] = col1;
    look[342] = col1;
    look[343] = col1;

    // CLONE TO REST OF TABLE

    uint32_t* look2bpp = (uint32_t *) look8bpp;

    // 0
    uint32_t col = look2bpp[0];
    look2bpp[2] = col;
    look2bpp[8] = col;
    look2bpp[10] = col;
    look2bpp[32] = col;
    look2bpp[34] = col;
    look2bpp[40] = col;
    look2bpp[42] = col;
    look2bpp[128] = col;
    look2bpp[130] = col;
    look2bpp[136] = col;
    look2bpp[138] = col;
    look2bpp[160] = col;
    look2bpp[162] = col;
    look2bpp[168] = col;
    look2bpp[170] = col;

    // 1
    col = look2bpp[16];
    look2bpp[18]=col;
    look2bpp[24]=col;
    look2bpp[26]=col;
    look2bpp[48]=col;
    look2bpp[50]=col;
    look2bpp[56]=col;
    look2bpp[58]=col;
    look2bpp[144]=col;
    look2bpp[146]=col;
    look2bpp[152]=col;
    look2bpp[154]=col;
    look2bpp[176]=col;
    look2bpp[178]=col;
    look2bpp[184]=col;
    look2bpp[186]=col;

    // 2
    col = look2bpp[64];
    look2bpp[98]=col;
    look2bpp[96]=col;
    look2bpp[74]=col;
    look2bpp[72]=col;
    look2bpp[66]=col;
    look2bpp[234]=col;
    look2bpp[232]=col;
    look2bpp[226]=col;
    look2bpp[224]=col;
    look2bpp[202]=col;
    look2bpp[200]=col;
    look2bpp[194]=col;
    look2bpp[192]=col;
    look2bpp[106]=col;
    look2bpp[104]=col;

    // 3
    col = look2bpp[80];
    look2bpp[90]=col;
    look2bpp[88]=col;
    look2bpp[82]=col;
    look2bpp[250]=col;
    look2bpp[248]=col;
    look2bpp[242]=col;
    look2bpp[240]=col;
    look2bpp[218]=col;
    look2bpp[216]=col;
    look2bpp[210]=col;
    look2bpp[208]=col;
    look2bpp[122]=col;
    look2bpp[120]=col;
    look2bpp[114]=col;
    look2bpp[112]=col;

    // 4
    col = look2bpp[1];
    look2bpp[9]=col;
    look2bpp[43]=col;
    look2bpp[41]=col;
    look2bpp[35]=col;
    look2bpp[33]=col;
    look2bpp[3]=col;
    look2bpp[171]=col;
    look2bpp[169]=col;
    look2bpp[163]=col;
    look2bpp[161]=col;
    look2bpp[139]=col;
    look2bpp[137]=col;
    look2bpp[131]=col;
    look2bpp[129]=col;
    look2bpp[11]=col;

    // 5
    col = look2bpp[17];
    look2bpp[59]=col;
    look2bpp[57]=col;
    look2bpp[51]=col;
    look2bpp[49]=col;
    look2bpp[27]=col;
    look2bpp[25]=col;
    look2bpp[19]=col;
    look2bpp[187]=col;
    look2bpp[185]=col;
    look2bpp[179]=col;
    look2bpp[177]=col;
    look2bpp[155]=col;
    look2bpp[153]=col;
    look2bpp[147]=col;
    look2bpp[145]=col;


    // 6
    col = look2bpp[65];
    look2bpp[99]=col;
    look2bpp[97]=col;
    look2bpp[75]=col;
    look2bpp[73]=col;
    look2bpp[67]=col;
    look2bpp[235]=col;
    look2bpp[233]=col;
    look2bpp[227]=col;
    look2bpp[225]=col;
    look2bpp[203]=col;
    look2bpp[201]=col;
    look2bpp[195]=col;
    look2bpp[193]=col;
    look2bpp[107]=col;
    look2bpp[105]=col;

    // 7
    col = look2bpp[81];
    look2bpp[91]=col;
    look2bpp[89]=col;
    look2bpp[83]=col;
    look2bpp[251]=col;
    look2bpp[249]=col;
    look2bpp[243]=col;
    look2bpp[241]=col;
    look2bpp[219]=col;
    look2bpp[217]=col;
    look2bpp[211]=col;
    look2bpp[209]=col;
    look2bpp[123]=col;
    look2bpp[121]=col;
    look2bpp[115]=col;
    look2bpp[113]=col;

    // 8
    col = look2bpp[4];
    look2bpp[6]=col;
    look2bpp[46]=col;
    look2bpp[44]=col;
    look2bpp[38]=col;
    look2bpp[36]=col;
    look2bpp[174]=col;
    look2bpp[172]=col;
    look2bpp[166]=col;
    look2bpp[164]=col;
    look2bpp[142]=col;
    look2bpp[140]=col;
    look2bpp[14]=col;
    look2bpp[134]=col;
    look2bpp[132]=col;
    look2bpp[12]=col;

    // 9
    col = look2bpp[20];
    look2bpp[62]=col;
    look2bpp[60]=col;
    look2bpp[54]=col;
    look2bpp[52]=col;
    look2bpp[30]=col;
    look2bpp[28]=col;
    look2bpp[22]=col;
    look2bpp[190]=col;
    look2bpp[188]=col;
    look2bpp[182]=col;
    look2bpp[180]=col;
    look2bpp[158]=col;
    look2bpp[156]=col;
    look2bpp[150]=col;
    look2bpp[148]=col;

    // 10
    col = look2bpp[68];
    look2bpp[78]=col;
    look2bpp[76]=col;
    look2bpp[70]=col;
    look2bpp[238]=col;
    look2bpp[236]=col;
    look2bpp[230]=col;
    look2bpp[228]=col;
    look2bpp[206]=col;
    look2bpp[204]=col;
    look2bpp[198]=col;
    look2bpp[196]=col;
    look2bpp[110]=col;
    look2bpp[108]=col;
    look2bpp[102]=col;
    look2bpp[100]=col;

    // 11
    col = look2bpp[84];
    look2bpp[94]=col;
    look2bpp[92]=col;
    look2bpp[86]=col;
    look2bpp[254]=col;
    look2bpp[252]=col;
    look2bpp[246]=col;
    look2bpp[244]=col;
    look2bpp[222]=col;
    look2bpp[220]=col;
    look2bpp[214]=col;
    look2bpp[212]=col;
    look2bpp[126]=col;
    look2bpp[124]=col;
    look2bpp[118]=col;
    look2bpp[116]=col;

    // 12
    col = look2bpp[5];
    look2bpp[7]=col;
    look2bpp[47]=col;
    look2bpp[45]=col;
    look2bpp[39]=col;
    look2bpp[37]=col;
    look2bpp[175]=col;
    look2bpp[173]=col;
    look2bpp[167]=col;
    look2bpp[165]=col;
    look2bpp[15]=col;
    look2bpp[143]=col;
    look2bpp[141]=col;
    look2bpp[135]=col;
    look2bpp[133]=col;
    look2bpp[13]=col;

    // 13
    col = look2bpp[21];
    look2bpp[63]=col;
    look2bpp[61]=col;
    look2bpp[55]=col;
    look2bpp[53]=col;
    look2bpp[31]=col;
    look2bpp[29]=col;
    look2bpp[23]=col;
    look2bpp[191]=col;
    look2bpp[189]=col;
    look2bpp[183]=col;
    look2bpp[181]=col;
    look2bpp[159]=col;
    look2bpp[157]=col;
    look2bpp[151]=col;
    look2bpp[149]=col;

    // 14
    col = look2bpp[69];
    look2bpp[79]=col;
    look2bpp[77]=col;
    look2bpp[71]=col;
    look2bpp[239]=col;
    look2bpp[237]=col;
    look2bpp[231]=col;
    look2bpp[229]=col;
    look2bpp[207]=col;
    look2bpp[205]=col;
    look2bpp[199]=col;
    look2bpp[197]=col;
    look2bpp[111]=col;
    look2bpp[109]=col;
    look2bpp[103]=col;
    look2bpp[101]=col;

    // 15
    col = look2bpp[85];
    look2bpp[95]=col;
    look2bpp[93]=col;
    look2bpp[87]=col;
    look2bpp[255]=col;
    look2bpp[253]=col;
    look2bpp[247]=col;
    look2bpp[245]=col;
    look2bpp[223]=col;
    look2bpp[221]=col;
    look2bpp[215]=col;
    look2bpp[213]=col;
    look2bpp[127]=col;
    look2bpp[125]=col;
    look2bpp[119]=col;
    look2bpp[117]=col;

}

// Patches the LUT of the present mode (look8bpp) for a pen whose colour has just
// changed: only the entries that pen appears in. Mode 2 and mode 3 rebuild it.
IRAM_ATTR void GateArray::patchPen(int pen) {

    if (OSD::scrW >= 720) {

        if (CPCESP::videoMode == 0) {
            // Mode 0 @ 640: 16 pens, each affects 16 entries in half0 and 16 in half1
            // Each uint32_t = same byte repeated 4 times
            uint8_t col = CPC_HW_COLOUR[gapal[pen]];
            uint32_t col32 = col | (col << 8) | (col << 16) | (col << 24);
            uint32_t (*look)[2] = look8bpp;

            switch(pen) {
            case 0:
                // half0 (a0)
                look[0][0]=col32; look[1][0]=col32; look[4][0]=col32; look[5][0]=col32;
                look[16][0]=col32; look[17][0]=col32; look[20][0]=col32; look[21][0]=col32;
                look[64][0]=col32; look[65][0]=col32; look[68][0]=col32; look[69][0]=col32;
                look[80][0]=col32; look[81][0]=col32; look[84][0]=col32; look[85][0]=col32;
                // half1 (a2)
                look[0][1]=col32; look[2][1]=col32; look[8][1]=col32; look[10][1]=col32;
                look[32][1]=col32; look[34][1]=col32; look[40][1]=col32; look[42][1]=col32;
                look[128][1]=col32; look[130][1]=col32; look[136][1]=col32; look[138][1]=col32;
                look[160][1]=col32; look[162][1]=col32; look[168][1]=col32; look[170][1]=col32;
                break;
            case 1:
                look[128][0]=col32; look[129][0]=col32; look[132][0]=col32; look[133][0]=col32;
                look[144][0]=col32; look[145][0]=col32; look[148][0]=col32; look[149][0]=col32;
                look[192][0]=col32; look[193][0]=col32; look[196][0]=col32; look[197][0]=col32;
                look[208][0]=col32; look[209][0]=col32; look[212][0]=col32; look[213][0]=col32;
                look[64][1]=col32; look[66][1]=col32; look[72][1]=col32; look[74][1]=col32;
                look[96][1]=col32; look[98][1]=col32; look[104][1]=col32; look[106][1]=col32;
                look[192][1]=col32; look[194][1]=col32; look[200][1]=col32; look[202][1]=col32;
                look[224][1]=col32; look[226][1]=col32; look[232][1]=col32; look[234][1]=col32;
                break;
            case 2:
                look[8][0]=col32; look[9][0]=col32; look[12][0]=col32; look[13][0]=col32;
                look[24][0]=col32; look[25][0]=col32; look[28][0]=col32; look[29][0]=col32;
                look[72][0]=col32; look[73][0]=col32; look[76][0]=col32; look[77][0]=col32;
                look[88][0]=col32; look[89][0]=col32; look[92][0]=col32; look[93][0]=col32;
                look[4][1]=col32; look[6][1]=col32; look[12][1]=col32; look[14][1]=col32;
                look[36][1]=col32; look[38][1]=col32; look[44][1]=col32; look[46][1]=col32;
                look[132][1]=col32; look[134][1]=col32; look[140][1]=col32; look[142][1]=col32;
                look[164][1]=col32; look[166][1]=col32; look[172][1]=col32; look[174][1]=col32;
                break;
            case 3:
                look[136][0]=col32; look[137][0]=col32; look[140][0]=col32; look[141][0]=col32;
                look[152][0]=col32; look[153][0]=col32; look[156][0]=col32; look[157][0]=col32;
                look[200][0]=col32; look[201][0]=col32; look[204][0]=col32; look[205][0]=col32;
                look[216][0]=col32; look[217][0]=col32; look[220][0]=col32; look[221][0]=col32;
                look[68][1]=col32; look[70][1]=col32; look[76][1]=col32; look[78][1]=col32;
                look[100][1]=col32; look[102][1]=col32; look[108][1]=col32; look[110][1]=col32;
                look[196][1]=col32; look[198][1]=col32; look[204][1]=col32; look[206][1]=col32;
                look[228][1]=col32; look[230][1]=col32; look[236][1]=col32; look[238][1]=col32;
                break;
            case 4:
                look[32][0]=col32; look[33][0]=col32; look[36][0]=col32; look[37][0]=col32;
                look[48][0]=col32; look[49][0]=col32; look[52][0]=col32; look[53][0]=col32;
                look[96][0]=col32; look[97][0]=col32; look[100][0]=col32; look[101][0]=col32;
                look[112][0]=col32; look[113][0]=col32; look[116][0]=col32; look[117][0]=col32;
                look[16][1]=col32; look[18][1]=col32; look[24][1]=col32; look[26][1]=col32;
                look[48][1]=col32; look[50][1]=col32; look[56][1]=col32; look[58][1]=col32;
                look[144][1]=col32; look[146][1]=col32; look[152][1]=col32; look[154][1]=col32;
                look[176][1]=col32; look[178][1]=col32; look[184][1]=col32; look[186][1]=col32;
                break;
            case 5:
                look[160][0]=col32; look[161][0]=col32; look[164][0]=col32; look[165][0]=col32;
                look[176][0]=col32; look[177][0]=col32; look[180][0]=col32; look[181][0]=col32;
                look[224][0]=col32; look[225][0]=col32; look[228][0]=col32; look[229][0]=col32;
                look[240][0]=col32; look[241][0]=col32; look[244][0]=col32; look[245][0]=col32;
                look[80][1]=col32; look[82][1]=col32; look[88][1]=col32; look[90][1]=col32;
                look[112][1]=col32; look[114][1]=col32; look[120][1]=col32; look[122][1]=col32;
                look[208][1]=col32; look[210][1]=col32; look[216][1]=col32; look[218][1]=col32;
                look[240][1]=col32; look[242][1]=col32; look[248][1]=col32; look[250][1]=col32;
                break;
            case 6:
                look[40][0]=col32; look[41][0]=col32; look[44][0]=col32; look[45][0]=col32;
                look[56][0]=col32; look[57][0]=col32; look[60][0]=col32; look[61][0]=col32;
                look[104][0]=col32; look[105][0]=col32; look[108][0]=col32; look[109][0]=col32;
                look[120][0]=col32; look[121][0]=col32; look[124][0]=col32; look[125][0]=col32;
                look[20][1]=col32; look[22][1]=col32; look[28][1]=col32; look[30][1]=col32;
                look[52][1]=col32; look[54][1]=col32; look[60][1]=col32; look[62][1]=col32;
                look[148][1]=col32; look[150][1]=col32; look[156][1]=col32; look[158][1]=col32;
                look[180][1]=col32; look[182][1]=col32; look[188][1]=col32; look[190][1]=col32;
                break;
            case 7:
                look[168][0]=col32; look[169][0]=col32; look[172][0]=col32; look[173][0]=col32;
                look[184][0]=col32; look[185][0]=col32; look[188][0]=col32; look[189][0]=col32;
                look[232][0]=col32; look[233][0]=col32; look[236][0]=col32; look[237][0]=col32;
                look[248][0]=col32; look[249][0]=col32; look[252][0]=col32; look[253][0]=col32;
                look[84][1]=col32; look[86][1]=col32; look[92][1]=col32; look[94][1]=col32;
                look[116][1]=col32; look[118][1]=col32; look[124][1]=col32; look[126][1]=col32;
                look[212][1]=col32; look[214][1]=col32; look[220][1]=col32; look[222][1]=col32;
                look[244][1]=col32; look[246][1]=col32; look[252][1]=col32; look[254][1]=col32;
                break;
            case 8:
                look[2][0]=col32; look[3][0]=col32; look[6][0]=col32; look[7][0]=col32;
                look[18][0]=col32; look[19][0]=col32; look[22][0]=col32; look[23][0]=col32;
                look[66][0]=col32; look[67][0]=col32; look[70][0]=col32; look[71][0]=col32;
                look[82][0]=col32; look[83][0]=col32; look[86][0]=col32; look[87][0]=col32;
                look[1][1]=col32; look[3][1]=col32; look[9][1]=col32; look[11][1]=col32;
                look[33][1]=col32; look[35][1]=col32; look[41][1]=col32; look[43][1]=col32;
                look[129][1]=col32; look[131][1]=col32; look[137][1]=col32; look[139][1]=col32;
                look[161][1]=col32; look[163][1]=col32; look[169][1]=col32; look[171][1]=col32;
                break;
            case 9:
                look[130][0]=col32; look[131][0]=col32; look[134][0]=col32; look[135][0]=col32;
                look[146][0]=col32; look[147][0]=col32; look[150][0]=col32; look[151][0]=col32;
                look[194][0]=col32; look[195][0]=col32; look[198][0]=col32; look[199][0]=col32;
                look[210][0]=col32; look[211][0]=col32; look[214][0]=col32; look[215][0]=col32;
                look[65][1]=col32; look[67][1]=col32; look[73][1]=col32; look[75][1]=col32;
                look[97][1]=col32; look[99][1]=col32; look[105][1]=col32; look[107][1]=col32;
                look[193][1]=col32; look[195][1]=col32; look[201][1]=col32; look[203][1]=col32;
                look[225][1]=col32; look[227][1]=col32; look[233][1]=col32; look[235][1]=col32;
                break;
            case 10:
                look[10][0]=col32; look[11][0]=col32; look[14][0]=col32; look[15][0]=col32;
                look[26][0]=col32; look[27][0]=col32; look[30][0]=col32; look[31][0]=col32;
                look[74][0]=col32; look[75][0]=col32; look[78][0]=col32; look[79][0]=col32;
                look[90][0]=col32; look[91][0]=col32; look[94][0]=col32; look[95][0]=col32;
                look[5][1]=col32; look[7][1]=col32; look[13][1]=col32; look[15][1]=col32;
                look[37][1]=col32; look[39][1]=col32; look[45][1]=col32; look[47][1]=col32;
                look[133][1]=col32; look[135][1]=col32; look[141][1]=col32; look[143][1]=col32;
                look[165][1]=col32; look[167][1]=col32; look[173][1]=col32; look[175][1]=col32;
                break;
            case 11:
                look[138][0]=col32; look[139][0]=col32; look[142][0]=col32; look[143][0]=col32;
                look[154][0]=col32; look[155][0]=col32; look[158][0]=col32; look[159][0]=col32;
                look[202][0]=col32; look[203][0]=col32; look[206][0]=col32; look[207][0]=col32;
                look[218][0]=col32; look[219][0]=col32; look[222][0]=col32; look[223][0]=col32;
                look[69][1]=col32; look[71][1]=col32; look[77][1]=col32; look[79][1]=col32;
                look[101][1]=col32; look[103][1]=col32; look[109][1]=col32; look[111][1]=col32;
                look[197][1]=col32; look[199][1]=col32; look[205][1]=col32; look[207][1]=col32;
                look[229][1]=col32; look[231][1]=col32; look[237][1]=col32; look[239][1]=col32;
                break;
            case 12:
                look[34][0]=col32; look[35][0]=col32; look[38][0]=col32; look[39][0]=col32;
                look[50][0]=col32; look[51][0]=col32; look[54][0]=col32; look[55][0]=col32;
                look[98][0]=col32; look[99][0]=col32; look[102][0]=col32; look[103][0]=col32;
                look[114][0]=col32; look[115][0]=col32; look[118][0]=col32; look[119][0]=col32;
                look[17][1]=col32; look[19][1]=col32; look[25][1]=col32; look[27][1]=col32;
                look[49][1]=col32; look[51][1]=col32; look[57][1]=col32; look[59][1]=col32;
                look[145][1]=col32; look[147][1]=col32; look[153][1]=col32; look[155][1]=col32;
                look[177][1]=col32; look[179][1]=col32; look[185][1]=col32; look[187][1]=col32;
                break;
            case 13:
                look[162][0]=col32; look[163][0]=col32; look[166][0]=col32; look[167][0]=col32;
                look[178][0]=col32; look[179][0]=col32; look[182][0]=col32; look[183][0]=col32;
                look[226][0]=col32; look[227][0]=col32; look[230][0]=col32; look[231][0]=col32;
                look[242][0]=col32; look[243][0]=col32; look[246][0]=col32; look[247][0]=col32;
                look[81][1]=col32; look[83][1]=col32; look[89][1]=col32; look[91][1]=col32;
                look[113][1]=col32; look[115][1]=col32; look[121][1]=col32; look[123][1]=col32;
                look[209][1]=col32; look[211][1]=col32; look[217][1]=col32; look[219][1]=col32;
                look[241][1]=col32; look[243][1]=col32; look[249][1]=col32; look[251][1]=col32;
                break;
            case 14:
                look[42][0]=col32; look[43][0]=col32; look[46][0]=col32; look[47][0]=col32;
                look[58][0]=col32; look[59][0]=col32; look[62][0]=col32; look[63][0]=col32;
                look[106][0]=col32; look[107][0]=col32; look[110][0]=col32; look[111][0]=col32;
                look[122][0]=col32; look[123][0]=col32; look[126][0]=col32; look[127][0]=col32;
                look[21][1]=col32; look[23][1]=col32; look[29][1]=col32; look[31][1]=col32;
                look[53][1]=col32; look[55][1]=col32; look[61][1]=col32; look[63][1]=col32;
                look[149][1]=col32; look[151][1]=col32; look[157][1]=col32; look[159][1]=col32;
                look[181][1]=col32; look[183][1]=col32; look[189][1]=col32; look[191][1]=col32;
                break;
            case 15:
                look[170][0]=col32; look[171][0]=col32; look[174][0]=col32; look[175][0]=col32;
                look[186][0]=col32; look[187][0]=col32; look[190][0]=col32; look[191][0]=col32;
                look[234][0]=col32; look[235][0]=col32; look[238][0]=col32; look[239][0]=col32;
                look[250][0]=col32; look[251][0]=col32; look[254][0]=col32; look[255][0]=col32;
                look[85][1]=col32; look[87][1]=col32; look[93][1]=col32; look[95][1]=col32;
                look[117][1]=col32; look[119][1]=col32; look[125][1]=col32; look[127][1]=col32;
                look[213][1]=col32; look[215][1]=col32; look[221][1]=col32; look[223][1]=col32;
                look[245][1]=col32; look[247][1]=col32; look[253][1]=col32; look[255][1]=col32;
                break;
            }

        } else if (CPCESP::videoMode == 1) {

            uint16_t col16 = CPC_HW_COL16[gapal[pen]];

            // Casting "mágico" para velocidad: tratamos la tabla de 32-bits como de 16-bits.
            // look8bpp[i][0] low  = p[i*4]
            // look8bpp[i][0] high = p[i*4+1]
            // look8bpp[i][1] low  = p[i*4+2]
            // look8bpp[i][1] high = p[i*4+3]
            uint16_t *p = (uint16_t *)look8bpp;

            // Macros para asignación directa (El compilador las convierte en MOV puro)
            // W0 = Write Half 0 Low, W1 = Write Half 0 High, etc.
            #define W0(i) p[(i)<<2] = col16
            #define W1(i) p[((i)<<2)+1] = col16
            #define W2(i) p[((i)<<2)+2] = col16
            #define W3(i) p[((i)<<2)+3] = col16

            switch(pen) {
                case 0:
                    // h0l (Bytes 0,1 of half0)
                    W0(0); W0(1); W0(2); W0(3); W0(8); W0(9); W0(10); W0(11);
                    W0(16); W0(17); W0(18); W0(19); W0(24); W0(25); W0(26); W0(27);
                    W0(32); W0(33); W0(34); W0(35); W0(40); W0(41); W0(42); W0(43);
                    W0(48); W0(49); W0(50); W0(51); W0(56); W0(57); W0(58); W0(59);
                    W0(128); W0(129); W0(130); W0(131); W0(136); W0(137); W0(138); W0(139);
                    W0(144); W0(145); W0(146); W0(147); W0(152); W0(153); W0(154); W0(155);
                    W0(160); W0(161); W0(162); W0(163); W0(168); W0(169); W0(170); W0(171);
                    W0(176); W0(177); W0(178); W0(179); W0(184); W0(185); W0(186); W0(187);

                    // h0h (Bytes 2,3 of half0)
                    W1(0); W1(1); W1(2); W1(3); W1(4); W1(5); W1(6); W1(7);
                    W1(16); W1(17); W1(18); W1(19); W1(20); W1(21); W1(22); W1(23);
                    W1(32); W1(33); W1(34); W1(35); W1(36); W1(37); W1(38); W1(39);
                    W1(48); W1(49); W1(50); W1(51); W1(52); W1(53); W1(54); W1(55);
                    W1(64); W1(65); W1(66); W1(67); W1(68); W1(69); W1(70); W1(71);
                    W1(80); W1(81); W1(82); W1(83); W1(84); W1(85); W1(86); W1(87);
                    W1(96); W1(97); W1(98); W1(99); W1(100); W1(101); W1(102); W1(103);
                    W1(112); W1(113); W1(114); W1(115); W1(116); W1(117); W1(118); W1(119);

                    // h1l (Bytes 0,1 of half1)
                    W2(0); W2(2); W2(4); W2(6); W2(8); W2(10); W2(12); W2(14);
                    W2(32); W2(34); W2(36); W2(38); W2(40); W2(42); W2(44); W2(46);
                    W2(64); W2(66); W2(68); W2(70); W2(72); W2(74); W2(76); W2(78);
                    W2(96); W2(98); W2(100); W2(102); W2(104); W2(106); W2(108); W2(110);
                    W2(128); W2(130); W2(132); W2(134); W2(136); W2(138); W2(140); W2(142);
                    W2(160); W2(162); W2(164); W2(166); W2(168); W2(170); W2(172); W2(174);
                    W2(192); W2(194); W2(196); W2(198); W2(200); W2(202); W2(204); W2(206);
                    W2(224); W2(226); W2(228); W2(230); W2(232); W2(234); W2(236); W2(238);

                    // h1h (Bytes 2,3 of half1)
                    W3(0); W3(1); W3(4); W3(5); W3(8); W3(9); W3(12); W3(13);
                    W3(16); W3(17); W3(20); W3(21); W3(24); W3(25); W3(28); W3(29);
                    W3(64); W3(65); W3(68); W3(69); W3(72); W3(73); W3(76); W3(77);
                    W3(80); W3(81); W3(84); W3(85); W3(88); W3(89); W3(92); W3(93);
                    W3(128); W3(129); W3(132); W3(133); W3(136); W3(137); W3(140); W3(141);
                    W3(144); W3(145); W3(148); W3(149); W3(152); W3(153); W3(156); W3(157);
                    W3(192); W3(193); W3(196); W3(197); W3(200); W3(201); W3(204); W3(205);
                    W3(208); W3(209); W3(212); W3(213); W3(216); W3(217); W3(220); W3(221);
                    break;

                case 1:
                    // h0l
                    W0(64); W0(65); W0(66); W0(67); W0(72); W0(73); W0(74); W0(75);
                    W0(80); W0(81); W0(82); W0(83); W0(88); W0(89); W0(90); W0(91);
                    W0(96); W0(97); W0(98); W0(99); W0(104); W0(105); W0(106); W0(107);
                    W0(112); W0(113); W0(114); W0(115); W0(120); W0(121); W0(122); W0(123);
                    W0(192); W0(193); W0(194); W0(195); W0(200); W0(201); W0(202); W0(203);
                    W0(208); W0(209); W0(210); W0(211); W0(216); W0(217); W0(218); W0(219);
                    W0(224); W0(225); W0(226); W0(227); W0(232); W0(233); W0(234); W0(235);
                    W0(240); W0(241); W0(242); W0(243); W0(248); W0(249); W0(250); W0(251);

                    // h0h
                    W1(128); W1(129); W1(130); W1(131); W1(132); W1(133); W1(134); W1(135);
                    W1(144); W1(145); W1(146); W1(147); W1(148); W1(149); W1(150); W1(151);
                    W1(160); W1(161); W1(162); W1(163); W1(164); W1(165); W1(166); W1(167);
                    W1(176); W1(177); W1(178); W1(179); W1(180); W1(181); W1(182); W1(183);
                    W1(192); W1(193); W1(194); W1(195); W1(196); W1(197); W1(198); W1(199);
                    W1(208); W1(209); W1(210); W1(211); W1(212); W1(213); W1(214); W1(215);
                    W1(224); W1(225); W1(226); W1(227); W1(228); W1(229); W1(230); W1(231);
                    W1(240); W1(241); W1(242); W1(243); W1(244); W1(245); W1(246); W1(247);

                    // h1l
                    W2(16); W2(18); W2(20); W2(22); W2(24); W2(26); W2(28); W2(30);
                    W2(48); W2(50); W2(52); W2(54); W2(56); W2(58); W2(60); W2(62);
                    W2(80); W2(82); W2(84); W2(86); W2(88); W2(90); W2(92); W2(94);
                    W2(112); W2(114); W2(116); W2(118); W2(120); W2(122); W2(124); W2(126);
                    W2(144); W2(146); W2(148); W2(150); W2(152); W2(154); W2(156); W2(158);
                    W2(176); W2(178); W2(180); W2(182); W2(184); W2(186); W2(188); W2(190);
                    W2(208); W2(210); W2(212); W2(214); W2(216); W2(218); W2(220); W2(222);
                    W2(240); W2(242); W2(244); W2(246); W2(248); W2(250); W2(252); W2(254);

                    // h1h
                    W3(32); W3(33); W3(36); W3(37); W3(40); W3(41); W3(44); W3(45);
                    W3(48); W3(49); W3(52); W3(53); W3(56); W3(57); W3(60); W3(61);
                    W3(96); W3(97); W3(100); W3(101); W3(104); W3(105); W3(108); W3(109);
                    W3(112); W3(113); W3(116); W3(117); W3(120); W3(121); W3(124); W3(125);
                    W3(160); W3(161); W3(164); W3(165); W3(168); W3(169); W3(172); W3(173);
                    W3(176); W3(177); W3(180); W3(181); W3(184); W3(185); W3(188); W3(189);
                    W3(224); W3(225); W3(228); W3(229); W3(232); W3(233); W3(236); W3(237);
                    W3(240); W3(241); W3(244); W3(245); W3(248); W3(249); W3(252); W3(253);
                    break;

                case 2:
                    // h0l
                    W0(4); W0(5); W0(6); W0(7); W0(12); W0(13); W0(14); W0(15);
                    W0(20); W0(21); W0(22); W0(23); W0(28); W0(29); W0(30); W0(31);
                    W0(36); W0(37); W0(38); W0(39); W0(44); W0(45); W0(46); W0(47);
                    W0(52); W0(53); W0(54); W0(55); W0(60); W0(61); W0(62); W0(63);
                    W0(132); W0(133); W0(134); W0(135); W0(140); W0(141); W0(142); W0(143);
                    W0(148); W0(149); W0(150); W0(151); W0(156); W0(157); W0(158); W0(159);
                    W0(164); W0(165); W0(166); W0(167); W0(172); W0(173); W0(174); W0(175);
                    W0(180); W0(181); W0(182); W0(183); W0(188); W0(189); W0(190); W0(191);

                    // h0h
                    W1(8); W1(9); W1(10); W1(11); W1(12); W1(13); W1(14); W1(15);
                    W1(24); W1(25); W1(26); W1(27); W1(28); W1(29); W1(30); W1(31);
                    W1(40); W1(41); W1(42); W1(43); W1(44); W1(45); W1(46); W1(47);
                    W1(56); W1(57); W1(58); W1(59); W1(60); W1(61); W1(62); W1(63);
                    W1(72); W1(73); W1(74); W1(75); W1(76); W1(77); W1(78); W1(79);
                    W1(88); W1(89); W1(90); W1(91); W1(92); W1(93); W1(94); W1(95);
                    W1(104); W1(105); W1(106); W1(107); W1(108); W1(109); W1(110); W1(111);
                    W1(120); W1(121); W1(122); W1(123); W1(124); W1(125); W1(126); W1(127);

                    // h1l
                    W2(1); W2(3); W2(5); W2(7); W2(9); W2(11); W2(13); W2(15);
                    W2(33); W2(35); W2(37); W2(39); W2(41); W2(43); W2(45); W2(47);
                    W2(65); W2(67); W2(69); W2(71); W2(73); W2(75); W2(77); W2(79);
                    W2(97); W2(99); W2(101); W2(103); W2(105); W2(107); W2(109); W2(111);
                    W2(129); W2(131); W2(133); W2(135); W2(137); W2(139); W2(141); W2(143);
                    W2(161); W2(163); W2(165); W2(167); W2(169); W2(171); W2(173); W2(175);
                    W2(193); W2(195); W2(197); W2(199); W2(201); W2(203); W2(205); W2(207);
                    W2(225); W2(227); W2(229); W2(231); W2(233); W2(235); W2(237); W2(239);

                    // h1h
                    W3(2); W3(3); W3(6); W3(7); W3(10); W3(11); W3(14); W3(15);
                    W3(18); W3(19); W3(22); W3(23); W3(26); W3(27); W3(30); W3(31);
                    W3(66); W3(67); W3(70); W3(71); W3(74); W3(75); W3(78); W3(79);
                    W3(82); W3(83); W3(86); W3(87); W3(90); W3(91); W3(94); W3(95);
                    W3(130); W3(131); W3(134); W3(135); W3(138); W3(139); W3(142); W3(143);
                    W3(146); W3(147); W3(150); W3(151); W3(154); W3(155); W3(158); W3(159);
                    W3(194); W3(195); W3(198); W3(199); W3(202); W3(203); W3(206); W3(207);
                    W3(210); W3(211); W3(214); W3(215); W3(218); W3(219); W3(222); W3(223);
                    break;

                case 3:
                    // h0l
                    W0(68); W0(69); W0(70); W0(71); W0(76); W0(77); W0(78); W0(79);
                    W0(84); W0(85); W0(86); W0(87); W0(92); W0(93); W0(94); W0(95);
                    W0(100); W0(101); W0(102); W0(103); W0(108); W0(109); W0(110); W0(111);
                    W0(116); W0(117); W0(118); W0(119); W0(124); W0(125); W0(126); W0(127);
                    W0(196); W0(197); W0(198); W0(199); W0(204); W0(205); W0(206); W0(207);
                    W0(212); W0(213); W0(214); W0(215); W0(220); W0(221); W0(222); W0(223);
                    W0(228); W0(229); W0(230); W0(231); W0(236); W0(237); W0(238); W0(239);
                    W0(244); W0(245); W0(246); W0(247); W0(252); W0(253); W0(254); W0(255);

                    // h0h
                    W1(136); W1(137); W1(138); W1(139); W1(140); W1(141); W1(142); W1(143);
                    W1(152); W1(153); W1(154); W1(155); W1(156); W1(157); W1(158); W1(159);
                    W1(168); W1(169); W1(170); W1(171); W1(172); W1(173); W1(174); W1(175);
                    W1(184); W1(185); W1(186); W1(187); W1(188); W1(189); W1(190); W1(191);
                    W1(200); W1(201); W1(202); W1(203); W1(204); W1(205); W1(206); W1(207);
                    W1(216); W1(217); W1(218); W1(219); W1(220); W1(221); W1(222); W1(223);
                    W1(232); W1(233); W1(234); W1(235); W1(236); W1(237); W1(238); W1(239);
                    W1(248); W1(249); W1(250); W1(251); W1(252); W1(253); W1(254); W1(255);

                    // h1l
                    W2(17); W2(19); W2(21); W2(23); W2(25); W2(27); W2(29); W2(31);
                    W2(49); W2(51); W2(53); W2(55); W2(57); W2(59); W2(61); W2(63);
                    W2(81); W2(83); W2(85); W2(87); W2(89); W2(91); W2(93); W2(95);
                    W2(113); W2(115); W2(117); W2(119); W2(121); W2(123); W2(125); W2(127);
                    W2(145); W2(147); W2(149); W2(151); W2(153); W2(155); W2(157); W2(159);
                    W2(177); W2(179); W2(181); W2(183); W2(185); W2(187); W2(189); W2(191);
                    W2(209); W2(211); W2(213); W2(215); W2(217); W2(219); W2(221); W2(223);
                    W2(241); W2(243); W2(245); W2(247); W2(249); W2(251); W2(253); W2(255);

                    // h1h
                    W3(34); W3(35); W3(38); W3(39); W3(42); W3(43); W3(46); W3(47);
                    W3(50); W3(51); W3(54); W3(55); W3(58); W3(59); W3(62); W3(63);
                    W3(98); W3(99); W3(102); W3(103); W3(106); W3(107); W3(110); W3(111);
                    W3(114); W3(115); W3(118); W3(119); W3(122); W3(123); W3(126); W3(127);
                    W3(162); W3(163); W3(166); W3(167); W3(170); W3(171); W3(174); W3(175);
                    W3(178); W3(179); W3(182); W3(183); W3(186); W3(187); W3(190); W3(191);
                    W3(226); W3(227); W3(230); W3(231); W3(234); W3(235); W3(238); W3(239);
                    W3(242); W3(243); W3(246); W3(247); W3(250); W3(251); W3(254); W3(255);
                    break;
            }

            // Limpiamos las macros para no ensuciar el resto del código
            #undef W0
            #undef W1
            #undef W2
            #undef W3

        } else if (CPCESP::videoMode == 3) {

            remakelookup_mode3();

        } else {
            // Mode 2 @ 640: only 2 colours, the whole table is rebuilt
            remake_mode2_640();

        }

        return;
    }

    if (CPCESP::videoMode == 0) {

        uint16_t* look16 = (uint16_t *) look8bpp;
        uint16_t new_pen = CPC_HW_COL16[gapal[pen]];
        int* pal_chg_ptr = pal_chg_mode0[pen];

        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;

        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;

        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;

        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;
        look16[*pal_chg_ptr++] = new_pen;

    } else if (CPCESP::videoMode == 1) {

        uint8_t* look8 = (uint8_t *) look8bpp;
        uint8_t new_pen = CPC_HW_COLOUR[gapal[pen]];

        switch(pen) {
        case 0:

            look8[0] = look8[1] = look8[2] = look8[3] = new_pen;
            look8[4] = look8[6] = look8[7] = look8[9] = new_pen;
            look8[10] = look8[11] = look8[14] = look8[15] = new_pen;
            look8[16] = look8[17] = look8[18] = look8[20] = new_pen;

            look8[22] = look8[25] = look8[26] = look8[30] = new_pen;
            look8[32] = look8[33] = look8[35] = look8[36] = new_pen;
            look8[39] = look8[41] = look8[43] = look8[47] = new_pen;
            look8[48] = look8[49] = look8[52] = look8[57] = new_pen;

            look8[64] = look8[66] = look8[67] = look8[68] = new_pen;
            look8[70] = look8[71] = look8[74] = look8[75] = new_pen;
            look8[78] = look8[79] = look8[80] = look8[82] = new_pen;
            look8[84] = look8[86] = look8[90] = look8[94] = new_pen;

            look8[96] = look8[99] = look8[100] = look8[103] = new_pen;
            look8[107] = look8[111] = look8[112] = look8[116] = new_pen;
            look8[129] = look8[130] = look8[131] = look8[134] = new_pen;
            look8[135] = look8[137] = look8[138] = look8[139] = new_pen;

            look8[142] = new_pen;
            look8[143] = new_pen;
            look8[145] = new_pen;
            look8[146] = new_pen;
            look8[150] = new_pen;
            look8[153] = new_pen;
            look8[154] = new_pen;
            look8[158] = new_pen;
            look8[161] = new_pen;
            look8[163] = new_pen;
            look8[167] = new_pen;
            look8[169] = new_pen;
            look8[171] = new_pen;
            look8[175] = new_pen;
            look8[177] = new_pen;
            look8[185] = new_pen;
            look8[194] = new_pen;
            look8[195] = new_pen;
            look8[198] = new_pen;
            look8[199] = new_pen;
            look8[202] = new_pen;
            look8[203] = new_pen;
            look8[206] = new_pen;
            look8[207] = new_pen;
            look8[210] = new_pen;
            look8[214] = new_pen;
            look8[218] = new_pen;
            look8[222] = new_pen;
            look8[227] = new_pen;
            look8[231] = new_pen;
            look8[235] = new_pen;
            look8[239] = new_pen;
            look8[256] = new_pen;
            look8[257] = new_pen;
            look8[258] = new_pen;
            look8[260] = new_pen;
            look8[262] = new_pen;
            look8[265] = new_pen;
            look8[266] = new_pen;
            look8[270] = new_pen;
            look8[272] = new_pen;
            look8[273] = new_pen;
            look8[274] = new_pen;
            look8[276] = new_pen;
            look8[278] = new_pen;
            look8[281] = new_pen;
            look8[282] = new_pen;
            look8[286] = new_pen;
            look8[288] = new_pen;
            look8[289] = new_pen;
            look8[292] = new_pen;
            look8[297] = new_pen;
            look8[304] = new_pen;
            look8[305] = new_pen;
            look8[308] = new_pen;
            look8[313] = new_pen;
            look8[320] = new_pen;
            look8[322] = new_pen;
            look8[324] = new_pen;
            look8[326] = new_pen;
            look8[330] = new_pen;
            look8[334] = new_pen;
            look8[336] = new_pen;
            look8[338] = new_pen;
            look8[340] = new_pen;
            look8[342] = new_pen;
            look8[346] = new_pen;
            look8[350] = new_pen;
            look8[352] = new_pen;
            look8[356] = new_pen;
            look8[368] = new_pen;
            look8[372] = new_pen;
            look8[385] = new_pen;
            look8[386] = new_pen;
            look8[390] = new_pen;
            look8[393] = new_pen;
            look8[394] = new_pen;
            look8[398] = new_pen;
            look8[401] = new_pen;
            look8[402] = new_pen;
            look8[406] = new_pen;
            look8[409] = new_pen;
            look8[410] = new_pen;
            look8[414] = new_pen;
            look8[417] = new_pen;
            look8[425] = new_pen;
            look8[433] = new_pen;
            look8[441] = new_pen;
            look8[450] = new_pen;
            look8[454] = new_pen;
            look8[458] = new_pen;
            look8[462] = new_pen;
            look8[466] = new_pen;
            look8[470] = new_pen;
            look8[474] = new_pen;
            look8[478] = new_pen;
            look8[512] = new_pen;
            look8[513] = new_pen;
            look8[515] = new_pen;
            look8[516] = new_pen;
            look8[519] = new_pen;
            look8[521] = new_pen;
            look8[523] = new_pen;
            look8[527] = new_pen;
            look8[528] = new_pen;
            look8[529] = new_pen;
            look8[532] = new_pen;
            look8[537] = new_pen;
            look8[544] = new_pen;
            look8[545] = new_pen;
            look8[547] = new_pen;
            look8[548] = new_pen;
            look8[551] = new_pen;
            look8[553] = new_pen;
            look8[555] = new_pen;
            look8[559] = new_pen;
            look8[560] = new_pen;
            look8[561] = new_pen;
            look8[564] = new_pen;
            look8[569] = new_pen;
            look8[576] = new_pen;
            look8[579] = new_pen;
            look8[580] = new_pen;
            look8[583] = new_pen;
            look8[587] = new_pen;
            look8[591] = new_pen;
            look8[592] = new_pen;
            look8[596] = new_pen;
            look8[608] = new_pen;
            look8[611] = new_pen;
            look8[612] = new_pen;
            look8[615] = new_pen;
            look8[619] = new_pen;
            look8[623] = new_pen;
            look8[624] = new_pen;
            look8[628] = new_pen;
            look8[641] = new_pen;
            look8[643] = new_pen;
            look8[647] = new_pen;
            look8[649] = new_pen;
            look8[651] = new_pen;
            look8[655] = new_pen;
            look8[657] = new_pen;
            look8[665] = new_pen;
            look8[673] = new_pen;
            look8[675] = new_pen;
            look8[679] = new_pen;
            look8[681] = new_pen;
            look8[683] = new_pen;
            look8[687] = new_pen;
            look8[689] = new_pen;
            look8[697] = new_pen;
            look8[707] = new_pen;
            look8[711] = new_pen;
            look8[715] = new_pen;
            look8[719] = new_pen;
            look8[739] = new_pen;
            look8[743] = new_pen;
            look8[747] = new_pen;
            look8[751] = new_pen;
            look8[768] = new_pen;
            look8[769] = new_pen;
            look8[772] = new_pen;
            look8[777] = new_pen;
            look8[784] = new_pen;
            look8[785] = new_pen;
            look8[788] = new_pen;
            look8[793] = new_pen;
            look8[800] = new_pen;
            look8[801] = new_pen;
            look8[804] = new_pen;
            look8[809] = new_pen;
            look8[816] = new_pen;
            look8[817] = new_pen;
            look8[820] = new_pen;
            look8[825] = new_pen;
            look8[832] = new_pen;
            look8[836] = new_pen;
            look8[848] = new_pen;
            look8[852] = new_pen;
            look8[864] = new_pen;
            look8[868] = new_pen;
            look8[880] = new_pen;
            look8[884] = new_pen;
            look8[897] = new_pen;
            look8[905] = new_pen;
            look8[913] = new_pen;
            look8[921] = new_pen;
            look8[929] = new_pen;
            look8[937] = new_pen;
            look8[945] = new_pen;
            look8[953] = new_pen;
            break;
        case 1:
            look8[65] = new_pen;
            look8[73] = new_pen;
            look8[81] = new_pen;
            look8[89] = new_pen;
            look8[97] = new_pen;
            look8[105] = new_pen;
            look8[113] = new_pen;
            look8[121] = new_pen;
            look8[128] = new_pen;
            look8[132] = new_pen;
            look8[144] = new_pen;
            look8[148] = new_pen;
            look8[160] = new_pen;
            look8[164] = new_pen;
            look8[176] = new_pen;
            look8[180] = new_pen;
            look8[192] = new_pen;
            look8[193] = new_pen;
            look8[196] = new_pen;
            look8[201] = new_pen;
            look8[208] = new_pen;
            look8[209] = new_pen;
            look8[212] = new_pen;
            look8[217] = new_pen;
            look8[224] = new_pen;
            look8[225] = new_pen;
            look8[228] = new_pen;
            look8[233] = new_pen;
            look8[240] = new_pen;
            look8[241] = new_pen;
            look8[244] = new_pen;
            look8[249] = new_pen;
            look8[259] = new_pen;
            look8[263] = new_pen;
            look8[267] = new_pen;
            look8[271] = new_pen;
            look8[291] = new_pen;
            look8[295] = new_pen;
            look8[299] = new_pen;
            look8[303] = new_pen;
            look8[321] = new_pen;
            look8[323] = new_pen;
            look8[327] = new_pen;
            look8[329] = new_pen;
            look8[331] = new_pen;
            look8[335] = new_pen;
            look8[337] = new_pen;
            look8[345] = new_pen;
            look8[353] = new_pen;
            look8[355] = new_pen;
            look8[359] = new_pen;
            look8[361] = new_pen;
            look8[363] = new_pen;
            look8[367] = new_pen;
            look8[369] = new_pen;
            look8[377] = new_pen;
            look8[384] = new_pen;
            look8[387] = new_pen;
            look8[388] = new_pen;
            look8[391] = new_pen;
            look8[395] = new_pen;
            look8[399] = new_pen;
            look8[400] = new_pen;
            look8[404] = new_pen;
            look8[416] = new_pen;
            look8[419] = new_pen;
            look8[420] = new_pen;
            look8[423] = new_pen;
            look8[427] = new_pen;
            look8[431] = new_pen;
            look8[432] = new_pen;
            look8[436] = new_pen;
            look8[448] = new_pen;
            look8[449] = new_pen;
            look8[451] = new_pen;
            look8[452] = new_pen;
            look8[455] = new_pen;
            look8[457] = new_pen;
            look8[459] = new_pen;
            look8[463] = new_pen;
            look8[464] = new_pen;
            look8[465] = new_pen;
            look8[468] = new_pen;
            look8[473] = new_pen;
            look8[480] = new_pen;
            look8[481] = new_pen;
            look8[483] = new_pen;
            look8[484] = new_pen;
            look8[487] = new_pen;
            look8[489] = new_pen;
            look8[491] = new_pen;
            look8[495] = new_pen;
            look8[496] = new_pen;
            look8[497] = new_pen;
            look8[500] = new_pen;
            look8[505] = new_pen;
            look8[514] = new_pen;
            look8[518] = new_pen;
            look8[522] = new_pen;
            look8[526] = new_pen;
            look8[530] = new_pen;
            look8[534] = new_pen;
            look8[538] = new_pen;
            look8[542] = new_pen;
            look8[577] = new_pen;
            look8[578] = new_pen;
            look8[582] = new_pen;
            look8[585] = new_pen;
            look8[586] = new_pen;
            look8[590] = new_pen;
            look8[593] = new_pen;
            look8[594] = new_pen;
            look8[598] = new_pen;
            look8[601] = new_pen;
            look8[602] = new_pen;
            look8[606] = new_pen;
            look8[609] = new_pen;
            look8[617] = new_pen;
            look8[625] = new_pen;
            look8[633] = new_pen;
            look8[640] = new_pen;
            look8[642] = new_pen;
            look8[644] = new_pen;
            look8[646] = new_pen;
            look8[650] = new_pen;
            look8[654] = new_pen;
            look8[656] = new_pen;
            look8[658] = new_pen;
            look8[660] = new_pen;
            look8[662] = new_pen;
            look8[666] = new_pen;
            look8[670] = new_pen;
            look8[672] = new_pen;
            look8[676] = new_pen;
            look8[688] = new_pen;
            look8[692] = new_pen;
            look8[704] = new_pen;
            look8[705] = new_pen;
            look8[706] = new_pen;
            look8[708] = new_pen;
            look8[710] = new_pen;
            look8[713] = new_pen;
            look8[714] = new_pen;
            look8[718] = new_pen;
            look8[720] = new_pen;
            look8[721] = new_pen;
            look8[722] = new_pen;
            look8[724] = new_pen;
            look8[726] = new_pen;
            look8[729] = new_pen;
            look8[730] = new_pen;
            look8[734] = new_pen;
            look8[736] = new_pen;
            look8[737] = new_pen;
            look8[740] = new_pen;
            look8[745] = new_pen;
            look8[752] = new_pen;
            look8[753] = new_pen;
            look8[756] = new_pen;
            look8[761] = new_pen;
            look8[770] = new_pen;
            look8[771] = new_pen;
            look8[774] = new_pen;
            look8[775] = new_pen;
            look8[778] = new_pen;
            look8[779] = new_pen;
            look8[782] = new_pen;
            look8[783] = new_pen;
            look8[786] = new_pen;
            look8[790] = new_pen;
            look8[794] = new_pen;
            look8[798] = new_pen;
            look8[803] = new_pen;
            look8[807] = new_pen;
            look8[811] = new_pen;
            look8[815] = new_pen;
            look8[833] = new_pen;
            look8[834] = new_pen;
            look8[835] = new_pen;
            look8[838] = new_pen;
            look8[839] = new_pen;
            look8[841] = new_pen;
            look8[842] = new_pen;
            look8[843] = new_pen;
            look8[846] = new_pen;
            look8[847] = new_pen;
            look8[849] = new_pen;
            look8[850] = new_pen;
            look8[854] = new_pen;
            look8[857] = new_pen;
            look8[858] = new_pen;
            look8[862] = new_pen;
            look8[865] = new_pen;
            look8[867] = new_pen;
            look8[871] = new_pen;
            look8[873] = new_pen;
            look8[875] = new_pen;
            look8[879] = new_pen;
            look8[881] = new_pen;
            look8[889] = new_pen;
            look8[896] = new_pen;
            look8[898] = new_pen;
            look8[899] = new_pen;
            look8[900] = new_pen;
            look8[902] = new_pen;
            look8[903] = new_pen;
            look8[906] = new_pen;
            look8[907] = new_pen;
            look8[910] = new_pen;
            look8[911] = new_pen;
            look8[912] = new_pen;
            look8[914] = new_pen;
            look8[916] = new_pen;
            look8[918] = new_pen;
            look8[922] = new_pen;
            look8[926] = new_pen;
            look8[928] = new_pen;
            look8[931] = new_pen;
            look8[932] = new_pen;
            look8[935] = new_pen;
            look8[939] = new_pen;
            look8[943] = new_pen;
            look8[944] = new_pen;
            look8[948] = new_pen;
            look8[960] = new_pen;
            look8[961] = new_pen;
            look8[962] = new_pen;
            look8[963] = new_pen;
            look8[964] = new_pen;
            look8[966] = new_pen;
            look8[967] = new_pen;
            look8[969] = new_pen;
            look8[970] = new_pen;
            look8[971] = new_pen;
            look8[974] = new_pen;
            look8[975] = new_pen;
            look8[976] = new_pen;
            look8[977] = new_pen;
            look8[978] = new_pen;
            look8[980] = new_pen;
            look8[982] = new_pen;
            look8[985] = new_pen;
            look8[986] = new_pen;
            look8[990] = new_pen;
            look8[992] = new_pen;
            look8[993] = new_pen;
            look8[995] = new_pen;
            look8[996] = new_pen;
            look8[999] = new_pen;
            look8[1001] = new_pen;
            look8[1003] = new_pen;
            look8[1007] = new_pen;
            look8[1008] = new_pen;
            look8[1009] = new_pen;
            look8[1012] = new_pen;
            look8[1017] = new_pen;
            break;
        case 2:
            look8[5] = new_pen;
            look8[8] = new_pen;
            look8[12] = new_pen;
            look8[13] = new_pen;
            look8[19] = new_pen;
            look8[21] = new_pen;
            look8[23] = new_pen;
            look8[24] = new_pen;
            look8[27] = new_pen;
            look8[28] = new_pen;
            look8[29] = new_pen;
            look8[31] = new_pen;
            look8[34] = new_pen;
            look8[37] = new_pen;
            look8[38] = new_pen;
            look8[40] = new_pen;
            look8[42] = new_pen;
            look8[44] = new_pen;
            look8[45] = new_pen;
            look8[46] = new_pen;
            look8[50] = new_pen;
            look8[51] = new_pen;
            look8[53] = new_pen;
            look8[54] = new_pen;
            look8[55] = new_pen;
            look8[56] = new_pen;
            look8[58] = new_pen;
            look8[59] = new_pen;
            look8[60] = new_pen;
            look8[61] = new_pen;
            look8[62] = new_pen;
            look8[63] = new_pen;
            look8[72] = new_pen;
            look8[76] = new_pen;
            look8[83] = new_pen;
            look8[87] = new_pen;
            look8[88] = new_pen;
            look8[91] = new_pen;
            look8[92] = new_pen;
            look8[95] = new_pen;
            look8[98] = new_pen;
            look8[102] = new_pen;
            look8[104] = new_pen;
            look8[106] = new_pen;
            look8[108] = new_pen;
            look8[110] = new_pen;
            look8[114] = new_pen;
            look8[115] = new_pen;
            look8[118] = new_pen;
            look8[119] = new_pen;
            look8[120] = new_pen;
            look8[122] = new_pen;
            look8[123] = new_pen;
            look8[124] = new_pen;
            look8[126] = new_pen;
            look8[127] = new_pen;
            look8[133] = new_pen;
            look8[141] = new_pen;
            look8[147] = new_pen;
            look8[149] = new_pen;
            look8[151] = new_pen;
            look8[155] = new_pen;
            look8[157] = new_pen;
            look8[159] = new_pen;
            look8[162] = new_pen;
            look8[165] = new_pen;
            look8[166] = new_pen;
            look8[170] = new_pen;
            look8[173] = new_pen;
            look8[174] = new_pen;
            look8[178] = new_pen;
            look8[179] = new_pen;
            look8[181] = new_pen;
            look8[182] = new_pen;
            look8[183] = new_pen;
            look8[186] = new_pen;
            look8[187] = new_pen;
            look8[189] = new_pen;
            look8[190] = new_pen;
            look8[191] = new_pen;
            look8[211] = new_pen;
            look8[215] = new_pen;
            look8[219] = new_pen;
            look8[223] = new_pen;
            look8[226] = new_pen;
            look8[230] = new_pen;
            look8[234] = new_pen;
            look8[238] = new_pen;
            look8[242] = new_pen;
            look8[243] = new_pen;
            look8[246] = new_pen;
            look8[247] = new_pen;
            look8[250] = new_pen;
            look8[251] = new_pen;
            look8[254] = new_pen;
            look8[255] = new_pen;
            look8[261] = new_pen;
            look8[264] = new_pen;
            look8[268] = new_pen;
            look8[269] = new_pen;
            look8[277] = new_pen;
            look8[280] = new_pen;
            look8[284] = new_pen;
            look8[285] = new_pen;
            look8[290] = new_pen;
            look8[293] = new_pen;
            look8[294] = new_pen;
            look8[296] = new_pen;
            look8[298] = new_pen;
            look8[300] = new_pen;
            look8[301] = new_pen;
            look8[302] = new_pen;
            look8[306] = new_pen;
            look8[309] = new_pen;
            look8[310] = new_pen;
            look8[312] = new_pen;
            look8[314] = new_pen;
            look8[316] = new_pen;
            look8[317] = new_pen;
            look8[318] = new_pen;
            look8[328] = new_pen;
            look8[332] = new_pen;
            look8[344] = new_pen;
            look8[348] = new_pen;
            look8[354] = new_pen;
            look8[358] = new_pen;
            look8[360] = new_pen;
            look8[362] = new_pen;
            look8[364] = new_pen;
            look8[366] = new_pen;
            look8[370] = new_pen;
            look8[374] = new_pen;
            look8[376] = new_pen;
            look8[378] = new_pen;
            look8[380] = new_pen;
            look8[382] = new_pen;
            look8[389] = new_pen;
            look8[397] = new_pen;
            look8[405] = new_pen;
            look8[413] = new_pen;
            look8[418] = new_pen;
            look8[421] = new_pen;
            look8[422] = new_pen;
            look8[426] = new_pen;
            look8[429] = new_pen;
            look8[430] = new_pen;
            look8[434] = new_pen;
            look8[437] = new_pen;
            look8[438] = new_pen;
            look8[442] = new_pen;
            look8[445] = new_pen;
            look8[446] = new_pen;
            look8[482] = new_pen;
            look8[486] = new_pen;
            look8[490] = new_pen;
            look8[494] = new_pen;
            look8[498] = new_pen;
            look8[502] = new_pen;
            look8[506] = new_pen;
            look8[510] = new_pen;
            look8[517] = new_pen;
            look8[520] = new_pen;
            look8[524] = new_pen;
            look8[525] = new_pen;
            look8[531] = new_pen;
            look8[533] = new_pen;
            look8[535] = new_pen;
            look8[536] = new_pen;
            look8[539] = new_pen;
            look8[540] = new_pen;
            look8[541] = new_pen;
            look8[543] = new_pen;
            look8[549] = new_pen;
            look8[552] = new_pen;
            look8[556] = new_pen;
            look8[557] = new_pen;
            look8[563] = new_pen;
            look8[565] = new_pen;
            look8[567] = new_pen;
            look8[568] = new_pen;
            look8[571] = new_pen;
            look8[572] = new_pen;
            look8[573] = new_pen;
            look8[575] = new_pen;
            look8[584] = new_pen;
            look8[588] = new_pen;
            look8[595] = new_pen;
            look8[599] = new_pen;
            look8[600] = new_pen;
            look8[603] = new_pen;
            look8[604] = new_pen;
            look8[607] = new_pen;
            look8[616] = new_pen;
            look8[620] = new_pen;
            look8[627] = new_pen;
            look8[631] = new_pen;
            look8[632] = new_pen;
            look8[635] = new_pen;
            look8[636] = new_pen;
            look8[639] = new_pen;
            look8[645] = new_pen;
            look8[653] = new_pen;
            look8[659] = new_pen;
            look8[661] = new_pen;
            look8[663] = new_pen;
            look8[667] = new_pen;
            look8[669] = new_pen;
            look8[671] = new_pen;
            look8[677] = new_pen;
            look8[685] = new_pen;
            look8[691] = new_pen;
            look8[693] = new_pen;
            look8[695] = new_pen;
            look8[699] = new_pen;
            look8[701] = new_pen;
            look8[703] = new_pen;
            look8[723] = new_pen;
            look8[727] = new_pen;
            look8[731] = new_pen;
            look8[735] = new_pen;
            look8[755] = new_pen;
            look8[759] = new_pen;
            look8[763] = new_pen;
            look8[767] = new_pen;
            look8[773] = new_pen;
            look8[776] = new_pen;
            look8[780] = new_pen;
            look8[781] = new_pen;
            look8[789] = new_pen;
            look8[792] = new_pen;
            look8[796] = new_pen;
            look8[797] = new_pen;
            look8[805] = new_pen;
            look8[808] = new_pen;
            look8[812] = new_pen;
            look8[813] = new_pen;
            look8[821] = new_pen;
            look8[824] = new_pen;
            look8[828] = new_pen;
            look8[829] = new_pen;
            look8[840] = new_pen;
            look8[844] = new_pen;
            look8[856] = new_pen;
            look8[860] = new_pen;
            look8[872] = new_pen;
            look8[876] = new_pen;
            look8[888] = new_pen;
            look8[892] = new_pen;
            look8[901] = new_pen;
            look8[909] = new_pen;
            look8[917] = new_pen;
            look8[925] = new_pen;
            look8[933] = new_pen;
            look8[941] = new_pen;
            look8[949] = new_pen;
            look8[957] = new_pen;
            break;
        case 3:
            look8[69] = new_pen;
            look8[77] = new_pen;
            look8[85] = new_pen;
            look8[93] = new_pen;
            look8[101] = new_pen;
            look8[109] = new_pen;
            look8[117] = new_pen;
            look8[125] = new_pen;
            look8[136] = new_pen;
            look8[140] = new_pen;
            look8[152] = new_pen;
            look8[156] = new_pen;
            look8[168] = new_pen;
            look8[172] = new_pen;
            look8[184] = new_pen;
            look8[188] = new_pen;
            look8[197] = new_pen;
            look8[200] = new_pen;
            look8[204] = new_pen;
            look8[205] = new_pen;
            look8[213] = new_pen;
            look8[216] = new_pen;
            look8[220] = new_pen;
            look8[221] = new_pen;
            look8[229] = new_pen;
            look8[232] = new_pen;
            look8[236] = new_pen;
            look8[237] = new_pen;
            look8[245] = new_pen;
            look8[248] = new_pen;
            look8[252] = new_pen;
            look8[253] = new_pen;
            look8[275] = new_pen;
            look8[279] = new_pen;
            look8[283] = new_pen;
            look8[287] = new_pen;
            look8[307] = new_pen;
            look8[311] = new_pen;
            look8[315] = new_pen;
            look8[319] = new_pen;
            look8[325] = new_pen;
            look8[333] = new_pen;
            look8[339] = new_pen;
            look8[341] = new_pen;
            look8[343] = new_pen;
            look8[347] = new_pen;
            look8[349] = new_pen;
            look8[351] = new_pen;
            look8[357] = new_pen;
            look8[365] = new_pen;
            look8[371] = new_pen;
            look8[373] = new_pen;
            look8[375] = new_pen;
            look8[379] = new_pen;
            look8[381] = new_pen;
            look8[383] = new_pen;
            look8[392] = new_pen;
            look8[396] = new_pen;
            look8[403] = new_pen;
            look8[407] = new_pen;
            look8[408] = new_pen;
            look8[411] = new_pen;
            look8[412] = new_pen;
            look8[415] = new_pen;
            look8[424] = new_pen;
            look8[428] = new_pen;
            look8[435] = new_pen;
            look8[439] = new_pen;
            look8[440] = new_pen;
            look8[443] = new_pen;
            look8[444] = new_pen;
            look8[447] = new_pen;
            look8[453] = new_pen;
            look8[456] = new_pen;
            look8[460] = new_pen;
            look8[461] = new_pen;
            look8[467] = new_pen;
            look8[469] = new_pen;
            look8[471] = new_pen;
            look8[472] = new_pen;
            look8[475] = new_pen;
            look8[476] = new_pen;
            look8[477] = new_pen;
            look8[479] = new_pen;
            look8[485] = new_pen;
            look8[488] = new_pen;
            look8[492] = new_pen;
            look8[493] = new_pen;
            look8[499] = new_pen;
            look8[501] = new_pen;
            look8[503] = new_pen;
            look8[504] = new_pen;
            look8[507] = new_pen;
            look8[508] = new_pen;
            look8[509] = new_pen;
            look8[511] = new_pen;
            look8[546] = new_pen;
            look8[550] = new_pen;
            look8[554] = new_pen;
            look8[558] = new_pen;
            look8[562] = new_pen;
            look8[566] = new_pen;
            look8[570] = new_pen;
            look8[574] = new_pen;
            look8[581] = new_pen;
            look8[589] = new_pen;
            look8[597] = new_pen;
            look8[605] = new_pen;
            look8[610] = new_pen;
            look8[613] = new_pen;
            look8[614] = new_pen;
            look8[618] = new_pen;
            look8[621] = new_pen;
            look8[622] = new_pen;
            look8[626] = new_pen;
            look8[629] = new_pen;
            look8[630] = new_pen;
            look8[634] = new_pen;
            look8[637] = new_pen;
            look8[638] = new_pen;
            look8[648] = new_pen;
            look8[652] = new_pen;
            look8[664] = new_pen;
            look8[668] = new_pen;
            look8[674] = new_pen;
            look8[678] = new_pen;
            look8[680] = new_pen;
            look8[682] = new_pen;
            look8[684] = new_pen;
            look8[686] = new_pen;
            look8[690] = new_pen;
            look8[694] = new_pen;
            look8[696] = new_pen;
            look8[698] = new_pen;
            look8[700] = new_pen;
            look8[702] = new_pen;
            look8[709] = new_pen;
            look8[712] = new_pen;
            look8[716] = new_pen;
            look8[717] = new_pen;
            look8[725] = new_pen;
            look8[728] = new_pen;
            look8[732] = new_pen;
            look8[733] = new_pen;
            look8[738] = new_pen;
            look8[741] = new_pen;
            look8[742] = new_pen;
            look8[744] = new_pen;
            look8[746] = new_pen;
            look8[748] = new_pen;
            look8[749] = new_pen;
            look8[750] = new_pen;
            look8[754] = new_pen;
            look8[757] = new_pen;
            look8[758] = new_pen;
            look8[760] = new_pen;
            look8[762] = new_pen;
            look8[764] = new_pen;
            look8[765] = new_pen;
            look8[766] = new_pen;
            look8[787] = new_pen;
            look8[791] = new_pen;
            look8[795] = new_pen;
            look8[799] = new_pen;
            look8[802] = new_pen;
            look8[806] = new_pen;
            look8[810] = new_pen;
            look8[814] = new_pen;
            look8[818] = new_pen;
            look8[819] = new_pen;
            look8[822] = new_pen;
            look8[823] = new_pen;
            look8[826] = new_pen;
            look8[827] = new_pen;
            look8[830] = new_pen;
            look8[831] = new_pen;
            look8[837] = new_pen;
            look8[845] = new_pen;
            look8[851] = new_pen;
            look8[853] = new_pen;
            look8[855] = new_pen;
            look8[859] = new_pen;
            look8[861] = new_pen;
            look8[863] = new_pen;
            look8[866] = new_pen;
            look8[869] = new_pen;
            look8[870] = new_pen;
            look8[874] = new_pen;
            look8[877] = new_pen;
            look8[878] = new_pen;
            look8[882] = new_pen;
            look8[883] = new_pen;
            look8[885] = new_pen;
            look8[886] = new_pen;
            look8[887] = new_pen;
            look8[890] = new_pen;
            look8[891] = new_pen;
            look8[893] = new_pen;
            look8[894] = new_pen;
            look8[895] = new_pen;
            look8[904] = new_pen;
            look8[908] = new_pen;
            look8[915] = new_pen;
            look8[919] = new_pen;
            look8[920] = new_pen;
            look8[923] = new_pen;
            look8[924] = new_pen;
            look8[927] = new_pen;
            look8[930] = new_pen;
            look8[934] = new_pen;
            look8[936] = new_pen;
            look8[938] = new_pen;
            look8[940] = new_pen;
            look8[942] = new_pen;
            look8[946] = new_pen;
            look8[947] = new_pen;
            look8[950] = new_pen;
            look8[951] = new_pen;
            look8[952] = new_pen;
            look8[954] = new_pen;
            look8[955] = new_pen;
            look8[956] = new_pen;
            look8[958] = new_pen;
            look8[959] = new_pen;
            look8[965] = new_pen;
            look8[968] = new_pen;
            look8[972] = new_pen;
            look8[973] = new_pen;
            look8[979] = new_pen;
            look8[981] = new_pen;
            look8[983] = new_pen;
            look8[984] = new_pen;
            look8[987] = new_pen;
            look8[988] = new_pen;
            look8[989] = new_pen;
            look8[991] = new_pen;
            look8[994] = new_pen;
            look8[997] = new_pen;
            look8[998] = new_pen;
            look8[1000] = new_pen;
            look8[1002] = new_pen;
            look8[1004] = new_pen;
            look8[1005] = new_pen;
            look8[1006] = new_pen;
            look8[1010] = new_pen;
            look8[1011] = new_pen;
            look8[1013] = new_pen;
            look8[1014] = new_pen;
            look8[1015] = new_pen;
            look8[1016] = new_pen;
            look8[1018] = new_pen;
            look8[1019] = new_pen;
            look8[1020] = new_pen;
            look8[1021] = new_pen;
            look8[1022] = new_pen;
            look8[1023] = new_pen;
        }

    } else if (CPCESP::videoMode == 3) {

        remakelookup_mode3();

    } else {

        // Mode 2: only 2 colours, the whole table is rebuilt
        remake_mode2_320();

    }

}

// Rebuilds look8bpp for the present mode, 320 px
IRAM_ATTR void GateArray::remake320() {


    switch (CPCESP::videoMode) {
    case 0:
        remake_mode0_320();
        break;
    case 1:
        remake_mode1_320();
        break;
    case 2:
        remake_mode2_320();
        break;
    case 3:
        remake_mode3_320();
    }



}

// Mode 0 lookup table for 720/768 resolution
// Each VRAM byte produces 2 CPC pixels, each repeated 4x to fill 8 output pixels
// Order from precalc_mode0: a2 (left pixel), a0 (right pixel)


IRAM_ATTR void GateArray::remake_mode0_640() {

    // Written through a local copy: through the member, look8bpp is loaded again before
    // every store, as a store to the table could change it for all the compiler knows
    uint32_t (*look)[2] = look8bpp;

    // Mode 0 @ 640: 16 pens, each entry is col repeated 4x in a uint32_t
    // look[c][0] = a0 (right pixel), look[c][1] = a2 (left pixel)

    // Pen 0 - half0 (a0)
    uint8_t col = CPC_HW_COLOUR[gapal[0]];
    uint32_t col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[0][0]=col32; look[1][0]=col32; look[4][0]=col32; look[5][0]=col32;
    look[16][0]=col32; look[17][0]=col32; look[20][0]=col32; look[21][0]=col32;
    look[64][0]=col32; look[65][0]=col32; look[68][0]=col32; look[69][0]=col32;
    look[80][0]=col32; look[81][0]=col32; look[84][0]=col32; look[85][0]=col32;
    // Pen 0 - half1 (a2)
    look[0][1]=col32; look[2][1]=col32; look[8][1]=col32; look[10][1]=col32;
    look[32][1]=col32; look[34][1]=col32; look[40][1]=col32; look[42][1]=col32;
    look[128][1]=col32; look[130][1]=col32; look[136][1]=col32; look[138][1]=col32;
    look[160][1]=col32; look[162][1]=col32; look[168][1]=col32; look[170][1]=col32;

    // Pen 1
    col = CPC_HW_COLOUR[gapal[1]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[128][0]=col32; look[129][0]=col32; look[132][0]=col32; look[133][0]=col32;
    look[144][0]=col32; look[145][0]=col32; look[148][0]=col32; look[149][0]=col32;
    look[192][0]=col32; look[193][0]=col32; look[196][0]=col32; look[197][0]=col32;
    look[208][0]=col32; look[209][0]=col32; look[212][0]=col32; look[213][0]=col32;
    look[64][1]=col32; look[66][1]=col32; look[72][1]=col32; look[74][1]=col32;
    look[96][1]=col32; look[98][1]=col32; look[104][1]=col32; look[106][1]=col32;
    look[192][1]=col32; look[194][1]=col32; look[200][1]=col32; look[202][1]=col32;
    look[224][1]=col32; look[226][1]=col32; look[232][1]=col32; look[234][1]=col32;

    // Pen 2
    col = CPC_HW_COLOUR[gapal[2]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[8][0]=col32; look[9][0]=col32; look[12][0]=col32; look[13][0]=col32;
    look[24][0]=col32; look[25][0]=col32; look[28][0]=col32; look[29][0]=col32;
    look[72][0]=col32; look[73][0]=col32; look[76][0]=col32; look[77][0]=col32;
    look[88][0]=col32; look[89][0]=col32; look[92][0]=col32; look[93][0]=col32;
    look[4][1]=col32; look[6][1]=col32; look[12][1]=col32; look[14][1]=col32;
    look[36][1]=col32; look[38][1]=col32; look[44][1]=col32; look[46][1]=col32;
    look[132][1]=col32; look[134][1]=col32; look[140][1]=col32; look[142][1]=col32;
    look[164][1]=col32; look[166][1]=col32; look[172][1]=col32; look[174][1]=col32;

    // Pen 3
    col = CPC_HW_COLOUR[gapal[3]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[136][0]=col32; look[137][0]=col32; look[140][0]=col32; look[141][0]=col32;
    look[152][0]=col32; look[153][0]=col32; look[156][0]=col32; look[157][0]=col32;
    look[200][0]=col32; look[201][0]=col32; look[204][0]=col32; look[205][0]=col32;
    look[216][0]=col32; look[217][0]=col32; look[220][0]=col32; look[221][0]=col32;
    look[68][1]=col32; look[70][1]=col32; look[76][1]=col32; look[78][1]=col32;
    look[100][1]=col32; look[102][1]=col32; look[108][1]=col32; look[110][1]=col32;
    look[196][1]=col32; look[198][1]=col32; look[204][1]=col32; look[206][1]=col32;
    look[228][1]=col32; look[230][1]=col32; look[236][1]=col32; look[238][1]=col32;

    // Pen 4
    col = CPC_HW_COLOUR[gapal[4]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[32][0]=col32; look[33][0]=col32; look[36][0]=col32; look[37][0]=col32;
    look[48][0]=col32; look[49][0]=col32; look[52][0]=col32; look[53][0]=col32;
    look[96][0]=col32; look[97][0]=col32; look[100][0]=col32; look[101][0]=col32;
    look[112][0]=col32; look[113][0]=col32; look[116][0]=col32; look[117][0]=col32;
    look[16][1]=col32; look[18][1]=col32; look[24][1]=col32; look[26][1]=col32;
    look[48][1]=col32; look[50][1]=col32; look[56][1]=col32; look[58][1]=col32;
    look[144][1]=col32; look[146][1]=col32; look[152][1]=col32; look[154][1]=col32;
    look[176][1]=col32; look[178][1]=col32; look[184][1]=col32; look[186][1]=col32;

    // Pen 5
    col = CPC_HW_COLOUR[gapal[5]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[160][0]=col32; look[161][0]=col32; look[164][0]=col32; look[165][0]=col32;
    look[176][0]=col32; look[177][0]=col32; look[180][0]=col32; look[181][0]=col32;
    look[224][0]=col32; look[225][0]=col32; look[228][0]=col32; look[229][0]=col32;
    look[240][0]=col32; look[241][0]=col32; look[244][0]=col32; look[245][0]=col32;
    look[80][1]=col32; look[82][1]=col32; look[88][1]=col32; look[90][1]=col32;
    look[112][1]=col32; look[114][1]=col32; look[120][1]=col32; look[122][1]=col32;
    look[208][1]=col32; look[210][1]=col32; look[216][1]=col32; look[218][1]=col32;
    look[240][1]=col32; look[242][1]=col32; look[248][1]=col32; look[250][1]=col32;

    // Pen 6
    col = CPC_HW_COLOUR[gapal[6]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[40][0]=col32; look[41][0]=col32; look[44][0]=col32; look[45][0]=col32;
    look[56][0]=col32; look[57][0]=col32; look[60][0]=col32; look[61][0]=col32;
    look[104][0]=col32; look[105][0]=col32; look[108][0]=col32; look[109][0]=col32;
    look[120][0]=col32; look[121][0]=col32; look[124][0]=col32; look[125][0]=col32;
    look[20][1]=col32; look[22][1]=col32; look[28][1]=col32; look[30][1]=col32;
    look[52][1]=col32; look[54][1]=col32; look[60][1]=col32; look[62][1]=col32;
    look[148][1]=col32; look[150][1]=col32; look[156][1]=col32; look[158][1]=col32;
    look[180][1]=col32; look[182][1]=col32; look[188][1]=col32; look[190][1]=col32;

    // Pen 7
    col = CPC_HW_COLOUR[gapal[7]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[168][0]=col32; look[169][0]=col32; look[172][0]=col32; look[173][0]=col32;
    look[184][0]=col32; look[185][0]=col32; look[188][0]=col32; look[189][0]=col32;
    look[232][0]=col32; look[233][0]=col32; look[236][0]=col32; look[237][0]=col32;
    look[248][0]=col32; look[249][0]=col32; look[252][0]=col32; look[253][0]=col32;
    look[84][1]=col32; look[86][1]=col32; look[92][1]=col32; look[94][1]=col32;
    look[116][1]=col32; look[118][1]=col32; look[124][1]=col32; look[126][1]=col32;
    look[212][1]=col32; look[214][1]=col32; look[220][1]=col32; look[222][1]=col32;
    look[244][1]=col32; look[246][1]=col32; look[252][1]=col32; look[254][1]=col32;

    // Pen 8
    col = CPC_HW_COLOUR[gapal[8]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[2][0]=col32; look[3][0]=col32; look[6][0]=col32; look[7][0]=col32;
    look[18][0]=col32; look[19][0]=col32; look[22][0]=col32; look[23][0]=col32;
    look[66][0]=col32; look[67][0]=col32; look[70][0]=col32; look[71][0]=col32;
    look[82][0]=col32; look[83][0]=col32; look[86][0]=col32; look[87][0]=col32;
    look[1][1]=col32; look[3][1]=col32; look[9][1]=col32; look[11][1]=col32;
    look[33][1]=col32; look[35][1]=col32; look[41][1]=col32; look[43][1]=col32;
    look[129][1]=col32; look[131][1]=col32; look[137][1]=col32; look[139][1]=col32;
    look[161][1]=col32; look[163][1]=col32; look[169][1]=col32; look[171][1]=col32;

    // Pen 9
    col = CPC_HW_COLOUR[gapal[9]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[130][0]=col32; look[131][0]=col32; look[134][0]=col32; look[135][0]=col32;
    look[146][0]=col32; look[147][0]=col32; look[150][0]=col32; look[151][0]=col32;
    look[194][0]=col32; look[195][0]=col32; look[198][0]=col32; look[199][0]=col32;
    look[210][0]=col32; look[211][0]=col32; look[214][0]=col32; look[215][0]=col32;
    look[65][1]=col32; look[67][1]=col32; look[73][1]=col32; look[75][1]=col32;
    look[97][1]=col32; look[99][1]=col32; look[105][1]=col32; look[107][1]=col32;
    look[193][1]=col32; look[195][1]=col32; look[201][1]=col32; look[203][1]=col32;
    look[225][1]=col32; look[227][1]=col32; look[233][1]=col32; look[235][1]=col32;

    // Pen 10
    col = CPC_HW_COLOUR[gapal[10]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[10][0]=col32; look[11][0]=col32; look[14][0]=col32; look[15][0]=col32;
    look[26][0]=col32; look[27][0]=col32; look[30][0]=col32; look[31][0]=col32;
    look[74][0]=col32; look[75][0]=col32; look[78][0]=col32; look[79][0]=col32;
    look[90][0]=col32; look[91][0]=col32; look[94][0]=col32; look[95][0]=col32;
    look[5][1]=col32; look[7][1]=col32; look[13][1]=col32; look[15][1]=col32;
    look[37][1]=col32; look[39][1]=col32; look[45][1]=col32; look[47][1]=col32;
    look[133][1]=col32; look[135][1]=col32; look[141][1]=col32; look[143][1]=col32;
    look[165][1]=col32; look[167][1]=col32; look[173][1]=col32; look[175][1]=col32;

    // Pen 11
    col = CPC_HW_COLOUR[gapal[11]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[138][0]=col32; look[139][0]=col32; look[142][0]=col32; look[143][0]=col32;
    look[154][0]=col32; look[155][0]=col32; look[158][0]=col32; look[159][0]=col32;
    look[202][0]=col32; look[203][0]=col32; look[206][0]=col32; look[207][0]=col32;
    look[218][0]=col32; look[219][0]=col32; look[222][0]=col32; look[223][0]=col32;
    look[69][1]=col32; look[71][1]=col32; look[77][1]=col32; look[79][1]=col32;
    look[101][1]=col32; look[103][1]=col32; look[109][1]=col32; look[111][1]=col32;
    look[197][1]=col32; look[199][1]=col32; look[205][1]=col32; look[207][1]=col32;
    look[229][1]=col32; look[231][1]=col32; look[237][1]=col32; look[239][1]=col32;

    // Pen 12
    col = CPC_HW_COLOUR[gapal[12]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[34][0]=col32; look[35][0]=col32; look[38][0]=col32; look[39][0]=col32;
    look[50][0]=col32; look[51][0]=col32; look[54][0]=col32; look[55][0]=col32;
    look[98][0]=col32; look[99][0]=col32; look[102][0]=col32; look[103][0]=col32;
    look[114][0]=col32; look[115][0]=col32; look[118][0]=col32; look[119][0]=col32;
    look[17][1]=col32; look[19][1]=col32; look[25][1]=col32; look[27][1]=col32;
    look[49][1]=col32; look[51][1]=col32; look[57][1]=col32; look[59][1]=col32;
    look[145][1]=col32; look[147][1]=col32; look[153][1]=col32; look[155][1]=col32;
    look[177][1]=col32; look[179][1]=col32; look[185][1]=col32; look[187][1]=col32;

    // Pen 13
    col = CPC_HW_COLOUR[gapal[13]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[162][0]=col32; look[163][0]=col32; look[166][0]=col32; look[167][0]=col32;
    look[178][0]=col32; look[179][0]=col32; look[182][0]=col32; look[183][0]=col32;
    look[226][0]=col32; look[227][0]=col32; look[230][0]=col32; look[231][0]=col32;
    look[242][0]=col32; look[243][0]=col32; look[246][0]=col32; look[247][0]=col32;
    look[81][1]=col32; look[83][1]=col32; look[89][1]=col32; look[91][1]=col32;
    look[113][1]=col32; look[115][1]=col32; look[121][1]=col32; look[123][1]=col32;
    look[209][1]=col32; look[211][1]=col32; look[217][1]=col32; look[219][1]=col32;
    look[241][1]=col32; look[243][1]=col32; look[249][1]=col32; look[251][1]=col32;

    // Pen 14
    col = CPC_HW_COLOUR[gapal[14]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[42][0]=col32; look[43][0]=col32; look[46][0]=col32; look[47][0]=col32;
    look[58][0]=col32; look[59][0]=col32; look[62][0]=col32; look[63][0]=col32;
    look[106][0]=col32; look[107][0]=col32; look[110][0]=col32; look[111][0]=col32;
    look[122][0]=col32; look[123][0]=col32; look[126][0]=col32; look[127][0]=col32;
    look[21][1]=col32; look[23][1]=col32; look[29][1]=col32; look[31][1]=col32;
    look[53][1]=col32; look[55][1]=col32; look[61][1]=col32; look[63][1]=col32;
    look[149][1]=col32; look[151][1]=col32; look[157][1]=col32; look[159][1]=col32;
    look[181][1]=col32; look[183][1]=col32; look[189][1]=col32; look[191][1]=col32;

    // Pen 15
    col = CPC_HW_COLOUR[gapal[15]];
    col32 = col | (col << 8) | (col << 16) | (col << 24);
    look[170][0]=col32; look[171][0]=col32; look[174][0]=col32; look[175][0]=col32;
    look[186][0]=col32; look[187][0]=col32; look[190][0]=col32; look[191][0]=col32;
    look[234][0]=col32; look[235][0]=col32; look[238][0]=col32; look[239][0]=col32;
    look[250][0]=col32; look[251][0]=col32; look[254][0]=col32; look[255][0]=col32;
    look[85][1]=col32; look[87][1]=col32; look[93][1]=col32; look[95][1]=col32;
    look[117][1]=col32; look[119][1]=col32; look[125][1]=col32; look[127][1]=col32;
    look[213][1]=col32; look[215][1]=col32; look[221][1]=col32; look[223][1]=col32;
    look[245][1]=col32; look[247][1]=col32; look[253][1]=col32; look[255][1]=col32;

}

// Mode 1 @ 640: 4 pens, each pixel repeated 2x
// look8bpp[c][0] = a2 | (a2 << 8) | (a3 << 16) | (a3 << 24)  (low=a2, high=a3)
// look8bpp[c][1] = a0 | (a0 << 8) | (a1 << 16) | (a1 << 24)  (low=a0, high=a1)
IRAM_ATTR void GateArray::remake_mode1_640() {

    // Casting "mágico" para velocidad: tratamos la tabla de 32-bits como de 16-bits.
    // look8bpp[i][0] low  = p[i*4]
    // look8bpp[i][0] high = p[i*4+1]
    // look8bpp[i][1] low  = p[i*4+2]
    // look8bpp[i][1] high = p[i*4+3]
    uint16_t *p = (uint16_t *)CPCESP::gate_array_chip.look8bpp;

    // Macros para asignación directa (El compilador las convierte en MOV puro)
    // W0 = Write Half 0 Low, W1 = Write Half 0 High, etc.
    #define W0(i) p[(i)<<2] = col16
    #define W1(i) p[((i)<<2)+1] = col16
    #define W2(i) p[((i)<<2)+2] = col16
    #define W3(i) p[((i)<<2)+3] = col16

    uint16_t col16 = CPC_HW_COL16[gapal[0]];

    // h0l (Bytes 0,1 of half0)
    W0(0); W0(1); W0(2); W0(3); W0(8); W0(9); W0(10); W0(11);
    W0(16); W0(17); W0(18); W0(19); W0(24); W0(25); W0(26); W0(27);
    W0(32); W0(33); W0(34); W0(35); W0(40); W0(41); W0(42); W0(43);
    W0(48); W0(49); W0(50); W0(51); W0(56); W0(57); W0(58); W0(59);
    W0(128); W0(129); W0(130); W0(131); W0(136); W0(137); W0(138); W0(139);
    W0(144); W0(145); W0(146); W0(147); W0(152); W0(153); W0(154); W0(155);
    W0(160); W0(161); W0(162); W0(163); W0(168); W0(169); W0(170); W0(171);
    W0(176); W0(177); W0(178); W0(179); W0(184); W0(185); W0(186); W0(187);

    // h0h (Bytes 2,3 of half0)
    W1(0); W1(1); W1(2); W1(3); W1(4); W1(5); W1(6); W1(7);
    W1(16); W1(17); W1(18); W1(19); W1(20); W1(21); W1(22); W1(23);
    W1(32); W1(33); W1(34); W1(35); W1(36); W1(37); W1(38); W1(39);
    W1(48); W1(49); W1(50); W1(51); W1(52); W1(53); W1(54); W1(55);
    W1(64); W1(65); W1(66); W1(67); W1(68); W1(69); W1(70); W1(71);
    W1(80); W1(81); W1(82); W1(83); W1(84); W1(85); W1(86); W1(87);
    W1(96); W1(97); W1(98); W1(99); W1(100); W1(101); W1(102); W1(103);
    W1(112); W1(113); W1(114); W1(115); W1(116); W1(117); W1(118); W1(119);

    // h1l (Bytes 0,1 of half1)
    W2(0); W2(2); W2(4); W2(6); W2(8); W2(10); W2(12); W2(14);
    W2(32); W2(34); W2(36); W2(38); W2(40); W2(42); W2(44); W2(46);
    W2(64); W2(66); W2(68); W2(70); W2(72); W2(74); W2(76); W2(78);
    W2(96); W2(98); W2(100); W2(102); W2(104); W2(106); W2(108); W2(110);
    W2(128); W2(130); W2(132); W2(134); W2(136); W2(138); W2(140); W2(142);
    W2(160); W2(162); W2(164); W2(166); W2(168); W2(170); W2(172); W2(174);
    W2(192); W2(194); W2(196); W2(198); W2(200); W2(202); W2(204); W2(206);
    W2(224); W2(226); W2(228); W2(230); W2(232); W2(234); W2(236); W2(238);

    // h1h (Bytes 2,3 of half1)
    W3(0); W3(1); W3(4); W3(5); W3(8); W3(9); W3(12); W3(13);
    W3(16); W3(17); W3(20); W3(21); W3(24); W3(25); W3(28); W3(29);
    W3(64); W3(65); W3(68); W3(69); W3(72); W3(73); W3(76); W3(77);
    W3(80); W3(81); W3(84); W3(85); W3(88); W3(89); W3(92); W3(93);
    W3(128); W3(129); W3(132); W3(133); W3(136); W3(137); W3(140); W3(141);
    W3(144); W3(145); W3(148); W3(149); W3(152); W3(153); W3(156); W3(157);
    W3(192); W3(193); W3(196); W3(197); W3(200); W3(201); W3(204); W3(205);
    W3(208); W3(209); W3(212); W3(213); W3(216); W3(217); W3(220); W3(221);

    col16 = CPC_HW_COL16[gapal[1]];

    // h0l
    W0(64); W0(65); W0(66); W0(67); W0(72); W0(73); W0(74); W0(75);
    W0(80); W0(81); W0(82); W0(83); W0(88); W0(89); W0(90); W0(91);
    W0(96); W0(97); W0(98); W0(99); W0(104); W0(105); W0(106); W0(107);
    W0(112); W0(113); W0(114); W0(115); W0(120); W0(121); W0(122); W0(123);
    W0(192); W0(193); W0(194); W0(195); W0(200); W0(201); W0(202); W0(203);
    W0(208); W0(209); W0(210); W0(211); W0(216); W0(217); W0(218); W0(219);
    W0(224); W0(225); W0(226); W0(227); W0(232); W0(233); W0(234); W0(235);
    W0(240); W0(241); W0(242); W0(243); W0(248); W0(249); W0(250); W0(251);

    // h0h
    W1(128); W1(129); W1(130); W1(131); W1(132); W1(133); W1(134); W1(135);
    W1(144); W1(145); W1(146); W1(147); W1(148); W1(149); W1(150); W1(151);
    W1(160); W1(161); W1(162); W1(163); W1(164); W1(165); W1(166); W1(167);
    W1(176); W1(177); W1(178); W1(179); W1(180); W1(181); W1(182); W1(183);
    W1(192); W1(193); W1(194); W1(195); W1(196); W1(197); W1(198); W1(199);
    W1(208); W1(209); W1(210); W1(211); W1(212); W1(213); W1(214); W1(215);
    W1(224); W1(225); W1(226); W1(227); W1(228); W1(229); W1(230); W1(231);
    W1(240); W1(241); W1(242); W1(243); W1(244); W1(245); W1(246); W1(247);

    // h1l
    W2(16); W2(18); W2(20); W2(22); W2(24); W2(26); W2(28); W2(30);
    W2(48); W2(50); W2(52); W2(54); W2(56); W2(58); W2(60); W2(62);
    W2(80); W2(82); W2(84); W2(86); W2(88); W2(90); W2(92); W2(94);
    W2(112); W2(114); W2(116); W2(118); W2(120); W2(122); W2(124); W2(126);
    W2(144); W2(146); W2(148); W2(150); W2(152); W2(154); W2(156); W2(158);
    W2(176); W2(178); W2(180); W2(182); W2(184); W2(186); W2(188); W2(190);
    W2(208); W2(210); W2(212); W2(214); W2(216); W2(218); W2(220); W2(222);
    W2(240); W2(242); W2(244); W2(246); W2(248); W2(250); W2(252); W2(254);

    // h1h
    W3(32); W3(33); W3(36); W3(37); W3(40); W3(41); W3(44); W3(45);
    W3(48); W3(49); W3(52); W3(53); W3(56); W3(57); W3(60); W3(61);
    W3(96); W3(97); W3(100); W3(101); W3(104); W3(105); W3(108); W3(109);
    W3(112); W3(113); W3(116); W3(117); W3(120); W3(121); W3(124); W3(125);
    W3(160); W3(161); W3(164); W3(165); W3(168); W3(169); W3(172); W3(173);
    W3(176); W3(177); W3(180); W3(181); W3(184); W3(185); W3(188); W3(189);
    W3(224); W3(225); W3(228); W3(229); W3(232); W3(233); W3(236); W3(237);
    W3(240); W3(241); W3(244); W3(245); W3(248); W3(249); W3(252); W3(253);

    col16 = CPC_HW_COL16[gapal[2]];

    // h0l
    W0(4); W0(5); W0(6); W0(7); W0(12); W0(13); W0(14); W0(15);
    W0(20); W0(21); W0(22); W0(23); W0(28); W0(29); W0(30); W0(31);
    W0(36); W0(37); W0(38); W0(39); W0(44); W0(45); W0(46); W0(47);
    W0(52); W0(53); W0(54); W0(55); W0(60); W0(61); W0(62); W0(63);
    W0(132); W0(133); W0(134); W0(135); W0(140); W0(141); W0(142); W0(143);
    W0(148); W0(149); W0(150); W0(151); W0(156); W0(157); W0(158); W0(159);
    W0(164); W0(165); W0(166); W0(167); W0(172); W0(173); W0(174); W0(175);
    W0(180); W0(181); W0(182); W0(183); W0(188); W0(189); W0(190); W0(191);

    // h0h
    W1(8); W1(9); W1(10); W1(11); W1(12); W1(13); W1(14); W1(15);
    W1(24); W1(25); W1(26); W1(27); W1(28); W1(29); W1(30); W1(31);
    W1(40); W1(41); W1(42); W1(43); W1(44); W1(45); W1(46); W1(47);
    W1(56); W1(57); W1(58); W1(59); W1(60); W1(61); W1(62); W1(63);
    W1(72); W1(73); W1(74); W1(75); W1(76); W1(77); W1(78); W1(79);
    W1(88); W1(89); W1(90); W1(91); W1(92); W1(93); W1(94); W1(95);
    W1(104); W1(105); W1(106); W1(107); W1(108); W1(109); W1(110); W1(111);
    W1(120); W1(121); W1(122); W1(123); W1(124); W1(125); W1(126); W1(127);

    // h1l
    W2(1); W2(3); W2(5); W2(7); W2(9); W2(11); W2(13); W2(15);
    W2(33); W2(35); W2(37); W2(39); W2(41); W2(43); W2(45); W2(47);
    W2(65); W2(67); W2(69); W2(71); W2(73); W2(75); W2(77); W2(79);
    W2(97); W2(99); W2(101); W2(103); W2(105); W2(107); W2(109); W2(111);
    W2(129); W2(131); W2(133); W2(135); W2(137); W2(139); W2(141); W2(143);
    W2(161); W2(163); W2(165); W2(167); W2(169); W2(171); W2(173); W2(175);
    W2(193); W2(195); W2(197); W2(199); W2(201); W2(203); W2(205); W2(207);
    W2(225); W2(227); W2(229); W2(231); W2(233); W2(235); W2(237); W2(239);

    // h1h
    W3(2); W3(3); W3(6); W3(7); W3(10); W3(11); W3(14); W3(15);
    W3(18); W3(19); W3(22); W3(23); W3(26); W3(27); W3(30); W3(31);
    W3(66); W3(67); W3(70); W3(71); W3(74); W3(75); W3(78); W3(79);
    W3(82); W3(83); W3(86); W3(87); W3(90); W3(91); W3(94); W3(95);
    W3(130); W3(131); W3(134); W3(135); W3(138); W3(139); W3(142); W3(143);
    W3(146); W3(147); W3(150); W3(151); W3(154); W3(155); W3(158); W3(159);
    W3(194); W3(195); W3(198); W3(199); W3(202); W3(203); W3(206); W3(207);
    W3(210); W3(211); W3(214); W3(215); W3(218); W3(219); W3(222); W3(223);

    col16 = CPC_HW_COL16[gapal[3]];

    // h0l
    W0(68); W0(69); W0(70); W0(71); W0(76); W0(77); W0(78); W0(79);
    W0(84); W0(85); W0(86); W0(87); W0(92); W0(93); W0(94); W0(95);
    W0(100); W0(101); W0(102); W0(103); W0(108); W0(109); W0(110); W0(111);
    W0(116); W0(117); W0(118); W0(119); W0(124); W0(125); W0(126); W0(127);
    W0(196); W0(197); W0(198); W0(199); W0(204); W0(205); W0(206); W0(207);
    W0(212); W0(213); W0(214); W0(215); W0(220); W0(221); W0(222); W0(223);
    W0(228); W0(229); W0(230); W0(231); W0(236); W0(237); W0(238); W0(239);
    W0(244); W0(245); W0(246); W0(247); W0(252); W0(253); W0(254); W0(255);

    // h0h
    W1(136); W1(137); W1(138); W1(139); W1(140); W1(141); W1(142); W1(143);
    W1(152); W1(153); W1(154); W1(155); W1(156); W1(157); W1(158); W1(159);
    W1(168); W1(169); W1(170); W1(171); W1(172); W1(173); W1(174); W1(175);
    W1(184); W1(185); W1(186); W1(187); W1(188); W1(189); W1(190); W1(191);
    W1(200); W1(201); W1(202); W1(203); W1(204); W1(205); W1(206); W1(207);
    W1(216); W1(217); W1(218); W1(219); W1(220); W1(221); W1(222); W1(223);
    W1(232); W1(233); W1(234); W1(235); W1(236); W1(237); W1(238); W1(239);
    W1(248); W1(249); W1(250); W1(251); W1(252); W1(253); W1(254); W1(255);

    // h1l
    W2(17); W2(19); W2(21); W2(23); W2(25); W2(27); W2(29); W2(31);
    W2(49); W2(51); W2(53); W2(55); W2(57); W2(59); W2(61); W2(63);
    W2(81); W2(83); W2(85); W2(87); W2(89); W2(91); W2(93); W2(95);
    W2(113); W2(115); W2(117); W2(119); W2(121); W2(123); W2(125); W2(127);
    W2(145); W2(147); W2(149); W2(151); W2(153); W2(155); W2(157); W2(159);
    W2(177); W2(179); W2(181); W2(183); W2(185); W2(187); W2(189); W2(191);
    W2(209); W2(211); W2(213); W2(215); W2(217); W2(219); W2(221); W2(223);
    W2(241); W2(243); W2(245); W2(247); W2(249); W2(251); W2(253); W2(255);

    // h1h
    W3(34); W3(35); W3(38); W3(39); W3(42); W3(43); W3(46); W3(47);
    W3(50); W3(51); W3(54); W3(55); W3(58); W3(59); W3(62); W3(63);
    W3(98); W3(99); W3(102); W3(103); W3(106); W3(107); W3(110); W3(111);
    W3(114); W3(115); W3(118); W3(119); W3(122); W3(123); W3(126); W3(127);
    W3(162); W3(163); W3(166); W3(167); W3(170); W3(171); W3(174); W3(175);
    W3(178); W3(179); W3(182); W3(183); W3(186); W3(187); W3(190); W3(191);
    W3(226); W3(227); W3(230); W3(231); W3(234); W3(235); W3(238); W3(239);
    W3(242); W3(243); W3(246); W3(247); W3(250); W3(251); W3(254); W3(255);

    // Limpiamos las macros para no ensuciar el resto del código
    #undef W0
    #undef W1
    #undef W2
    #undef W3

}


// Mode 2 lookup table for 640 pixels (720/768 resolution)
// Each VRAM byte produces 8 pixels (2 uint32_t = 8 bytes)
// Bit layout: bit7=px0, bit6=px1, bit5=px2, bit4=px3, bit3=px4, bit2=px5, bit1=px6, bit0=px7
IRAM_ATTR inline __attribute__((always_inline)) void GateArray::remake_mode2_640() {

    if (Config::mode2Blend640) {
        mode2Blend640(look8bpp, CPC_HW_COLOUR[gapal[0]], CPC_HW_COLOUR[gapal[1]]);
        return;
    }

    // 1. Preparación de colores en 32 bits para evitar shifts constantes
    uint32_t c0 = CPC_HW_COLOUR[gapal[0]];
    uint32_t c1 = CPC_HW_COLOUR[gapal[1]];

    // 2. Tabla de Permutaciones (LUT temporal)
    // Mapeamos los 4 bits de un nibble a la extraña disposición de bytes del modo 1.
    // Orden de memoria requerido: Bit 1, Bit 0, Bit 3, Bit 2 (Indices relativos del nibble)
    // p[i] contiene la palabra de 32 bits para el valor de nibble 'i'
    uint32_t p[16];

    // Macro auxiliar para construir el patrón (Bit1, Bit0, Bit3, Bit2)
    // B3, B2, B1, B0 son los bits del nibble (8, 4, 2, 1)
    #define P(b3, b2, b1, b0) \
        ( ((b1?c1:c0)) | ((b0?c1:c0)<<8) | ((b3?c1:c0)<<16) | ((b2?c1:c0)<<24) )

    p[0]  = P(0,0,0,0); p[1]  = P(0,0,0,1); p[2]  = P(0,0,1,0); p[3]  = P(0,0,1,1);
    p[4]  = P(0,1,0,0); p[5]  = P(0,1,0,1); p[6]  = P(0,1,1,0); p[7]  = P(0,1,1,1);
    p[8]  = P(1,0,0,0); p[9]  = P(1,0,0,1); p[10] = P(1,0,1,0); p[11] = P(1,0,1,1);
    p[12] = P(1,1,0,0); p[13] = P(1,1,0,1); p[14] = P(1,1,1,0); p[15] = P(1,1,1,1);

    #undef P // Limpieza

    // 3. Llenado masivo (Bulk Fill)
    // Definimos una macro que llena 16 entradas consecutivas.
    // 'high' es el índice del nibble alto (0-15), que determina look[...][0].
    // look[...][1] siempre es una copia de p[0]..p[15].

    // Written through a local copy: through the member, look8bpp is loaded again before
    // every store, as a store to the table could change it for all the compiler knows
    uint32_t (*look)[2] = look8bpp;

    #define ROW(high) \
        { int base = high * 16; \
        look[base+0][0] = p[high]; look[base+0][1] = p[0]; \
        look[base+1][0] = p[high]; look[base+1][1] = p[1]; \
        look[base+2][0] = p[high]; look[base+2][1] = p[2]; \
        look[base+3][0] = p[high]; look[base+3][1] = p[3]; \
        look[base+4][0] = p[high]; look[base+4][1] = p[4]; \
        look[base+5][0] = p[high]; look[base+5][1] = p[5]; \
        look[base+6][0] = p[high]; look[base+6][1] = p[6]; \
        look[base+7][0] = p[high]; look[base+7][1] = p[7]; \
        look[base+8][0] = p[high]; look[base+8][1] = p[8]; \
        look[base+9][0] = p[high]; look[base+9][1] = p[9]; \
        look[base+10][0] = p[high]; look[base+10][1] = p[10]; \
        look[base+11][0] = p[high]; look[base+11][1] = p[11]; \
        look[base+12][0] = p[high]; look[base+12][1] = p[12]; \
        look[base+13][0] = p[high]; look[base+13][1] = p[13]; \
        look[base+14][0] = p[high]; look[base+14][1] = p[14]; \
        look[base+15][0] = p[high]; look[base+15][1] = p[15]; }

    // Ejecutamos las 16 filas (256 entradas en total)
    ROW(0); ROW(1); ROW(2); ROW(3);
    ROW(4); ROW(5); ROW(6); ROW(7);
    ROW(8); ROW(9); ROW(10); ROW(11);
    ROW(12); ROW(13); ROW(14); ROW(15);

    #undef ROW

}

// Rebuilds look8bpp for the present mode, 640 px (720/768 screens)
IRAM_ATTR void GateArray::remake640() {


    switch (CPCESP::videoMode) {
    case 0:
        remake_mode0_640();  // Mode 0: 2 pixels per byte, each repeated 4x
        break;
    case 1:
        remake_mode1_640();  // Mode 1: 4 pixels per byte, each repeated 2x
        break;
    case 2:
        remake_mode2_640();  // Mode 2: 8 pixels per byte (real 640)
        break;
    case 3:
        remake_mode3_640();  // Mode 3: like mode 0, only pens 0 to 3
    }


}

//=======================================================================================
// ONE LUT PER MODE
//=======================================================================================

// Pens each mode's LUT depends on
static const uint16_t lutModePens[4] = { 0xffff, 0x000f, 0x0003, 0x000f };


static inline uint32_t mode1Key(const int* gapal) {
    return gapal[0] | (gapal[1] << 5) | (gapal[2] << 10) | (gapal[3] << 15);
}

// The mode 1 LUT for the present colours of pens 0-3: one of the four already
// built, or the least recently used one, patched for the pens that differ
IRAM_ATTR void GateArray::mode1Table() {

    const uint32_t key = mode1Key(gapal);

    int i = 0;
    while (i < 4 && lut1Key[lut1Lru[i]] != key) i++;

    int slot;
    if (i < 4) {
        slot = lut1Lru[i];
        look8bpp = lut1Slot[slot];
    } else {
        i = 3;
        slot = lut1Lru[3];
        look8bpp = lut1Slot[slot];
        const uint32_t old = lut1Key[slot];
        if (old == ~0u) {
            if (OSD::scrW >= 720) remake640(); else remake320();
        } else {
            for (int p = 0; p < 4; p++) if (((old ^ key) >> (5 * p)) & 31) patchPen(p);
        }
        lut1Key[slot] = key;
    }

    for (; i > 0; i--) lut1Lru[i] = lut1Lru[i - 1];
    lut1Lru[0] = slot;

}

// Rebuild of the present mode from scratch (reset, snapshot, screen width): the
// other modes are left to be rebuilt when the GA takes them
IRAM_ATTR void GateArray::remakelookup_320() {

    for (int i = 0; i < 4; i++) lut1Key[i] = ~0u;
    lutPending[0] = lutPending[1] = lutPending[2] = lutPending[3] = 0xffff;
    lutPending[CPCESP::videoMode] = 0;
    if (CPCESP::videoMode == 1) { mode1Table(); return; }
    look8bpp = lut[CPCESP::videoMode];
    remake320();

}

IRAM_ATTR void GateArray::remakelookup_640() {

    for (int i = 0; i < 4; i++) lut1Key[i] = ~0u;
    lutPending[0] = lutPending[1] = lutPending[2] = lutPending[3] = 0xffff;
    lutPending[CPCESP::videoMode] = 0;
    if (CPCESP::videoMode == 1) { mode1Table(); return; }
    look8bpp = lut[CPCESP::videoMode];
    remake640();

}

// The GA has taken a new mode (end of the HSYNC): its LUT, with the pens changed
// while it was not in use patched in, or rebuilt if they are all of its pens
IRAM_ATTR void GateArray::selectMode() {

    const int m = CPCESP::videoMode;

    if (m == 1) {
        mode1Table();
        return;
    }

    look8bpp = lut[m];

    const uint32_t pend = lutPending[m] & lutModePens[m];
    lutPending[m] = 0;

    if (pend) {
        // Modes 2 and 3 have no per pen patch: patchPen rebuilds them
        if (pend == lutModePens[m] || m >= 2) {
            if (OSD::scrW >= 720) remake640(); else remake320();
        } else {
            for (uint32_t p = pend; p; p &= p - 1) patchPen(__builtin_ctz(p));
        }
    }


}

IRAM_ATTR void GateArray::penChanged(int pen) {

    // Mode 1 uses pens 0-3 only, and its LUTs are never patched in place
    if (CPCESP::videoMode == 1) {
        if (pen < 4) mode1Table();
    } else {
        patchPen(pen);
    }

    // Pending in the LUTs of the other modes that use this pen
    const uint16_t bit = 1 << pen;
    lutPending[0] |= bit;
    if (pen < 4) { lutPending[1] |= bit; lutPending[3] |= bit; }
    if (pen < 2) lutPending[2] |= bit;
    lutPending[CPCESP::videoMode] &= ~bit;


}
