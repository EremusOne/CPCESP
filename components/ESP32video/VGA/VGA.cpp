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

#include "VGA.h"

VGA::VGA(const int i2sIndex) : I2S(i2sIndex) {
    videoModeInitialized = false;
}

void VGA::setVideoMode(const unsigned short int *modeData) {
    if (modeData == nullptr) {
        videoModeInitialized = false;
        return;
    }

    for (int i = 0; i < VGA_MODE_PROPERTY_COUNT; ++i) {
        videoMode[i] = modeData[i];
    }
    videoModeInitialized = true;
}

unsigned short int VGA::currentVideoModeValue(vmodeproperties property) const {
    return videoModeInitialized ? videoMode[property] : 0;
}

const unsigned short int *VGA::currentVideoMode() const {
    return videoModeInitialized ? videoMode : nullptr;
}

bool VGA::hasVideoMode() const {
    return videoModeInitialized;
}

// A mode drives the DMA either one frame buffer line per VGA line (vDiv > 1
// repeats them) or, for the "fake scanline" modes, one real line every other
// VGA line with a single shared black line in between. Those are the modes of
// 400 lines or more with vDiv 1 (480 and 400 in ESPectrum and MSPX, 576 and 600
// in CPCESP): no frame buffer that tall fits, so nothing else is like them.
static inline bool isScanlineMode(const unsigned short int *modeData) {
    return modeData[vmodeproperties::vRes] >= 400 && modeData[vmodeproperties::vDiv] == 1;
}

int VGA::frameBufferLinesFor(const unsigned short int *modeData) {
    if (isScanlineMode(modeData))
        return (modeData[vmodeproperties::vRes] >> 1) + 1;
    return modeData[vmodeproperties::vRes] / modeData[vmodeproperties::vDiv];
}

// Lines that can be drawn on, which is what Graphics takes as yres and clips
// against. A scanline mode has half its VGA lines in the frame buffer (the
// extra one is the shared black line, not for drawing): taking the VGA lines
// would let clear(), fillRect() and the rest run past the end of it.
static inline int drawLinesFor(const unsigned short int *modeData) {
    if (isScanlineMode(modeData))
        return modeData[vmodeproperties::vRes] >> 1;
    return modeData[vmodeproperties::vRes] / modeData[vmodeproperties::vDiv];
}

int VGA::inactiveSamplesFor(const unsigned short int *modeData) {
    return (modeData[vmodeproperties::hFront] + modeData[vmodeproperties::hSync]
            + modeData[vmodeproperties::hBack] + 3) & ~3;
}

int VGA::descriptorCountFor(const unsigned short int *modeData) {
    int effectiveVDiv = isScanlineMode(modeData) ? 2 : modeData[vmodeproperties::vDiv];
    // The batch must divide the VGA lines: 300 frame buffer lines (600 VGA
    // lines, with scanlines or not) take 10, the rest 8
    int batchLines = (drawLinesFor(modeData) == 300) ? 10 : RING_BATCH_LINES;
    // CenterV only shifts lines between vFront and vBack, so it cancels out of
    // the blanking total and is deliberately left out here.
    int blanking = modeData[vmodeproperties::vFront] + modeData[vmodeproperties::vSync]
                   + modeData[vmodeproperties::vBack];
    return blanking + 2 * batchLines * effectiveVDiv;
}

void VGA::reserveMode(const unsigned short int *modeData) {
    if (modeData == nullptr) return;

    int hRes = modeData[vmodeproperties::hRes];
    int lines = frameBufferLinesFor(modeData);
    int inactive = inactiveSamplesFor(modeData);
    int descs = descriptorCountFor(modeData);

    if (hRes > reservedHRes) reservedHRes = hRes;
    if (lines > reservedFbLines) reservedFbLines = lines;
    if (inactive > reservedInactiveSamples) reservedInactiveSamples = inactive;
    if (descs > reservedDescCount) reservedDescCount = descs;
}

bool VGA::init(const unsigned short int *modeData, const int *pinMap, const int bitCount, const int clockPin) {
    setVideoMode(modeData);
    if (!hasVideoMode()) {
        return false;
    }

    // Fold the boot mode into the reservations so everything below allocates
    // for the worst case even if reserveMode() was never called.
    reserveMode(currentVideoMode());

    const unsigned short int *vMode = currentVideoMode();
    int xres = vMode[vmodeproperties::hRes];
    int yres = drawLinesFor(vMode);
    int scanlines = vMode[vmodeproperties::scanlinesMode];
    initSyncBits();
    propagateResolution(xres, yres, scanlines);
    allocateLineBuffers();
    initParallelOutputMode(pinMap, vMode, bitCount, clockPin);

    hwInitialized = true;

    startTX();

    return true;
}

