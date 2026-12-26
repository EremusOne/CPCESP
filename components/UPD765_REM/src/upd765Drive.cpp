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

#include "upd765/upd765Drive.h"
#include "upd765/upd765.h"
#include "upd765/dsk_loader.h"
#include "esp_heap_caps.h"

upd765Drive::upd765Drive() : DiskLoaded(false), _fdc(nullptr) {}

void upd765Drive::SetFDC(rvmUpd765* fdc, int unit) {
    _fdc = fdc;
    _unit = unit;
}

void upd765Drive::EjectDisk(bool save) {

    rvmDisk* d = _fdc ? _fdc->disk[_unit] : nullptr;

    if (DiskLoaded && d) {

        // Auto mode: what is not on the card yet goes now, in place or the whole file again
        // (an eject the interface did not ask about first). Offline:
        // the interface asked already
        if (save && !_fdc->offline) DSKLoader::save(d);

        // Out of the FDC first: a command on this drive ends, as the drive stops being ready
        rvmUpd765InsertDisk(_fdc, nullptr, _unit);
        rvmDiskFree(d);

    }

    DiskLoaded = false;
    currentFilePath = "";

}

// Taken out and put back the other way: the FDC sees it go and come back (a command on the
// drive ends, and the ready line changes), as when a disk is changed
void upd765Drive::Flip() {
    rvmDisk* d = _fdc ? _fdc->disk[_unit] : nullptr;
    if (!DiskLoaded || !d) return;
    rvmUpd765InsertDisk(_fdc, nullptr, _unit);
    rvmDiskFlip(d);
    rvmUpd765InsertDisk(_fdc, d, _unit);
}

bool upd765Drive::Flipped() const {
    rvmDisk* d = _fdc ? _fdc->disk[_unit] : nullptr;
    return DiskLoaded && d && d->flipped;
}

uint8_t upd765Drive::Sides() const {
    rvmDisk* d = _fdc ? _fdc->disk[_unit] : nullptr;
    return DiskLoaded && d ? d->sides : 0;
}

uint16_t upd765Drive::Tracks() const {
    rvmDisk* d = _fdc ? _fdc->disk[_unit] : nullptr;
    return DiskLoaded && d ? d->tracks : 0;
}

void upd765Drive::Reset() {

    // Resetear el estado del FDC para esta unidad (como vimos antes)
    _fdc->trackI[_unit] = 0;
    _fdc->trackD[_unit] = 0;

    // Resetear rvmDisk
    rvmDiskReset(_fdc->disk[_unit]);


}

bool upd765Drive::LoadDisk(const std::string& imageFile) {

    EjectDisk();

    // Cargar desde archivo
    rvmDisk* nuevoDisco = DSKLoader::load(imageFile.c_str());

    if (nuevoDisco) {
        rvmUpd765InsertDisk(_fdc, nuevoDisco, _unit);
        DiskLoaded = true;
        currentFilePath = imageFile;
        return true;
    }

    return false;

}
