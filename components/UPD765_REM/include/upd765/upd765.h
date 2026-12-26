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

#ifndef __rvmUPD765
#define __rvmUPD765

// The machine, for the whole build (the emulator's CMake COMPILE_OPTIONS):
//
// UPD765_REM_STEPSTATES: Z80 T-states in a byte of the disk, 32 us at 250 kbit/s. 112 on the
// Spectrum +3 (3.5469 MHz), 128 on the Amstrad CPC (4 MHz)
#ifndef UPD765_REM_STEPSTATES
#define UPD765_REM_STEPSTATES 112
#endif
// UPD765_REM_HOLD_READ: 1, the disk waits while the Z80 has not taken a data byte of a sector
// read, so there is never an overrun (ESPectrum, for Iron Lord on the +3). 0: the disk goes
// on and the FDC ends the command with an overrun, as the chip does (CPCESP, as it always was)
#ifndef UPD765_REM_HOLD_READ
#define UPD765_REM_HOLD_READ 1
#endif

#define UPD765STEPSTATES UPD765_REM_STEPSTATES // 8 bits at a time
#define UPD765HEADSTEPTIMES 62

//Status register
#define kRVMUPD765Busy0 0x1
#define kRVMUPD765Busy1 0x2
#define kRVMUPD765Busy2 0x4
#define kRVMUPD765Busy3 0x8
#define kRVMUPD765Busy  0x10 // Busy flag. Explanation: When set, the FDC is busy processing a command. When reset, the FDC is not busy.
#define kRVMUPD765Exec  0x20 // Execution. Explanation: When set, the FDC is executing a command. When reset, the FDC is not executing a command.
#define kRVMUPD765DIO   0x40 // Data Input/Output. Explanation: When set, the FDC is transferring data to/from the CPU. When reset, no data transfer is in progress.
#define kRVMUPD765RQM   0x80 // Request for Master. Explanation: When set, the FDC is ready to transfer a byte of data to/from the CPU. When reset, the FDC is busy processing a command.

//st0
#define kRVMUPD765NormalTermination 0x00
#define kRVMUPD765AnormalTermination 0x40
#define kRVMUPD765InvalidCommand 0x80

#define kRVMUPD765ATF   0xc0
#define kRVMUPD765SeekEnd 0x20
#define kRVMUPD765EquipamentCheck 0x10
#define kRVMUPD765NotReady 0x08
#define kRVMUPD765HD    0x10

//st1
#define kRVMUPD765EndCyl    0x80
#define kRVMUPD765IDError   0x20
#define kRVMUPD765Overrun   0x10
#define kRVMUPD765NoData    0x4
#define kRVMUPD765WriteProtect 0x2
#define kRVMUPD765MissingAddress 0x1

//st2
#define kRVMUPD765ControlMark   0x40
#define kRVMUPD765DataError     0x20
#define kRVMUPD765WrongCylinder 0x10
#define kRVMUPD765ScanHit       0x08
#define kRVMUPD765ScanNot       0x04
#define kRVMUPD765BadCylinder   0x02
#define kRVMUPD765MissingAddressData 0x01

//st3
#define kRVMUPD765Fault         0x80
#define kRVMUPD765WriteProtectS 0x40
#define kRVMUPD765Ready         0x20
#define kRVMUPD765Track0        0x10
#define kRVMUPD765TwoSide       0x08
#define kRVMUPD765HeadAddress   0x04
#define kRVMUPD765US1           0x01
#define kRVMUPD765US0           0x01


//Commands
#define kRVMUPD765CommandReadTrack        0x02
#define kRVMUPD765CommandSpecify          0x03
#define kRVMUPD765CommandSenseStatus      0x04
#define kRVMUPD765CommandWriteData        0x05
#define kRVMUPD765CommandReadData         0x06
#define kRVMUPD765CommandRecalibrate      0x07
#define kRVMUPD765CommandWriteDeletedData 0x09
#define kRVMUPD765CommandReadID           0x0a
#define kRVMUPD765CommandReadDeletedData  0x0c
#define kRVMUPD765CommandFormat           0x0d
#define kRVMUPD765CommandSeek             0x0f
#define kRVMUPD765CommandScanEQ           0x11
#define kRVMUPD765CommandScanLE           0x19
#define kRVMUPD765CommandScanGE           0x1D

//WriteState
#define kRVMUPD765WriteIdle     0x00
#define kRVMUPD765WriteCommand  0x01
#define kRVMUPD765WriteArgs     0x02
#define kRVMUPD765WriteData     0x03

//ReadState
#define kRVMUPD765ReadIdle 0x00
#define kRVMUPD765Result 0x01
#define kRVMUPD765ReadRead 0x02

//Control
#define kRVMUPD765Motor         0x01
#define kRVMUPD765Head          0x02
#define kRVMUPD765DriveSelected 0x04
#define kRVMUPD765SideSelected  0x08
#define kRVMUPD765DriveSeek0    0x10
#define kRVMUPD765DriveSeek1    0x20
#define kRVMUPD765DriveSeek2    0x40
#define kRVMUPD765DriveSeek3    0x80
#define kRVMUPD765RW            0x100
#define kRVMUPD765Index         0x200
#define kRVMUPD765Seeking       0xf0
#define kRVMUPD765Irq           0x400
#define kRVMUPD765IrqReady      0x800

//Step States
#define kRVMUPD765StepIdle      0x00
#define kRVMUPD765StepWaitMark  0x01
#define kRVMUPD765StepRead      0x02
#define kRVMUPD765StepWrite     0x03
#define kRVMUPD765StepWriteRaw  0x04
#define kRVMUPD765StepWaitIndex 0x05

#include "upd765/disk.h"
#include <inttypes.h>

