#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "led_strip.h"

#include "cc_board_led.h"

typedef enum {
    LED_FORCE_NONE = 0,
    LED_FORCE_GPIO,
    LED_FORCE_STRIP,
} led_force_mode_t;

typedef struct {
    bool initialized;
    bool present;
    board_led_type_t type;

    int gpio_num;
    bool gpio_active_low;

    int strip_gpio_num;
    led_strip_handle_t strip;
} board_led_state_t;

static const char *TAG_LED = "board_led";
static portMUX_TYPE s_led_lock = portMUX_INITIALIZER_UNLOCKED;

static board_led_state_t s_led = {
    .initialized = false,
    .present = false,
    .type = BOARD_LED_TYPE_NONE,
    .gpio_num = -1,
    .gpio_active_low = false,
    .strip_gpio_num = -1,
    .strip = NULL,
};

static TaskHandle_t s_flash_task = NULL;
static bool s_flash_enabled = false;
static uint32_t s_flash_on_ms = 250;
static uint32_t s_flash_off_ms = 250;
static uint8_t s_flash_r = 16;
static uint8_t s_flash_g = 16;
static uint8_t s_flash_b = 16;

static void apply_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    if (!s_led.present) {
        return;
    }

    if (s_led.type == BOARD_LED_TYPE_STRIP && s_led.strip != NULL) {
        led_strip_set_pixel(s_led.strip, 0, r, g, b);
        led_strip_refresh(s_led.strip);
        return;
    }

    if (s_led.type == BOARD_LED_TYPE_GPIO) {
        int level = ((r > 0) || (g > 0) || (b > 0)) ? 1 : 0;
        if (s_led.gpio_active_low) {
            level = !level;
        }
        gpio_set_level(s_led.gpio_num, level);
    }
}

static void flash_task(void *arg)
{
    (void)arg;

    while (true) {
        bool enabled;
        uint32_t on_ms;
        uint32_t off_ms;
        uint8_t r;
        uint8_t g;
        uint8_t b;

        taskENTER_CRITICAL(&s_led_lock);
        enabled = s_flash_enabled;
        on_ms = s_flash_on_ms;
        off_ms = s_flash_off_ms;
        r = s_flash_r;
        g = s_flash_g;
        b = s_flash_b;
        taskEXIT_CRITICAL(&s_led_lock);

        if (!enabled) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        apply_rgb(r, g, b);

        vTaskDelay(pdMS_TO_TICKS((on_ms == 0) ? 1 : on_ms));

        taskENTER_CRITICAL(&s_led_lock);
        enabled = s_flash_enabled;
        taskEXIT_CRITICAL(&s_led_lock);

        if (!enabled) {
            continue;
        }

        apply_rgb(0, 0, 0);

        vTaskDelay(pdMS_TO_TICKS((off_ms == 0) ? 1 : off_ms));
    }
}

static void ensure_flash_task(void)
{
    if (s_flash_task != NULL) {
        return;
    }

    BaseType_t created = xTaskCreate(flash_task, "board_led_flash", 2048, NULL, 5, &s_flash_task);
    if (created != pdPASS) {
        ESP_LOGW(TAG_LED, "Failed to create LED flash task");
        s_flash_task = NULL;
    }
}

static bool init_gpio_led(int gpio_num, bool active_low)
{
    if (gpio_num < 0) {
        return false;
    }

    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << gpio_num),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    esp_err_t err = gpio_config(&cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG_LED, "GPIO LED init failed on GPIO%d: %s", gpio_num, esp_err_to_name(err));
        return false;
    }

    s_led.type = BOARD_LED_TYPE_GPIO;
    s_led.present = true;
    s_led.gpio_num = gpio_num;
    s_led.gpio_active_low = active_low;

    gpio_set_level(gpio_num, active_low ? 1 : 0);
    ESP_LOGI(TAG_LED, "Using GPIO LED on GPIO%d (active_%s)", gpio_num, active_low ? "low" : "high");
    return true;
}

