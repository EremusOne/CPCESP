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

#include "I2S.h"
#include "../Tools/Log.h"
#include "../VGA/VGA.h"
#include <soc/rtc.h>
#include <driver/rtc_io.h>

static i2s_dev_t *i2sDevices[] = {&I2S0, &I2S1};

I2S::I2S(const int i2sIndex) {
    const periph_module_t deviceModule[] = {PERIPH_I2S0_MODULE, PERIPH_I2S1_MODULE};
    this->i2sIndex = i2sIndex;
    periph_module_enable(deviceModule[i2sIndex]);
    interruptHandle = 0;
    dmaBufferDescriptorActive = 0;
    dmaBufferDescriptors = 0;
    stopSignal = false;
    interruptStaticChild = 0;
}

IRAM_ATTR void I2S::interruptStatic(void *arg) {
    volatile I2S *i2s = (volatile I2S *)arg;

    if (GET_PERI_REG_BITS(I2S_INT_ST_REG(i2s->i2sIndex), I2S_OUT_EOF_INT_ST_V, I2S_OUT_EOF_INT_ST_S)) {
        if (i2s->interruptStaticChild)
            i2s->interruptStaticChild((void *)i2s);
    }

    // Clear I2S interrupt flags
    REG_WRITE(I2S_INT_CLR_REG(i2s->i2sIndex), (REG_READ(I2S_INT_ST_REG(i2s->i2sIndex)) & 0xffffffc0) | 0x3f);
}

void I2S::reset() {
    volatile i2s_dev_t &i2s = *i2sDevices[i2sIndex];
    const unsigned long lc_conf_reset_flags = I2S_IN_RST_M | I2S_OUT_RST_M | I2S_AHBM_RST_M | I2S_AHBM_FIFO_RST_M;
    i2s.lc_conf.val |= lc_conf_reset_flags;
    i2s.lc_conf.val &= ~lc_conf_reset_flags;

    const uint32_t conf_reset_flags = I2S_RX_RESET_M | I2S_RX_FIFO_RESET_M | I2S_TX_RESET_M | I2S_TX_FIFO_RESET_M;
    i2s.conf.val |= conf_reset_flags;
    i2s.conf.val &= ~conf_reset_flags;
    while (i2s.state.rx_fifo_reset_back)
        ;
}

void I2S::stop() {
    i2sStop();
}

void I2S::i2sStop() {
    volatile i2s_dev_t &i2s = *i2sDevices[i2sIndex];
    if (interruptHandle) {
        esp_intr_disable(interruptHandle);
    }
    reset();
    i2s.conf.rx_start = 0;
    i2s.conf.tx_start = 0;
}

void I2S::startTX() {
    volatile i2s_dev_t &i2s = *i2sDevices[i2sIndex];
    if (interruptHandle) {
        esp_intr_disable(interruptHandle);
    }
    reset();
    i2s.lc_conf.val = I2S_OUT_DATA_BURST_EN | I2S_OUTDSCR_BURST_EN;
    dmaBufferDescriptorActive = 0;
    i2s.out_link.addr = (uint32_t)firstDescriptorAddress();
    i2s.out_link.start = 1;
    i2s.int_clr.val = i2s.int_raw.val;
    i2s.int_ena.val = 0;
    if (useInterrupt()) {
        i2s.int_ena.out_eof = 1;
        if (interruptHandle) {
            esp_intr_enable(interruptHandle);
        }
    }
    i2s.conf.tx_start = 1;
}

void I2S::resetDMA() {
    volatile i2s_dev_t &i2s = *i2sDevices[i2sIndex];
    i2s.lc_conf.in_rst = 1;
    i2s.lc_conf.in_rst = 0;
    i2s.lc_conf.out_rst = 1;
    i2s.lc_conf.out_rst = 0;
}

void I2S::resetFIFO() {
    volatile i2s_dev_t &i2s = *i2sDevices[i2sIndex];
    i2s.conf.rx_fifo_reset = 1;
    i2s.conf.rx_fifo_reset = 0;
    i2s.conf.tx_fifo_reset = 1;
    i2s.conf.tx_fifo_reset = 0;
}

DMABufferDescriptor *I2S::firstDescriptorAddress() const {
    return &dmaBufferDescriptors[0];
}

bool I2S::useInterrupt() {
    return false;
}

