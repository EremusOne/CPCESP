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

#include "esp_heap_caps.h"
#include "soc/soc.h"
#include "soc/gpio_sig_map.h"
#include "soc/i2s_reg.h"
#include "soc/i2s_struct.h"
#include "soc/io_mux_reg.h"
#include "driver/gpio.h"
#include "driver/periph_ctrl.h"
#include "rom/lldesc.h"
#include "DMABufferDescriptor.h"

// How many VGA lines before the end of the active area to signal vsync
// to the emulator main loop.
#define RING_VSYNC_EARLY_LINES 8

// VGA lines per ring batch. Higher = fewer ISR calls but more DMA descriptors.
#define RING_BATCH_LINES 8

class I2S {
  public:
    int i2sIndex;
    intr_handle_t interruptHandle;
    int dmaBufferDescriptorActive;
    DMABufferDescriptor *dmaBufferDescriptors;
    volatile bool stopSignal;

    I2S(const int i2sIndex = 0);
    void reset();

    // Reprograms only the clock (APLL + dividers) for a new video mode.
    // Everything else (pin routing, FIFO/DMA config, interrupt) is left
    // untouched, so this can retime an already initialized I2S on the fly.
    // TX must be stopped while it runs.
    void updateClock(const unsigned short int *videoMode);

    void stop();
    void i2sStop();
    void startTX();
    void resetDMA();
    void resetFIFO();
    bool initParallelOutputMode(const int *pinMap, const unsigned short int *videoMode, const int bitCount = 8, int wordSelect = -1, int baseClock = -1);
    DMABufferDescriptor *firstDescriptorAddress() const;

    void (*interruptStaticChild)(void *arg) = 0;

    // Bit width the parallel output was configured with, kept so updateClock()
    // can restore sample_rate_conf without the caller passing it again.
    int i2sBitCount = 8;

    // Ring DMA: single batch of descriptors recycled by ISR.
    // EOF on last inactive desc -> ISR runs while DMA outputs last pixel ->
    // safe window to modify stqe_next and buf pointers.
    volatile int ringLineIndex;       // Next VGA scanline to prepare
    int ringVDiv;                     // Vertical line repeat factor
    int ringVRes;                     // Total VGA active scanlines
    int ringHRes;                     // Horizontal resolution in bytes
    void **ringFrameBuffer;           // Pointer to frameBuffer[] array
    DMABufferDescriptor *ringDesc;    // First descriptor of the batch
    DMABufferDescriptor *blankDesc0;  // First blanking descriptor
    int ringDescsPerBatch;            // Descriptors in the batch
    bool ringScanlineMode;            // True for fake scanline modes (400 lines or more, vDiv=1)
    int ringScanlineBlackIdx;         // Black line index in scanline mode
    int ringVsyncLine;                // VGA line at which vsync is signaled

  protected:
    virtual bool useInterrupt();

  private:
    static void interruptStatic(void *arg);
};