static bool init_strip_led(int gpio_num)
{
    if (gpio_num < 0) {
        return false;
    }

    led_strip_config_t strip_config = {
        .strip_gpio_num = gpio_num,
        .max_leds = 1,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        .flags = {
            .invert_out = false,
        },
    };

    led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
        .mem_block_symbols = 64,
        .flags = {
            .with_dma = false,
        },
    };

    led_strip_handle_t strip = NULL;
    esp_err_t err = led_strip_new_rmt_device(&strip_config, &rmt_config, &strip);
    if (err != ESP_OK || strip == NULL) {
        ESP_LOGW(TAG_LED, "Addressable LED init failed on GPIO%d: %s", gpio_num, esp_err_to_name(err));
        return false;
    }

    s_led.type = BOARD_LED_TYPE_STRIP;
    s_led.present = true;
    s_led.strip_gpio_num = gpio_num;
    s_led.strip = strip;

    led_strip_clear(strip);
    ESP_LOGI(TAG_LED, "Using addressable RGB LED on GPIO%d", gpio_num);
    return true;
}

static led_force_mode_t configured_force_mode(void)
{
#if CONFIG_BOARD_LED_FORCE_GPIO
    return LED_FORCE_GPIO;
#elif CONFIG_BOARD_LED_FORCE_STRIP
    return LED_FORCE_STRIP;
#else
    return LED_FORCE_NONE;
#endif
}

void board_led_init_auto(void)
{
    if (s_led.initialized) {
        return;
    }

    s_led.initialized = true;

#if !CONFIG_BOARD_LED_ENABLE
    ESP_LOGI(TAG_LED, "Board LED support disabled");
    return;
#else
    const led_force_mode_t force_mode = configured_force_mode();

    if (force_mode == LED_FORCE_GPIO) {
        if (!init_gpio_led(CONFIG_BOARD_LED_GPIO_NUM, CONFIG_BOARD_LED_GPIO_ACTIVE_LOW)) {
            ESP_LOGW(TAG_LED, "Forced GPIO LED mode failed");
        }
        return;
    }

    if (force_mode == LED_FORCE_STRIP) {
        if (!init_strip_led(CONFIG_BOARD_LED_STRIP_GPIO_NUM)) {
            ESP_LOGW(TAG_LED, "Forced strip LED mode failed");
        }
        return;
    }

    if (!CONFIG_BOARD_LED_AUTO_DETECT) {
        ESP_LOGI(TAG_LED, "Auto-detect disabled and no forced LED mode selected");
        return;
    }

    if (init_strip_led(CONFIG_BOARD_LED_STRIP_GPIO_NUM)) {
        return;
    }
    if (CONFIG_BOARD_LED_STRIP_GPIO_NUM != 48 && init_strip_led(48)) {
        return;
    }

    if (init_gpio_led(CONFIG_BOARD_LED_GPIO_NUM, CONFIG_BOARD_LED_GPIO_ACTIVE_LOW)) {
        return;
    }
    if (CONFIG_BOARD_LED_GPIO_NUM != 2 && init_gpio_led(2, true)) {
        return;
    }

    ESP_LOGI(TAG_LED, "No controllable board LED detected; LED API will be no-op");
#endif
}

void board_led_set_onoff(bool on)
{
    board_led_init_auto();

    if (!s_led.present) {
        return;
    }

    taskENTER_CRITICAL(&s_led_lock);
    s_flash_enabled = false;
    taskEXIT_CRITICAL(&s_led_lock);

    apply_rgb(on ? 16 : 0, on ? 16 : 0, on ? 16 : 0);
}

void board_led_set_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    board_led_init_auto();

    if (!s_led.present) {
        return;
    }

    taskENTER_CRITICAL(&s_led_lock);
    s_flash_enabled = false;
    taskEXIT_CRITICAL(&s_led_lock);

    apply_rgb(r, g, b);
}

void board_led_set_flash(bool enable, uint32_t on_ms, uint32_t off_ms, uint8_t r, uint8_t g, uint8_t b)
{
    board_led_init_auto();

    if (!s_led.present) {
        return;
    }

    taskENTER_CRITICAL(&s_led_lock);
    if (!enable) {
        s_flash_enabled = false;
        taskEXIT_CRITICAL(&s_led_lock);
        apply_rgb(0, 0, 0);
        return;
    }

    s_flash_on_ms = on_ms;
    s_flash_off_ms = off_ms;
    s_flash_r = r;
    s_flash_g = g;
    s_flash_b = b;
    s_flash_enabled = true;
    taskEXIT_CRITICAL(&s_led_lock);

    ensure_flash_task();
}

bool board_led_is_present(void)
{
    board_led_init_auto();
    return s_led.present;
}

board_led_type_t board_led_type(void)
{
    board_led_init_auto();
    return s_led.type;
}
