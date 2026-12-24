/**
 * =============================================================================
 * FSR ADC DRIVER — fsr_adc.c
 * ESP-IDF v5.5 — 8 FSR sensors (FSR2 through FSR9), FSR1 removed
 * =============================================================================
 *
 * Safe Pin Layout (Zero-Drift & Zero-Touch Pins):
 *   Index 0 -> FSR2 -> GPIO 25 (D25)  / ADC2_CH8
 *   Index 1 -> FSR3 -> GPIO 27 (D27)  / ADC2_CH7
 *   Index 2 -> FSR4 -> GPIO 36 (VP)   / ADC1_CH0  (Pure input analog)
 *   Index 3 -> FSR5 -> GPIO 26 (D26)  / ADC2_CH9
 *   Index 4 -> FSR6 -> GPIO 14 (D14)  / ADC2_CH6  (Standard clean ADC, no touch circuitry)
 *   Index 5 -> FSR7 -> GPIO 35 (D35)  / ADC1_CH7
 *   Index 6 -> FSR8 -> GPIO 34 (D34)  / ADC1_CH6
 *   Index 7 -> FSR9 -> GPIO 39 (VN)   / ADC1_CH3
 *
 * Bluetooth Low Energy (BLE):
 *   Fully supported on NimBLE. No conflict with any ADC channels.
 * =============================================================================
 */

#include "fsr_adc.h"
#include "esp_adc/adc_oneshot.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static const char *TAG = "FSR_ADC";

/* --------------------------------------------------------------------------
 * Configuration
 * -------------------------------------------------------------------------- */
#define ADC_OVERSAMPLE          16
#define ADC_SAMPLE_DELAY_US     20
#define ADC_ATTENUATION         ADC_ATTEN_DB_12
#define ADC_RESOLUTION          ADC_BITWIDTH_12
#define ADC_MIN_VALUE           0
#define ADC_MAX_VALUE           4095
#define EMA_ALPHA               0.10f
#define EMA_OLD_WEIGHT          0.90f

#define SENSOR_DEADBAND         15
#define SENSOR_MAX_STEP         600
#define BASELINE_TRACKING_LIMIT 120
#define BASELINE_ALPHA          0.002f

/* --------------------------------------------------------------------------
 * Pin mapping (Safe Layout with D14 for FSR6)
 * -------------------------------------------------------------------------- */
typedef struct {
    adc_unit_t    unit;
    adc_channel_t channel;
} fsr_pin_config_t;

static const fsr_pin_config_t s_fsr_pins[FSR_COUNT] = {
    { ADC_UNIT_2, ADC_CHANNEL_8 },   /* FSR2 -> GPIO 25 (D25) */
    { ADC_UNIT_2, ADC_CHANNEL_7 },   /* FSR3 -> GPIO 27 (D27) */
    { ADC_UNIT_1, ADC_CHANNEL_0 },   /* FSR4 -> GPIO 36 / VP (SENSOR_VP) */
    { ADC_UNIT_2, ADC_CHANNEL_9 },   /* FSR5 -> GPIO 26 (D26) */
    { ADC_UNIT_2, ADC_CHANNEL_6 },   /* FSR6 -> GPIO 14 (D14) */
    { ADC_UNIT_1, ADC_CHANNEL_7 },   /* FSR7 -> GPIO 35 (D35) */
    { ADC_UNIT_1, ADC_CHANNEL_6 },   /* FSR8 -> GPIO 34 (D34) */
    { ADC_UNIT_1, ADC_CHANNEL_3 }    /* FSR9 -> GPIO 39 / VN (SENSOR_VN) */
};

/* --------------------------------------------------------------------------
 * Per-channel Gain Multipliers (1.0 = standard, 0.90 = 10% attenuation)
 * -------------------------------------------------------------------------- */
