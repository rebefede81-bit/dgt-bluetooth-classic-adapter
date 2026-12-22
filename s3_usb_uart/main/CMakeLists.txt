idf_component_register(SRCS "main.c" "cc_bridge.c" "cc_dgt_usb.c" "cc_board_led.c"
                    INCLUDE_DIRS "."
                    REQUIRES led_strip driver esp_system esp_timer usb)
