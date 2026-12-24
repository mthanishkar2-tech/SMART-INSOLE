/**
 * =============================================================================
 * NimBLE GATT SERVER — ble_server.h
 * =============================================================================
 * Exposes FSR telemetry over BLE GATT Notify at 40 Hz.
 *
 * Service UUID:        4fafc201-1fb5-459e-8fcc-c5c9c331914b
 * Characteristic UUID: beb5483e-36e1-4688-b7f5-ea07361b26a8  [NOTIFY]
 *
 * Packet format (same as Arduino version, dashboard unchanged):
 *   "millis,fsr0,fsr1,...,fsr8,ax,ay,az\n"
 * =============================================================================
 */

#pragma once

#include "esp_err.h"
#include <stdbool.h>

/**
 * @brief Start NimBLE stack, register GATT service, begin advertising.
 *        Call once from app_main after NVS flash is initialized.
 * @return ESP_OK on success.
 */
esp_err_t ble_server_start(void);

/**
 * @brief Send a telemetry payload to the connected BLE client.
 *        No-op if no client is subscribed.
 *
 * @param payload  Null-terminated CSV string.
 * @return true if notification was sent, false if no subscriber.
 */
bool ble_server_notify(const char *payload);

/**
 * @brief Returns true if a BLE central (phone/browser) is currently connected.
 */
bool ble_server_is_connected(void);
