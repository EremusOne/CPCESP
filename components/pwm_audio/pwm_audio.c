/* SPDX-FileCopyrightText: 2022-2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "soc/ledc_struct.h"
#include "pwm_audio.h"

static const char *TAG = "pwm_audio";

#define PWM_AUDIO_CHECK(a, str, ret_val)                          \
    if (!(a))                                                     \
    {                                                             \
        ESP_LOGE(TAG, "%s(%d): %s", __FUNCTION__, __LINE__, str); \
        return (ret_val);                                         \
    }

static const char *PWM_AUDIO_PARAM_ADDR_ERROR = "PWM AUDIO PARAM ADDR ERROR";
static const char *PWM_AUDIO_FRAMERATE_ERROR  = "PWM AUDIO FRAMERATE ERROR";
static const char *PWM_AUDIO_STATUS_ERROR     = "PWM AUDIO STATUS ERROR";
static const char *PWM_AUDIO_ALLOC_ERROR      = "PWM AUDIO ALLOC ERROR";
static const char *PWM_AUDIO_RESOLUTION_ERROR = "PWM AUDIO RESOLUTION ERROR";
static const char *PWM_AUDIO_NOT_INITIALIZED  = "PWM AUDIO Uninitialized";
#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(5, 0, 0)
static const char *PWM_AUDIO_TG_NUM_ERROR     = "PWM AUDIO TIMER GROUP NUMBER ERROR";
static const char *PWM_AUDIO_TIMER_NUM_ERROR  = "PWM AUDIO TIMER NUMBER ERROR";
#endif

#define BUFFER_MIN_SIZE     (256UL)
#define SAMPLE_RATE_MAX     (48000)
#define SAMPLE_RATE_MIN     (8000)
#define CHANNEL_LEFT_INDEX  (0)
#define CHANNEL_RIGHT_INDEX (1)
#define CHANNEL_LEFT_MASK   (0x01)
#define CHANNEL_RIGHT_MASK  (0x02)
#define VOLUME_0DB          (16)

/**
 * LEDC speed mode used for both channels.
 * The ISR relies on HIGH speed: there the new duty is latched by conf1.duty_start alone.
 * LOW speed would also need conf0.low_speed_update (bit 4) on every sample, which the ISR
 * does not write, so switching this without changing the ISR gives silence.
 */
#define PWM_AUDIO_SPEED_MODE LEDC_HIGH_SPEED_MODE

#ifndef TIMER_BASE_CLK
#define TIMER_BASE_CLK 80000000
#endif
#define TIMER_DIVIDER  3 // 16

/**
 * Debug Configuration
 **/
#define ISR_DEBUG 0  /**< INDEBUG SWITCH */
#define ISR_DEBUG_IO_MASK 0x8000

typedef struct {
    char *buf;                         /**< Original pointer */
    volatile uint32_t head;            /**< ending pointer */
    volatile uint32_t tail;            /**< Read pointer */
    volatile uint32_t size;            /**< Buffer size */
    volatile uint32_t is_give;         /**< semaphore give flag */
    SemaphoreHandle_t semaphore_rb;    /**< Semaphore for ringbuffer */
} ringbuf_handle_t;

typedef struct {
    pwm_audio_config_t    config;                          /**< pwm audio config struct */
    ledc_channel_config_t ledc_channel[PWM_AUDIO_CH_MAX];  /**< ledc channel config */
    ledc_timer_config_t   ledc_timer;                      /**< ledc timer config  */
    ringbuf_handle_t      *ringbuf;                        /**< audio ringbuffer pointer */
    uint32_t              channel_mask;                    /**< channel gpio mask */
    uint32_t              channel_set_num;                 /**< channel audio set number */
    int32_t               framerate;                       /*!< frame rates in Hz */
    int32_t               bits_per_sample;                 /*!< bits per sample (8, 16, 32) */
    int32_t               volume;                          /*!< the volume(-VOLUME_0DB ~ VOLUME_0DB) */
    pwm_audio_status_t status;
} pwm_audio_data_t;

/**< ledc some register pointer */
static volatile uint32_t *g_ledc_left_conf1_val  = NULL;
static volatile uint32_t *g_ledc_left_duty_val   = NULL;
static volatile uint32_t *g_ledc_right_conf1_val = NULL;
static volatile uint32_t *g_ledc_right_duty_val  = NULL;

/**
 * conf1 value written on every sample: the channel config read once in pwm_audio_init plus
 * duty_start (bit 31, cleared by hardware after each latch). Writing it as a constant avoids
 * reading conf1 back in the ISR. Valid while nothing else changes the channel's fade fields
 * (duty_inc/num/cycle/scale) during playback: nothing in this project uses LEDC hardware fade.
 */
