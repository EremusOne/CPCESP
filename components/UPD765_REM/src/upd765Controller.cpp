/*

UPD765_REM, the uPD765 disk controller shared by the RETROESPMachine emulators

Copyright (c) 2025-2026 Víctor Iborra [Eremus]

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

#include "upd765/upd765Controller.h"
#include "upd765/upd765.h"
#include "upd765/dsk_loader.h"
#include "esp_heap_caps.h"
#include "esp_attr.h"

upd765DiskController::upd765DiskController() {

    Drive[0].SetFDC(&_fdc, 0);
    Drive[1].SetFDC(&_fdc, 1);

    reset();

}

void upd765DiskController::reset(bool resetDrives) {

    // The +3 and the CPC reset the FDC with the Z80: a command halfway through is gone
    _fdc.status=0x80;
    _fdc.st0=_fdc.st1=_fdc.st2=_fdc.st3=_fdc.C=_fdc.H=_fdc.R=_fdc.N=0;
    _fdc.control=0;
    _fdc.readstate=kRVMUPD765ReadIdle;
    _fdc.stepstate=kRVMUPD765StepIdle;
    _fdc.writestate=kRVMUPD765WriteCommand;
    _fdc.actionState=kStateIdle;
    _fdc.i=_fdc.c=_fdc.cr=0;
    _fdc.headT=0;
    _fdc.seekDelay=0;
    _fdc.led=0;
    _fdc.seekV[0]=_fdc.seekV[1]=false;
    _fdc.power=3; // Drives A and B powered on
    rvmUpd765SetFast(&_fdc, _fdc.fast); // As SetFast left it, the drive times back to it

    if (resetDrives) {
        Drive[0].Reset();
        Drive[1].Reset();
    }

}

void upd765DiskController::EjectDisk(uint8_t drive) {

    Drive[drive].EjectDisk();

}

void upd765DiskController::EjectAllDisks() {
    Drive[0].EjectDisk();
    Drive[1].EjectDisk();
}

void upd765DiskController::EjectIfFile(const std::string& path, bool save) {
    for (int d = 0; d < 2; d++)
        if (Drive[d].DiskLoaded && Drive[d].currentFilePath == path) Drive[d].EjectDisk(save);
}

bool upd765DiskController::AnyDiskLoaded() {
    return Drive[0].DiskLoaded || Drive[1].DiskLoaded;
}

bool upd765DiskController::TakeWrites() {
    bool wrote = false;
    for (int d = 0; d < 2; d++) {
        rvmDisk* disk = _fdc.disk[d];
        if (disk && disk->wrote) {
            disk->wrote = 0;
            wrote = true;
        }
    }
    return wrote;
}

bool upd765DiskController::SyncPending() {
    for (int d = 0; d < 2; d++) {
        rvmDisk* disk = _fdc.disk[d];
        if (disk && ((disk->dirty && disk->canWriteInPlace) || disk->needsSync)) return true;
    }
    return false;
}

void upd765DiskController::SyncStep() {

    for (int d = 0; d < 2; d++) {

        rvmDisk* disk = _fdc.disk[d];
        if (!disk) continue;

        if (disk->dirty && disk->canWriteInPlace) {
            for (int t = 0; t < disk->tracks; t++) {
                if (disk->index[t].dirty) {
                    // A failure stops the writes in place: needsEjectToSave shows it
                    DSKLoader::saveTrack(disk, t);
                    return;
                }
            }
            disk->dirty = 0;
        }

        if (disk->needsSync) {
            DSKLoader::sync(disk);
            return;
        }

    }

}

void upd765DiskController::FlushAll() {
    if (_fdc.offline) return;  // Offline: saved when the interface asks
    for (int d = 0; d < 2; d++)
        if (_fdc.disk[d]) DSKLoader::save(_fdc.disk[d]);  // In place, or the whole file again
}

bool upd765DiskController::EjectOwed() {
    for (int d = 0; d < 2; d++) {
        const rvmDisk* disk = _fdc.disk[d];
        if (disk && (disk->needsEjectToSave || (_fdc.offline && disk->dirty))) return true;
    }
    return false;
}

UPD765_REM_HOT uint8_t upd765DiskController::ReturnOutput() {

    switch(_fdc.readstate) {

        case kRVMUPD765Result: {

            uint8_t r=_fdc.buffer[_fdc.i++];

            if(_fdc.i==_fdc.c) {
                _fdc.status=(_fdc.status & 0xf) | kRVMUPD765RQM;
                _fdc.readstate=kRVMUPD765ReadIdle;
                _fdc.writestate=kRVMUPD765WriteCommand;
            }

            return r;

        }

        case kRVMUPD765ReadRead: {

            _fdc.status&=0x7f;
            return _fdc.data;

        }

        default:
            return 0xff;

    }

}

void upd765DiskController::SetMotor(bool state) {

  if (state) {
    _fdc.control|=kRVMUPD765Motor;
  } else {
    _fdc.control&=~kRVMUPD765Motor;
  }

}
