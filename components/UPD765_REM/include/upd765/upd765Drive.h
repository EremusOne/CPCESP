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

#ifndef UPD765DISKDRIVE_H
#define UPD765DISKDRIVE_H

#include <string>
#include <cstdint>

// Forward declaration
struct _rvmUpd765;
typedef struct _rvmUpd765 rvmUpd765;

class upd765Drive {
public:
    upd765Drive();
    void SetFDC(rvmUpd765* fdc, int unit);
    bool LoadDisk(const std::string& imageFile);
    void EjectDisk(bool save = true);  // save false: what was written goes (the file is going)
    void Reset();
    // The disk turned over (rvmDiskFlip). A new disk goes in the right way up
    void Flip();
    bool Flipped() const;
    uint8_t Sides() const;   // Of the disk in, 0 without one
    uint16_t Tracks() const;

    bool DiskLoaded;
    std::string currentFilePath; // Ruta del archivo cargado

private:
    int _unit;
    rvmUpd765* _fdc;

};

#endif // DISKDRIVE_H
