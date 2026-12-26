///////////////////////////////////////////////////////////////////////////////
//
// z80cpp - Z80 emulator core
//
// Copyright (c) 2017, 2018, 2019, 2020 jsanchezv - https://github.com/jsanchezv
//
// Heretic optimizations and minor adaptations
// Copyright (c) 2021 dcrespo3d - https://github.com/dcrespo3d
//
// License: GNU General Public License v3 (see LICENSE)
//

#ifndef Z80OPERATIONS_H
#define Z80OPERATIONS_H

#include <stdint.h>
#include "esp_attr.h"

// Class grouping callbacks for Z80 operations
// methods declared here should be defined elsewhere... for example, in CPU.cpp

class Z80Ops
{
public:

    // Put an address on bus lasting 'tstates' cycles

    // CPC interrupt request
    static bool IntReq;
    static void setIntReq(bool state) { IntReq = state; }



};

#endif // Z80OPERATIONS_H