static uint32_t g_ledc_left_conf1_start  = 0;
static uint32_t g_ledc_right_conf1_start = 0;

/**< pwm audio handle pointer */
static pwm_audio_data_t *g_pwm_audio_handle = NULL;

/**
 * Output mode and ringbuffer resolved once, so the ISR does not read channel_mask,
 * channel_set_num and ringbuf from the handle on every sample.
 * Kept up to date by pwm_audio_update_isr_mode(), called wherever those change.
 */
#define ISR_MODE_LEFT_ONLY 0   /**< only the left channel is configured */
#define ISR_MODE_MONO_BOTH 1   /**< one sample per frame, written to both channels */
#define ISR_MODE_STEREO    2   /**< two samples per frame, one per channel */

static uint32_t g_isr_mode = ISR_MODE_LEFT_ONLY;
static ringbuf_handle_t *g_isr_ringbuf = NULL;

static void pwm_audio_update_isr_mode(void)
{
    pwm_audio_data_t *handle = g_pwm_audio_handle;

    if (handle == NULL) {
        g_isr_ringbuf = NULL;
        g_isr_mode = ISR_MODE_LEFT_ONLY;
        return;
    }

    g_isr_ringbuf = handle->ringbuf;

    if (0 == (handle->channel_mask & CHANNEL_RIGHT_MASK)) {
        g_isr_mode = ISR_MODE_LEFT_ONLY;
    } else {
        g_isr_mode = (handle->channel_set_num == 2) ? ISR_MODE_STEREO : ISR_MODE_MONO_BOTH;
    }
}

static uint8_t volume_table[256] = { 0 };

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
static gptimer_handle_t g_gptimer;
#endif

// The sample interrupt's level (pwm_audio_set_isr_level): 1 unless asked
static int g_isr_level = 1;

void pwm_audio_set_isr_level(int level)
{
    g_isr_level = level < 1 ? 1 : level > 3 ? 3 : level;
}

/**
 * Ringbuffer for pwm audio
 */
static esp_err_t rb_destroy(ringbuf_handle_t *rb)
{
    if (rb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (rb->buf) {
        heap_caps_free(rb->buf);
    }

    if (rb->semaphore_rb) {
        vSemaphoreDelete(rb->semaphore_rb);
    }

    heap_caps_free(rb);
    rb = NULL;
    return ESP_OK;
}

static ringbuf_handle_t *rb_create(uint32_t size)
{
    if (size < (BUFFER_MIN_SIZE << 2)) {
        ESP_LOGE(TAG, "Invalid buffer size, Minimum = %"PRIi32"", (int32_t)(BUFFER_MIN_SIZE << 2));
        return NULL;
    }

    ringbuf_handle_t *rb = NULL;
    char *buf = NULL;

    do {
        bool _success =
            (
                (rb             = heap_caps_malloc(sizeof(ringbuf_handle_t), MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL)) &&
                (buf            = heap_caps_malloc(size, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL))   &&
                (rb->semaphore_rb   = xSemaphoreCreateBinary())

            );

        if (!_success) {
            break;
        }

        rb->is_give = 0;
        rb->buf = buf;
        rb->head = rb->tail = 0;
        rb->size = size;
        return rb;

    } while (0);

    rb_destroy(rb);
    return NULL;
}

static uint32_t IRAM_ATTR rb_get_count(ringbuf_handle_t *rb)
{
    uint32_t tail = rb->tail;

    if (rb->head >= tail) {
        return (rb->head - tail);
    }

    return (rb->size - (tail - rb->head));
}

static uint32_t IRAM_ATTR rb_get_free(ringbuf_handle_t *rb)
{
    /** < Free a byte to judge the ringbuffer direction */
    return (rb->size - rb_get_count(rb) - 1);
}

static esp_err_t rb_flush(ringbuf_handle_t *rb)
{
    rb->tail = rb->head = 0;
    return ESP_OK;
}

/**
 * Copy n bytes through the volume table into the ringbuffer and return the advanced input pointer.
 * The caller guarantees n <= rb_get_free(), so there is no per-byte full check.
 * Single writer: head is only written here and the ISR only reads it, so head, size and buf are
 * kept in locals (no volatile reloads or MEMW per byte) and head is published once at the end.
 * always_inline keeps it inside pwm_audio_write, which lives in IRAM.
 */
static inline __attribute__((always_inline)) const uint8_t *rb_write_block(ringbuf_handle_t *rb, const uint8_t *in, uint32_t n)
{
    char *const buf = rb->buf;
    const uint32_t size = rb->size;
    uint32_t head = rb->head;

    // Run 1: from head up to the end of the buffer
    uint32_t run = size - head;
    if (run > n) run = n;
    for (uint32_t i = 0; i < run; i++) buf[head + i] = volume_table[*in++];
    head += run;
    n -= run;
    if (head == size) head = 0;

    // Run 2: wrapped part from the start of the buffer (n is 0 if there was no wrap)
    for (uint32_t i = 0; i < n; i++) buf[i] = volume_table[*in++];
    head += n;

    rb->head = head;
    return in;
}

static esp_err_t rb_wait_semaphore(ringbuf_handle_t *rb, TickType_t ticks_to_wait)
{
    rb->is_give = 0; /**< As long as it's written, it's allowed to give semaphore again */

    if (xSemaphoreTake(rb->semaphore_rb, ticks_to_wait) == pdTRUE) {
        return ESP_OK;
    }

    return ESP_FAIL;
}

/*
 * Note:
 * In order to improve efficiency, register is operated directly
 */
static inline void ledc_set_left_duty_fast(uint32_t duty_val)
{
    *g_ledc_left_duty_val = (duty_val) << 4; /* Discard decimal part */
    *g_ledc_left_conf1_val = g_ledc_left_conf1_start;
}
static inline void ledc_set_right_duty_fast(uint32_t duty_val)
{
    *g_ledc_right_duty_val = (duty_val) << 4; /* Discard decimal part */
    *g_ledc_right_conf1_val = g_ledc_right_conf1_start;
}

/*
 * Timer group ISR handler
 */

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)

