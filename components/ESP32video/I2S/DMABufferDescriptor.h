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

#include <stdlib.h>
#include "esp_heap_caps.h"
#include "rom/lldesc.h"
#include "../Tools/Log.h"

class DMABufferDescriptor : protected lldesc_t {
  public:
    static void *allocateBuffer(int bytes, bool clear = true, unsigned long clearValue = 0) {
        bytes = (bytes + 3) & ~3;
        void *b = heap_caps_aligned_alloc(4, bytes, MALLOC_CAP_DMA);

        if (!b)
            DEBUG_PRINTLN("Failed to alloc dma buffer");
        if (clear && b) {
            uint32_t *p = (uint32_t *)b;
            int count = bytes >> 2;
            for (int i = 0; i < count; i++)
                p[i] = clearValue;
        }
        return b;
    }

    // Plain line-buffer array allocator: allocates exactly `count` buffers of
    // `bytes` each. allocateDMABufferArray() below reinterprets 480/400 as
    // "fake scanline mode" and silently allocates a different number of
    // buffers; callers that already know how many lines they need (e.g. one
    // sized for the worst case of a set of modes, so switching mode never
    // reallocates) must use this one instead.
    static void **allocateDMABufferArrayExact(int count, int bytes, bool clear = true, unsigned long clearValue = 0) {
        void **arr = (void **)malloc(count * sizeof(void *));
        if (!arr)
            ERROR("Not enough DMA memory");
        for (int i = 0; i < count; i++) {
            arr[i] = DMABufferDescriptor::allocateBuffer(bytes, clear, clearValue);
            if (!arr[i])
                ERROR("Not enough DMA memory");
        }
        return arr;
    }

    static void **allocateDMABufferArray(int count, int bytes, bool clear = true, unsigned long clearValue = 0) {
        if (count == 480 || count == 400) {
            // Fake scanline modes (480 or 400): yres/2 + 1 buffers (last is black line)
            int nlin = (count >> 1) + 1;
            void **arr = (void **)malloc(nlin * sizeof(void *));
            if (!arr)
                ERROR("Not enough DMA memory");
            for (int i = 0; i < nlin; i++) {
                arr[i] = DMABufferDescriptor::allocateBuffer(bytes, clear, clearValue);
                if (!arr[i])
                    ERROR("Not enough DMA memory");
            }
            return arr;
        } else {
            void **arr = (void **)malloc(count * sizeof(void *));
            if (!arr)
                ERROR("Not enough DMA memory");
            for (int i = 0; i < count; i++) {
                arr[i] = DMABufferDescriptor::allocateBuffer(bytes, clear, clearValue);
                if (!arr[i])
                    ERROR("Not enough DMA memory");
            }
            return arr;
        }
    }

    inline void setBuffer(void *buffer, int bytes) {
        length = bytes;
        size = length;
        buf = (uint8_t *)buffer;
    }

    inline void *buffer() const {
        return (void *)buf;
    }

    inline void init() {
        length = 0;
        size = 0;
        owner = 1;
        sosf = 0;
        buf = (uint8_t *)0;
        offset = 0;
        empty = 0;
        eof = 0;
        qe.stqe_next = 0;
    }

    inline void next(DMABufferDescriptor &nextDesc) {
        qe.stqe_next = &nextDesc;
    }

    inline void setEof(int value) {
        eof = value;
    }

    static DMABufferDescriptor *allocateDescriptorsRaw(int count) {
        DMABufferDescriptor *b = (DMABufferDescriptor *)heap_caps_aligned_alloc(4, sizeof(DMABufferDescriptor) * count, MALLOC_CAP_DMA);
        if (!b)
            DEBUG_PRINTLN("Failed to alloc DMABufferDescriptors");
        for (int i = 0; i < count; i++)
            b[i].init();
        return b;
    }

    inline int sampleCount() const {
        return length >> 2;
    }

    void destroy() {
        if (buf) {
            free((void *)buf);
            buf = 0;
        }
        free(this);
    }
};
