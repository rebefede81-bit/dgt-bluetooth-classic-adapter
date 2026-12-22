#include <string.h>
#include "esp_log.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "cc_bridge.h"
#include "cc_board_led.h"

static SemaphoreHandle_t status_led_mutex = NULL;

//---------------------- Log ------------------------
void debuglog(const char *msg)
{
    ESP_LOGI(TAG, "%s", msg);
}

//---------------------- USB -> UART ------------------------
void uart_send_data(const uint8_t *data, size_t data_len)
{
    uart_write_bytes(BRIDGE_UART_NUM, (const char *)data, data_len);
}

//---------------------- UART -> USB ------------------------
static void uart_rx_task(void *arg)
{
    uint8_t buf[256];
    while (true) {
        int n = uart_read_bytes(BRIDGE_UART_NUM, buf, sizeof(buf), pdMS_TO_TICKS(20));
        if (n > 0) {
            usb_send_data(buf, (size_t)n);
        }
    }
}

//---------------------- LED di stato ------------------------
// verde fisso      : scacchiera DGT collegata e aperta
// arancione lampeg.: dispositivo USB presente ma non aperto
// rosso lampeggiante: nessuna scacchiera
void update_status_led(void)
{
    if (!board_led_is_present() || status_led_mutex == NULL) {
        return;
    }
    xSemaphoreTake(status_led_mutex, portMAX_DELAY);

    const bool usb_connected = is_usb_connected();
    const bool usb_attached = is_usb_device_attached();

    if (usb_connected) {
        board_led_set_flash(false, 0, 0, 0, 0, 0);
        board_led_set_rgb(0, 32, 0);
    } else if (usb_attached) {
        if (board_led_type() == BOARD_LED_TYPE_GPIO) {
            board_led_set_flash(true, 100, 100, 32, 32, 32);
        } else {
            board_led_set_flash(true, 500, 500, 32, 12, 0);
        }
    } else {
        board_led_set_flash(true, 500, 500, 32, 0, 0);
    }

    xSemaphoreGive(status_led_mutex);
}

//---------------------- Init ------------------------
void bridge_init(void)
{
    status_led_mutex = xSemaphoreCreateMutex();

    const uart_config_t cfg = {
        .baud_rate = BRIDGE_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(BRIDGE_UART_NUM, 2048, 2048, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(BRIDGE_UART_NUM, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(BRIDGE_UART_NUM, BRIDGE_UART_TX_GPIO, BRIDGE_UART_RX_GPIO,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    xTaskCreate(uart_rx_task, "uart_rx", 4096, NULL, 10, NULL);
}