static bool IRAM_ATTR timer_group_isr(gptimer_handle_t timer, const gptimer_alarm_event_data_t *edata, void *user_ctx) {

    if (g_isr_ringbuf == NULL) {
        return false;
    }

#else


static void IRAM_ATTR timer_group_isr(void *para) {

    // int64_t m = xthal_get_ccount();

    // if (g_isr_ringbuf == NULL) {
    //     return;
    // }

    // /* Clear the interrupt */
    // timer_group_clr_intr_status_in_isr(handle->config.tg_num, handle->config.timer_num);
    // /* After the alarm has been triggered we need enable it again, so it is triggered the next time */
    // timer_group_enable_alarm_in_isr(handle->config.tg_num, handle->config.timer_num);


    // Limpiar interrupción y re-habilitar alarma - acceso directo a registros
    // int_clr is write-1-to-clear: a plain write of bit 0 (t0) avoids the read a bitfield
    // assignment generates, and the 0 written to t1 leaves AudioIn's interrupt untouched.
    // config must stay read-modify-write: pwm_audio_stop clears config.enable from another
    // task, and writing a cached value here could restart the timer after it was paused.
    TIMERG0.int_clr_timers.val = 1;
    TIMERG0.hw_timer[0].config.alarm_en = 1;

#endif

    // Per sample only duty and conf1 (constant with duty_start set, see g_ledc_left_conf1_start)
    // are written. conf0 is not:
    // sig_out_en is set by ledc_channel_config() and only ledc_stop() clears it, and
    // low_speed_update is reserved in HIGH speed mode (see PWM_AUDIO_SPEED_MODE).
    // Channel layout resolved in pwm_audio_update_isr_mode(), not read from the handle here
    ringbuf_handle_t *rb = g_isr_ringbuf;

    uint32_t tail = rb->tail;

    if (tail != rb->head) {

        uint32_t wave_data = rb->buf[tail] << 4;

        *g_ledc_left_duty_val = wave_data;
        *g_ledc_left_conf1_val = g_ledc_left_conf1_start;

        // Update tail position
        if (++tail == rb->size) tail = 0;

        const uint32_t mode = g_isr_mode;

        if (mode == ISR_MODE_STEREO) {

            if (tail != rb->head) {

                wave_data = rb->buf[tail] << 4;

                *g_ledc_right_duty_val = wave_data;
                *g_ledc_right_conf1_val = g_ledc_right_conf1_start;

                // Update tail position
                if (++tail == rb->size) tail = 0;

            }

        } else if (mode == ISR_MODE_MONO_BOTH) {

            *g_ledc_right_duty_val = wave_data;
            *g_ledc_right_conf1_val = g_ledc_right_conf1_start;

        }

        rb->tail = tail;

    }

    // Send semaphore when buffer free is more than BUFFER_MIN_SIZE
    uint32_t free_size = rb_get_free(rb);
    if (0 == rb->is_give && free_size > BUFFER_MIN_SIZE) {
        // The execution time of the following code is 2.71 microsecond
        rb->is_give = 1; // To prevent multiple give semaphores
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;
        xSemaphoreGiveFromISR(rb->semaphore_rb, &xHigherPriorityTaskWoken);
        if (xHigherPriorityTaskWoken == pdTRUE) {
            portYIELD_FROM_ISR();
        }
    }

}

esp_err_t pwm_audio_get_status(pwm_audio_status_t *status)
{
    pwm_audio_data_t *handle = g_pwm_audio_handle;
    PWM_AUDIO_CHECK(NULL != handle, PWM_AUDIO_NOT_INITIALIZED, ESP_ERR_INVALID_STATE);
    *status = handle->status;
    return ESP_OK;
}

esp_err_t pwm_audio_get_param(int *rate, int *bits, int *ch)
{
    pwm_audio_data_t *handle = g_pwm_audio_handle;
    PWM_AUDIO_CHECK(NULL != handle, PWM_AUDIO_NOT_INITIALIZED, ESP_ERR_INVALID_STATE);

    if (NULL != rate) {
        *rate = handle->framerate;
    }

    if (NULL != bits) {
        *bits = (int)handle->bits_per_sample;
    }

    if (NULL != ch) {
        *ch = handle->channel_set_num;
    }

    return ESP_OK;
}

esp_err_t pwm_audio_init(const pwm_audio_config_t *cfg)
{
    ESP_LOGI(TAG, "PWM Audio Version: %d.%d.%d",PWM_AUDIO_VER_MAJOR, PWM_AUDIO_VER_MINOR, PWM_AUDIO_VER_PATCH);
    esp_err_t res = ESP_OK;
#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(5, 0, 0)
    PWM_AUDIO_CHECK(cfg->tg_num < TIMER_GROUP_MAX, PWM_AUDIO_TG_NUM_ERROR, ESP_ERR_INVALID_ARG);
    PWM_AUDIO_CHECK(cfg->timer_num < TIMER_MAX, PWM_AUDIO_TIMER_NUM_ERROR, ESP_ERR_INVALID_ARG);
    /**
     * The ISR writes TIMERG0.int_clr_timers and TIMERG0.hw_timer[0] directly, while the rest of the
     * driver uses tg_num/timer_num. Any other timer would be started but never cleared or re-armed,
     * and timer 0 of group 0 would be disturbed instead (AudioIn uses timer 1 of that group in ESPectrum).
     */
    PWM_AUDIO_CHECK(cfg->tg_num == TIMER_GROUP_0 && cfg->timer_num == TIMER_0,
                    "The ISR of this driver only supports timer group 0, timer 0", ESP_ERR_INVALID_ARG);
#endif
    PWM_AUDIO_CHECK(cfg != NULL, PWM_AUDIO_PARAM_ADDR_ERROR, ESP_ERR_INVALID_ARG);
    PWM_AUDIO_CHECK(cfg->duty_resolution <= 10 && cfg->duty_resolution >= 8, PWM_AUDIO_RESOLUTION_ERROR, ESP_ERR_INVALID_ARG);
    PWM_AUDIO_CHECK(NULL == g_pwm_audio_handle, "Already initiate", ESP_ERR_INVALID_STATE);

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
    ESP_LOGI(TAG, "left io: %d | right io: %d | resolution: %dBIT",
             cfg->gpio_num_left, cfg->gpio_num_right, cfg->duty_resolution);
#else
    ESP_LOGI(TAG, "timer: %d:%d | left io: %d | right io: %d | resolution: %dBIT",
             cfg->tg_num, cfg->timer_num, cfg->gpio_num_left, cfg->gpio_num_right, cfg->duty_resolution);
#endif


    pwm_audio_data_t *handle = NULL;

    handle = heap_caps_malloc(sizeof(pwm_audio_data_t), MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
    PWM_AUDIO_CHECK(handle != NULL, PWM_AUDIO_ALLOC_ERROR, ESP_ERR_NO_MEM);
    memset(handle, 0, sizeof(pwm_audio_data_t));

    handle->ringbuf = rb_create(cfg->ringbuf_len);
    PWM_AUDIO_CHECK(handle->ringbuf != NULL, PWM_AUDIO_ALLOC_ERROR, ESP_ERR_NO_MEM);

    handle->config = *cfg;
    g_pwm_audio_handle = handle;
#if (1==ISR_DEBUG)
    gpio_config_t io_conf;
    //disable interrupt
    io_conf.intr_type = GPIO_PIN_INTR_DISABLE;
    //set as output mode
    io_conf.mode = GPIO_MODE_OUTPUT;
    //bit mask of the pins that you want to set,e.g.GPIO18/19
    io_conf.pin_bit_mask = ISR_DEBUG_IO_MASK;
    //disable pull-down mode
    io_conf.pull_down_en = 0;
    //disable pull-up mode
    io_conf.pull_up_en = 0;
    //configure GPIO with the given settings
    gpio_config(&io_conf);
#endif

    /**
     * config ledc to generate pwm
     */
    handle->channel_mask = 0;
    handle->ledc_channel[CHANNEL_LEFT_INDEX].gpio_num = -1;
    handle->ledc_channel[CHANNEL_RIGHT_INDEX].gpio_num = -1;

    if (handle->config.gpio_num_left >= 0) {
        handle->ledc_channel[CHANNEL_LEFT_INDEX].channel = handle->config.ledc_channel_left;
        handle->ledc_channel[CHANNEL_LEFT_INDEX].duty = 0;
        handle->ledc_channel[CHANNEL_LEFT_INDEX].gpio_num = handle->config.gpio_num_left;
        handle->ledc_channel[CHANNEL_LEFT_INDEX].speed_mode = PWM_AUDIO_SPEED_MODE;
        handle->ledc_channel[CHANNEL_LEFT_INDEX].hpoint = 0;
        handle->ledc_channel[CHANNEL_LEFT_INDEX].timer_sel = handle->config.ledc_timer_sel;
        handle->ledc_channel[CHANNEL_LEFT_INDEX].intr_type = LEDC_INTR_DISABLE;
        res = ledc_channel_config(&handle->ledc_channel[CHANNEL_LEFT_INDEX]);
        PWM_AUDIO_CHECK(ESP_OK == res, "LEDC channel left configuration failed", ESP_ERR_INVALID_ARG);
        handle->channel_mask |= CHANNEL_LEFT_MASK;
    }

    if (handle->config.gpio_num_right >= 0) {
        handle->ledc_channel[CHANNEL_RIGHT_INDEX].channel = handle->config.ledc_channel_right;
        handle->ledc_channel[CHANNEL_RIGHT_INDEX].duty = 0;
        handle->ledc_channel[CHANNEL_RIGHT_INDEX].gpio_num = handle->config.gpio_num_right;
        handle->ledc_channel[CHANNEL_RIGHT_INDEX].speed_mode = PWM_AUDIO_SPEED_MODE;
        handle->ledc_channel[CHANNEL_RIGHT_INDEX].hpoint = 0;
        handle->ledc_channel[CHANNEL_RIGHT_INDEX].timer_sel = handle->config.ledc_timer_sel;
        handle->ledc_channel[CHANNEL_RIGHT_INDEX].intr_type = LEDC_INTR_DISABLE;
        res = ledc_channel_config(&handle->ledc_channel[CHANNEL_RIGHT_INDEX]);
        PWM_AUDIO_CHECK(ESP_OK == res, "LEDC channel right configuration failed", ESP_ERR_INVALID_ARG);
        handle->channel_mask |= CHANNEL_RIGHT_MASK;
    }

    PWM_AUDIO_CHECK(0 != handle->channel_mask, "Assign at least one channel gpio", ESP_ERR_INVALID_ARG);

    pwm_audio_update_isr_mode(); // channel_set_num still comes later, in pwm_audio_set_param()

#ifdef CONFIG_IDF_TARGET_ESP32S2
    handle->ledc_timer.clk_cfg = LEDC_USE_APB_CLK;
#endif
    handle->ledc_timer.speed_mode = PWM_AUDIO_SPEED_MODE;
    handle->ledc_timer.duty_resolution = handle->config.duty_resolution;
    handle->ledc_timer.timer_num = handle->config.ledc_timer_sel;
    uint32_t freq = (APB_CLK_FREQ / (1 << handle->ledc_timer.duty_resolution));
    handle->ledc_timer.freq_hz = freq - (freq % 1000); // fixed PWM frequency ,It's a multiple of 1000
    res = ledc_timer_config(&handle->ledc_timer);
    PWM_AUDIO_CHECK(res == ESP_OK, "LEDC timer configuration failed", ESP_ERR_INVALID_ARG);

    /**
     * Get the address of LEDC register to reduce the addressing time
     */
    g_ledc_left_duty_val = &LEDC.channel_group[handle->ledc_timer.speed_mode].channel[handle->ledc_channel[CHANNEL_LEFT_INDEX].channel].duty.val;
    g_ledc_left_conf1_val = &LEDC.channel_group[handle->ledc_timer.speed_mode].channel[handle->ledc_channel[CHANNEL_LEFT_INDEX].channel].conf1.val;
    g_ledc_right_duty_val = &LEDC.channel_group[handle->ledc_timer.speed_mode].channel[handle->ledc_channel[CHANNEL_RIGHT_INDEX].channel].duty.val;
    g_ledc_right_conf1_val = &LEDC.channel_group[handle->ledc_timer.speed_mode].channel[handle->ledc_channel[CHANNEL_RIGHT_INDEX].channel].conf1.val;

    g_ledc_left_conf1_start  = *g_ledc_left_conf1_val  | 0x80000000;
    g_ledc_right_conf1_start = *g_ledc_right_conf1_val | 0x80000000;

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
    gptimer_config_t timer_config = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = TIMER_BASE_CLK / TIMER_DIVIDER,
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 1, 0)
        .intr_priority = g_isr_level > 1 ? g_isr_level : 0,     // 0: as before, the driver's choice
#endif
    };

    gptimer_event_callbacks_t cbs = {
        .on_alarm = timer_group_isr,
    };

    res = gptimer_new_timer(&timer_config, &g_gptimer);
    PWM_AUDIO_CHECK(ESP_OK == res, "gptimer configuration failed", res);
    res = gptimer_register_event_callbacks(g_gptimer, &cbs, NULL);
    PWM_AUDIO_CHECK(ESP_OK == res, "gptimer register event callback failed", res);
#else
    /* Select and initialize basic parameters of the timer */
    timer_config_t config = {
        .divider = TIMER_DIVIDER,
        .counter_dir = TIMER_COUNT_UP,
        .counter_en = TIMER_PAUSE,
        .alarm_en = TIMER_ALARM_EN,
        .intr_type = TIMER_INTR_LEVEL,
        .auto_reload = 1,
    };
#ifdef TIMER_GROUP_SUPPORTS_XTAL_CLOCK
    config.clk_src = TIMER_SRC_CLK_APB;  /* ESP32-S2 specific control bit !!!*/
#endif
    res = timer_init(handle->config.tg_num, handle->config.timer_num, &config);
    PWM_AUDIO_CHECK(ESP_OK == res, "Timer group configuration failed", res);
    const int level = g_isr_level == 3 ? ESP_INTR_FLAG_LEVEL3 : g_isr_level == 2 ? ESP_INTR_FLAG_LEVEL2 : 0;
    res = timer_isr_register(handle->config.tg_num, handle->config.timer_num, timer_group_isr, NULL, ESP_INTR_FLAG_IRAM | level, NULL);
    PWM_AUDIO_CHECK(ESP_OK == res, "Timer register event callback failed", res);
#endif
    /**< set a initial parameter */
    res = pwm_audio_set_param(16000, 8, 2);
    PWM_AUDIO_CHECK(ESP_OK == res, "Set parameter failed", ESP_FAIL);

    pwm_audio_set_volume(0);

    handle->status = PWM_AUDIO_STATUS_IDLE;

    return ESP_OK;
}

