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

class Font {
  public:
    const unsigned char *pixels;
    const int charWidth;
    const int charHeight;

    Font(int charWidth, int charHeight, const unsigned char *pixels)
        : pixels(pixels),
          charWidth(charWidth),
          charHeight(charHeight)
    {}
};
