/**
 * =============================================================================
 * MPU6050 I2C DRIVER — mpu6050.h
 * =============================================================================
 * Raw I2C register access for the GY-521 MPU6050 IMU.
 * No external libraries. Uses esp-idf driver/i2c.h directly.
 *
 * Wiring:
 *   SDA → GPIO21 (ESP32)
 *   SCL → GPIO22 (ESP32)
 *   I2C Address: 0x68 (AD0 pulled LOW)
 * =============================================================================
 */

#pragma once

#include "esp_err.h"

/**
 * @brief Initialize I2C bus and MPU6050.
 *        Sets: accelerometer ±8G, gyro ±500°/s, 21Hz LPF, power up.
 * @return ESP_OK on success, ESP_ERR_NOT_FOUND if device not detected.
 */
esp_err_t mpu6050_init(void);

/**
 * @brief Read acceleration values from MPU6050 in m/s².
 *
 * @param[out] ax  Lateral (X) acceleration in m/s²
 * @param[out] ay  Anterior (Y) acceleration in m/s²
 * @param[out] az  Vertical (Z) acceleration in m/s²
 * @return ESP_OK on success.
 */
esp_err_t mpu6050_read_accel(float *ax, float *ay, float *az);

/**
 * @brief De-initialize I2C driver.
 */
void mpu6050_deinit(void);