// esp_err_t pwm_audio_set_param(int rate, ledc_timer_bit_t bits, int ch)
esp_err_t pwm_audio_set_param(int rate, int bits, int ch) {

    esp_err_t res = ESP_OK;

    PWM_AUDIO_CHECK(g_pwm_audio_handle->status != PWM_AUDIO_STATUS_BUSY, PWM_AUDIO_STATUS_ERROR, ESP_ERR_INVALID_ARG);
    PWM_AUDIO_CHECK(rate <= SAMPLE_RATE_MAX && rate >= SAMPLE_RATE_MIN, PWM_AUDIO_FRAMERATE_ERROR, ESP_ERR_INVALID_ARG);
    PWM_AUDIO_CHECK(bits == 32 || bits == 16 || bits == 8, " Unsupported Bit width, only support 8, 16, 32", ESP_ERR_INVALID_ARG);
    PWM_AUDIO_CHECK(ch <= 2 && ch >= 1, "Unsupported channel number, only support mono and stereo", ESP_ERR_INVALID_ARG);

    pwm_audio_data_t *handle = g_pwm_audio_handle;

    handle->framerate = rate;
    handle->bits_per_sample = bits;
    handle->channel_set_num = ch;
    pwm_audio_update_isr_mode();

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
    gptimer_set_raw_count(g_gptimer, 0x00000000ULL);
    /* Configure the alarm value and the interrupt on alarm. */
    gptimer_alarm_config_t alarm_config = {
        .reload_count = 0,
        .alarm_count = (TIMER_BASE_CLK / TIMER_DIVIDER) / handle->framerate,
        .flags.auto_reload_on_alarm = true, // enable auto-reload
    };

    res = gptimer_set_alarm_action(g_gptimer, &alarm_config);
#else
    /* Timer's counter will initially start from value below. Also, if auto_reload is set, this value will be automatically reload on alarm */
    timer_set_counter_value(handle->config.tg_num, handle->config.timer_num, 0x00000000ULL);
    /* Configure the alarm value and the interrupt on alarm. */
    res = timer_set_alarm_value(handle->config.tg_num, handle->config.timer_num, ((TIMER_BASE_CLK / TIMER_DIVIDER) / handle->framerate) - 1);
#endif
    PWM_AUDIO_CHECK(ESP_OK == res, "pwm_audio set param failed", res);
    return ESP_OK;
}