struct _rvmUpd765;

typedef enum {
    kStateIdle = 0,

    // Result Phase
    kStateResult,

    // Read ID
    kStateReadIdWaitMark, kStateReadIdReadMark, kStateReadIdReadData,

    // Read Data
    kStateReadDataIdWaitMark, kStateReadDataIdReadMark, kStateReadDataIdReadData,
    kStateReadDataDataWaitMark, kStateReadDataDataReadMark, kStateReadDataDataReadData,

    // Read Deleted Data
    kStateReadDeletedDataIdWaitMark, kStateReadDeletedDataIdReadMark, kStateReadDeletedDataIdReadData,
    kStateReadDeletedDataDataWaitMark, kStateReadDeletedDataDataReadMark, kStateReadDeletedDataDataReadData,

    // Read Track
    kStateTrackWaitIndex, kStateTrackIdWaitMark, kStateTrackIdReadMark, kStateTrackIdReadData,
    kStateTrackDataWaitMark, kStateTrackDataReadMark, kStateTrackDataReadData,

    // Write Data
    kStateWriteDataIdWaitMark, kStateWriteDataIdReadMark, kStateWriteDataIdReadData,
    kStateWriteDataDataWaitMark, kStateWriteDataDataWriteMark, kStateWriteDataDataWriteData,

    // Write Deleted Data
    kStateWriteDeletedDataIdWaitMark, kStateWriteDeletedDataIdReadMark, kStateWriteDeletedDataIdReadData,
    kStateWriteDeletedDataDataWaitMark, kStateWriteDeletedDataDataWriteMark, kStateWriteDeletedDataDataWriteData,

    // Scan
    kStateScanEQIdWaitMark, kStateScanEQIdReadMark, kStateScanEQIdReadData, kStateScanEQDataWaitMark, kStateScanEQDataReadMark, kStateScanEQDataScanData,
    kStateScanLEIdWaitMark, kStateScanLEIdReadMark, kStateScanLEIdReadData, kStateScanLEDataWaitMark, kStateScanLEDataReadMark, kStateScanLEDataScanData,
    kStateScanGEIdWaitMark, kStateScanGEIdReadMark, kStateScanGEIdReadData, kStateScanGEDataWaitMark, kStateScanGEDataReadMark, kStateScanGEDataScanData,

    // Format
    kStateFormatWaitIndex, kStateFormatGap4Init, kStateFormatIndexSync, kStateFormatIndexMark, kStateFormatGap1,
    kStateFormatSectorSync, kStateFormatSectorMark, kStateFormatSectorHeader, kStateFormatGap2b,
    kStateFormatDataSync, kStateFormatDataMark, kStateFormatData, kStateFormatGap3, kStateFormatGap4Final,

    // Seek & Recalibrate
    kStateSeekAction, kStateRecalibrateAction

} rvmUpd765State;
typedef struct _rvmUpd765 {
  uint32_t readstate,writestate,stepstate;
  uint8_t data,status;
  uint8_t st0,st1,st2,st3;
  uint8_t buffer[16];
  uint8_t cmd;
  uint32_t i,c,cr;
  uint32_t hut,srt,hlt; //head unload time, step rate time, head load time
  uint32_t control;
  uint8_t d0,d1;
  int32_t headT;
  uint64_t marka; //Mark acumulator
  uint16_t crc;
  uint8_t a,e,one; //acumulator, bits readed
  uint32_t seekDelay;
  uint8_t trackI[2]; //trackIndex for each drive
  uint8_t trackD[2]; //track destination for each drive

  rvmUpd765State actionState;

  rvmDisk *disk[2];
  uint8_t C,H,R,N,EOT,GPL,DTL;
  uint8_t power;
  uint8_t led;
  uint8_t lastPCN;

  bool seekV[2];
  void *tag;
  uint8_t fast;     // Fast mode (rvmUpd765SetFast)
  uint8_t spec[2];  // Last SPECIFY, for its times again when fast mode changes
  uint8_t readyNeedsDisk; // SENSE DRIVE STATUS gives READY only with a disk in, and WP without one (CPC); 0: READY with the motor on (+3)
  uint8_t offline;        // Write mode: 0 Auto, what is written goes to the file; 1 Offline, only when asked
}rvmUpd765;

void rvmUpd765WriteData(rvmUpd765 *u,uint8_t v);
void rvmUpd765InsertDisk(rvmUpd765 *u,rvmDisk *d,uint8_t unit);

// Fast mode: the disk is not emulated in real time. No step, head load or settle times, the
// disk turns straight to the sector sought (or to the index hole), and the data goes as fast
// as the Z80 takes or gives it (rvmUpd765Port). Protections that time the disk may fail
void rvmUpd765SetFast(rvmUpd765 *u, uint8_t fast);

// The disk turned for ticks T-states. What is left, less than a byte of the disk, is returned
// for the next call. Called before each access to the FDC's ports (rvmUpd765Port) and at the
// end of each frame
uint32_t rvmUpd765Exec(rvmUpd765 *u, uint32_t ticks);

// rvmUpd765Exec before an access to the FDC's ports. In fast mode, while a command runs and
// the Z80 has already served the last byte (no RQM), the disk moves on a byte now, without
// waiting its 32 us. It never gets ahead of the Z80, so there is no overrun
static inline uint32_t rvmUpd765Port(rvmUpd765 *u, uint32_t ticks) {
  if (u->fast && ticks < UPD765STEPSTATES && u->actionState != kStateIdle &&
      (u->status & (kRVMUPD765Busy | kRVMUPD765RQM)) == kRVMUPD765Busy)
    ticks = UPD765STEPSTATES;
  return rvmUpd765Exec(u, ticks);
}

const uint64_t mark=0x912291229122;

#endif
