/*
	Author: bitluni 2019
	License:
	Creative Commons Attribution ShareAlike 4.0
	https://creativecommons.org/licenses/by-sa/4.0/

	For further details check out:
		https://youtube.com/bitlunislab
		https://github.com/bitluni
		http://bitluni.net

	Modified for ESPectrum and the RETROESPMachine emulators:
	Copyright (c) 2023-2026 Víctor Iborra [Eremus]
*/

#pragma once

#include "Graphics.h"

class GraphicsR2G2B2S2Swapped : public Graphics {
  public:
    GraphicsR2G2B2S2Swapped() : Graphics() {
        SBits = 0xc0;
        frontColor = 0xff;
    }
};