bool I2S::initParallelOutputMode(const int *pinMap, const unsigned short int *videoMode, const int bitCount, int wordSelect, int baseClock) {
    volatile i2s_dev_t &i2s = *i2sDevices[i2sIndex];
    const int deviceBaseIndex[] = {I2S0O_DATA_OUT0_IDX, I2S1O_DATA_OUT0_IDX};
    const int deviceClockIndex[] = {I2S0O_BCK_OUT_IDX, I2S1O_BCK_OUT_IDX};
    const int deviceWordSelectIndex[] = {I2S0O_WS_OUT_IDX, I2S1O_WS_OUT_IDX};
    const periph_module_t deviceModule[] = {PERIPH_I2S0_MODULE, PERIPH_I2S1_MODULE};

    for (int i = 0; i < bitCount; i++) {
        if (pinMap[i] > -1) {
            PIN_FUNC_SELECT(GPIO_PIN_MUX_REG[pinMap[i]], PIN_FUNC_GPIO);
            gpio_set_direction((gpio_num_t)pinMap[i], (gpio_mode_t)GPIO_MODE_DEF_OUTPUT);
            if (i2sIndex == 1) {
                if (bitCount == 16)
                    gpio_matrix_out(pinMap[i], deviceBaseIndex[i2sIndex] + i + 8, false, false);
                else
                    gpio_matrix_out(pinMap[i], deviceBaseIndex[i2sIndex] + i, false, false);
            } else {
                gpio_matrix_out(pinMap[i], deviceBaseIndex[i2sIndex] + i + 24 - bitCount, false, false);
            }
        }
    }
    if (baseClock > -1)
        gpio_matrix_out(baseClock, deviceClockIndex[i2sIndex], false, false);
    if (wordSelect > -1)
        gpio_matrix_out(wordSelect, deviceWordSelectIndex[i2sIndex], false, false);

    periph_module_enable(deviceModule[i2sIndex]);

    i2s.conf.tx_reset = 1;
    i2s.conf.tx_reset = 0;
    i2s.conf.rx_reset = 1;
    i2s.conf.rx_reset = 0;

    resetFIFO();
    resetDMA();

    // Parallel mode
    i2s.conf2.val = 0;
    i2s.conf2.lcd_en = 1;
    i2s.conf2.lcd_tx_wrx2_en = 1;
    i2s.conf2.lcd_tx_sdx2_en = 0;

    i2sBitCount = bitCount;
    updateClock(videoMode);

    i2s.fifo_conf.val = 0;
    i2s.fifo_conf.tx_fifo_mod_force_en = 1;
    i2s.fifo_conf.tx_fifo_mod = 1;   // Byte packing 0A0B_0C0D = 1
    i2s.fifo_conf.tx_data_num = 32;  // FIFO length
    i2s.fifo_conf.dscr_en = 1;       // Use DMA

    i2s.conf1.val = 0;
    i2s.conf1.tx_stop_en = 0;
    i2s.conf1.tx_pcm_bypass = 1;

    i2s.conf_chan.val = 0;
    i2s.conf_chan.tx_chan_mod = 1;

    i2s.conf.tx_right_first = 1;
    i2s.timing.val = 0;

    i2s.conf.tx_msb_right = 0;
    i2s.conf.tx_msb_shift = 0;
    i2s.conf.tx_mono = 0;

    // Allocate interrupt if requested. One-shot: retiming the output for a
    // different video mode must not allocate a second handler.
    if (useInterrupt() && !interruptHandle) {
        const int interruptSource[] = {ETS_I2S0_INTR_SOURCE, ETS_I2S1_INTR_SOURCE};
        esp_intr_alloc(interruptSource[i2sIndex], ESP_INTR_FLAG_LEVEL3 | ESP_INTR_FLAG_IRAM, interruptStatic, this, &interruptHandle);
    }

    return true;
}

// Programs the APLL and the I2S clock dividers for the given video mode.
// Split out of initParallelOutputMode() so a running output can be retimed
// for a machine with a different frame rate without redoing the pin routing
// or reallocating the interrupt. Call with TX stopped.
void I2S::updateClock(const unsigned short int *videoMode) {
    volatile i2s_dev_t &i2s = *i2sDevices[i2sIndex];

    int clockN = 2, clockA = 1, clockB = 0, clockDiv = 1;

#ifdef ESP32_CHIPREV0
    rtc_clk_apll_enable(true, 0, 0, videoMode[vmodeproperties::r0sdm2], videoMode[vmodeproperties::r0odiv]);
#else
    rtc_clk_apll_enable(true, videoMode[vmodeproperties::r1sdm0], videoMode[vmodeproperties::r1sdm1], videoMode[vmodeproperties::r1sdm2], videoMode[vmodeproperties::r1odiv]);
#endif

    i2s.sample_rate_conf.val = 0;
    i2s.sample_rate_conf.tx_bits_mod = i2sBitCount;
    i2s.sample_rate_conf.tx_bck_div_num = clockDiv;

    i2s.clkm_conf.val = 0;
    i2s.clkm_conf.clka_en = 1;
    i2s.clkm_conf.clkm_div_num = clockN;
    i2s.clkm_conf.clkm_div_a = clockA;
    i2s.clkm_conf.clkm_div_b = clockB;
}
