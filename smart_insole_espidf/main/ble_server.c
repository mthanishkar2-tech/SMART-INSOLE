/**
 * =============================================================================
 * NimBLE GATT SERVER — ble_server.c
 * ESP-IDF v5.1 NimBLE implementation.
 * Service/Characteristic UUIDs match the Arduino BLE firmware so the
 * existing Python/web dashboard works with zero modifications.
 * =============================================================================
 */

#include "ble_server.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/ble_gatt.h"
#include "host/ble_gap.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "host/ble_hs_id.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "BLE_SERVER";

/* ----------------------------------------------------------------
 * UUIDs
 * 4fafc201-1fb5-459e-8fcc-c5c9c331914b   (service)
 * beb5483e-36e1-4688-b7f5-ea07361b26a8   (characteristic, notify)
 *
 * NimBLE expects 128-bit UUIDs in little-endian byte order.
 * ---------------------------------------------------------------- */
static const ble_uuid128_t s_svc_uuid =
    BLE_UUID128_INIT(0x4b, 0x91, 0x31, 0xc3, 0xc9, 0xc5, 0xcc, 0x8f,
                     0x9e, 0x45, 0xb5, 0x1f, 0x01, 0xc2, 0xaf, 0x4f);

static const ble_uuid128_t s_chr_uuid =
    BLE_UUID128_INIT(0xa8, 0x26, 0x1b, 0x36, 0x07, 0xea, 0xf5, 0xb7,
                     0x88, 0x46, 0xe1, 0x36, 0x3e, 0x48, 0xb5, 0xbe);

/* ----------------------------------------------------------------
 * State
 * ---------------------------------------------------------------- */
static uint16_t s_conn_handle    = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_attr_handle    = 0;
static bool     s_notify_enabled = false;

/* Forward declaration — gap_event_cb is referenced by start_advertising() */
static int gap_event_cb(struct ble_gap_event *event, void *arg);

/* ----------------------------------------------------------------
 * GATT Characteristic read/write callback (required even for notify-only)
 * ---------------------------------------------------------------- */
static int chr_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                          struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    /* We only support GATT notify (write from server). No client-read logic needed. */
    return 0;
}

/* ----------------------------------------------------------------
 * GATT Service Table
 * ---------------------------------------------------------------- */
static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid       = &s_chr_uuid.u,
                .access_cb  = chr_access_cb,
                .flags      = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_attr_handle,
            },
            { 0 }, /* Terminator */
        },
    },
    { 0 }, /* Terminator */
};

static uint8_t s_own_addr_type = BLE_OWN_ADDR_PUBLIC;

/* ----------------------------------------------------------------
 * Advertising helpers
 * ---------------------------------------------------------------- */
static void start_advertising(void)
{
    struct ble_gap_adv_params adv_params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,    /* Undirected connectable */
        .disc_mode = BLE_GAP_DISC_MODE_GEN,    /* General discoverable */
        .itvl_min  = BLE_GAP_ADV_ITVL_MS(50),
        .itvl_max  = BLE_GAP_ADV_ITVL_MS(100),
    };

    /* Primary Advertisement: Flags, Name, TX Power */
    struct ble_hs_adv_fields fields = {
        .flags                 = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .name                  = (uint8_t *)"SmartInsole_Right",
        .name_len              = strlen("SmartInsole_Right"),
        .name_is_complete      = 1,
        .tx_pwr_lvl            = BLE_HS_ADV_TX_PWR_LVL_AUTO,
        .tx_pwr_lvl_is_present = 1,
    };

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_set_fields error: %d", rc);
        return;
    }

    /* Scan Response: 128-bit Service UUID */
    struct ble_hs_adv_fields rsp_fields = {
        .uuids128              = (ble_uuid128_t[]){ s_svc_uuid },
        .num_uuids128          = 1,
        .uuids128_is_complete  = 1,
    };
    rc = ble_gap_adv_rsp_set_fields(&rsp_fields);
    if (rc != 0) {
        ESP_LOGW(TAG, "ble_gap_adv_rsp_set_fields warning: %d", rc);
    }

    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER,
                            &adv_params, gap_event_cb, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_start error: %d", rc);
    } else {
        ESP_LOGI(TAG, "Advertising as 'SmartInsole_Right' (Addr type: %d). Waiting for connection...", s_own_addr_type);
    }
}

