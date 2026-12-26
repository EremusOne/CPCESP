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
	CRT modes after an idea and a first version by David Crespo
*/

#pragma once

#include "VGA.h"
#include "../Graphics/GraphicsR2G2B2S2Swapped.h"

class VGA6Bit : public VGA, public GraphicsR2G2B2S2Swapped {
  public:
    bool VGA6Bit_useinterrupt;

    VGA6Bit() : VGA(1) { // 8-bit based parallel modes work with I2S1
        interruptStaticChild = &VGA6Bit::interrupt;
        VGA6Bit_useinterrupt = false;
    }

    bool init(const unsigned short int *modeData, const int *redPins, const int *greenPins, const int *bluePins, const int hsyncPin, const int vsyncPin, const int clockPin = -1) {
        int pinMap[8];
        for (int i = 0; i < 2; i++) {
            pinMap[i] = redPins[i];
            pinMap[i + 2] = greenPins[i];
            pinMap[i + 4] = bluePins[i];
        }
        pinMap[6] = hsyncPin;
        pinMap[7] = vsyncPin;
        return VGA::init(modeData, pinMap, 8, clockPin);
    }

    template <size_t PropertyCount>
    bool init(const unsigned short int (&modeData)[PropertyCount], const int *redPins, const int *greenPins, const int *bluePins, const int hsyncPin, const int vsyncPin, const int clockPin = -1) {
        static_assert(PropertyCount == VGA_MODE_PROPERTY_COUNT, "Invalid VGA mode property count");
        return init(&modeData[0], redPins, greenPins, bluePins, hsyncPin, vsyncPin, clockPin);
    }

    inline void initSyncBits() override {
        hsyncBitI = currentVideoModeValue(vmodeproperties::hSyncPolarity) ? 0x40 : 0;
        vsyncBitI = currentVideoModeValue(vmodeproperties::vSyncPolarity) ? 0x80 : 0;
        hsyncBit = hsyncBitI ^ 0x40;
        vsyncBit = vsyncBitI ^ 0x80;
        SBits = (Color)syncLevels(false, false);
    }

    inline long syncBits(bool hSync, bool vSync) override {
        return syncLevels(hSync, vSync) * 0x01010101L;
    }

    inline void propagateResolution(const int xres, const int yres, const int scanlines) override {
        setResolution(xres, yres, scanlines);
    }

    inline void propagateResolutionKeepBuffers(const int xres, const int yres, const int scanlines) override {
        this->xres = xres;
        this->yres = yres;
        this->scanlines = scanlines;
    }

    inline Color **allocateFrameBuffer() override {
        int lines = frameBufferLinesFor(currentVideoMode());
        int bytes = currentVideoModeValue(vmodeproperties::hRes);
        // Size for the largest reserved mode, not just the boot one, so that
        // switching to a taller or wider mode later never has to reallocate.
        if (reservedFbLines > lines) lines = reservedFbLines;
        if (reservedHRes > bytes) bytes = reservedHRes;
        allocatedFbLines = lines;
        allocatedFbBytes = bytes;
        return (Color **)DMABufferDescriptor::allocateDMABufferArrayExact(lines, bytes, true, syncBits(false, false));
    }

    // The sync bits live in the top two bits of every frame buffer byte and
    // they differ between modes (in ESPectrum, Pentagon inverts vsync, and so
    // does the TK 60Hz mode relative to its 50Hz siblings). After a mode
    // switch every byte already in the buffer still carries the old pattern,
    // so rewrite them in place. Colour bits are preserved, so whatever is on
    // screen survives the switch untouched.
    void rewriteSyncBits() {
        if (!frameBuffer) return;
        for (int y = 0; y < allocatedFbLines; y++) {
            unsigned char *line = (unsigned char *)frameBuffer[y];
            for (int x = 0; x < allocatedFbBytes; x++)
                line[x] = (line[x] & RGBAXMask) | SBits;
        }
    }

    inline void allocateLineBuffers() override {
        VGA::allocateLineBuffersRing((void **)frameBuffer);
    }

  protected:
    inline bool useInterrupt() override {
        return VGA6Bit_useinterrupt;
    }

    static void interrupt(void *arg);
};
