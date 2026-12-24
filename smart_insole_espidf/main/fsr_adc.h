#ifndef FSR_ADC_H
#define FSR_ADC_H

#include "esp_err.h"
#include <stdint.h>

#define FSR_COUNT 8

/**
 * Initialize ADC1 and ADC2 channels for 8 FSR sensors (FSR2–FSR9).
 */
esp_err_t fsr_adc_init(void);

/**
 * Read all FSR sensors.
 *
 * out_raw receives values from 0 to 4095.
 *
 * The function may return a non-ESP_OK status if one or more ADC samples
 * fail. The output array will still contain the latest available values.
 */
esp_err_t fsr_adc_read(int out_raw[FSR_COUNT]);

/**
 * Return the number of complete ADC2 sensor-read failures per sensor.
 */
esp_err_t fsr_adc_get_adc2_failures(uint32_t failures[FSR_COUNT]);

/**
 * Return the number of individual ADC read failures per sensor.
 */
esp_err_t fsr_adc_get_read_failures(uint32_t failures[FSR_COUNT]);

/**
 * Reset EMA filter state.
 */
esp_err_t fsr_adc_reset_filter(void);

/**
 * Deinitialize ADC units.
 */
esp_err_t fsr_adc_deinit(void);

#endif /* FSR_ADC_H */