bool VGA::setMode(const unsigned short int *modeData) {
    if (!hwInitialized || modeData == nullptr) return false;

    // Nothing here may allocate: the frame buffer alone is tens of KB of
    // internal DMA RAM, so freeing and reallocating it mid-session would risk
    // losing it to fragmentation. Refuse instead of half-switching.
    if (modeData[vmodeproperties::hRes] > allocatedFbBytes) return false;
    if (frameBufferLinesFor(modeData) > allocatedFbLines) return false;
    if (inactiveSamplesFor(modeData) > reservedInactiveSamples) return false;
    if (descriptorCountFor(modeData) > allocatedDescCount) return false;

    i2sStop();

    setVideoMode(modeData);
    initSyncBits();

    const unsigned short int *vMode = currentVideoMode();
    propagateResolutionKeepBuffers(vMode[vmodeproperties::hRes],
                                   drawLinesFor(vMode),
                                   vMode[vmodeproperties::scanlinesMode]);

    // Rebuilds the blanking pattern and the ring batch in place, and
    // republishes the ring state the ISR reads. Safe here: i2sStop() has
    // already disabled the interrupt.
    allocateLineBuffers();

    updateClock(vMode);

    startTX();

    return true;
}

void VGA::allocateLineBuffers() {}

// =============================================================================
// Ring Buffer: single batch of descriptors recycled by the ISR.
// EOF on last inactive gives safe window while DMA outputs last pixel.
// =============================================================================
void VGA::allocateLineBuffersRing(void **frameBuffer) {
    const unsigned short int *vMode = currentVideoMode();

    int vRes   = vMode[vmodeproperties::vRes];
    int vDiv   = vMode[vmodeproperties::vDiv];
    int hRes   = vMode[vmodeproperties::hRes];
    int vFront = vMode[vmodeproperties::vFront];
    int vSync  = vMode[vmodeproperties::vSync];
    int vBack  = vMode[vmodeproperties::vBack];

    int inactiveSamples = (vMode[vmodeproperties::hFront] + vMode[vmodeproperties::hSync] + vMode[vmodeproperties::hBack] + 3) & ~3;

    // Shared line buffers: allocated once at the worst case of the reserved
    // mode set, then only refilled. A mode switch must not hit the heap.
    if (!ringInactiveBuffer) {
        int capSamples = reservedInactiveSamples > inactiveSamples ? reservedInactiveSamples : inactiveSamples;
        int capHRes = reservedHRes > hRes ? reservedHRes : hRes;
        ringInactiveBuffer = DMABufferDescriptor::allocateBuffer(capSamples, true);
        ringVSyncBuffer    = DMABufferDescriptor::allocateBuffer(capSamples + capHRes, true);
        ringBlankBuffer    = DMABufferDescriptor::allocateBuffer(capSamples + capHRes, true);
    }
    void *inactiveBuffer = ringInactiveBuffer;
    void *vSyncBuffer    = ringVSyncBuffer;
    void *blankBuffer    = ringBlankBuffer;

    const unsigned char sIdle = syncLevels(false, false);
    const unsigned char sH    = syncLevels(true, false);
    const unsigned char sV    = syncLevels(false, true);
    const unsigned char sHV   = syncLevels(true, true);

    // Fill inactive buffer with hsync pattern
    for (int i = 0; i < inactiveSamples; i++) {
        if (i >= (vMode[vmodeproperties::hFront] - CenterH) && i < (vMode[vmodeproperties::hFront] - CenterH + vMode[vmodeproperties::hSync])) {
            ((unsigned char *)inactiveBuffer)[i ^ 2] = sH;
        } else {
            ((unsigned char *)inactiveBuffer)[i ^ 2] = sIdle;
        }
    }

    // Fill vsync and blank buffers
    for (int i = 0; i < inactiveSamples; i++) {
        if (i >= (vMode[vmodeproperties::hFront] - CenterH) && i < (vMode[vmodeproperties::hFront] - CenterH + vMode[vmodeproperties::hSync])) {
            ((unsigned char *)vSyncBuffer)[i ^ 2] = sHV;
            ((unsigned char *)blankBuffer)[i ^ 2] = sH;
        } else {
            ((unsigned char *)vSyncBuffer)[i ^ 2] = sV;
            ((unsigned char *)blankBuffer)[i ^ 2] = sIdle;
        }
    }
    for (int i = inactiveSamples; i < (inactiveSamples + hRes); i++) {
        ((unsigned char *)vSyncBuffer)[i ^ 2] = sV;
        ((unsigned char *)blankBuffer)[i ^ 2] = sIdle;
    }

    // Detect fake scanline mode (isScanlineMode)
    bool scanlineMode = isScanlineMode(vMode);
    const int effectiveVDiv = scanlineMode ? 2 : vDiv;

    // 300-line modes use 10 batch lines, otherwise 8
    int batchLinesLocal = (drawLinesFor(vMode) == 300) ? 10 : RING_BATCH_LINES;
    int descsPerBatch = 2 * batchLinesLocal * effectiveVDiv;

    // Blanking descriptors count
    int blankingCount = (vFront - CenterV) + vSync + (vBack + CenterV);
    int totalDescs = blankingCount + descsPerBatch;

    // Allocate all descriptors in DMA RAM, once, for the largest chain any
    // reserved mode needs. Later modes use a prefix of it.
    if (!dmaBufferDescriptors) {
        allocatedDescCount = reservedDescCount > totalDescs ? reservedDescCount : totalDescs;
        dmaBufferDescriptors = DMABufferDescriptor::allocateDescriptorsRaw(allocatedDescCount);
    }

    // Re-init before chaining: the previous mode may have left an EOF flag or
    // a stale buffer on a descriptor this one uses differently.
    for (int i = 0; i < totalDescs; i++)
        dmaBufferDescriptors[i].init();

    // Chain sequentially
    for (int i = 0; i < totalDescs; i++)
        dmaBufferDescriptors[i].next(dmaBufferDescriptors[(i + 1) % totalDescs]);

    // Fill blanking zone
    int d = 0;
    for (int i = 0; i < (vFront - CenterV); i++)
        dmaBufferDescriptors[d++].setBuffer(blankBuffer, inactiveSamples + hRes);
    for (int i = 0; i < vSync; i++)
        dmaBufferDescriptors[d++].setBuffer(vSyncBuffer, inactiveSamples + hRes);
    for (int i = 0; i < (vBack + CenterV); i++)
        dmaBufferDescriptors[d++].setBuffer(blankBuffer, inactiveSamples + hRes);

    // Fill ring batch
    DMABufferDescriptor *ring = &dmaBufferDescriptors[blankingCount];

    // EOF on second-to-last descriptor in batch (last inactive).
    // When it fires, DMA outputs last pixel -> safe window to modify stqe_next.
    ring[descsPerBatch - 2].setEof(1);

    // Prefill batch with first lines
    int vgaLine = 0;
    for (int i = 0; i < descsPerBatch; i += 2) {
        ring[i].setBuffer(inactiveBuffer, inactiveSamples);
        if (scanlineMode) {
            int fbIdx = (vgaLine & 1) ? (vRes >> 1) : (vgaLine >> 1);
            ring[i + 1].setBuffer(frameBuffer[fbIdx], hRes);
        } else {
            ring[i + 1].setBuffer(frameBuffer[vgaLine / vDiv], hRes);
        }
        vgaLine++;
    }

    // Last pixel loops back to first descriptor of ring
    ring[descsPerBatch - 1].next(ring[0]);

    // Last blanking -> first ring descriptor
    dmaBufferDescriptors[blankingCount - 1].next(ring[0]);

    // Store ring state for ISR
    ringLineIndex = vgaLine;
    ringVDiv = vDiv;
    ringVRes = vRes;
    ringHRes = hRes;
    ringFrameBuffer = frameBuffer;
    ringDesc = ring;
    blankDesc0 = &dmaBufferDescriptors[0];
    ringDescsPerBatch = descsPerBatch;
    ringScanlineMode = scanlineMode;
    ringScanlineBlackIdx = scanlineMode ? (vRes >> 1) : 0;

    // Precompute vsync line snapped to batch step
    int batchStep = descsPerBatch >> 1; // VGA lines per batch
    int rawVsyncLine = vRes - RING_VSYNC_EARLY_LINES;
    if (rawVsyncLine < batchStep) rawVsyncLine = batchStep;
    ringVsyncLine = (rawVsyncLine / batchStep) * batchStep;
}