/* ----------------------------------------------------------------
 * GAP Event Callback
 * ---------------------------------------------------------------- */
static int gap_event_cb(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                s_conn_handle = event->connect.conn_handle;
                ESP_LOGI(TAG, "Client connected! Handle=%d", s_conn_handle);
            } else {
                ESP_LOGW(TAG, "Connection failed. Re-advertising...");
                s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
                start_advertising();
            }
            break;

        case BLE_GAP_EVENT_DISCONNECT:
            ESP_LOGI(TAG, "Client disconnected. Reason=%d. Re-advertising...", event->disconnect.reason);
            s_conn_handle    = BLE_HS_CONN_HANDLE_NONE;
            s_notify_enabled = false;
            start_advertising();
            break;

        case BLE_GAP_EVENT_SUBSCRIBE:
            s_notify_enabled = (event->subscribe.cur_notify != 0);
            ESP_LOGI(TAG, "Notify subscription: %s", s_notify_enabled ? "ENABLED" : "DISABLED");
            break;

        case BLE_GAP_EVENT_MTU:
            ESP_LOGI(TAG, "MTU updated: conn=%d mtu=%d",
                     event->mtu.conn_handle, event->mtu.value);
            break;

        default:
            break;
    }
    return 0;
}

/* ----------------------------------------------------------------
 * NimBLE host sync callback — called when BT stack is ready
 * ---------------------------------------------------------------- */
static void on_sync(void)
{
    int rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_hs_id_infer_auto failed: %d", rc);
        s_own_addr_type = BLE_OWN_ADDR_PUBLIC;
    }

    ESP_LOGI(TAG, "NimBLE host synced. Device address type: %d", s_own_addr_type);
    start_advertising();
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "NimBLE host reset (reason %d). Re-syncing...", reason);
}

/* NimBLE host task runs on its own FreeRTOS task */
static void nimble_host_task(void *param)
{
    nimble_port_run();              /* Blocks until nimble_port_stop() */
    nimble_port_freertos_deinit();
}

/* ----------------------------------------------------------------
 * Public API
 * ---------------------------------------------------------------- */
esp_err_t ble_server_start(void)
{
    /* Initialize NimBLE port */
    esp_err_t ret = nimble_port_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %d", ret);
        return ret;
    }

    /* Configure host callbacks */
    ble_hs_cfg.sync_cb  = on_sync;
    ble_hs_cfg.reset_cb = on_reset;

    /* Register GATT services */
    ble_svc_gap_init();
    ble_svc_gatt_init();

    int rc = ble_gatts_count_cfg(s_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_count_cfg failed: %d", rc);
        return ESP_FAIL;
    }

    rc = ble_gatts_add_svcs(s_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_add_svcs failed: %d", rc);
        return ESP_FAIL;
    }

    /* Set device name */
    rc = ble_svc_gap_device_name_set("SmartInsole_Right");
    assert(rc == 0);

    /* Start NimBLE host FreeRTOS task (pinned to core 0) */
    nimble_port_freertos_init(nimble_host_task);

    ESP_LOGI(TAG, "NimBLE BLE server started.");
    return ESP_OK;
}

bool ble_server_notify(const char *payload)
{
    if (!s_notify_enabled || s_conn_handle == BLE_HS_CONN_HANDLE_NONE) {
        return false;
    }

    size_t len = strlen(payload);
    struct os_mbuf *om = ble_hs_mbuf_from_flat(payload, len);
    if (!om) {
        return false;
    }

    int rc = ble_gatts_notify_custom(s_conn_handle, s_attr_handle, om);
    return (rc == 0);
}

bool ble_server_is_connected(void)
{
    return (s_conn_handle != BLE_HS_CONN_HANDLE_NONE);
}