esp_err_t pwm_audio_set_sample_rate(int rate)
{
    esp_err_t res;
    PWM_AUDIO_CHECK(NULL != g_pwm_audio_handle, PWM_AUDIO_NOT_INITIALIZED, ESP_ERR_INVALID_STATE);
    // PWM_AUDIO_CHECK(g_pwm_audio_handle->status != PWM_AUDIO_STATUS_BUSY, PWM_AUDIO_STATUS_ERROR, ESP_ERR_INVALID_ARG);
    PWM_AUDIO_CHECK(rate <= SAMPLE_RATE_MAX && rate >= SAMPLE_RATE_MIN, PWM_AUDIO_FRAMERATE_ERROR, ESP_ERR_INVALID_ARG);

    pwm_audio_data_t *handle = g_pwm_audio_handle;
    handle->framerate = rate;
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
    gptimer_alarm_config_t alarm_config = {
        .reload_count = 0,
        .alarm_count = (TIMER_BASE_CLK / TIMER_DIVIDER) / handle->framerate,
        .flags.auto_reload_on_alarm = true, // enable auto-reload
    };
    res = gptimer_set_alarm_action(g_gptimer, &alarm_config);
#else
    res = timer_set_alarm_value(handle->config.tg_num, handle->config.timer_num, ((TIMER_BASE_CLK / TIMER_DIVIDER) / handle->framerate) - 1);
#endif
    PWM_AUDIO_CHECK(ESP_OK == res, "pwm_audio set sample rate failed", res);
    return ESP_OK;
}