static const float s_fsr_gain[FSR_COUNT] = {
    1.00f,  /* FSR2 */
    1.00f,  /* FSR3 */
    0.90f,  /* FSR4 (GPIO 36/VP) - 10% sensitivity reduction */
    1.00f,  /* FSR5 */
    1.00f,  /* FSR6 (GPIO 14/D14) */
    1.00f,  /* FSR7 */
    1.00f,  /* FSR8 */
    1.00f   /* FSR9 (GPIO 39/VN) */
};

/* --------------------------------------------------------------------------
 * Driver state
 * -------------------------------------------------------------------------- */
static adc_oneshot_unit_handle_t s_adc1_handle = NULL;
static adc_oneshot_unit_handle_t s_adc2_handle = NULL;

static float    s_ema_value[FSR_COUNT];
static bool     s_ema_initialized[FSR_COUNT];
static int      s_adc2_last_value[FSR_COUNT];
static uint32_t s_adc2_failure_count[FSR_COUNT];
static uint32_t s_adc_read_failure_count[FSR_COUNT];

static int      s_baseline[FSR_COUNT];
static int      s_previous_value[FSR_COUNT];
static bool     s_baseline_initialized[FSR_COUNT];
static bool     s_driver_initialized = false;

/* --------------------------------------------------------------------------
 * Internal helpers
 * -------------------------------------------------------------------------- */
static int clamp_adc_value(int value)
{
    if (value < ADC_MIN_VALUE) return ADC_MIN_VALUE;
    if (value > ADC_MAX_VALUE) return ADC_MAX_VALUE;
    return value;
}

static adc_oneshot_unit_handle_t get_adc_handle(int index)
{
    if (s_fsr_pins[index].unit == ADC_UNIT_1) {
        return s_adc1_handle;
    }
    return s_adc2_handle;
}

/**
 * Universal sensor signal processing for all 8 channels:
 * 1. Automatic boot baseline capture
 * 2. Glitch / spike rejection
 * 3. Slow drift compensation for unloaded state
 * 4. Gain scaling and deadband thresholding
 */
static int process_sensor_channel(int averaged_value, int index)
{
    int value = averaged_value;
    value = clamp_adc_value(value);

    /* Initial auto-zero baseline capture on startup (cap at 800 to prevent tare lockup) */
    if (!s_baseline_initialized[index]) {
        if (value < 800) {
            s_baseline[index] = value;
        } else {
            s_baseline[index] = 0;
        }
        s_previous_value[index]       = value;
        s_baseline_initialized[index] = true;
        return 0;
    }

    /* Glitch / Step limiter: reject unrealistic instantaneous ADC jumps */
    int difference = value - s_previous_value[index];
    if (difference > SENSOR_MAX_STEP) {
        value = s_previous_value[index] + SENSOR_MAX_STEP;
    } else if (difference < -SENSOR_MAX_STEP) {
        value = s_previous_value[index] - SENSOR_MAX_STEP;
    }
    value = clamp_adc_value(value);

    /* Slow baseline tracking: track low-level resting drift only */
    int delta_from_baseline = value - s_baseline[index];
    if (delta_from_baseline >= -50 && delta_from_baseline <= BASELINE_TRACKING_LIMIT) {
        s_baseline[index] = (int)(
            ((1.0f - BASELINE_ALPHA) * (float)s_baseline[index]) +
            (BASELINE_ALPHA * (float)value)
        );
    }

    /* Tare: subtract baseline */
    int corrected = value - s_baseline[index];
    if (corrected <= SENSOR_DEADBAND) {
        corrected = 0;
    } else {
        corrected -= SENSOR_DEADBAND;
    }

    /* Apply channel gain */
    float scaled = (float)corrected * s_fsr_gain[index];
    corrected = (int)scaled;

    s_previous_value[index] = value;
    return clamp_adc_value(corrected);
}

