/*
Copyright ©2017 Juan Carlos González Amestoy

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
*/

#include <stdio.h>
#include <inttypes.h>
#include <string>

#include "upd765/upd765.h"
#include "upd765/upd765Controller.h"

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"

#pragma GCC optimize("O3")

// =====================================================
// OPTIMIZACIÓN: Tabla CRC-CCITT de 256 entradas
// Calcula CRC de un byte completo en una sola operación
// en lugar de 2 operaciones de 4 bits (2x más rápido)
// =====================================================
static const uint16_t DRAM_ATTR crc_table[256] = {
    0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7,
    0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF,
    0x1231, 0x0210, 0x3273, 0x2252, 0x52B5, 0x4294, 0x72F7, 0x62D6,
    0x9339, 0x8318, 0xB37B, 0xA35A, 0xD3BD, 0xC39C, 0xF3FF, 0xE3DE,
    0x2462, 0x3443, 0x0420, 0x1401, 0x64E6, 0x74C7, 0x44A4, 0x5485,
    0xA56A, 0xB54B, 0x8528, 0x9509, 0xE5EE, 0xF5CF, 0xC5AC, 0xD58D,
    0x3653, 0x2672, 0x1611, 0x0630, 0x76D7, 0x66F6, 0x5695, 0x46B4,
    0xB75B, 0xA77A, 0x9719, 0x8738, 0xF7DF, 0xE7FE, 0xD79D, 0xC7BC,
    0x48C4, 0x58E5, 0x6886, 0x78A7, 0x0840, 0x1861, 0x2802, 0x3823,
    0xC9CC, 0xD9ED, 0xE98E, 0xF9AF, 0x8948, 0x9969, 0xA90A, 0xB92B,
    0x5AF5, 0x4AD4, 0x7AB7, 0x6A96, 0x1A71, 0x0A50, 0x3A33, 0x2A12,
    0xDBFD, 0xCBDC, 0xFBBF, 0xEB9E, 0x9B79, 0x8B58, 0xBB3B, 0xAB1A,
    0x6CA6, 0x7C87, 0x4CE4, 0x5CC5, 0x2C22, 0x3C03, 0x0C60, 0x1C41,
    0xEDAE, 0xFD8F, 0xCDEC, 0xDDCD, 0xAD2A, 0xBD0B, 0x8D68, 0x9D49,
    0x7E97, 0x6EB6, 0x5ED5, 0x4EF4, 0x3E13, 0x2E32, 0x1E51, 0x0E70,
    0xFF9F, 0xEFBE, 0xDFDD, 0xCFFC, 0xBF1B, 0xAF3A, 0x9F59, 0x8F78,
    0x9188, 0x81A9, 0xB1CA, 0xA1EB, 0xD10C, 0xC12D, 0xF14E, 0xE16F,
    0x1080, 0x00A1, 0x30C2, 0x20E3, 0x5004, 0x4025, 0x7046, 0x6067,
    0x83B9, 0x9398, 0xA3FB, 0xB3DA, 0xC33D, 0xD31C, 0xE37F, 0xF35E,
    0x02B1, 0x1290, 0x22F3, 0x32D2, 0x4235, 0x5214, 0x6277, 0x7256,
    0xB5EA, 0xA5CB, 0x95A8, 0x8589, 0xF56E, 0xE54F, 0xD52C, 0xC50D,
    0x34E2, 0x24C3, 0x14A0, 0x0481, 0x7466, 0x6447, 0x5424, 0x4405,
    0xA7DB, 0xB7FA, 0x8799, 0x97B8, 0xE75F, 0xF77E, 0xC71D, 0xD73C,
    0x26D3, 0x36F2, 0x0691, 0x16B0, 0x6657, 0x7676, 0x4615, 0x5634,
    0xD94C, 0xC96D, 0xF90E, 0xE92F, 0x99C8, 0x89E9, 0xB98A, 0xA9AB,
    0x5844, 0x4865, 0x7806, 0x6827, 0x18C0, 0x08E1, 0x3882, 0x28A3,
    0xCB7D, 0xDB5C, 0xEB3F, 0xFB1E, 0x8BF9, 0x9BD8, 0xABBB, 0xBB9A,
    0x4A75, 0x5A54, 0x6A37, 0x7A16, 0x0AF1, 0x1AD0, 0x2AB3, 0x3A92,
    0xFD2E, 0xED0F, 0xDD6C, 0xCD4D, 0xBDAA, 0xAD8B, 0x9DE8, 0x8DC9,
    0x7C26, 0x6C07, 0x5C64, 0x4C45, 0x3CA2, 0x2C83, 0x1CE0, 0x0CC1,
    0xEF1F, 0xFF3E, 0xCF5D, 0xDF7C, 0xAF9B, 0xBFBA, 0x8FD9, 0x9FF8,
    0x6E17, 0x7E36, 0x4E55, 0x5E74, 0x2E93, 0x3EB2, 0x0ED1, 0x1EF0
};

// CRC inicial después de A1 A1 A1 (precalculado para evitar 3 llamadas)
#define CRC_AFTER_SYNC 0xCDB4

#define kRVMUPD765CRCHigh 0xcd
#define kRVMUPD765CRCLow 0xb4

// OPTIMIZACIÓN: Función CRC inline usando tabla de 256 entradas
static inline __attribute__((always_inline)) uint16_t crc(uint16_t c, uint8_t v) {
    return (c << 8) ^ crc_table[(c >> 8) ^ v];
}

// EDSK Extension: Calcular tamaño de sector según N
// Para N >= 8, tratar como N=8 (32K) según comportamiento real del uPD765
// Esto es necesario para protecciones como OperaSoft que usan sectores N=8
static inline __attribute__((always_inline)) uint32_t sectorSize(uint8_t n) {
    if (n == 0) return 128;
    if (n > 8) n = 8;
    return 0x80U << n;
}

static void rvmUpd765FastSearch(rvmUpd765 *u);

// A new search on the track: the index holes it may take (repeat count), and in fast mode
// the disk turned to where it ends. Only at the start of a search, never while the disk turns
static inline void rvmUpd765NewSearch(rvmUpd765 *u) {
  u->buffer[0xf]=2;
  if (u->fast) rvmUpd765FastSearch(u);
}