esp_err_t pwm_audio_set_channel_num(int8_t ch) {
    pwm_audio_data_t *handle = g_pwm_audio_handle;
    PWM_AUDIO_CHECK(NULL != handle, PWM_AUDIO_NOT_INITIALIZED, ESP_ERR_INVALID_STATE);
    PWM_AUDIO_CHECK(ch <= 2 && ch >= 1, "Unsupported channel number, only support mono and stereo", ESP_ERR_INVALID_ARG);
    handle->channel_set_num = ch;
    pwm_audio_update_isr_mode();
    return ESP_OK;
}

esp_err_t pwm_audio_set_volume(int8_t volume)
{
    pwm_audio_data_t *handle = g_pwm_audio_handle;
    PWM_AUDIO_CHECK(NULL != handle, PWM_AUDIO_NOT_INITIALIZED, ESP_ERR_INVALID_STATE);
    if (volume < 0) {
        PWM_AUDIO_CHECK(-volume <= VOLUME_0DB, "Volume is too small", ESP_ERR_INVALID_ARG);
    } else {
        PWM_AUDIO_CHECK(volume <= VOLUME_0DB, "Volume is too large", ESP_ERR_INVALID_ARG);
    }

    handle->volume = volume + VOLUME_0DB;

    for (int i = 0; i < 256; i++)
        volume_table[i] = ((i * handle->volume) >> 4) & 0xff;

    return ESP_OK;
}

