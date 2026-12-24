/**
 * =============================================================================
 * MPU6050 I2C DRIVER — mpu6050.c
 * Raw ESP-IDF I2C register access. No Adafruit or third-party library.
 * =============================================================================
 */

#include "mpu6050.h"
#include "driver/i2c.h"
#include "esp_log.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "MPU6050";

/* ----------------------------------------------------------------
 * Hardware Configuration
 * ---------------------------------------------------------------- */
#define I2C_MASTER_NUM          I2C_NUM_0
#define I2C_MASTER_SDA_IO       21
#define I2C_MASTER_SCL_IO       22
#define I2C_MASTER_FREQ_HZ      400000     /* 400 kHz Fast Mode */
#define I2C_MASTER_TIMEOUT_MS   50

#define MPU6050_ADDR            0x68       /* AD0 = LOW */

/* ----------------------------------------------------------------
 * MPU6050 Register Map (used subset)
 * ---------------------------------------------------------------- */
#define MPU_REG_PWR_MGMT_1      0x6B
#define MPU_REG_CONFIG          0x1A
#define MPU_REG_GYRO_CONFIG     0x1B
#define MPU_REG_ACCEL_CONFIG    0x1C
#define MPU_REG_ACCEL_XOUT_H    0x3B
#define MPU_REG_WHO_AM_I        0x75

/* Accelerometer scale: ±8G → 4096 LSB/g */
#define ACCEL_SCALE_FACTOR      (9.80665f / 4096.0f)

static bool s_initialized = false;

/* ----------------------------------------------------------------
 * Low-level I2C helpers
 * ---------------------------------------------------------------- */
static esp_err_t mpu_write_reg(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return i2c_master_write_to_device(
        I2C_MASTER_NUM, MPU6050_ADDR,
        buf, sizeof(buf),
        pdMS_TO_TICKS(I2C_MASTER_TIMEOUT_MS));
}

static esp_err_t mpu_read_regs(uint8_t reg, uint8_t *data, size_t len)
{
    return i2c_master_write_read_device(
        I2C_MASTER_NUM, MPU6050_ADDR,
        &reg, 1,
        data, len,
        pdMS_TO_TICKS(I2C_MASTER_TIMEOUT_MS));
}

/* ----------------------------------------------------------------
 * Public API
 * ---------------------------------------------------------------- */
esp_err_t mpu6050_init(void)
{
    /* Install I2C master driver */
    i2c_config_t conf = {
        .mode             = I2C_MODE_MASTER,
        .sda_io_num       = I2C_MASTER_SDA_IO,
        .scl_io_num       = I2C_MASTER_SCL_IO,
        .sda_pullup_en    = GPIO_PULLUP_ENABLE,
        .scl_pullup_en    = GPIO_PULLUP_ENABLE,
        .master.clk_speed = I2C_MASTER_FREQ_HZ,
    };
    ESP_ERROR_CHECK(i2c_param_config(I2C_MASTER_NUM, &conf));
    ESP_ERROR_CHECK(i2c_driver_install(I2C_MASTER_NUM, I2C_MODE_MASTER, 0, 0, 0));

    /* Verify WHO_AM_I register (should return 0x68) */
    uint8_t who_am_i = 0;
    esp_err_t ret = mpu_read_regs(MPU_REG_WHO_AM_I, &who_am_i, 1);
    if (ret != ESP_OK || who_am_i != 0x68) {
        ESP_LOGW(TAG, "MPU6050 not found at 0x68 (WHO_AM_I=0x%02X). Continuing without IMU.", who_am_i);
        return ESP_ERR_NOT_FOUND;
    }

    /* Wake up: clear sleep bit (bit 6 of PWR_MGMT_1) */
    ESP_ERROR_CHECK(mpu_write_reg(MPU_REG_PWR_MGMT_1, 0x00));
    vTaskDelay(pdMS_TO_TICKS(50));

    /* Digital Low-Pass Filter: 21 Hz bandwidth (DLPF_CFG = 4) */
    ESP_ERROR_CHECK(mpu_write_reg(MPU_REG_CONFIG, 0x04));

    /* Gyroscope Full Scale: ±500 °/s (FS_SEL = 1) */
    ESP_ERROR_CHECK(mpu_write_reg(MPU_REG_GYRO_CONFIG, 0x08));

    /* Accelerometer Full Scale: ±8G (AFS_SEL = 2) → 4096 LSB/g */
    ESP_ERROR_CHECK(mpu_write_reg(MPU_REG_ACCEL_CONFIG, 0x10));

    s_initialized = true;
    ESP_LOGI(TAG, "MPU6050 initialized at 0x68. Accel ±8G, Gyro ±500°/s, LPF 21Hz.");
    return ESP_OK;
}

esp_err_t mpu6050_read_accel(float *ax, float *ay, float *az)
{
    if (!s_initialized) {
        /* Not available — return gravity on Z axis as safe default */
        if (ax) *ax = 0.0f;
        if (ay) *ay = 0.0f;
        if (az) *az = 9.81f;
        return ESP_ERR_INVALID_STATE;
    }

    /* Read 6 bytes of raw accelerometer data starting at ACCEL_XOUT_H */
    uint8_t raw[6] = {0};
    esp_err_t ret = mpu_read_regs(MPU_REG_ACCEL_XOUT_H, raw, 6);
    if (ret != ESP_OK) {
        return ret;
    }

    /* Combine high and low bytes, sign-extend to int16 */
    int16_t raw_x = (int16_t)((raw[0] << 8) | raw[1]);
    int16_t raw_y = (int16_t)((raw[2] << 8) | raw[3]);
    int16_t raw_z = (int16_t)((raw[4] << 8) | raw[5]);

    /* Convert raw counts to m/s² using ±8G scale factor (4096 LSB/g) */
    if (ax) *ax = (float)raw_x * ACCEL_SCALE_FACTOR;
    if (ay) *ay = (float)raw_y * ACCEL_SCALE_FACTOR;
    if (az) *az = (float)raw_z * ACCEL_SCALE_FACTOR;

    return ESP_OK;
}

void mpu6050_deinit(void)
{
    i2c_driver_delete(I2C_MASTER_NUM);
    s_initialized = false;
}
