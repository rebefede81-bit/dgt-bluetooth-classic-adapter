#ifndef CC_BRIDGE_H
#define CC_BRIDGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TAG "DGT_USB_UART_Bridge"
#define VERSION "2.0-uart"

#define MAX_USB_DATA_LEN    512
#define USB_HOST_PRIORITY   20

// UART verso l'ESP32 classico (Bluetooth SPP)
// S3 TX (GPIO17) -> ESP32 RX2 (GPIO16);  S3 RX (GPIO18) <- ESP32 TX2 (GPIO17)
#define BRIDGE_UART_NUM       1
#define BRIDGE_UART_TX_GPIO   17
#define BRIDGE_UART_RX_GPIO   18
#define BRIDGE_UART_BAUD      115200

// cc_dgt_usb.c
extern void init_usb(void);
extern void usb_send_data(const uint8_t *data, size_t data_len);
extern bool is_usb_connected(void);
extern bool is_usb_device_attached(void);
extern void usb_diag_note_stack_log(char level, const char *tag, const char *msg);
extern void usb_diag_log_summary(void);

// cc_bridge.c
extern void bridge_init(void);                 // LED-Mutex + UART
extern void uart_send_data(const uint8_t *data, size_t data_len);  // USB -> UART
extern void debuglog(const char *msg);
extern void update_status_led(void);

#endif
