/*
 * Ponte UART <-> Bluetooth Classic (SPP) per una scacchiera DGT.
 * L'ESP32-S3 (host USB) invia/riceve i byte grezzi della DGT su questa UART;
 * qui vengono inoltrati senza modifiche sul canale SPP.
 * Nome Bluetooth: DGT_BT_12345 (l'app MoveAPiece cerca i nomi che iniziano per DGT_BT).
 */
#include <stdint.h>
#include <string.h>
#include <stdbool.h>
#include <stdio.h>
#include <inttypes.h>
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gap_bt_api.h"
#include "esp_bt_device.h"
#include "esp_spp_api.h"
#include "driver/uart.h"

#define TAG              "DGT_SPP"
#define BT_NAME          "DGT_BT_12345"
#define SPP_SERVER_NAME  "DGT_SPP"

// UART verso l'ESP32-S3: RX=GPIO16 (da TX S3 GPIO17), TX=GPIO17 (verso RX S3 GPIO18)
#define BRIDGE_UART_NUM  UART_NUM_2
#define BRIDGE_RX_GPIO   16
#define BRIDGE_TX_GPIO   17
#define BRIDGE_BAUD      115200

// 1 = scrive nel monitor seriale ogni gruppo di byte che passa (utile per la diagnosi),
// 0 = monitor silenzioso
#define BRIDGE_HEXDUMP   1

static volatile bool     s_connected = false;
static volatile uint32_t s_handle = 0;
static SemaphoreHandle_t s_write_ready;   // "si puo' scrivere di nuovo su SPP"

//---------------------- SPP ------------------------
static void spp_cb(esp_spp_cb_event_t event, esp_spp_cb_param_t *param)
{
    switch (event) {
    case ESP_SPP_INIT_EVT:
        if (param->init.status == ESP_SPP_SUCCESS) {
            esp_spp_start_srv(ESP_SPP_SEC_NONE, ESP_SPP_ROLE_SLAVE, 0, SPP_SERVER_NAME);
        } else {
            ESP_LOGE(TAG, "SPP init failed: %d", param->init.status);
        }
        break;
    case ESP_SPP_START_EVT:
        if (param->start.status == ESP_SPP_SUCCESS) {
            esp_bt_gap_set_device_name(BT_NAME);
            esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
            ESP_LOGI(TAG, "In attesa di connessione come \"%s\"", BT_NAME);
        } else {
            ESP_LOGE(TAG, "SPP start failed: %d", param->start.status);
        }
        break;
    case ESP_SPP_SRV_OPEN_EVT:
        s_handle = param->srv_open.handle;
        s_connected = true;
        xSemaphoreGive(s_write_ready);
        ESP_LOGI(TAG, "Connesso");
        break;
    case ESP_SPP_CLOSE_EVT:
        s_connected = false;
        xSemaphoreGive(s_write_ready);
        ESP_LOGI(TAG, "Connessione chiusa");
        break;
    case ESP_SPP_DATA_IND_EVT:
        // App -> scacchiera (via UART verso l'S3)
#if BRIDGE_HEXDUMP
        ESP_LOG_BUFFER_HEXDUMP("APP->S3", param->data_ind.data, param->data_ind.len, ESP_LOG_INFO);
#endif
        uart_write_bytes(BRIDGE_UART_NUM, (const char *)param->data_ind.data, param->data_ind.len);
        break;
    case ESP_SPP_WRITE_EVT:
        // Scrittura finita: se non c'e' congestione si puo' proseguire
        if (param->write.status != ESP_SPP_SUCCESS) {
            ESP_LOGW(TAG, "Scrittura SPP fallita: status=%d len=%d", param->write.status, param->write.len);
        }
        if (param->write.status != ESP_SPP_SUCCESS || !param->write.cong) {
            xSemaphoreGive(s_write_ready);
        }
        break;
    case ESP_SPP_CONG_EVT:
        if (!param->cong.cong) {
            xSemaphoreGive(s_write_ready);
        }
        break;
    default:
        break;
    }
}

