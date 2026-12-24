/**
 * =============================================================================
 * SMART INSOLE — main.c
 * ESP-IDF v5.5 Entry Point
 * =============================================================================
 * Target:   ESP32 NodeMCU (battery-powered)
 * Sensors:  8 FSRs (FSR2–FSR9, FSR1 removed) + GY-521 MPU6050
 * Outputs:  USB Serial (115200) + BLE GATT Notify (40 Hz)
 *
 * FreeRTOS Architecture:
 *   Core 0: NimBLE host task (managed by nimble_port_freertos)
 *   Core 1: sensor_task — reads FSRs + IMU, broadcasts CSV at 40 Hz
 *
 * Telemetry CSV format:
 *   "<millis>,<fsr2>,<fsr3>,<fsr4>,<fsr5>,<fsr6>,<fsr7>,<fsr8>,<fsr9>,<ax>,<ay>,<az>\n"
 * =============================================================================
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include <stdio.h>
#include <string.h>

#include "fsr_adc.h"
#include "mpu6050.h"
#include "ble_server.h"

static const char *TAG = "MAIN";

/* ----------------------------------------------------------------
 * Configuration
 * ---------------------------------------------------------------- */
#define SAMPLE_INTERVAL_MS  25     /* 40 Hz */
#define SERIAL_BAUD         115200 /* Configured in sdkconfig.defaults */

/* ----------------------------------------------------------------
 * Sensor Task (Core 1, runs at 40 Hz)
 * ---------------------------------------------------------------- */
static void sensor_task(void *pvParameters)
{
    ESP_LOGI(TAG, "Sensor task started on core %d at %d Hz.", xPortGetCoreID(), 1000 / SAMPLE_INTERVAL_MS);

    TickType_t xLastWakeTime = xTaskGetTickCount();
    const TickType_t xInterval = pdMS_TO_TICKS(SAMPLE_INTERVAL_MS);

    while (true) {
        /* ---- 1. Read 8 FSR values (FSR2–FSR9) ---- */
        int fsr[FSR_COUNT] = {0};
        fsr_adc_read(fsr);

        /* ---- 2. Read MPU6050 acceleration ---- */
        float ax = 0.0f, ay = 0.0f, az = 9.81f;
        mpu6050_read_accel(&ax, &ay, &az);

        /* ---- 3. Get uptime in ms ---- */
        uint64_t now_ms = (uint64_t)(esp_timer_get_time() / 1000ULL);

        /* ---- 4. Format CSV payload (8 FSR + 3 accel = 12 fields) ---- */
        char payload[160];
        int len = snprintf(payload, sizeof(payload),
                           "%llu,%d,%d,%d,%d,%d,%d,%d,%d,%.2f,%.2f,%.2f",
                           now_ms,
                           fsr[0], fsr[1], fsr[2], fsr[3],
                           fsr[4], fsr[5], fsr[6], fsr[7],
                           ax, ay, az);

        if (len <= 0 || len >= (int)sizeof(payload)) {
            ESP_LOGW(TAG, "Payload formatting error (len=%d)", len);
            goto next_tick;
        }

        /* ---- 5. Wired: USB Serial output ---- */
        printf("%s\n", payload);
        fflush(stdout);

        /* ---- 6. Wireless: BLE GATT Notify ---- */
        ble_server_notify(payload);

next_tick:
        /* Precise 40 Hz pacing using vTaskDelayUntil */
        vTaskDelayUntil(&xLastWakeTime, xInterval);
    }
}

/* ----------------------------------------------------------------
 * Application Entry Point
 * ---------------------------------------------------------------- */
void app_main(void)
{
    /* Banner */
    printf("\n");
    printf("=================================================================\n");
    printf("  SMART INSOLE - 8-FSR DUAL MODE (ESP-IDF v5.5)\n");
    printf("  Transport: USB Serial (115200) + Bluetooth Low Energy (NimBLE)\n");
    printf("  Sensors: FSR2-FSR9 (8 active) | Foot: Right, UK Size 9\n");
    printf("=================================================================\n\n");

    /* ---- NVS Flash (required by NimBLE for bond storage) ---- */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS partition wiped and re-initialized.");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* ---- 1. Initialize 8 FSR ADC channels (FSR2–FSR9) ---- */
    ESP_ERROR_CHECK(fsr_adc_init());

    /* ---- 2. Initialize MPU6050 (non-fatal if not present) ---- */
    ret = mpu6050_init();
    if (ret == ESP_ERR_NOT_FOUND) {
        ESP_LOGW(TAG, "MPU6050 absent — IMU fields will be 0.00, 0.00, 9.81.");
    } else if (ret != ESP_OK) {
        ESP_LOGW(TAG, "MPU6050 init warning (0x%x). Continuing...", ret);
    }

    /* ---- 3. Start NimBLE BLE GATT Server ---- */
    ESP_ERROR_CHECK(ble_server_start());

    /* ---- 4. Launch sensor task on Core 1 ---- */
    BaseType_t task_created = xTaskCreatePinnedToCore(
        sensor_task,          /* Task function    */
        "sensor_task",        /* Task name        */
        8192,                 /* Stack size bytes */
        NULL,                 /* Parameter        */
        5,                    /* Priority (0=low) */
        NULL,                 /* Task handle      */
        1                     /* Core ID          */
    );

    if (task_created != pdPASS) {
        ESP_LOGE(TAG, "Failed to create sensor task!");
        return;
    }

    ESP_LOGI(TAG, "System ready. Streaming at 40 Hz via Serial + BLE.");
    /* app_main returns here — FreeRTOS scheduler takes over */
}
