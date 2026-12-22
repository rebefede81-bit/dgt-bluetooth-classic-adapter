#include "esp_log.h"
#include "cc_bridge.h"
#include "cc_board_led.h"

void app_main(void)
{
    ESP_LOGI(TAG, "==================================================");
    ESP_LOGI(TAG, "DGT USB -> UART Bridge - versione %s", VERSION);
    ESP_LOGI(TAG, "UART%d: TX=GPIO%d RX=GPIO%d %d baud", BRIDGE_UART_NUM,
             BRIDGE_UART_TX_GPIO, BRIDGE_UART_RX_GPIO, BRIDGE_UART_BAUD);
    ESP_LOGI(TAG, "==================================================");

    board_led_init_auto();
    bridge_init();
    update_status_led();

    init_usb();
}