//---------------------- GAP (accoppiamento senza PIN) ------------------------
static void gap_cb(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
{
    switch (event) {
    case ESP_BT_GAP_AUTH_CMPL_EVT:
        if (param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS) {
            ESP_LOGI(TAG, "Accoppiato con: %s", param->auth_cmpl.device_name);
        } else {
            ESP_LOGE(TAG, "Accoppiamento fallito: %d", param->auth_cmpl.stat);
        }
        break;
    case ESP_BT_GAP_CFM_REQ_EVT:
        esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, true);
        break;
    case ESP_BT_GAP_PIN_REQ_EVT: {
        // Solo per dispositivi molto vecchi che usano il PIN
        esp_bt_pin_code_t pin = { '1', '2', '3', '4' };
        esp_bt_gap_pin_reply(param->pin_req.bda, true, 4, pin);
        break;
    }
    default:
        break;
    }
}

//---------------------- UART -> SPP (scacchiera -> app) ------------------------
static void uart_to_spp_task(void *arg)
{
    uint8_t buf[256];
    while (true) {
        int n = uart_read_bytes(BRIDGE_UART_NUM, buf, sizeof(buf), pdMS_TO_TICKS(20));
        if (n <= 0) {
            continue;
        }
#if BRIDGE_HEXDUMP
        ESP_LOG_BUFFER_HEXDUMP("S3->UART", buf, n, ESP_LOG_INFO);
#endif
        if (!s_connected) {
            ESP_LOGW(TAG, "Nessun client Bluetooth collegato: %d byte scartati", n);
            continue;   // nessuno collegato: i byte vengono scartati
        }
        // Attende che la scrittura precedente sia conclusa (max 1 s)
        xSemaphoreTake(s_write_ready, pdMS_TO_TICKS(1000));
        if (s_connected) {
            esp_err_t r = esp_spp_write(s_handle, n, buf);
            if (r != ESP_OK) {
                ESP_LOGW(TAG, "esp_spp_write errore: %s", esp_err_to_name(r));
            }
        }
    }
}

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    s_write_ready = xSemaphoreCreateBinary();

    // UART verso l'S3
    const uart_config_t ucfg = {
        .baud_rate = BRIDGE_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(BRIDGE_UART_NUM, 2048, 2048, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(BRIDGE_UART_NUM, &ucfg));
    ESP_ERROR_CHECK(uart_set_pin(BRIDGE_UART_NUM, BRIDGE_TX_GPIO, BRIDGE_RX_GPIO,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    // Bluetooth Classic
    ESP_ERROR_CHECK(esp_bt_controller_mem_release(ESP_BT_MODE_BLE));
    esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_bt_controller_init(&bt_cfg));
    ESP_ERROR_CHECK(esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT));

    esp_bluedroid_config_t bd_cfg = BT_BLUEDROID_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_bluedroid_init_with_cfg(&bd_cfg));
    ESP_ERROR_CHECK(esp_bluedroid_enable());

    ESP_ERROR_CHECK(esp_bt_gap_register_callback(gap_cb));
    ESP_ERROR_CHECK(esp_spp_register_callback(spp_cb));

    esp_spp_cfg_t spp_cfg = {
        .mode = ESP_SPP_MODE_CB,
        .enable_l2cap_ertm = true,
        .tx_buffer_size = 0,   // solo per ESP_SPP_MODE_VFS
    };
    ESP_ERROR_CHECK(esp_spp_enhanced_init(&spp_cfg));

    // Accoppiamento "Just Works": nessun PIN da inserire
    esp_bt_io_cap_t iocap = ESP_BT_IO_CAP_NONE;
    esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &iocap, sizeof(uint8_t));

    xTaskCreate(uart_to_spp_task, "uart_to_spp", 4096, NULL, 10, NULL);

    const uint8_t *a = esp_bt_dev_get_address();
    ESP_LOGI(TAG, "Indirizzo Bluetooth: %02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2], a[3], a[4], a[5]);
}