static void reset_internal_state(void)
{
    memset(s_ema_value,              0, sizeof(s_ema_value));
    memset(s_ema_initialized,        0, sizeof(s_ema_initialized));
    memset(s_adc2_last_value,        0, sizeof(s_adc2_last_value));
    memset(s_adc2_failure_count,     0, sizeof(s_adc2_failure_count));
    memset(s_adc_read_failure_count, 0, sizeof(s_adc_read_failure_count));
    memset(s_baseline,               0, sizeof(s_baseline));
    memset(s_previous_value,         0, sizeof(s_previous_value));
    memset(s_baseline_initialized,   0, sizeof(s_baseline_initialized));
}

/* --------------------------------------------------------------------------
 * Initialization
 * -------------------------------------------------------------------------- */
esp_err_t fsr_adc_init(void)
{
    esp_err_t ret;

    if (s_driver_initialized) {
        ESP_LOGW(TAG, "Driver is already initialized");
        return ESP_ERR_INVALID_STATE;
    }

    adc_oneshot_unit_init_cfg_t adc1_config = {
        .unit_id  = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    adc_oneshot_unit_init_cfg_t adc2_config = {
        .unit_id  = ADC_UNIT_2,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    adc_oneshot_chan_cfg_t channel_config = {
        .atten    = ADC_ATTENUATION,
        .bitwidth = ADC_RESOLUTION,
    };

    ret = adc_oneshot_new_unit(&adc1_config, &s_adc1_handle);
    if (ret != ESP_OK) {
        s_adc1_handle = NULL;
        ESP_LOGE(TAG, "ADC1 initialization failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = adc_oneshot_new_unit(&adc2_config, &s_adc2_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "ADC2 initialization failed: %s", esp_err_to_name(ret));
        adc_oneshot_del_unit(s_adc1_handle);
        s_adc1_handle = NULL;
        s_adc2_handle = NULL;
        return ret;
    }

    /* Reset GPIO matrix / JTAG pins (GPIO 14 MTMS has boot pull-up enabled by default) */
    gpio_reset_pin(GPIO_NUM_14);
    gpio_set_pull_mode(GPIO_NUM_14, GPIO_FLOATING);
    gpio_reset_pin(GPIO_NUM_25);
    gpio_set_pull_mode(GPIO_NUM_25, GPIO_FLOATING);
    gpio_reset_pin(GPIO_NUM_26);
    gpio_set_pull_mode(GPIO_NUM_26, GPIO_FLOATING);
    gpio_reset_pin(GPIO_NUM_27);
    gpio_set_pull_mode(GPIO_NUM_27, GPIO_FLOATING);

    for (int i = 0; i < FSR_COUNT; i++) {
        adc_oneshot_unit_handle_t handle = get_adc_handle(i);
        ret = adc_oneshot_config_channel(
            handle, s_fsr_pins[i].channel, &channel_config
        );
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "FSR%d ADC configuration failed: %s",
                     i + 2, esp_err_to_name(ret));
            adc_oneshot_del_unit(s_adc2_handle);
            adc_oneshot_del_unit(s_adc1_handle);
            s_adc1_handle = NULL;
            s_adc2_handle = NULL;
            return ret;
        }
    }

    reset_internal_state();
    s_driver_initialized = true;

    ESP_LOGI(TAG, "Initialized 8 FSR sensors (FSR6 on GPIO 14 / D14)");
    return ESP_OK;
}

/* --------------------------------------------------------------------------
 * Read all sensors
 * -------------------------------------------------------------------------- */
esp_err_t fsr_adc_read(int out_raw[FSR_COUNT])
{
    esp_err_t result = ESP_OK;

    if (out_raw == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_driver_initialized ||
        s_adc1_handle == NULL ||
        s_adc2_handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    for (int i = 0; i < FSR_COUNT; i++) {
        adc_oneshot_unit_handle_t handle = get_adc_handle(i);
        int64_t sum = 0;
        int successful_samples = 0;

        for (int sample = 0; sample < ADC_OVERSAMPLE; sample++) {
            int raw_value = 0;
            esp_err_t ret = adc_oneshot_read(
                handle, s_fsr_pins[i].channel, &raw_value
            );
            if (ret == ESP_OK) {
                raw_value = clamp_adc_value(raw_value);
                sum += raw_value;
                successful_samples++;
            } else {
                s_adc_read_failure_count[i]++;
                if (result == ESP_OK) {
                    result = ret;
                }
            }
            esp_rom_delay_us(ADC_SAMPLE_DELAY_US);
        }

        int current_value = 0;

        if (successful_samples == 0) {
            if (s_fsr_pins[i].unit == ADC_UNIT_2) {
                s_adc2_failure_count[i]++;
                current_value = s_adc2_last_value[i];
            } else {
                current_value = 0;
            }
            if (result == ESP_OK) {
                result = ESP_ERR_TIMEOUT;
            }
        } else {
            int averaged_value = (int)(sum / (int64_t)successful_samples);
            current_value = process_sensor_channel(averaged_value, i);
            current_value = clamp_adc_value(current_value);

            if (s_fsr_pins[i].unit == ADC_UNIT_2) {
                s_adc2_last_value[i] = current_value;
            }
        }

        /* Exponential Moving Average smoothing */
        if (!s_ema_initialized[i]) {
            s_ema_value[i] = (float)current_value;
            s_ema_initialized[i] = true;
        } else {
            s_ema_value[i] = (EMA_OLD_WEIGHT * s_ema_value[i]) +
                             (EMA_ALPHA * (float)current_value);
        }

        out_raw[i] = clamp_adc_value((int)s_ema_value[i]);
    }

    return result;
}

/* --------------------------------------------------------------------------
 * Diagnostics
 * -------------------------------------------------------------------------- */
esp_err_t fsr_adc_get_adc2_failures(uint32_t failures[FSR_COUNT])
{
    if (failures == NULL) return ESP_ERR_INVALID_ARG;
    if (!s_driver_initialized) return ESP_ERR_INVALID_STATE;
    memcpy(failures, s_adc2_failure_count, sizeof(s_adc2_failure_count));
    return ESP_OK;
}

esp_err_t fsr_adc_get_read_failures(uint32_t failures[FSR_COUNT])
{
    if (failures == NULL) return ESP_ERR_INVALID_ARG;
    if (!s_driver_initialized) return ESP_ERR_INVALID_STATE;
    memcpy(failures, s_adc_read_failure_count, sizeof(s_adc_read_failure_count));
    return ESP_OK;
}

/* --------------------------------------------------------------------------
 * Filter reset
 * -------------------------------------------------------------------------- */
esp_err_t fsr_adc_reset_filter(void)
{
    if (!s_driver_initialized) return ESP_ERR_INVALID_STATE;

    memset(s_ema_value,            0, sizeof(s_ema_value));
    memset(s_ema_initialized,      0, sizeof(s_ema_initialized));
    memset(s_baseline,             0, sizeof(s_baseline));
    memset(s_previous_value,       0, sizeof(s_previous_value));
    memset(s_baseline_initialized, 0, sizeof(s_baseline_initialized));
    return ESP_OK;
}

/* --------------------------------------------------------------------------
 * Deinitialization
 * -------------------------------------------------------------------------- */
esp_err_t fsr_adc_deinit(void)
{
    esp_err_t first_error = ESP_OK;
    esp_err_t ret;

    if (!s_driver_initialized &&
        s_adc1_handle == NULL &&
        s_adc2_handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    if (s_adc2_handle != NULL) {
        ret = adc_oneshot_del_unit(s_adc2_handle);
        if (ret != ESP_OK && first_error == ESP_OK) first_error = ret;
        s_adc2_handle = NULL;
    }
    if (s_adc1_handle != NULL) {
        ret = adc_oneshot_del_unit(s_adc1_handle);
        if (ret != ESP_OK && first_error == ESP_OK) first_error = ret;
        s_adc1_handle = NULL;
    }

    reset_internal_state();
    s_driver_initialized = false;
    return first_error;
}