esp_err_t pwm_audio_get_volume(int8_t *volume)
{
    pwm_audio_data_t *handle = g_pwm_audio_handle;
    PWM_AUDIO_CHECK(NULL != handle, PWM_AUDIO_NOT_INITIALIZED, ESP_ERR_INVALID_STATE);
    PWM_AUDIO_CHECK(NULL != volume, PWM_AUDIO_PARAM_ADDR_ERROR, ESP_ERR_INVALID_ARG);
    *volume = handle->volume;
    return ESP_OK;
}

esp_err_t IRAM_ATTR pwm_audio_write(const uint8_t *inbuf, size_t inbuf_len, size_t *bytes_written, TickType_t ticks_to_wait) {

    // pwm_audio_data_t *handle = g_pwm_audio_handle;
    ringbuf_handle_t *const rb = g_pwm_audio_handle->ringbuf;
    const int numchannels = g_pwm_audio_handle->channel_set_num;

    *bytes_written = inbuf_len;

    esp_err_t res = ESP_OK;

    const TickType_t start_ticks = xTaskGetTickCount();

    while (true) {

        uint32_t free = rb_get_free(rb);

        if (ESP_OK == rb_wait_semaphore(rb, ticks_to_wait)) {

            // inbuf_len counts frames but free counts bytes: only whole frames are written,
            // so a stereo frame is never split and the ISR's L,R byte pairing stays in phase.
            // numchannels is 1 or 2 (checked in pwm_audio_set_param / pwm_audio_set_channel_num).
            const uint32_t free_frames = free >> (numchannels - 1);

            if (inbuf_len > free_frames) {

                inbuf_len -= free_frames;
                inbuf = rb_write_block(rb, inbuf, free_frames << (numchannels - 1));

            } else {

                rb_write_block(rb, inbuf, inbuf_len << (numchannels - 1));

                return res;

            }

        } else res = ESP_FAIL;

        if ((xTaskGetTickCount() - start_ticks) >= ticks_to_wait) {
            *bytes_written = *bytes_written - inbuf_len;
            return res;
        }

    }

}