//READID
static uint32_t rvmUpd765Result(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ReadIdWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ReadIdReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ReadIdReadData(rvmUpd765*,uint16_t);

static inline uint32_t rvmUpd765Result(rvmUpd765 *u,uint16_t v) {
  // ST0 bit 6 (Abnormal Termination) - original behavior with DDAM fix.
  // The +3 DOS expects ST0=0x40 when ST1 has any bit set (including End of Cylinder).
  // Exception: ST2=0x40 (Control Mark) alone should NOT set ST0=0x40.
  // Control Mark just indicates deleted vs normal data mismatch, not an error.
  // Original condition preserved ST2=8 as non-error (scan commands).
  // We add ST2=0x40 to the list of non-error conditions.
  uint8_t st2_masked = u->st2 & ~0x40;  // Ignore Control Mark bit for error check
  if((u->st1 || st2_masked) && (u->st1!=0 || (st2_masked!=8 && st2_masked!=0))) u->st0|=0x40;
  u->buffer[0]=u->st0;
  u->buffer[1]=u->st1;
  u->buffer[2]=u->st2;
  u->buffer[3]=u->C;
  u->buffer[4]=u->H;
  u->buffer[5]=u->R;
  u->buffer[6]=u->N;
  u->i=0;
  u->c=7;
  u->readstate=kRVMUPD765Result;
  u->stepstate=kRVMUPD765StepIdle;
  u->status=(u->status & 0xf) | kRVMUPD765Busy | kRVMUPD765DIO | kRVMUPD765RQM;
  u->actionState = kStateIdle;
  return 0;
}

static inline uint32_t rvmUpd765ReadIdWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
        u->actionState = kStateReadIdReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC; // Precalculado: crc(crc(crc(0xffff,0xa1),0xa1),0xa1)
    u->e=0;

  }

  return 0;

}
static inline uint32_t rvmUpd765ReadIdReadMark(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateReadIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    if(v>=0xfe) {
        u->i=0; u->c=6;
  u->actionState = kStateReadIdReadData;
  u->stepstate = kRVMUPD765StepRead;

    } else {
        u->marka = mark;
  u->stepstate = kRVMUPD765StepWaitMark;
  u->actionState = kStateReadIdWaitMark;

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ReadIdReadData(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateReadIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    u->buffer[u->i++]=v;
    if(u->i==u->c) {
        u->C=u->buffer[0];
  u->H=u->buffer[1];
  u->R=u->buffer[2];
  u->N=u->buffer[3];
  if(u->crc) {
    u->st1|=kRVMUPD765IDError;
  }
  u->st1&=~kRVMUPD765MissingAddress;

  if(u->buffer[0]!=u->C) {
    u->st2|=kRVMUPD765WrongCylinder;
    if(u->C==0xff)
      u->st2|=kRVMUPD765BadCylinder;
  }

  return rvmUpd765Result(u,0);

    }

  }

  return 0;

}

//READData /Read deleted data
static uint32_t rvmUpd765ReadDataIdWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ReadDataIdReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ReadDataIdReadData(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ReadDataDataWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ReadDataDataReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ReadDataDataReadData(rvmUpd765*,uint16_t);

static inline uint32_t rvmUpd765ReadDataIdWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      u->st1|=kRVMUPD765NoData;  // Sector not found
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
    u->actionState = kStateReadDataIdReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}
static inline uint32_t rvmUpd765ReadDataIdReadMark(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      u->st1|=kRVMUPD765NoData;  // Sector not found
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateReadDataIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    if(v>=0xfe) {
        u->i=0; u->c=6;
  u->actionState = kStateReadDataIdReadData;
  u->stepstate = kRVMUPD765StepRead;

    } else {
  u->marka = mark;
  u->stepstate = kRVMUPD765StepWaitMark;
  u->actionState = kStateReadDataIdWaitMark;

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ReadDataIdReadData(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      u->st1|=kRVMUPD765NoData;  // Sector not found
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateReadDataIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    u->buffer[u->i++]=v;
    if(u->i==u->c) {
        if(u->crc) {
    u->st1|=kRVMUPD765IDError;
  }
  u->st1&=~kRVMUPD765MissingAddress;
  u->marka=mark;
  u->stepstate=kRVMUPD765StepWaitMark;


  if(u->buffer[2]==u->R) {
    if(u->buffer[0]!=u->C) {
      u->st2|=kRVMUPD765WrongCylinder;
      if(u->C==0xff)
        u->st2|=kRVMUPD765BadCylinder;
    }

    u->cr=(u->N)?sectorSize(u->N):u->DTL;
    u->c=((u->N)?sectorSize(u->N):sectorSize(u->buffer[3]))+2;
    u->actionState = kStateReadDataDataWaitMark;
  } else {
    u->actionState = kStateReadDataIdWaitMark;
  }

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ReadDataDataWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      u->st1|=kRVMUPD765NoData;  // Sector not found
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
        u->actionState = kStateReadDataDataReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}

static inline uint32_t rvmUpd765ReadDataDataReadMark(rvmUpd765 *u,uint16_t v) {

  if(v>0xff) {

    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      u->st1|=kRVMUPD765NoData;  // Sector not found
      return rvmUpd765Result(u,v);
    } else {
      u->marka=mark;
      u->actionState = kStateReadDataDataWaitMark;
      u->stepstate=kRVMUPD765StepWaitMark;
    }

  } else {

    u->crc=crc(u->crc,v);

    if(v!=0xfb) {

      if(v==0xfe)  {

        // OPERASOFT FIX: Para sectores N>=8 (32K+), el Data Mark puede no existir
        // porque la pista es demasiado pequeña para contener el sector completo.
        // En este caso, continuamos leyendo los datos que siguen (wrapeados).
        // El sector R=8 N=8 de OperaSoft tiene solo ~1554 bytes reales.
        if(u->N >= 8) {

          // Simular que encontramos 0xFB y continuar leyendo
          // Los datos estarán "desplazados" pero el juego verifica la protección
          u->st1 &= ~kRVMUPD765NoData;
          u->i = 0;
          u->buffer[0xf] = 4;  // Permitir hasta 4 rotaciones antes de timeout
          u->actionState = kStateReadDataDataReadData;
          u->stepstate = kRVMUPD765StepRead;
          return 0;

        }

        //NO DATA FIX VIXEN +3 - encontramos ID mark en lugar de Data mark
        u->st1|=kRVMUPD765NoData;
        return rvmUpd765Result(u,0);

      }

      if(u->cmd & 0x20) { //SK
        u->cr=0; //Skip the data.
      } else {
        u->st2|=0x40;
      }

    }

    if(u->buffer[3]==u->N) u->st1&=~kRVMUPD765NoData;

    u->i=0;

    // Limpiar RQM al iniciar la lectura de datos para evitar OVERRUN
    // El Z80 puede tener RQM activo del comando anterior
    u->status &= ~kRVMUPD765RQM;

    u->actionState = kStateReadDataDataReadData;
    u->stepstate = kRVMUPD765StepRead;

  }

  return 0;

}

static inline uint32_t rvmUpd765ReadDataDataReadData(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    // EDSK Extension: Para sectores MUY grandes que "envuelven" la pista,
    // debemos ignorar el pulso de índice y seguir leyendo datos.
    // Esto es esencial para protecciones como OperaSoft (N=8, 32K sector).
    // Solo aplicamos cuando:
    // - u->c > 6250: quedan más bytes que una pista completa
    // - u->N >= 8: el comando solicita un sector >= 32KB
    // Esto evita que sectores N<=7 (Captain Blood) activen este código.
    if(u->c > 6250 && u->N >= 8) {
      // Sector muy grande (N>=8) con wrap-around - ignorar índice
      // Pero limitar a 3 rotaciones máximo para evitar bucle infinito
      // (Guillermo Tell tiene sector sin datos)
      if(u->buffer[0xf] > 0) {
          u->buffer[0xf]--;
          if(u->buffer[0xf] == 0) {
              // Timeout después de múltiples rotaciones - devolver EndCyl
              u->st0 = 0x40;  // Abnormal termination
              u->st1 = kRVMUPD765EndCyl;  // End of Cylinder (0x80)
              u->st2 = 0x00;
              return rvmUpd765Result(u, 0);
          }
      }
      return 0;
    }
    // Sector normal o N<=7 - decrementar contador
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      u->st1|=kRVMUPD765NoData;  // Sector not found
      return rvmUpd765Result(u,v);
    }
    // Sector normal - buscar nueva marca (comportamiento original)
    u->marka=mark;
    u->actionState = kStateReadDataDataWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;
  } else {
        u->crc=crc(u->crc,v);
    u->data=v;

    if(u->cr>0) {
      if(u->status & kRVMUPD765RQM) { //overrun
        u->st1|=kRVMUPD765Overrun;
      }
      u->status|=kRVMUPD765RQM|kRVMUPD765Exec;
      u->readstate=kRVMUPD765ReadRead;
      u->cr--;
    }
    u->c--;
    if(!u->c) {

      if(u->crc) {
        u->st0|=0x40;
        u->st1|=0x20;
        u->st2|=0x20;
        return rvmUpd765Result(u,0);
      }

      // EDSK Fix: Control Mark (ST2 bit 6) is NOT a fatal error.
      // Only bits 0-5 of ST1/ST2 are real errors. Control Mark just indicates
      // the data type didn't match the command (normal vs deleted).
      // The FDC should continue reading unless SK (Skip Deleted) was set.
      if(u->R==u->EOT || (u->st2 & 0x40) || ((u->st1|u->st2) & 0x3F)) {
        if(!(u->st2 & 0x40) && (u->cmd & 0x80)) //MT
        {
          u->cmd&=0x7f;
          u->control^=0x2;
          u->R = 1;
          u->marka = mark;
          u->actionState = kStateReadDataIdWaitMark;
          u->stepstate = kRVMUPD765StepWaitMark;
          rvmUpd765NewSearch(u);
        } else {
          u->st1|=kRVMUPD765EndCyl;
          return rvmUpd765Result(u,0);
        }
      } else {
        u->R++;
        u->marka = mark;
        u->actionState = kStateReadDataIdWaitMark;
        u->stepstate = kRVMUPD765StepWaitMark;
        rvmUpd765NewSearch(u);
      }
    }

  }

  return 0;

}

//READData /Read deleted data
static uint32_t rvmUpd765ReadDeletedDataIdWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ReadDeletedDataIdReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ReadDeletedDataIdReadData(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ReadDeletedDataDataWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ReadDeletedDataDataReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ReadDeletedDataDataReadData(rvmUpd765*,uint16_t);

static inline uint32_t rvmUpd765ReadDeletedDataIdWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      u->st1|=kRVMUPD765NoData;  // Sector not found
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
      u->actionState = kStateReadDeletedDataIdReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}
static inline uint32_t rvmUpd765ReadDeletedDataIdReadMark(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      u->st1|=kRVMUPD765NoData;  // Sector not found
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateReadDeletedDataIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    if(v>=0xfe) {
        u->i=0; u->c=6;
  u->actionState = kStateReadDeletedDataIdReadData;
  u->stepstate = kRVMUPD765StepRead;

    } else {
  u->marka = mark;
  u->stepstate = kRVMUPD765StepWaitMark;
  u->actionState = kStateReadDeletedDataIdWaitMark;

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ReadDeletedDataIdReadData(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      u->st1|=kRVMUPD765NoData;  // Sector not found
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateReadDeletedDataIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    u->buffer[u->i++]=v;
    if(u->i==u->c) {
        if(u->crc) {
    u->st1|=kRVMUPD765IDError;
  }
  u->st1&=~kRVMUPD765MissingAddress;
  u->marka=mark;
  u->stepstate=kRVMUPD765StepWaitMark;

  if(u->buffer[2]==u->R) {
    if(u->buffer[0]!=u->C) {
      u->st2|=kRVMUPD765WrongCylinder;
      if(u->C==0xff)
        u->st2|=kRVMUPD765BadCylinder;
    }

    u->cr=(u->N)?sectorSize(u->N):u->DTL;
    u->c=((u->N)?sectorSize(u->N):sectorSize(u->buffer[3]))+2;
    u->actionState = kStateReadDeletedDataDataWaitMark;
  } else {
    u->actionState = kStateReadDeletedDataIdWaitMark;
  }

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ReadDeletedDataDataWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      u->st1|=kRVMUPD765NoData;  // Sector not found
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
    u->actionState = kStateReadDeletedDataDataReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}

static inline uint32_t rvmUpd765ReadDeletedDataDataReadMark(rvmUpd765 *u,uint16_t v) {

  if(v>0xff) {

    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      u->st1|=kRVMUPD765NoData;  // Sector not found
      return rvmUpd765Result(u,v);
    } else {
      u->marka=mark;
      u->actionState = kStateReadDeletedDataDataWaitMark;
      u->stepstate=kRVMUPD765StepWaitMark;
    }

  } else {

    u->crc=crc(u->crc,v);

      if(v!=0xf8) {

        if(v==0xfe)  {

          //NO DATA FIX VIXEN +3 - encontramos ID mark en lugar de Data mark
          u->st1|=kRVMUPD765NoData;
          return rvmUpd765Result(u,0);

        }

        if(u->cmd & 0x20) { //SK
          u->cr=0; //Skip the data.
        } else {
          u->st2|=0x40;  // Control Mark - found normal data instead of deleted
        }

      } //else {

        if(u->buffer[3]==u->N) u->st1&=~kRVMUPD765NoData;

      u->i=0;
      u->actionState = kStateReadDeletedDataDataReadData;
      u->stepstate = kRVMUPD765StepRead;

  }

  return 0;

}


static inline uint32_t rvmUpd765ReadDeletedDataDataReadData(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    // EDSK Extension: Para sectores MUY grandes que "envuelven" la pista,
    // debemos ignorar el pulso de índice. Solo cuando:
    // - u->c > 6250: quedan más bytes que una pista completa
    // - u->N >= 8: el comando solicita un sector >= 32KB
    // Esto evita que sectores N<=7 (Captain Blood) activen este código.
    if(u->c > 6250 && u->N >= 8) {
      // Sector muy grande (N>=8) con wrap-around - ignorar índice
      return 0;
    }
    // Sector normal o N<=7 - decrementar contador
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      u->st1|=kRVMUPD765NoData;  // Sector not found
      return rvmUpd765Result(u,v);
    }
    // Sector normal - buscar nueva marca (comportamiento original)
    u->marka=mark;
    u->actionState = kStateReadDeletedDataDataWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;
  } else {
        u->crc=crc(u->crc,v);
    u->data=v;


    if(u->cr>0) {
      if(u->status & kRVMUPD765RQM) { //overrun
        u->st1|=kRVMUPD765Overrun;
      }
      u->status|=kRVMUPD765RQM|kRVMUPD765Exec;
      u->readstate=kRVMUPD765ReadRead;
      u->cr--;
    }
    u->c--;
    if(!u->c) {

      if(u->crc) {
        u->st0|=0x40;
        u->st1|=0x20;
        u->st2|=0x20;
        return rvmUpd765Result(u,0);
      }


      // EDSK Fix: Control Mark (ST2 bit 6) is NOT a fatal error.
      // Only bits 0-5 of ST1/ST2 are real errors.
      if(u->R==u->EOT || (u->st2 & 0x40) || ((u->st1|u->st2) & 0x3F)) {
        if(!(u->st2 & 0x01) && (u->cmd & 0x80)) //MT
        {
          u->cmd&=0x7f;
          u->control^=0x2;
          u->R = 1;
          u->marka = mark;
          u->actionState = kStateReadDeletedDataIdWaitMark;
          u->stepstate = kRVMUPD765StepWaitMark;
          rvmUpd765NewSearch(u);
        } else {
          u->st1|=kRVMUPD765EndCyl;
          return rvmUpd765Result(u,0);
        }
      } else {
        u->R++;
        u->marka = mark;
        u->actionState = kStateReadDeletedDataIdWaitMark;
        u->stepstate = kRVMUPD765StepWaitMark;
        rvmUpd765NewSearch(u);
      }
    }

  }

  return 0;

}

//READData /Read deleted data
static uint32_t rvmUpd765TrackWaitIndex(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765TrackIdWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765TrackIdReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765TrackIdReadData(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765TrackDataWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765TrackDataReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765TrackDataReadData(rvmUpd765*,uint16_t);

static inline uint32_t rvmUpd765TrackWaitIndex(rvmUpd765 *u,uint16_t v) {

  if (v > 0xff) {

      u->actionState = kStateTrackIdWaitMark;
      u->stepstate=kRVMUPD765StepWaitMark;  // Switch to wait for sync mark
      u->marka=mark;  // Initialize mark detection pattern
      u->control|=kRVMUPD765Index;  // Mark that we've seen the index pulse
      return 0;

  }

  return 0;

}

static inline uint32_t rvmUpd765TrackIdWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
      // Still searching for sync, do nothing (continue waiting)
    }
  } else {
      u->actionState = kStateTrackIdReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}
static inline uint32_t rvmUpd765TrackIdReadMark(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateTrackIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    if(v>=0xfe) {
        u->i=0; u->c=6;
  u->actionState = kStateTrackIdReadData;
  u->stepstate = kRVMUPD765StepRead;

    } else {
        u->st1&=~kRVMUPD765NoData;
  u->marka = mark;
  u->stepstate = kRVMUPD765StepWaitMark;
  u->actionState = kStateTrackIdWaitMark;

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765TrackIdReadData(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateTrackIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    u->buffer[u->i++]=v;
    if(u->i==u->c) {
      // READ TRACK (based on working Delphi implementation):
      // buffer[0xe] = sector_read_track counter (how many sectors we've read, 0-based index)
      // buffer[0xd] = EOT (total sectors to read)
      // We read ALL sectors sequentially from the first one, NOT skipping to R

      // Process this sector - no skipping in READ TRACK
      if(u->crc) {
    u->st1|=kRVMUPD765IDError;
  }
  u->st1&=~kRVMUPD765MissingAddress;
  u->marka=mark;
  u->stepstate=kRVMUPD765StepWaitMark;

  // For READ TRACK, we don't check if the sector matches R/C/H/N
  // because we're reading sectors in physical order, not by ID
  // But we still need to set up the read
  u->cr=(u->N)?sectorSize(u->N):u->DTL;
  u->c=((u->N)?sectorSize(u->N):sectorSize(u->buffer[3]))+2;
  u->actionState = kStateTrackDataWaitMark;

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765TrackDataWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
    u->actionState = kStateTrackDataReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}
static inline uint32_t rvmUpd765TrackDataReadMark(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateTrackDataWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    if(1) {
        if(v!=0xfb) {
    if(u->cmd & 0x20) { //SK
      u->cr=0; //Skip the data.
    } else {
      u->st2|=0x40;
    }
  } else {
    u->st1&=~kRVMUPD765NoData;
  }
  u->i=0;
  u->actionState = kStateTrackDataReadData;
  u->stepstate = kRVMUPD765StepRead;

    } else {

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765TrackDataReadData(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
        u->crc=crc(u->crc,v);
    u->data=v;

    // READ TRACK: Reading sectors sequentially, no skipping

    if(u->cr>0) {
      // Send data to host
      if(u->status & kRVMUPD765RQM) { //overrun
        u->st1|=kRVMUPD765Overrun;
      }
      u->status|=kRVMUPD765RQM|kRVMUPD765Exec;
      u->readstate=kRVMUPD765ReadRead;
      u->cr--;
    }
    u->c--;
    if(!u->c) {
      // Sector data complete
      // buffer[0xe] = how many sectors we've read (0-based, incremented after each sector)
      // buffer[0xd] = EOT (total sectors to read)

      if((u->st0 & kRVMUPD765AnormalTermination)) {
        return rvmUpd765Result(u,0);
      }

      if(u->crc) {
        u->st0|=0x40;
        u->st1=u->st2=0x20;
      }

      // Increment sector counter AFTER reading
      u->buffer[0xe]++;

      // Check if we've read enough sectors (Delphi: sector_read_track == EOT-1 after increment means done)
      // Our counter is 0-based and we increment after reading, so buffer[0xe] == buffer[0xd] means done
      if(u->buffer[0xe] >= u->buffer[0xd]) {
        u->st1 |= 0x80;  // Set EN bit like Delphi does
        return rvmUpd765Result(u,0);
      }

      u->marka = mark;
      u->actionState = kStateTrackIdWaitMark;
      u->stepstate = kRVMUPD765StepWaitMark;
      rvmUpd765NewSearch(u);
    }

  }

  return 0;

}

//Write
//READData /Read deleted data
static uint32_t rvmUpd765WriteDataIdWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765WriteDataIdReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765WriteDataIdReadData(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765WriteDataDataWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765WriteDataDataWriteMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765WriteDataDataWriteData(rvmUpd765*,uint16_t);

static inline uint32_t rvmUpd765WriteDataIdWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
    u->actionState = kStateWriteDataIdReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}
static inline uint32_t rvmUpd765WriteDataIdReadMark(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateWriteDataIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    if(v>=0xfe) {
        u->i=0; u->c=6;
  u->actionState = kStateWriteDataIdReadData;
  u->stepstate = kRVMUPD765StepRead;

    } else {
        u->st1&=~kRVMUPD765NoData;
  u->marka = mark;
  u->stepstate = kRVMUPD765StepWaitMark;
  u->actionState = kStateWriteDataIdWaitMark;

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765WriteDataIdReadData(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateWriteDataIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    u->buffer[u->i++]=v;
    if(u->i==u->c) {
        if(u->crc) {
    u->st1|=kRVMUPD765IDError;
  }

  u->marka=mark;
  u->stepstate=kRVMUPD765StepWaitMark;
  u->st1&=~kRVMUPD765MissingAddress;
  if(u->buffer[2]==u->R) {
    if(u->buffer[0]!=u->C) {
      u->st2|=kRVMUPD765WrongCylinder;
      if(u->C==0xff)
        u->st2|=kRVMUPD765BadCylinder;
    }

    u->cr=((u->N)?sectorSize(u->N):u->DTL);
    u->c=((u->N)?sectorSize(u->N):sectorSize(u->buffer[3]))+2;
    u->actionState = kStateWriteDataDataWaitMark;

  } else {
    u->actionState = kStateWriteDataIdWaitMark;
  }

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765WriteDataDataWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
    u->actionState = kStateWriteDataDataWriteMark;
    u->stepstate=kRVMUPD765StepWrite;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;
    u->writestate=kRVMUPD765WriteData;

  }

  return 0;

}
static inline uint32_t rvmUpd765WriteDataDataWriteMark(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
  u->actionState = kStateWriteDataDataWriteData;
  u->a=0xfb;
  u->crc=crc(u->crc,u->a);
  u->status|=kRVMUPD765RQM|kRVMUPD765Exec;

  }

  return 0;
}
static inline uint32_t rvmUpd765WriteDataDataWriteData(rvmUpd765 *u,uint16_t v) {
  if(u->cr>1) {
    if(u->status & kRVMUPD765RQM) { //overrun
      u->st1|=kRVMUPD765Overrun;
    }
    u->status|=kRVMUPD765RQM|kRVMUPD765Exec;

    u->cr--;
  } else {
  }
  if(u->c==2) {
    u->data=u->crc >>8;
  }
  if(u->c==1) u->data=u->crc & 0xff;
  if(u->c>2) u->crc=crc(u->crc,u->data);

  if(!u->c) {
    rvmDiskEndWrite(u->disk[u->st0 & 1],((u->st0 & 0x4)<<9));
    u->R++;
    if(u->R>u->EOT) {
      if(u->cmd & 0x80) //MT
      {
        u->cmd&=0x7f;
        u->control^=0x2;
        u->R = 1;
        u->marka = mark;
        u->actionState = kStateWriteDataIdWaitMark;
        u->stepstate = kRVMUPD765StepWaitMark;
        rvmUpd765NewSearch(u);
        return 1;
      } else {
        u->C++;
        // Flush now handled by rvmDiskStep on write->read transition
        rvmUpd765Result(u,0);
      }
    } else {
      u->marka = mark;
      u->actionState = kStateWriteDataIdWaitMark;
      u->stepstate = kRVMUPD765StepWaitMark;
      rvmUpd765NewSearch(u);
      return 1;
    }
  }
  u->c--;
  u->a=u->data;

  return 0;
}
//READData /Read deleted data
static uint32_t rvmUpd765WriteDeletedDataIdWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765WriteDeletedDataIdReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765WriteDeletedDataIdReadData(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765WriteDeletedDataDataWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765WriteDeletedDataDataWriteMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765WriteDeletedDataDataWriteData(rvmUpd765*,uint16_t);

static inline uint32_t rvmUpd765WriteDeletedDataIdWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
    u->actionState = kStateWriteDeletedDataIdReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}
static inline uint32_t rvmUpd765WriteDeletedDataIdReadMark(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateWriteDeletedDataIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    if(v>=0xfe) {
        u->i=0; u->c=6;
  u->actionState = kStateWriteDeletedDataIdReadData;
  u->stepstate = kRVMUPD765StepRead;

    } else {
        u->st1&=~kRVMUPD765NoData;
  u->marka = mark;
  u->stepstate = kRVMUPD765StepWaitMark;
  u->actionState = kStateWriteDeletedDataIdWaitMark;

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765WriteDeletedDataIdReadData(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateWriteDeletedDataIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    u->buffer[u->i++]=v;
    if(u->i==u->c) {
        if(u->crc) {
    u->st1|=kRVMUPD765IDError;
  }

  u->marka=mark;
  u->stepstate=kRVMUPD765StepWaitMark;
  u->st1&=~kRVMUPD765MissingAddress;
  if(u->buffer[2]==u->R) {
    if(u->buffer[0]!=u->C) {
      u->st2|=kRVMUPD765WrongCylinder;
      if(u->C==0xff)
        u->st2|=kRVMUPD765BadCylinder;
    }

    u->cr=((u->N)?sectorSize(u->N):u->DTL);
    u->c=((u->N)?sectorSize(u->N):sectorSize(u->buffer[3]))+2;
    u->actionState = kStateWriteDeletedDataDataWaitMark;

  } else {
    u->actionState = kStateWriteDeletedDataIdWaitMark;
  }

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765WriteDeletedDataDataWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
    u->actionState = kStateWriteDeletedDataDataWriteMark;
    u->stepstate=kRVMUPD765StepWrite;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;
    u->writestate=kRVMUPD765WriteData;

  }

  return 0;

}
static inline uint32_t rvmUpd765WriteDeletedDataDataWriteMark(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
  u->actionState = kStateWriteDeletedDataDataWriteData;
  u->a=0xf8;
  u->crc=crc(u->crc,u->a);
  u->status|=kRVMUPD765RQM|kRVMUPD765Exec;

  }

  return 0;
}
static inline uint32_t rvmUpd765WriteDeletedDataDataWriteData(rvmUpd765 *u,uint16_t v) {
  if(u->cr>1) {
    if(u->status & kRVMUPD765RQM) { //overrun
      u->st1|=kRVMUPD765Overrun;
    }
    u->status|=kRVMUPD765RQM|kRVMUPD765Exec;

    u->cr--;
  } else {
  }
  if(u->c==2) {
    u->data=u->crc >>8;
  }
  if(u->c==1) u->data=u->crc & 0xff;
  if(u->c>2) u->crc=crc(u->crc,u->data);

  if(!u->c) {
    rvmDiskEndWrite(u->disk[u->st0 & 1],((u->st0 & 0x4)<<9));
    u->R++;
    if(u->R>u->EOT) {
      if(u->cmd & 0x80) //MT
      {
        u->cmd&=0x7f;
        u->control^=0x2;
        u->R = 1;
        u->marka = mark;
        u->actionState = kStateWriteDeletedDataIdWaitMark;
        u->stepstate = kRVMUPD765StepWaitMark;
        rvmUpd765NewSearch(u);
        return 1;
      } else {
        u->C++;
        // Flush now handled by rvmDiskStep on write->read transition
        rvmUpd765Result(u,0);
      }
    } else {
      u->marka = mark;
      u->actionState = kStateWriteDeletedDataIdWaitMark;
      u->stepstate = kRVMUPD765StepWaitMark;
      rvmUpd765NewSearch(u);
      return 1;
    }
  }
  u->c--;
  u->a=u->data;

  return 0;
}

//Scan

static uint32_t rvmUpd765ScanEQIdWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanEQIdReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanEQIdReadData(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanEQDataWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanEQDataReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanEQDataScanData(rvmUpd765*,uint16_t);

static inline uint32_t rvmUpd765ScanEQIdWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
    u->actionState = kStateScanEQIdReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanEQIdReadMark(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateScanEQIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    if(v>=0xfe) {
        u->i=0; u->c=6;
  u->actionState = kStateScanEQIdReadData;
  u->stepstate = kRVMUPD765StepRead;

    } else {
        u->st1&=~kRVMUPD765NoData;
  u->marka = mark;
  u->stepstate = kRVMUPD765StepWaitMark;
  u->actionState = kStateScanEQIdWaitMark;

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanEQIdReadData(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateScanEQIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    u->buffer[u->i++]=v;
    if(u->i==u->c) {
        if(u->crc) {
    u->st1|=kRVMUPD765IDError;
  }

  u->marka=mark;
  u->stepstate=kRVMUPD765StepWaitMark;
  if(u->buffer[2]==u->R) {
    u->cr=(u->N)?sectorSize(u->N):u->DTL;
    u->c=((u->N)?sectorSize(u->N):sectorSize(u->buffer[3]))+3;
    u->actionState = kStateScanEQDataWaitMark;

  } else {
    u->actionState = kStateScanEQIdWaitMark;
  }

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanEQDataWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
    u->actionState = kStateScanEQDataReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanEQDataReadMark(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateScanEQDataWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    if(1) {
        if(v!=0xfb) {
    u->st2|=kRVMUPD765ControlMark;
    if(u->cmd & 0x20) { //SK
      u->cr=0; //Skip the data.
    } else {

    }
  } else {
    u->st1&=~kRVMUPD765NoData;
  }
  u->i=0;
  u->actionState = kStateScanEQDataScanData;
  u->stepstate = kRVMUPD765StepRead;
  if(u->cr) {
    u->status|=kRVMUPD765RQM|kRVMUPD765Exec;
    u->writestate = kRVMUPD765WriteData;
  }

    } else {

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanEQDataScanData(rvmUpd765 *u,uint16_t v) {
  if(u->c>1) u->crc=crc(u->crc,u->data);

  if(u->c==1) u->data=u->crc & 0xff;
  if(u->c==0) u->data=u->crc >> 8;

  if(u->cr>0) {
    if(u->status & kRVMUPD765RQM) { //overrun
      u->st1|=kRVMUPD765Overrun;
    }
    u->status|=kRVMUPD765RQM|kRVMUPD765Exec;

    u->cr--;
  } else {
    u->data=0;
  }
  u->c--;
  if(!u->c) {
    if(u->st2 & (kRVMUPD765ScanHit)) {
      rvmUpd765Result(u,0);
      return 0;
    }

    if((u->st2 & (kRVMUPD765ControlMark)) && !(u->cmd&0x20)) {
      rvmUpd765Result(u,0);
      return 0;
    }

    if(u->R>=u->EOT) {
      if(u->R==u->EOT) {
        if(u->cmd & 0x80) //MT
        {
          u->cmd&=0x7f;
          u->control^=0x2;
          u->R = 1;
          u->marka = mark;
          u->actionState = kStateScanEQIdWaitMark;
          u->stepstate = kRVMUPD765StepWaitMark;
          rvmUpd765NewSearch(u);
          u->st2|=kRVMUPD765ScanHit;
          u->st2&=~kRVMUPD765ScanNot;
          return 1;
        } else {
          u->C++;
          rvmUpd765Result(u,0);
          return 0;
        }
      } else {
        rvmUpd765Result(u,0);
        return 0;
      }
    } else {
      u->marka = mark;
      u->actionState = kStateScanEQIdWaitMark;
      u->stepstate = kRVMUPD765StepWaitMark;
      rvmUpd765NewSearch(u);
      u->R+=u->DTL;
      u->st2|=kRVMUPD765ScanHit;
      u->st2&=~kRVMUPD765ScanNot;
      return 1;
    }
  }
  if(u->cr && v!=u->data) {
    u->st2&=~kRVMUPD765ScanHit;
        u->st2|=kRVMUPD765ScanNot;
      }
  return 0;
}

static uint32_t rvmUpd765ScanLEIdWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanLEIdReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanLEIdReadData(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanLEDataWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanLEDataReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanLEDataScanData(rvmUpd765*,uint16_t);

static inline uint32_t rvmUpd765ScanLEIdWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
    u->actionState = kStateScanLEIdReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanLEIdReadMark(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateScanLEIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    if(v>=0xfe) {
        u->i=0; u->c=6;
  u->actionState = kStateScanLEIdReadData;
  u->stepstate = kRVMUPD765StepRead;

    } else {
        u->st1&=~kRVMUPD765NoData;
  u->marka = mark;
  u->stepstate = kRVMUPD765StepWaitMark;
  u->actionState = kStateScanLEIdWaitMark;

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanLEIdReadData(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateScanLEIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    u->buffer[u->i++]=v;
    if(u->i==u->c) {
        if(u->crc) {
    u->st1|=kRVMUPD765IDError;
  }

  u->marka=mark;
  u->stepstate=kRVMUPD765StepWaitMark;
  if(u->buffer[2]==u->R) {
    u->cr=(u->N)?sectorSize(u->N):u->DTL;
    u->c=((u->N)?sectorSize(u->N):sectorSize(u->buffer[3]))+3;
    u->actionState = kStateScanLEDataWaitMark;

  } else {
    u->actionState = kStateScanLEIdWaitMark;
  }

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanLEDataWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
    u->actionState = kStateScanLEDataReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanLEDataReadMark(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateScanLEDataWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    if(1) {
        if(v!=0xfb) {
    u->st2|=kRVMUPD765ControlMark;
    if(u->cmd & 0x20) { //SK
      u->cr=0; //Skip the data.
    } else {

    }
  } else {
    u->st1&=~kRVMUPD765NoData;
  }
  u->i=0;
  u->actionState = kStateScanLEDataScanData;
  u->stepstate = kRVMUPD765StepRead;
  if(u->cr) {
    u->status|=kRVMUPD765RQM|kRVMUPD765Exec;
    u->writestate = kRVMUPD765WriteData;
  }

    } else {

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanLEDataScanData(rvmUpd765 *u,uint16_t v) {
  if(u->c>1) u->crc=crc(u->crc,u->data);

  if(u->c==1) u->data=u->crc & 0xff;
  if(u->c==0) u->data=u->crc >> 8;

  if(u->cr>0) {
    if(u->status & kRVMUPD765RQM) { //overrun
      u->st1|=kRVMUPD765Overrun;
    }
    u->status|=kRVMUPD765RQM|kRVMUPD765Exec;

    u->cr--;
  } else {
    u->data=0;
  }
  u->c--;
  if(!u->c) {
    if(u->st2 & (kRVMUPD765ScanHit)) {
      rvmUpd765Result(u,0);
      return 0;
    }

    if((u->st2 & (kRVMUPD765ControlMark)) && !(u->cmd&0x20)) {
      rvmUpd765Result(u,0);
      return 0;
    }

    if(u->R>=u->EOT) {
      if(u->R==u->EOT) {
        if(u->cmd & 0x80) //MT
        {
          u->cmd&=0x7f;
          u->control^=0x2;
          u->R = 1;
          u->marka = mark;
          u->actionState = kStateScanLEIdWaitMark;
          u->stepstate = kRVMUPD765StepWaitMark;
          rvmUpd765NewSearch(u);
          u->st2|=kRVMUPD765ScanHit;
          u->st2&=~kRVMUPD765ScanNot;
          return 1;
        } else {
          u->C++;
          rvmUpd765Result(u,0);
          return 0;
        }
      } else {
        rvmUpd765Result(u,0);
        return 0;
      }
    } else {
      u->marka = mark;
      u->actionState = kStateScanLEIdWaitMark;
      u->stepstate = kRVMUPD765StepWaitMark;
      rvmUpd765NewSearch(u);
      u->R+=u->DTL;
      u->st2|=kRVMUPD765ScanHit;
      u->st2&=~kRVMUPD765ScanNot;
      return 1;
    }
  }
  if(u->cr && v!=u->data) {
    u->st2&=~kRVMUPD765ScanHit;
        if(!(v<u->data)) {
        u->st2|=kRVMUPD765ScanNot;
        }
      }
  return 0;
}

static uint32_t rvmUpd765ScanGEIdWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanGEIdReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanGEIdReadData(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanGEDataWaitMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanGEDataReadMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765ScanGEDataScanData(rvmUpd765*,uint16_t);

static inline uint32_t rvmUpd765ScanGEIdWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
    u->actionState = kStateScanGEIdReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanGEIdReadMark(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateScanGEIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    if(v>=0xfe) {
        u->i=0; u->c=6;
  u->actionState = kStateScanGEIdReadData;
  u->stepstate = kRVMUPD765StepRead;

    } else {
        u->st1&=~kRVMUPD765NoData;
  u->marka = mark;
  u->stepstate = kRVMUPD765StepWaitMark;
  u->actionState = kStateScanGEIdWaitMark;

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanGEIdReadData(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateScanGEIdWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    u->buffer[u->i++]=v;
    if(u->i==u->c) {
        if(u->crc) {
    u->st1|=kRVMUPD765IDError;
  }

  u->marka=mark;
  u->stepstate=kRVMUPD765StepWaitMark;
  if(u->buffer[2]==u->R) {
    u->cr=(u->N)?sectorSize(u->N):u->DTL;
    u->c=((u->N)?sectorSize(u->N):sectorSize(u->buffer[3]))+3;
    u->actionState = kStateScanGEDataWaitMark;

  } else {
    u->actionState = kStateScanGEIdWaitMark;
  }

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanGEDataWaitMark(rvmUpd765 *u,uint16_t v) {
    if(v) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {

    }
  } else {
    u->actionState = kStateScanGEDataReadMark;
    u->stepstate=kRVMUPD765StepRead;
    u->crc=CRC_AFTER_SYNC;
    u->e=0;

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanGEDataReadMark(rvmUpd765 *u,uint16_t v) {
    if(v>0xff) {
    if(!--u->buffer[0xf]) {
      u->st0|=0x40;
      //FIXME: Si se quita esto no va discology pero se quito por algo (posiblemente del +3)
      return rvmUpd765Result(u,v);
    } else {
          u->marka=mark;
    u->actionState = kStateScanGEDataWaitMark;
    u->stepstate=kRVMUPD765StepWaitMark;

    }
  } else {
        u->crc=crc(u->crc,v);
    if(1) {
        if(v!=0xfb) {
    u->st2|=kRVMUPD765ControlMark;
    if(u->cmd & 0x20) { //SK
      u->cr=0; //Skip the data.
    } else {

    }
  } else {
    u->st1&=~kRVMUPD765NoData;
  }
  u->i=0;
  u->actionState = kStateScanGEDataScanData;
  u->stepstate = kRVMUPD765StepRead;
  if(u->cr) {
    u->status|=kRVMUPD765RQM|kRVMUPD765Exec;
    u->writestate = kRVMUPD765WriteData;
  }

    } else {

    }

  }

  return 0;

}
static inline uint32_t rvmUpd765ScanGEDataScanData(rvmUpd765 *u,uint16_t v) {
  if(u->c>1) u->crc=crc(u->crc,u->data);

  if(u->c==1) u->data=u->crc & 0xff;
  if(u->c==0) u->data=u->crc >> 8;

  if(u->cr>0) {
    if(u->status & kRVMUPD765RQM) { //overrun
      u->st1|=kRVMUPD765Overrun;
    }
    u->status|=kRVMUPD765RQM|kRVMUPD765Exec;

    u->cr--;
  } else {
    u->data=0;
  }
  u->c--;
  if(!u->c) {
    if(u->st2 & (kRVMUPD765ScanHit)) {
      rvmUpd765Result(u,0);
      return 0;
    }

    if((u->st2 & (kRVMUPD765ControlMark)) && !(u->cmd&0x20)) {
      rvmUpd765Result(u,0);
      return 0;
    }

    if(u->R>=u->EOT) {
      if(u->R==u->EOT) {
        if(u->cmd & 0x80) //MT
        {
          u->cmd&=0x7f;
          u->control^=0x2;
          u->R = 1;
          u->marka = mark;
          u->actionState = kStateScanGEIdWaitMark;
          u->stepstate = kRVMUPD765StepWaitMark;
          rvmUpd765NewSearch(u);
          u->st2|=kRVMUPD765ScanHit;
          u->st2&=~kRVMUPD765ScanNot;
          return 1;
        } else {
          u->C++;
          rvmUpd765Result(u,0);
          return 0;
        }
      } else {
        rvmUpd765Result(u,0);
        return 0;
      }
    } else {
      u->marka = mark;
      u->actionState = kStateScanGEIdWaitMark;
      u->stepstate = kRVMUPD765StepWaitMark;
      rvmUpd765NewSearch(u);
      u->R+=u->DTL;
      u->st2|=kRVMUPD765ScanHit;
      u->st2&=~kRVMUPD765ScanNot;
      return 1;
    }
  }
  if(u->cr && v!=u->data) {
    u->st2&=~kRVMUPD765ScanHit;
        if(!(v>u->data)) {
        u->st2|=kRVMUPD765ScanNot;
        }
      }
  return 0;
}

//Format
static uint32_t rvmUpd765FormatWaitIndex(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765FormatGap4Init(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765FormatIndexSync(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765FormatIndexMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765FormatGap1(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765FormatSectorSync(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765FormatSectorMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765FormatSectorHeader(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765FormatGap2b(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765FormatDataSync(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765FormatDataMark(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765FormatData(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765FormatGap3(rvmUpd765*,uint16_t);
static uint32_t rvmUpd765FormatGap4Final(rvmUpd765*,uint16_t);

const uint8_t cRvmIndexSync[]={0xa1,0xaa,0x18,0xa1,0x18,0xa1,0x18,0xa1};
const uint8_t cRvmSectorMark[]={0x46,0x88,0x46,0x88,0x46,0x88};
static inline uint32_t rvmUpd765FormatWaitIndex(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
      u->actionState = kStateFormatGap4Init;
  u->stepstate=kRVMUPD765StepWrite;
  u->c=80;
  u->e=0;
  return 0;

  }

  return 0;
}
static inline uint32_t rvmUpd765FormatGap4Init(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    rvmUpd765Result(u,0);
  } else {
        if(!--u->c) {
      u->actionState = kStateFormatIndexSync;
      u->c=13;
    }
    u->a=0x4e;
    return 0;

  }

  return 0;
}
static inline uint32_t rvmUpd765FormatIndexSync(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    rvmUpd765Result(u,0);
  } else {
      if(!--u->c) {
    u->actionState = kStateFormatIndexMark;
    u->c=8;
    u->stepstate=kRVMUPD765StepWriteRaw;
    u->e=0;
    return 1;
  } else {
    u->a=0x0;
    return 0;
  }

  }

  return 0;
}
static inline uint32_t rvmUpd765FormatIndexMark(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    rvmUpd765Result(u,0);
  } else {
      if(!u->c--) {
    u->actionState = kStateFormatGap1;
    u->stepstate=kRVMUPD765StepWrite;
    u->c=50;
    return 1;
  }
  u->a=cRvmIndexSync[u->c];
  return 0;

  }

  return 0;
}
static inline uint32_t rvmUpd765FormatGap1(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    rvmUpd765Result(u,0);
  } else {
        if(!--u->c) {
      u->actionState = kStateFormatSectorSync;
      u->c=13;
    }
    u->a=0x4e;
    return 0;

  }

  return 0;
}
static inline uint32_t rvmUpd765FormatSectorSync(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    rvmUpd765Result(u,0);
  } else {
      if(!--u->c) {
    u->actionState = kStateFormatSectorMark;
    u->c=6;
    u->stepstate=kRVMUPD765StepWriteRaw;
    u->e=0;
    return 1;
  } else {
    u->a=0x0;
    return 0;
  }

  }

  return 0;
}
static inline uint32_t rvmUpd765FormatSectorMark(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    rvmUpd765Result(u,0);
  } else {
      if(!u->c--) {
    u->actionState = kStateFormatSectorHeader;
    u->stepstate=kRVMUPD765StepWrite;
    u->writestate=kRVMUPD765WriteData;
    u->c=7;
    u->a=0xfe;
    u->crc=CRC_AFTER_SYNC;

    return 1;
  }
  u->a=cRvmSectorMark[u->c];
  return 0;

  }

  return 0;
}
static inline uint32_t rvmUpd765FormatSectorHeader(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    rvmUpd765Result(u,0);
  } else {
      if(!u->c--) {
    u->actionState = kStateFormatGap2b;
    u->writestate=kRVMUPD765WriteIdle;
    u->c=22;
    u->a=0x4e;
    return 1;
  }
  if(u->c>2) u->status|=kRVMUPD765RQM|kRVMUPD765Exec;
  if(u->c==6) {
    u->a=0xfe;
    u->crc=crc(u->crc,0xfe);
    return 0;
  }
  if(u->c>1) {
    u->crc=crc(u->crc,u->data);
    if(u->c==5) u->C=u->data;
    if(u->c==4) u->H=u->data;
    if(u->c==3) u->R=u->data+1;
    if(u->c==2) u->N=u->data;
  }
  if(u->c==0) {
    u->data=u->crc & 0xff;
  }
  if(u->c==1) u->data=u->crc >> 8;
  u->a=u->data;
  return 0;

  }

  return 0;
}
static inline uint32_t rvmUpd765FormatGap2b(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    rvmUpd765Result(u,0);
  } else {
        if(!--u->c) {
      u->actionState = kStateFormatDataSync;
      u->c=13;
    }
    u->a=0x4e;
    return 0;

  }

  return 0;
}
static inline uint32_t rvmUpd765FormatDataSync(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    rvmUpd765Result(u,0);
  } else {
      if(!--u->c) {
    u->actionState = kStateFormatDataMark;
    u->c=6;
    u->stepstate=kRVMUPD765StepWriteRaw;
    u->e=0;
    return 1;
  } else {
    u->a=0x0;
    return 0;
  }

  }

  return 0;
}
static inline uint32_t rvmUpd765FormatDataMark(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    rvmUpd765Result(u,0);
  } else {
      if(!u->c--) {
    u->actionState = kStateFormatData;
    u->stepstate=kRVMUPD765StepWrite;
    u->c=sectorSize(u->buffer[1])+3;
    u->cr=u->c-1;
    u->crc=CRC_AFTER_SYNC;

    return 1;
  }
  u->a=cRvmSectorMark[u->c];
  return 0;

  }

  return 0;
}
static inline uint32_t rvmUpd765FormatData(rvmUpd765 *u,uint16_t v) {
    if(!u->c--) {
    u->actionState = kStateFormatGap3;
    u->c=u->buffer[3];
    u->a=0x4e;
  }
  if(u->cr==u->c) {
    u->a=0xfb;
    u->crc=crc(u->crc,0xfb);
    return 0;
  }
  if(u->c>1) {
    u->crc=crc(u->crc,u->buffer[4]); //Filler byte
    u->a=u->buffer[4];
  }
  if(u->c==0) u->a=u->crc & 0xff;
  if(u->c==1) u->a=u->crc >> 8;
  return 0;

  return 0;
}
static inline uint32_t rvmUpd765FormatGap3(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    // Flush now handled by rvmDiskStep on write->read transition
    rvmUpd765Result(u,0);
  } else {
      if(!--u->c) {
    if(!--u->buffer[2]) {
      u->actionState = kStateFormatGap4Final;
    } else {
      u->c=12;
      u->actionState = kStateFormatSectorSync;
    }
    u->a=0x4e;
  }

  return 0;

  }

  return 0;
}
static inline uint32_t rvmUpd765FormatGap4Final(rvmUpd765 *u,uint16_t v) {
  if(v>0xff) {
    // Flush now handled by rvmDiskStep on write->read transition
    rvmUpd765Result(u,0);
  } else {
      u->a=0x4e;
  return 0;

  }

  return 0;
}

//Seek / Recalibrate
static inline uint32_t rvmUPD765SeekAction(rvmUpd765 *u,uint16_t v) {
  if(u->trackI[v]<u->trackD[v]) {
    rvmDisk* disk=u->disk[v & 0x1];
    disk->t=disk->t<(uint32_t)(disk->tracks-1)?disk->t+1:disk->tracks-1;
    disk->actual=disk->index + disk->t;
    rvmDiskStep(disk,0);
    u->trackI[v]++;
    u->seekDelay=u->srt;
    return kRVMDiskControlSeekUp;
  } else if(u->trackI[v]>u->trackD[v]) {
    rvmDisk* disk=u->disk[v & 0x1];
    disk->t=disk->t?disk->t-1:0; // Down
    disk->actual=disk->index + disk->t;
    rvmDiskStep(disk,0);
    u->trackI[v]--;
    u->seekDelay=u->srt;
    return kRVMDiskControlSeekDown;
  } else {
    u->lastPCN=u->trackD[v];
    u->st0 |= kRVMUPD765SeekEnd |  kRVMUPD765NormalTermination;
    u->status &= ~(1 << v);
    u->control &= ~(0x10 << v);
    u->control |= kRVMUPD765Irq;
    u->actionState = kStateIdle;
    return 0;
  }

}

static inline uint32_t rvmUPD765RecalibrateAction(rvmUpd765 *u, uint16_t v) {
  rvmDisk* disk=u->disk[v & 0x1];
  if(!disk->t) {
    u->st0 |= kRVMUPD765SeekEnd | kRVMUPD765NormalTermination;
    u->status&=~(1<<v);
    u->control&=~(0x10<<v);
    u->control|=kRVMUPD765Irq;
    u->lastPCN=0;
    u->trackI[v] = 0;
  }
  else if (!u->trackI[v]) {
    u->st0 |= kRVMUPD765SeekEnd | kRVMUPD765EquipamentCheck | kRVMUPD765AnormalTermination;
    u->status &= ~(1 << v);
    u->control &= ~(0x10 << v);
    u->control |= kRVMUPD765Irq;
    u->trackI[v] = 0;
    u->actionState = kStateIdle;
  } else {
    disk->t=disk->t?disk->t-1:0; // Down
    disk->actual=disk->index+disk->t;
    rvmDiskStep(disk,0);
    u->trackI[v]--;
    u->seekDelay=u->srt;
  }
  return 0;
}

// The drive times SPECIFY sets, none in fast mode
static void rvmUpd765Times(rvmUpd765 *u) {
  if (u->fast) {
    u->hut = u->srt = u->hlt = 0;
  } else {
    u->hut = (u->spec[0] & 0xf) * 32 * UPD765HEADSTEPTIMES; //en T
    u->srt = (16 - (u->spec[0] >> 4)) * UPD765HEADSTEPTIMES;
    u->hlt = ( 2 + (u->spec[1] >> 1) * 2) * UPD765HEADSTEPTIMES;
  }
}

void rvmUpd765SetFast(rvmUpd765 *u, uint8_t fast) {
  u->fast = fast;
  rvmUpd765Times(u);
}

// Fast mode: where the search starting now would end, the disk is turned to at once
static void rvmUpd765FastSearch(rvmUpd765 *u) {
  rvmDisk *disk = u->disk[u->st0 & 0x1];
  if (!disk || !disk->actual) return;

  if (u->stepstate == kRVMUPD765StepWaitIndex) {
    // READ TRACK, FORMAT: the index hole comes next
    disk->i = disk->actual->size ? disk->actual->size : 12498;
    disk->sh = 0;
    disk->id = 0;
    return;
  }

  switch (u->actionState) {
    case kStateReadDataIdWaitMark: case kStateReadDeletedDataIdWaitMark:
    case kStateWriteDataIdWaitMark: case kStateWriteDeletedDataIdWaitMark:
    case kStateScanEQIdWaitMark: case kStateScanLEIdWaitMark: case kStateScanGEIdWaitMark:
      break;
    default:
      return;  // READ ID and READ TRACK take what comes
  }

  // Just before the sync of the next ID of this sector. Not on the track: the search
  // runs, and fails, at the real pace
  uint32_t pos = rvmDiskFindID(disk, (u->st0 >> 2) & 0x1, u->R);
  if (pos == 0xffffffff) return;
  disk->i = pos >= 5 ? pos - 5 : 0xffffffff;  // Two bytes of the sync zeros first
  disk->sh = 0;
  disk->id = 0;
  u->marka = mark;
}

//Write data
UPD765_REM_HOT void rvmUpd765WriteData(rvmUpd765 *u,uint8_t v) {
  switch(u->writestate) {
    case kRVMUPD765WriteCommand: {
      u->cmd=v;

      if((v & 0x1f)==0x8 && (u->control & (kRVMUPD765Irq|kRVMUPD765IrqReady))) { //Sense
        u->buffer[0]=(u->control & kRVMUPD765IrqReady)?u->st0|0xc0:u->st0;
        u->buffer[1]=u->lastPCN;
        u->c=2;
        u->i=0;
        u->writestate=kRVMUPD765WriteIdle;
        u->readstate=kRVMUPD765Result;
        u->control&=~(kRVMUPD765Irq|kRVMUPD765IrqReady);
        u->status=(u->status & 0xf) |kRVMUPD765RQM |kRVMUPD765DIO|kRVMUPD765Busy;
        return;
      }

      if((u->status & 0xf) && ((v&0x1f)!=kRVMUPD765CommandRecalibrate && (v&0x1f)!=kRVMUPD765CommandSeek)) v=0xff;

      switch(v&0x1f) {
        case kRVMUPD765CommandWriteData:
        case kRVMUPD765CommandWriteDeletedData:
        case kRVMUPD765CommandReadDeletedData:
        case kRVMUPD765CommandReadData:
        case kRVMUPD765CommandReadTrack:
        case kRVMUPD765CommandScanEQ:
        case kRVMUPD765CommandScanLE:
        case kRVMUPD765CommandScanGE:
          u->c=8;
          u->i=0;
          u->writestate=kRVMUPD765WriteArgs;
          u->status|=kRVMUPD765Busy;
          break;
        case kRVMUPD765CommandFormat:
          u->c=5;
          u->i=0;
          u->writestate=kRVMUPD765WriteArgs;
          u->status|=kRVMUPD765Busy;
          break;
        case kRVMUPD765CommandRecalibrate:
          if(u->cmd!=kRVMUPD765CommandRecalibrate) goto invalid;
        case kRVMUPD765CommandReadID:
        case kRVMUPD765CommandSenseStatus:
          u->c=1;
          u->i=0;
          u->writestate=kRVMUPD765WriteArgs;
          u->status|=kRVMUPD765Busy;
          break;
        case kRVMUPD765CommandSeek:
          if(u->cmd!=kRVMUPD765CommandSeek) goto invalid;
        case kRVMUPD765CommandSpecify: {
          u->c=2;
          u->i=0;
          u->writestate=kRVMUPD765WriteArgs;
          u->status|=kRVMUPD765Busy;
          break;
        }
        default:
        invalid:
          u->buffer[0]=0x80;
          u->i=0;
          u->c=1;
          u->readstate=kRVMUPD765Result;
          u->writestate=kRVMUPD765WriteIdle;
          u->status=(u->status & 0xf) |kRVMUPD765RQM |kRVMUPD765DIO|kRVMUPD765Busy;
          break;
      }
      break;
    }

    //read arguments
    case kRVMUPD765WriteArgs: {
      u->buffer[u->i++]=v;
      if(u->i==u->c) {
        u->status&=~kRVMUPD765Busy;
        switch(u->cmd & 0x1f) {
          case kRVMUPD765CommandSpecify: {
            u->spec[0] = u->buffer[0];
            u->spec[1] = u->buffer[1];
            rvmUpd765Times(u);
            u->writestate=kRVMUPD765WriteCommand;
            break;
          }

          case kRVMUPD765CommandSenseStatus: {

            uint8_t driveNum = u->buffer[0] & 0x1;
            uint8_t power = ((u->power >> driveNum) & 0x1) << 5;
            power = (u->control & kRVMUPD765Motor) ? power : 0;

            uint8_t wp = 0;
            // Solo miramos Write Protect si hay disco
            if (u->disk[driveNum]) {
                wp = u->disk[driveNum]->wp << 6;
            } else if (u->readyNeedsDisk && ((u->power >> driveNum) & 0x1)) {
                // A CPC drive with no disk gives write protect (its sensor sees the 3" hole open).
                // CP/M Plus counts drive B by READY or WP: without it, an empty B is not there
                wp = kRVMUPD765WriteProtectS;
            }

            // The +3 needs READY with the motor on, disk or not, to know the drive is there.
            // The CPC's drives give it only with a disk in: AMSDOS says "disc missing" by it
            uint8_t ready = (u->readyNeedsDisk && !u->disk[driveNum]) ? 0 : power;

            u->buffer[0] = (u->buffer[0] & 0x7) | ready | wp | 0x8;
            u->i = 0;
            u->c = 1;
            u->readstate = kRVMUPD765Result;
            u->stepstate = kRVMUPD765StepIdle;
            u->status = (u->status & 0xf) | kRVMUPD765Busy | kRVMUPD765DIO | kRVMUPD765RQM;
            u->actionState = kStateIdle;
            break;

          }

          case kRVMUPD765CommandSeek: {
            uint8_t power=((u->power>>(u->buffer[0] & 0x1)) & 0x1);
            power=(u->control&kRVMUPD765Motor)?power:0;
            uint32_t d=u->buffer[0] & 0x1;

            if(!u->disk[d] || !power) {
              //No disc - generate interrupt with error, Seek/Recalibrate don't use result phase
              u->st0 = d | kRVMUPD765SeekEnd | kRVMUPD765AnormalTermination | kRVMUPD765NotReady;
              u->control |= kRVMUPD765Irq;
              u->writestate = kRVMUPD765WriteCommand;
              u->status = (u->status & 0xf) | kRVMUPD765RQM;
              u->actionState = kStateIdle;
              break;
            }
            u->trackD[d]=u->buffer[1];

            u->control|=0x10<<d;
            u->status=(u->status & 0xf) | (1<<d) | kRVMUPD765RQM;
            u->st0=d;
            u->actionState = kStateSeekAction;
            u->writestate=kRVMUPD765WriteCommand;
            break;
          }

          case kRVMUPD765CommandRecalibrate: {
            uint8_t power=((u->power>>(u->buffer[0] & 0x1)) & 0x1);
            power=(u->control&kRVMUPD765Motor)?power:0;
            uint32_t d=u->buffer[0] & 0x1;

            if(!u->disk[d] || !power) {
              //No disc - generate interrupt with error, Seek/Recalibrate don't use result phase
              u->st0 = d | kRVMUPD765SeekEnd | kRVMUPD765AnormalTermination | kRVMUPD765NotReady;
              u->control |= kRVMUPD765Irq;
              u->writestate = kRVMUPD765WriteCommand;
              u->status = (u->status & 0xf) | kRVMUPD765RQM;
              u->actionState = kStateIdle;
              break;
            }

            u->trackI[d]=77;
            u->trackD[d]=0;
            u->control|=0x10<<d;
            u->status=(u->status & 0xf) | (1<<d) | kRVMUPD765RQM;
            u->st0=d;
            u->actionState = kStateRecalibrateAction;
            u->writestate=kRVMUPD765WriteCommand;
            break;
          }

          case kRVMUPD765CommandReadDeletedData:
          case kRVMUPD765CommandReadData: {
            uint8_t power=((u->power>>(u->buffer[0] & 0x1)) & 0x1);
            power=(u->control&kRVMUPD765Motor)?power:0;

            if(!u->disk[u->buffer[0] & 0x1] || !power) { // The drive asked for, not the last command's
              //No disc
              u->st0|=kRVMUPD765AnormalTermination|kRVMUPD765NotReady;
              rvmUpd765Result(u,0);
              break;
            }
            u->actionState = ((u->cmd & 0x1f)==kRVMUPD765CommandReadData)?kStateReadDataIdWaitMark:kStateReadDeletedDataIdWaitMark;
            u->C=u->buffer[1];
            u->H=u->buffer[2];
            u->R=u->buffer[3];
            u->N=u->buffer[4];
            u->EOT=u->buffer[5];
            u->GPL=u->buffer[6];
            u->DTL=u->buffer[7];

            u->writestate=kRVMUPD765WriteCommand;
            u->marka = mark;
            u->stepstate=kRVMUPD765StepWaitMark;
            u->st0=(u->buffer[0x0] & 0x7);
            u->st1=0;
            u->st1=kRVMUPD765MissingAddress|kRVMUPD765NoData;
            u->st2=0;

            if(!(u->control & kRVMUPD765Head)) {
              u->headT=u->hut;
            } else {
              u->headT=0;
            }
            rvmUpd765NewSearch(u); //repeat count
            u->status=(u->status & 0xf) | kRVMUPD765Busy | /*kRVMUPD765Exec |*/ kRVMUPD765DIO;
            break;
          }

          case kRVMUPD765CommandReadTrack: {
            uint8_t power=((u->power>>(u->buffer[0] & 0x1)) & 0x1);
            power=(u->control&kRVMUPD765Motor)?power:0;

            if(!u->disk[u->buffer[0] & 0x1] || !power) { // The drive asked for, not the last command's
              //No disc
              u->st0|=kRVMUPD765AnormalTermination|kRVMUPD765NotReady;
              rvmUpd765Result(u,0);
              break;
            }
            u->actionState = kStateTrackWaitIndex;
            u->C=u->buffer[1];
            u->H=u->buffer[2];
            u->R=u->buffer[3];
            u->N=u->buffer[4];
            u->EOT=u->buffer[5];
            u->GPL=u->buffer[6];
            u->DTL=u->buffer[7];

            u->writestate=kRVMUPD765WriteCommand;
            u->marka = mark;
            u->stepstate=kRVMUPD765StepWaitIndex;  // Wait for index pulse to start reading track
            u->st0=(u->buffer[0x0] & 0x7);
            u->st1=0;
            u->st1=kRVMUPD765MissingAddress;
            u->st2=0;

            // For READ TRACK (based on working Delphi implementation):
            // buffer[0xe] = sector_read_track counter (starts at 0, increments after each sector)
            // buffer[0xd] = EOT (how many sectors to read total)
            // READ TRACK reads ALL sectors sequentially from the first one, NOT skipping to R
            u->buffer[0xe] = 0;  // sector_read_track starts at 0
            u->buffer[0xd] = u->EOT;  // Total sectors to read

            if(!(u->control & kRVMUPD765Head)) {
              u->headT=u->hut;
            } else {
              u->headT=0;
            }
            rvmUpd765NewSearch(u); //repeat count - need at least 2 rotations for READ TRACK
            u->status=(u->status & 0xf) | kRVMUPD765Busy | /*kRVMUPD765Exec |*/ kRVMUPD765DIO;
            break;
          }

          case kRVMUPD765CommandScanEQ:
          case kRVMUPD765CommandScanLE:
          case kRVMUPD765CommandScanGE: {
            uint8_t power=((u->power>>(u->buffer[0] & 0x1)) & 0x1);
            power=(u->control&kRVMUPD765Motor)?power:0;

            if(!u->disk[u->buffer[0] & 0x1] || !power) { // The drive asked for, not the last command's
              //No disc
              u->st0|=kRVMUPD765AnormalTermination|kRVMUPD765NotReady;
              rvmUpd765Result(u,0);
              break;
            }

            u->actionState = ((u->cmd & 0x1f)==kRVMUPD765CommandReadData)?kStateReadDataIdWaitMark:kStateReadDeletedDataIdWaitMark;
            switch(u->cmd & 0x1f) {
              case kRVMUPD765CommandScanEQ:
                u->actionState = kStateScanEQIdWaitMark;
                break;
              case kRVMUPD765CommandScanLE:
                u->actionState = kStateScanLEIdWaitMark;
                break;
              case kRVMUPD765CommandScanGE:
                u->actionState = kStateScanGEIdWaitMark;
                break;
            }
            u->C=u->buffer[1];
            u->H=u->buffer[2];
            u->R=u->buffer[3];
            u->N=u->buffer[4];
            u->EOT=u->buffer[5];
            u->GPL=u->buffer[6];
            u->DTL=u->buffer[7];

            u->writestate=kRVMUPD765WriteCommand;
            u->marka = mark;
            u->stepstate=kRVMUPD765StepWaitMark;
            u->st0=(u->buffer[0x0] & 0x7);
            u->st1=0;
            u->st2=kRVMUPD765ScanHit;

            if(!(u->control & kRVMUPD765Head)) {
              u->headT=u->hut;
            } else {
              u->headT=0;
            }
            rvmUpd765NewSearch(u); //repeat count
            u->status=(u->status & 0xf) | kRVMUPD765Busy | /*kRVMUPD765Exec |*/ kRVMUPD765DIO;
            break;
          }

          case kRVMUPD765CommandWriteDeletedData:
          case kRVMUPD765CommandWriteData: {
            uint8_t power=((u->power>>(u->buffer[0] & 0x1)) & 0x1);
            power=(u->control&kRVMUPD765Motor)?power:0;
            if(!u->disk[u->buffer[0] & 0x1] || !power) { // The drive asked for, not the last command's
              //No disc
              u->st0|=kRVMUPD765AnormalTermination|kRVMUPD765NotReady;
              rvmUpd765Result(u,0);
              break;
            }
            if(u->disk[u->buffer[0] & 0x1]->wp) {
              u->st0=0x40|(u->buffer[0] & 0x3);
              u->st1=0x2;
              u->st2=0;
              rvmUpd765Result(u,0);
              break;
            }
            u->actionState = ((u->cmd & 0x1f)==kRVMUPD765CommandWriteData)?kStateWriteDataIdWaitMark:kStateWriteDeletedDataIdWaitMark;
            u->C=u->buffer[1];
            u->H=u->buffer[2];
            u->R=u->buffer[3];
            u->N=u->buffer[4];
            u->EOT=u->buffer[5];
            u->GPL=u->buffer[6];
            u->DTL=u->buffer[7];
            u->writestate=kRVMUPD765WriteCommand;
            u->marka = mark;
            u->stepstate=kRVMUPD765StepWaitMark;
            u->st0=(u->buffer[0x0] & 0x7);
            u->st1=kRVMUPD765MissingAddress;
            u->st2=0;

            if(!(u->control & kRVMUPD765Head)) {
              u->headT=u->hut;
            } else {
              u->headT=0;
            }
            rvmUpd765NewSearch(u); //repeat count
            u->status=(u->status & 0xf) | kRVMUPD765Busy | /*kRVMUPD765Exec |*/ kRVMUPD765DIO;
            break;
          }

          case kRVMUPD765CommandReadID: {
            u->actionState = kStateReadIdWaitMark;
            rvmUpd765NewSearch(u); //repeat count

            u->st0=(u->buffer[0x0] & 0x7);
            u->st2=u->C=u->H=u->R=u->N=0;
            u->st1=kRVMUPD765MissingAddress;
            u->status=(u->status & 0xf) | kRVMUPD765Busy /*| kRVMUPD765Exec*/;

            uint8_t power=((u->power>>(u->buffer[0] & 0x1)) & 0x1);
            power=(u->control&kRVMUPD765Motor)?power:0;

            if(!u->disk[u->buffer[0] & 0x1] || !power) { // The drive asked for, not the last command's
              //No disc
              u->st0|=kRVMUPD765AnormalTermination|kRVMUPD765NotReady;
              rvmUpd765Result(u,0);
              break;
            }
            if(!(u->control & kRVMUPD765Head)) {
              u->headT=u->hut;
            } else {
              u->headT=0;
            }
            u->marka = mark;
            u->stepstate=kRVMUPD765StepWaitMark;
            u->writestate=kRVMUPD765WriteIdle;
            break;
          }

          case kRVMUPD765CommandFormat: {
            uint8_t power=((u->power>>(u->buffer[0] & 0x1)) & 0x1);
            power=(u->control&kRVMUPD765Motor)?power:0;

            if(!u->disk[u->buffer[0] & 0x1] || !power) { // The drive asked for, not the last command's
              //No disc
              u->st0|=kRVMUPD765AnormalTermination|kRVMUPD765NotReady;
              rvmUpd765Result(u,0);
              break;
            }

            if(u->disk[u->buffer[0] & 0x1]->wp) {
              u->st0=0x40|(u->buffer[0] & 0x3);
              u->st1=0x2;
              u->st2=0;
              rvmUpd765Result(u,0);
              break;
            }

            // The GAP3 and filler of this FORMAT, for the Track-Info of the track in the file
            {
              rvmDisk *fd = u->disk[u->buffer[0] & 0x1];
              if (fd->trackMeta && fd->t < fd->tracks) {
                rvmTrackSideMeta *m = &fd->trackMeta[fd->t].sides[(u->buffer[0] >> 2) & 0x1];
                m->gap3 = u->buffer[3];
                m->filler = u->buffer[4];
              }
            }

            u->st0=(u->buffer[0x0] & 0x7);
            u->st1=u->st2=0;
            u->status=(u->status & 0xf) | kRVMUPD765Busy /*| kRVMUPD765Exec*/;
            u->actionState = kStateFormatWaitIndex;
            u->stepstate=kRVMUPD765StepWaitIndex;
            u->writestate=kRVMUPD765WriteIdle;
            u->c=0;
            if (u->fast) rvmUpd765FastSearch(u);

            if(!(u->control & kRVMUPD765Head)) {
              u->headT=u->hut;
            } else {
              u->headT=0;
            }
          }
        }
      }
      break;
    }

    case kRVMUPD765WriteData: {
      if(u->status & kRVMUPD765RQM) {
        u->status&=~kRVMUPD765RQM;
        u->data=v;
      } //else printf("underrun!!\n");
      break;
    }
    default:
      return;
  }
}

// init:

void rvmUpd765InsertDisk(rvmUpd765 *u,rvmDisk *d,uint8_t unit) {

  if(d) {

    d->t=u->lastPCN;
    d->actual=d->index+d->t;

  } else {

    rvmDisk *p=u->disk[unit];

    if(p) {
      u->lastPCN=p->t;

      // A command working on this drive ends as the drive stops being ready, as on
      // the real FDC. Left running, it would go on turning a disk that is gone.
      // Seek and recalibrate see the missing disk themselves (rvmUpd765Exec)
      if (u->actionState != kStateIdle && u->actionState != kStateSeekAction &&
          u->actionState != kStateRecalibrateAction && (u->st0 & 0x1) == unit) {
        u->st0 |= kRVMUPD765AnormalTermination | kRVMUPD765NotReady;
        rvmUpd765Result(u,0);
      }
    }

  }

  u->control |= kRVMUPD765IrqReady;
  u->disk[unit]=d;

}

// Despachador central de estados (Sustituye a los punteros de función)
static UPD765_REM_COLD uint32_t rvmUpd765RunState(rvmUpd765 *u, uint16_t v) {
    switch (u->actionState) {
        case kStateIdle: return 0;

        case kStateResult: return rvmUpd765Result(u, v);

        // READ ID
        case kStateReadIdWaitMark: return rvmUpd765ReadIdWaitMark(u, v);
        case kStateReadIdReadMark: return rvmUpd765ReadIdReadMark(u, v);
        case kStateReadIdReadData: return rvmUpd765ReadIdReadData(u, v);

        // READ DATA
        case kStateReadDataIdWaitMark:   return rvmUpd765ReadDataIdWaitMark(u, v);
        case kStateReadDataIdReadMark:   return rvmUpd765ReadDataIdReadMark(u, v);
        case kStateReadDataIdReadData:   return rvmUpd765ReadDataIdReadData(u, v);
        case kStateReadDataDataWaitMark: return rvmUpd765ReadDataDataWaitMark(u, v);
        case kStateReadDataDataReadMark: return rvmUpd765ReadDataDataReadMark(u, v);
        case kStateReadDataDataReadData: return rvmUpd765ReadDataDataReadData(u, v);

        // READ DELETED DATA
        case kStateReadDeletedDataIdWaitMark:   return rvmUpd765ReadDeletedDataIdWaitMark(u, v);
        case kStateReadDeletedDataIdReadMark:   return rvmUpd765ReadDeletedDataIdReadMark(u, v);
        case kStateReadDeletedDataIdReadData:   return rvmUpd765ReadDeletedDataIdReadData(u, v);
        case kStateReadDeletedDataDataWaitMark: return rvmUpd765ReadDeletedDataDataWaitMark(u, v);
        case kStateReadDeletedDataDataReadMark: return rvmUpd765ReadDeletedDataDataReadMark(u, v);
        case kStateReadDeletedDataDataReadData: return rvmUpd765ReadDeletedDataDataReadData(u, v);

        // READ TRACK
        case kStateTrackWaitIndex:      return rvmUpd765TrackWaitIndex(u, v);
        case kStateTrackIdWaitMark:     return rvmUpd765TrackIdWaitMark(u, v);
        case kStateTrackIdReadMark:     return rvmUpd765TrackIdReadMark(u, v);
        case kStateTrackIdReadData:     return rvmUpd765TrackIdReadData(u, v);
        case kStateTrackDataWaitMark:   return rvmUpd765TrackDataWaitMark(u, v);
        case kStateTrackDataReadMark:   return rvmUpd765TrackDataReadMark(u, v);
        case kStateTrackDataReadData:   return rvmUpd765TrackDataReadData(u, v);

        // WRITE DATA
        case kStateWriteDataIdWaitMark:    return rvmUpd765WriteDataIdWaitMark(u, v);
        case kStateWriteDataIdReadMark:    return rvmUpd765WriteDataIdReadMark(u, v);
        case kStateWriteDataIdReadData:    return rvmUpd765WriteDataIdReadData(u, v);
        case kStateWriteDataDataWaitMark:  return rvmUpd765WriteDataDataWaitMark(u, v);
        case kStateWriteDataDataWriteMark: return rvmUpd765WriteDataDataWriteMark(u, v);
        case kStateWriteDataDataWriteData: return rvmUpd765WriteDataDataWriteData(u, v);

        // WRITE DELETED DATA
        case kStateWriteDeletedDataIdWaitMark:    return rvmUpd765WriteDeletedDataIdWaitMark(u, v);
        case kStateWriteDeletedDataIdReadMark:    return rvmUpd765WriteDeletedDataIdReadMark(u, v);
        case kStateWriteDeletedDataIdReadData:    return rvmUpd765WriteDeletedDataIdReadData(u, v);
        case kStateWriteDeletedDataDataWaitMark:  return rvmUpd765WriteDeletedDataDataWaitMark(u, v);
        case kStateWriteDeletedDataDataWriteMark: return rvmUpd765WriteDeletedDataDataWriteMark(u, v);
        case kStateWriteDeletedDataDataWriteData: return rvmUpd765WriteDeletedDataDataWriteData(u, v);

        // SCAN
        case kStateScanEQIdWaitMark:   return rvmUpd765ScanEQIdWaitMark(u, v);
        case kStateScanEQIdReadMark:   return rvmUpd765ScanEQIdReadMark(u, v);
        case kStateScanEQIdReadData:   return rvmUpd765ScanEQIdReadData(u, v);
        case kStateScanEQDataWaitMark: return rvmUpd765ScanEQDataWaitMark(u, v);
        case kStateScanEQDataReadMark: return rvmUpd765ScanEQDataReadMark(u, v);
        case kStateScanEQDataScanData: return rvmUpd765ScanEQDataScanData(u, v);

        case kStateScanLEIdWaitMark:   return rvmUpd765ScanLEIdWaitMark(u, v);
        case kStateScanLEIdReadMark:   return rvmUpd765ScanLEIdReadMark(u, v);
        case kStateScanLEIdReadData:   return rvmUpd765ScanLEIdReadData(u, v);
        case kStateScanLEDataWaitMark: return rvmUpd765ScanLEDataWaitMark(u, v);
        case kStateScanLEDataReadMark: return rvmUpd765ScanLEDataReadMark(u, v);
        case kStateScanLEDataScanData: return rvmUpd765ScanLEDataScanData(u, v);

        case kStateScanGEIdWaitMark:   return rvmUpd765ScanGEIdWaitMark(u, v);
        case kStateScanGEIdReadMark:   return rvmUpd765ScanGEIdReadMark(u, v);
        case kStateScanGEIdReadData:   return rvmUpd765ScanGEIdReadData(u, v);
        case kStateScanGEDataWaitMark: return rvmUpd765ScanGEDataWaitMark(u, v);
        case kStateScanGEDataReadMark: return rvmUpd765ScanGEDataReadMark(u, v);
        case kStateScanGEDataScanData: return rvmUpd765ScanGEDataScanData(u, v);

        // FORMAT
        case kStateFormatWaitIndex:    return rvmUpd765FormatWaitIndex(u, v);
        case kStateFormatGap4Init:     return rvmUpd765FormatGap4Init(u, v);
        case kStateFormatIndexSync:    return rvmUpd765FormatIndexSync(u, v);
        case kStateFormatIndexMark:    return rvmUpd765FormatIndexMark(u, v);
        case kStateFormatGap1:         return rvmUpd765FormatGap1(u, v);
        case kStateFormatSectorSync:   return rvmUpd765FormatSectorSync(u, v);
        case kStateFormatSectorMark:   return rvmUpd765FormatSectorMark(u, v);
        case kStateFormatSectorHeader: return rvmUpd765FormatSectorHeader(u, v);
        case kStateFormatGap2b:        return rvmUpd765FormatGap2b(u, v);
        case kStateFormatDataSync:     return rvmUpd765FormatDataSync(u, v);
        case kStateFormatDataMark:     return rvmUpd765FormatDataMark(u, v);
        case kStateFormatData:         return rvmUpd765FormatData(u, v);
        case kStateFormatGap3:         return rvmUpd765FormatGap3(u, v);
        case kStateFormatGap4Final:    return rvmUpd765FormatGap4Final(u, v);

        // SEEK / RECALIBRATE
        case kStateSeekAction:        return rvmUPD765SeekAction(u, v);
        case kStateRecalibrateAction: return rvmUPD765RecalibrateAction(u, v);

        default: return 0;
    }
}

//For each disk step
UPD765_REM_HOT uint32_t rvmUpd765Exec(rvmUpd765 *u, uint32_t ticks) {

// OPTIMIZACIÓN: Salida rápida si el FDC está totalmente inactivo.
// Se comprueba:
// 1. kRVMUPD765Busy: Si hay un comando (Lectura/Escritura/Format) en ejecución.
// 2. kRVMUPD765Seeking: Si hay motores moviéndose físicamente.
// 3. seekDelay: Si estamos esperando el retardo entre pasos del motor.
// 4. headT: Si el cabezal se está cargando o descargando (Head Load/Unload).
if (!(u->status & kRVMUPD765Busy) &&
    !(u->control & kRVMUPD765Seeking) &&
    !u->seekDelay &&
    !u->headT &&
    !(u->control & kRVMUPD765Motor)
    ) {
    return ticks % UPD765STEPSTATES;
}

int totalSteps = ticks / UPD765STEPSTATES;

if (!(u->status & kRVMUPD765Busy) &&
    !(u->control & kRVMUPD765Seeking) &&
    !u->seekDelay &&
    !u->headT &&
    (u->control & kRVMUPD765Motor)) {
    // Calculamos el total de pasos físicos
    totalSteps <<= 3;

    // Avanzamos los discos de golpe
    if (u->disk[0]) rvmDiskStepForward(u->disk[0], totalSteps);
    if (u->disk[1]) rvmDiskStepForward(u->disk[1], totalSteps);

    return ticks % UPD765STEPSTATES;
}

for (int i=0;i<totalSteps;i++) {

int i_slow = 0;

init:

  if(( u->control & kRVMUPD765Seeking) || u->seekDelay) { // Seeking drives
    if(!u->seekDelay) { // No delay
      uint8_t cm=0x10; // Control mask
      for(uint32_t n=0;n<4;n++,cm<<=1) { // For each drive
        if(u->control & cm) { // Drive seeking
          if(u->disk[n&0x1] && (u->power & (1<<n))) { // Drive present and powered
            if(/*_fdc.seekS && */!u->seekV[n&0x1]) { // Play seek sound
              u->led = 1; // u->led|=1<<(i&0x1);
              u->seekV[n & 0x1] = true;
            }
            if(u->actionState != kStateIdle) rvmUpd765RunState(u, n); // Call seek action
          } else {
            u->st0=0x68; // No drive present
            u->status&=~(1<<n); // Clear drive ready
            u->control&=~(0x10<<n); // Clear seeking
            u->control|=kRVMUPD765Irq; // Set IRQ
          }
        }
      }
    } else {
      u->seekDelay--; // Decrement delay
    }

    continue;

  }

  if( u->seekV[0] && !(u->control & 0x50) && !u->seekDelay) {
    u->led&=~3;
    u->seekV[0]=false;
  }

  if(u->seekV[1] && !(u->control & 0xa0) && !u->seekDelay) {
        u->led&=~3;
    u->seekV[1]=false;
  }

  //Sitting the head?
  if( u->headT>0) {
    if(!--u->headT) {
      u->control|=kRVMUPD765Head;
    }
    continue;
  } else if(u->headT<0) {
    if(!++u->headT) {
      u->control&=~kRVMUPD765Head; //Head out;
      continue;
    }
  }

  // Optimized Read Path
  if ( u->stepstate == kRVMUPD765StepRead) {

    // Si hay un byte pendiente de leer (RQM activo) Y estamos leyendo datos
    // de sector (cr > 0), pausamos el disco para dar tiempo al Z80.
    // Esto evita OVERRUN en juegos con timing ajustado como Iron Lord.
    // Solo afecta a la lectura de datos, no a la búsqueda de cabeceras.
    // EXCEPCIÓN: Sectores grandes (N >= 6, es decir 8K o más) no aplican este fix.
    // Estos sectores especiales (usados en Coin-Op Hits, etc.) tienen menos datos
    // físicos que los declarados, y el loader espera leer hasta encontrar error.
    // Aplicar el fix causaría bucle infinito porque el Z80 no lee mientras espera
    // el fin de la transferencia por error.
    // UPD765_REM_HOLD_READ (upd765.h): only on the machines that ask for it
    if (UPD765_REM_HOLD_READ && (u->status & kRVMUPD765RQM) && u->cr > 0 && u->N < 6) {
      continue;  // Esperar a que el Z80 lea el byte
    }

    uint32_t drive = (u->st0 & 0x1);
    u->led = 1;

    if (u->disk[drive]) {
        uint16_t res = rvmDiskReadDataByte(u->disk[drive], (u->st0 & 0x4) << 6);
        if (res & 0x100) {
            if (res & kRVMDiskOutIndex) {
                if (!(u->control & kRVMUPD765Index)) {
                    u->control |= kRVMUPD765Index;
                    rvmUpd765RunState(u, 0x100);
                }
            }
        } else {
            u->a = (uint8_t)res;
            u->control &= ~kRVMUPD765Index;
            rvmUpd765RunState(u, u->a);
            u->a = 0;
        }
    }
    continue;

  }

  for (; i_slow < 8; i_slow++) {

    //Spin of the disk
    uint8_t d0=0xff,d1=0xff;

    if(( u->control & kRVMUPD765Motor) && !(u->stepstate==kRVMUPD765StepWrite || u->stepstate==kRVMUPD765StepWriteRaw)) {
      if(u->disk[0]) d0=rvmDiskStep(u->disk[0],((u->st0 & 0x4)<<9));
      if(u->disk[1]) d1=rvmDiskStep(u->disk[1],((u->st0 & 0x4)<<9));
    }

    switch( u->stepstate) {
      case kRVMUPD765StepWaitMark: {
        uint32_t d=(u->st0 & 0x1)?d1:d0;
        u->led = 1;
        if(d & kRVMDiskOutIndex) {
          if(!(u->control & kRVMUPD765Index)) {
            u->control|=kRVMUPD765Index;
            rvmUpd765RunState(u, 0x100);
            break;
          }
        } else {
          u->control&=~kRVMUPD765Index;
        }

        if(!(( u->marka & 0x3) ^ (d & 0x3))) {
          u->marka>>=2;
          if(!u->marka)
            rvmUpd765RunState(u, 0);
        } else {
          u->marka=mark;
          u->crc=0;
        }
        break;
      }

      case kRVMUPD765StepWrite: {
        uint32_t d=( u->st0 & 0x1);
        u->led = 2;
        if(u->e==0) {
          uint32_t r = rvmUpd765RunState(u, (u->disk[d]->id)?0x100:0);
          if(r) goto init;
          u->e=8;
        }

        uint8_t dt=(u->a>>(--u->e)) & 0x1; // Next data bit
        if(dt) {
          dt=0x2;
          u->one=1;
        }else {
          if(u->one)
            dt=0x0;
          else
            dt=0x1;

          u->one=0;
        }
        rvmDiskStep(u->disk[d],((u->st0 & 0x4)<<9)|kRVMDiskControlWrite|dt);
        if((u->disk[d]->id)) u->e=0;
        if(u->disk[(~d)&0x1]) rvmDiskStep(u->disk[(~d)&0x1],0);
        break;
      }

      case kRVMUPD765StepWriteRaw: {
        uint32_t d=( u->st0 & 0x1);
        u->led = 2;
        if(u->e==0) {
          uint32_t r = rvmUpd765RunState(u, (u->disk[d]->id)?0x100:0);
          if(r) goto init;
          u->e=8;
        }

        u->e-=2;
        uint8_t dt=(u->a>>(u->e)) & 0x3;

        rvmDiskStep(u->disk[d],((u->st0 & 0x4)<<9)|kRVMDiskControlWrite|dt);
        if(u->disk[(~d)&0x1]) rvmDiskStep(u->disk[(~d)&0x1],0);
        break;
      }

      case kRVMUPD765StepWaitIndex: {
        uint32_t di=( u->st0 & 0x1);
        uint32_t d=di?d1:d0;
        if((d&kRVMDiskOutIndex) && u->disk[di]->id==0) {
          rvmUpd765RunState(u, 0x100);
        }
        break;
      }

      default: {
        if(( u->control & kRVMUPD765Head) && !u->headT) {
          u->headT=-u->hut;
        }
        u->led=0;
        break;
      }
    }

    if (u->stepstate == kRVMUPD765StepRead /*|| u->stepstate == kRVMUPD765StepWrite*/) {
        break;
    }

  }

}

return ticks % UPD765STEPSTATES;

}
