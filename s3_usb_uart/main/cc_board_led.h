#ifndef CC_BOARD_LED_H
#define CC_BOARD_LED_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    BOARD_LED_TYPE_NONE = 0,
    BOARD_LED_TYPE_GPIO,
    BOARD_LED_TYPE_STRIP,
} board_led_type_t;

void board_led_init_auto(void);
void board_led_set_onoff(bool on);
void board_led_set_rgb(uint8_t r, uint8_t g, uint8_t b);
void board_led_set_flash(bool enable, uint32_t on_ms, uint32_t off_ms, uint8_t r, uint8_t g, uint8_t b);
bool board_led_is_present(void);
board_led_type_t board_led_type(void);

#endif
