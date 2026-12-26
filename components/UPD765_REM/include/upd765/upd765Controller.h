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

#ifndef UPD765DISKCONTROLLER_H
#define UPD765DISKCONTROLLER_H

#include "upd765/upd765.h"
#include "upd765/upd765Drive.h"
#include <functional>
#include <cstdint>
#include <string>

// Auto write mode: what the machine writes goes to the card from the emulator's main loop,
// once the drives have gone this long without a write, a track per frame in the time the
// frame leaves over. As ESPectrum's Betadisk WD_SYNC_* in wd1793.h
#define UPD765_SYNC_QUIET_FRAMES 25     // Half a second without writes: the DOS is done
#define UPD765_SYNC_FORCE_FRAMES 250    // Five seconds: go on even without spare time (no delay mode)
#define UPD765_SYNC_MARGIN_US    6000   // Spare time a track may take out of the end of a frame

class upd765DiskController {
public:

    upd765DiskController();

    rvmUpd765 _fdc;
    upd765Drive Drive[2];

    // What the machine and its options are: the emulator sets them at boot,
    // and again when an option changes. reset() keeps them
    void SetReadyNeedsDisk(bool on) { _fdc.readyNeedsDisk = on; }  // CPC: true
    void SetWriteMode(uint8_t mode) { _fdc.offline = mode != 0; }  // 0 Auto, 1 Offline
    void SetFast(bool on) { rvmUpd765SetFast(&_fdc, on); }

    // The disk turned for ticks T-states, what is left returned (rvmUpd765Exec): the end of a
    // frame. Before a port access, rvmUpd765Port
    uint32_t Step(uint32_t ticks) { return rvmUpd765Exec(&_fdc, ticks); }

    void reset(bool resetDrives = true);
    void EjectDisk(uint8_t drive);
    void EjectAllDisks();
    // Before that file is deleted or created again: what was written to it does not matter
    void EjectIfFile(const std::string& path, bool save = false);
    bool AnyDiskLoaded();
    uint8_t ReturnOutput();
    void SetMotor(bool state);

    // Auto write mode
    bool TakeWrites();   // Whether the drives were written to since the last call
    bool SyncPending();  // Something written that is not yet on the card
    void SyncStep();     // A track to the card, or the fsync after the last one
    void FlushAll();     // All of it, now, the whole file again if need be (ESP32 reset)

    // Something written to a disk that only goes to the card when it is ejected: all of it
    // in Offline mode, and in Auto what no longer fits in place in the file (the drive light)
    bool EjectOwed();

    uint16_t syncQuiet = 0;  // Frames without writes (the emulator's main loop)

};

#endif // upd765DISKCONTROLLER_H