esp_err_t pwm_audio_start(void)
{
    esp_err_t res;
    pwm_audio_data_t *handle = g_pwm_audio_handle;
    PWM_AUDIO_CHECK(NULL != handle, PWM_AUDIO_NOT_INITIALIZED, ESP_ERR_INVALID_STATE);
    PWM_AUDIO_CHECK(handle->status == PWM_AUDIO_STATUS_IDLE, PWM_AUDIO_STATUS_ERROR, ESP_ERR_INVALID_STATE);
    handle->status = PWM_AUDIO_STATUS_BUSY;

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
    res = gptimer_enable(g_gptimer);
    PWM_AUDIO_CHECK(res == ESP_OK, "gptimer enable fail", res);
    res = gptimer_start(g_gptimer);
    PWM_AUDIO_CHECK(res == ESP_OK, "gptimer start fail", res);
#else
    res = timer_enable_intr(handle->config.tg_num, handle->config.timer_num);
    PWM_AUDIO_CHECK(res == ESP_OK, "timer enable Interrupt fail", res);
    res = timer_start(handle->config.tg_num, handle->config.timer_num);
    PWM_AUDIO_CHECK(res == ESP_OK, "timer start fail", res);
#endif
    return ESP_OK;
}

esp_err_t pwm_audio_stop(void)
{
    esp_err_t res;
    pwm_audio_data_t *handle = g_pwm_audio_handle;
    PWM_AUDIO_CHECK(NULL != handle, PWM_AUDIO_NOT_INITIALIZED, ESP_ERR_INVALID_STATE);
    PWM_AUDIO_CHECK(handle->status == PWM_AUDIO_STATUS_BUSY, PWM_AUDIO_STATUS_ERROR, ESP_ERR_INVALID_STATE);

    /**< just disable timer ,keep pwm output to reduce switching nosie */
    /**< timer disable interrupt */
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
    res = gptimer_stop(g_gptimer);
    PWM_AUDIO_CHECK(res == ESP_OK, "gptimer stop failed", res);
    res = gptimer_disable(g_gptimer);
    PWM_AUDIO_CHECK(res == ESP_OK, "gptimer disable failed", res);
#else
    res = timer_pause(handle->config.tg_num, handle->config.timer_num);
    PWM_AUDIO_CHECK(res == ESP_OK, "timer pause failed", res);
    res = timer_disable_intr(handle->config.tg_num, handle->config.timer_num);
    PWM_AUDIO_CHECK(res == ESP_OK, "timer disable failed", res);
#endif
    rb_flush(handle->ringbuf);  /**< flush ringbuf, avoid play noise */
    handle->status = PWM_AUDIO_STATUS_IDLE;
    return ESP_OK;
}

esp_err_t pwm_audio_deinit(void)
{
    esp_err_t res;
    pwm_audio_data_t *handle = g_pwm_audio_handle;
    PWM_AUDIO_CHECK(handle != NULL, PWM_AUDIO_PARAM_ADDR_ERROR, ESP_FAIL);
    handle->status = PWM_AUDIO_STATUS_UN_INIT;

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
    res = gptimer_del_timer(g_gptimer);
    PWM_AUDIO_CHECK(res == ESP_OK, "gptimer del failed", res);
#else
    res = timer_deinit(handle->config.tg_num, handle->config.timer_num);
    PWM_AUDIO_CHECK(res == ESP_OK, "timer deinit failed", res);
#endif

    for (size_t i = 0; i < PWM_AUDIO_CH_MAX; i++) {
        if (handle->ledc_channel[i].gpio_num >= 0) {
            ledc_stop(handle->ledc_channel[i].speed_mode, handle->ledc_channel[i].channel, 0);
        }
    }

    /**< set the channel gpios input mode */
    for (size_t i = 0; i < PWM_AUDIO_CH_MAX; i++) {
        if (handle->ledc_channel[i].gpio_num >= 0) {
            gpio_set_direction(handle->ledc_channel[i].gpio_num, GPIO_MODE_INPUT);
        }
    }

    g_isr_ringbuf = NULL; // Before freeing it: the ISR reads the ringbuffer through this pointer
    rb_destroy(handle->ringbuf);
    heap_caps_free(handle);
    g_pwm_audio_handle = NULL;
    return ESP_OK;
}

uint32_t pwm_audio_rbstats(void)
{

    pwm_audio_data_t *handle = g_pwm_audio_handle;

    return rb_get_count(handle->ringbuf);

}