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

#include <cstddef>
#include "../I2S/I2S.h"

enum vmodeproperties {
    hFront, hSync, hBack, hRes, vFront, vSync, vBack, vRes, vDiv, hSyncPolarity, vSyncPolarity, r1sdm0, r1sdm1, r1sdm2, r1odiv, r0sdm2, r0odiv, scanlinesMode
};

constexpr int VGA_MODE_PROPERTY_COUNT = 18;

// The modes live in each emulator. Their clock fields (r1sdm0..r0odiv) program
// the APLL, which runs at twice the pixel clock (I2S::updateClock divides it by
// 2): 40 MHz * (sdm2 + 4 + sdm1 / 256 + sdm0 / 65536) / (2 * (odiv + 2)), with
// the VCO, the 40 MHz * (...) part, between 350 and 500 MHz. Rev 0 chips have
// no sdm0 / sdm1, so their clock is the nearest the integer part gives. Check
// the line rate (pixel clock / total width) of any new mode with it.

class VGA : public I2S {
  public:
    VGA(const int i2sIndex = 0);

    void setVideoMode(const unsigned short int *modeData);
    template <size_t PropertyCount>
    void setVideoMode(const unsigned short int (&modeData)[PropertyCount]) {
        static_assert(PropertyCount == VGA_MODE_PROPERTY_COUNT, "Invalid VGA mode property count");
        setVideoMode(&modeData[0]);
    }
    unsigned short int currentVideoModeValue(vmodeproperties property) const;

    bool hasVideoMode() const;
    bool init(const unsigned short int *modeData, const int *pinMap, const int bitCount, const int clockPin = -1);

    // Declares a mode the output may later be switched to with setMode().
    // Every buffer a mode switch would otherwise have to reallocate (frame
    // buffer lines, sync/blank line buffers, DMA descriptors) is then sized
    // for the worst case of the declared set, so switching never touches the
    // heap. Call once per reachable mode BEFORE init().
    void reserveMode(const unsigned short int *modeData);

    // Retimes a running output to a different video mode: stops TX,
    // reprograms the APLL and rebuilds the descriptor chain in place, then
    // restarts. Requires init() to have run and the mode to fit within what
    // reserveMode() reserved; returns false, leaving the current mode
    // running, otherwise.
    bool setMode(const unsigned short int *modeData);

    int CenterH = 0;
    int CenterV = 0;

    // Composite sync, for a TV through a VGA-SCART cable: the hsync pin carries
    // the composite sync, low while exactly one of hsync and vsync is active
    // (inverted pulses inside vsync, as an XNOR gate gives), and the vsync pin
    // stays high. A cable that takes the hsync pin as the composite sync works
    // as is, and so does one with the XNOR gate, as x XNOR 1 = x. Always active
    // low, whatever the polarities of the mode. Set before init() or setMode().
    // Idea and first version: David Crespo.
    bool compositeSync = false;

    // Worst case over the modes declared with reserveMode(). The mode passed
    // to init() is folded in too, so a lone init() stays self-consistent.
    int reservedHRes = 0;
    int reservedFbLines = 0;
    int reservedInactiveSamples = 0;
    int reservedDescCount = 0;

    // What was actually allocated, so a mode switch can validate against it
    // and callers can walk the whole frame buffer.
    int allocatedFbLines = 0;
    int allocatedFbBytes = 0;
    int allocatedDescCount = 0;

  protected:
    // Line buffers a mode needs: fake scanline modes (400 lines or more, vDiv 1)
    // store half the lines plus one shared black line.
    static int frameBufferLinesFor(const unsigned short int *modeData);
    // Descriptors a mode needs: blanking lines plus one recycled ring batch.
    static int descriptorCountFor(const unsigned short int *modeData);
    static int inactiveSamplesFor(const unsigned short int *modeData);

    const unsigned short int *currentVideoMode() const;
    unsigned short int videoMode[VGA_MODE_PROPERTY_COUNT];
    bool videoModeInitialized;

    virtual void initSyncBits() = 0;
    virtual long syncBits(bool h, bool v) = 0;

    long vsyncBit;
    long hsyncBit;
    long vsyncBitI;
    long hsyncBitI;

    // The sync pins' byte for hsync and vsync active or not, separate or
    // composite (compositeSync). From the four values initSyncBits() sets.
    inline unsigned char syncLevels(bool h, bool v) const {
        if (compositeSync) {
            const long hPin = hsyncBit | hsyncBitI, vPin = vsyncBit | vsyncBitI;
            return (h != v) ? vPin : (hPin | vPin);
        }
        return (h ? hsyncBit : hsyncBitI) | (v ? vsyncBit : vsyncBitI);
    }

    virtual void allocateLineBuffers();
    void allocateLineBuffersRing(void **frameBuffer);
    virtual void propagateResolution(const int xres, const int yres, const int scanlines) = 0;
    // Same as propagateResolution() but without reallocating the frame
    // buffer, for a mode switch that reuses the buffers already in place.
    virtual void propagateResolutionKeepBuffers(const int xres, const int yres, const int scanlines) {}

    bool hwInitialized = false;

    // Sync/blank line buffers shared by every descriptor. Allocated once at
    // their worst-case size and refilled in place on a mode switch.
    void *ringInactiveBuffer = nullptr;
    void *ringVSyncBuffer = nullptr;
    void *ringBlankBuffer = nullptr;
};
