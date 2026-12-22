#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include "esp_system.h"
#include "esp_log.h"
#include "esp_err.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "usb/usb_host.h"
#include "usb/cdc_acm_host.h"
#include "usb/vcp_ftdi.h"
#include "usb/vcp_cp210x.h"
#include "usb/vcp_ch34x.h"

#include "soc/soc_caps.h"
#if SOC_USB_OTG_SUPPORTED
#include "soc/usb_dwc_struct.h"
#endif
#include "esp_timer.h"

#include "cc_bridge.h"

#define TX_TIMEOUT_MS      1000
#define MAX_USB_INTERFACE_PROBE 8

// How often the "no device" diagnosis is repeated while nothing changes
#define NO_DEVICE_REPORT_INTERVAL_MS 30000
// Port monitor: sample period and rate limit for attach/detach log lines
#define PORT_MONITOR_PERIOD_MS       20
#define PORT_LOG_WINDOW_MS           10000
#define PORT_LOG_MAX_PER_WINDOW      6
// Time an attached device gets to enumerate before "attached but not enumerated" is reported
#define ENUM_SETTLE_MS               3000

static SemaphoreHandle_t device_disconnected_sem;
static QueueHandle_t usb_send_queue;
static cdc_acm_dev_hdl_t cdc_dev = NULL;
static bool isUsbConnected = false;
static bool isUsbInitialized = false;

// Separate USB Host client used only to log the descriptor (VID/PID) of any
// device that enumerates, independent of whether we can open it as a serial
// port. This makes it possible to tell "no board enumerated at all" (power /
// cable / hardware) apart from "board enumerated but on an unsupported chip".
static usb_host_client_handle_t info_client_hdl = NULL;

// Last device descriptor seen by the info client. Kept so the connect task can
// report it even if the device enumerated before the BLE log was connected (in
// which case the one-shot enumeration log line was dropped).
static uint16_t last_enum_vid = 0;
static uint16_t last_enum_pid = 0;
// All interfaces of the last enumerated device belong to classes that are never
// a serial port (mass storage, HID, hub, ...). The generic CDC-ACM fallback
// accepts anything with bulk endpoints and would otherwise "connect" to e.g. a
// USB stick, so such devices are not opened at all.
static volatile bool last_enum_non_serial = false;

static bool is_non_serial_class(uint8_t cls)
{
    switch (cls) {
        case 0x01:  // audio
        case 0x03:  // HID
        case 0x05:  // physical
        case 0x06:  // image
        case 0x07:  // printer
        case 0x08:  // mass storage
        case 0x09:  // hub
        case 0x0B:  // smart card
        case 0x0D:  // content security
        case 0x0E:  // video
        case 0x0F:  // personal healthcare
        case 0x10:  // audio/video
        case 0xE0:  // wireless controller (e.g. Bluetooth dongle)
            return true;
        default:
            return false;
    }
}

static char logmessage[512];

//---------------------- USB diagnostics state ------------------------
// Together these allow a verdict on *where* the chain breaks:
//   no pull-up ever on D+/D-        -> board unpowered / wrong ESP port / cable
//   pull-up but no enumeration      -> data lines, power sagging during enum
//   enumerated but no driver match  -> unsupported device
static volatile bool port_attached = false;        // device pull-up on D+/D- right now
static volatile uint32_t port_attach_count = 0;    // attach events since boot
static volatile int64_t port_attached_since_ms = 0;
static volatile uint32_t stack_error_count = 0;    // USB host stack warnings/errors since boot
static char last_stack_error[120] = "";
static char last_device_info[140] = "none";
static portMUX_TYPE diag_mux = portMUX_INITIALIZER_UNLOCKED;

void usb_diag_note_stack_log(char level, const char *tag, const char *msg)
{
    taskENTER_CRITICAL(&diag_mux);
    stack_error_count++;
    snprintf(last_stack_error, sizeof(last_stack_error), "%s: %s", tag, msg);
    taskEXIT_CRITICAL(&diag_mux);

    char line[160];
    snprintf(line, sizeof(line), "USB stack %c %s: %s", level, tag, msg);
    debuglog(line);
}

static int count_enumerated_devices(void)
{
    uint8_t dev_addr_list[8];
    int num_devs = 0;
    usb_host_device_addr_list_fill(sizeof(dev_addr_list), dev_addr_list, &num_devs);
    return num_devs;
}

void usb_diag_log_summary(void)
{
    char msg[256];
    char err[120];
    char dev[140];
    taskENTER_CRITICAL(&diag_mux);
    strlcpy(err, last_stack_error, sizeof(err));
    strlcpy(dev, last_device_info, sizeof(dev));
    const uint32_t errors = stack_error_count;
    taskEXIT_CRITICAL(&diag_mux);
    const uint32_t uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);

    if (isUsbConnected) {
        snprintf(msg, sizeof(msg), "USB diagnosis: board connected (%s)", dev);
        debuglog(msg);
        return;
    }

    if (count_enumerated_devices() > 0) {
        snprintf(msg, sizeof(msg), "USB diagnosis: device enumerated but no serial driver matched (%s)", dev);
        debuglog(msg);
        debuglog("USB hint: wiring and power are OK - the attached device is not a supported DGT board/USB-serial chip");
    } else if (port_attached) {
        snprintf(msg, sizeof(msg), "USB diagnosis: device electrically attached but NOT enumerated (%" PRIu32 " stack errors)", errors);
        debuglog(msg);
        if (errors > 0) {
            snprintf(msg, sizeof(msg), "USB last stack error: %s", err);
            debuglog(msg);
        }
        debuglog("USB hint: check the cable/adapter data lines and that the board's power supply is stable");
    } else if (port_attach_count > 0) {
        snprintf(msg, sizeof(msg), "USB diagnosis: no device now; attached %" PRIu32 "x since boot, then lost (last: %s)",
                 port_attach_count, dev);
        debuglog(msg);
        debuglog("USB hint: loose cable/adapter, or the board loses its 5V supply");
    } else {
        snprintf(msg, sizeof(msg), "USB diagnosis: no device ever seen on the ESP's USB data lines (uptime %" PRIu32 "s)", uptime_s);
        debuglog(msg);
        debuglog("USB hint 1: board gets no 5V - OTG adapter/Y-splitter does not power its USB-A port");
        debuglog("USB hint 2: cable is in the ESP's COM/UART port instead of the native USB/OTG port");
        debuglog("USB hint 3: charge-only/defective cable. Test: plug a USB stick in place of the board - it must show as 'USB device enumerated'");
    }
}

//---------------------- USB port monitor ------------------------
// Polls the root port's connect status in the USB OTG controller (read-only).
// This sees the device's D+/D- pull-up even if enumeration fails later, so it
// separates "nothing electrically there" from "there, but not talking".
#if SOC_USB_OTG_SUPPORTED
static void usb_port_monitor_task(void *arg)
{
    bool last_attached = false;
    int64_t window_start_ms = 0;
    int logged_in_window = 0;
    int suppressed = 0;

    while (true) {
        const usb_dwc_hprt_reg_t hprt = { .val = USB_DWC.hprt_reg.val };
        const bool attached = hprt.prtconnsts;
        const int64_t now_ms = esp_timer_get_time() / 1000;

        if (now_ms - window_start_ms >= PORT_LOG_WINDOW_MS) {
            if (suppressed > 0) {
                // Local buffer: the shared logmessage buffer belongs to the connect task.
                char msg[120];
                snprintf(msg, sizeof(msg), "USB port: %d further attach/detach changes suppressed - unstable connection or power", suppressed);
                debuglog(msg);
            }
            window_start_ms = now_ms;
            logged_in_window = 0;
            suppressed = 0;
        }

        if (attached != last_attached) {
            last_attached = attached;
            if (attached) {
                // Set before port_attached so the connect task never sees a stale timestamp
                port_attached_since_ms = now_ms;
                port_attach_count++;
            } else {
                // Forget the old device's VID so a different board plugged in next is
                // never opened with the wrong driver before its descriptor is read.
                last_enum_vid = 0;
                last_enum_non_serial = false;
            }
            port_attached = attached;
            // LED: "Gerät steckt, aber (noch) nicht verbunden" sichtbar machen
            update_status_led();
            if (logged_in_window < PORT_LOG_MAX_PER_WINDOW) {
                logged_in_window++;
                char msg[100];
                if (attached) {
                    // prtlnsts bit0 = D+, bit1 = D-: full-speed devices pull up D+, low-speed D-
                    snprintf(msg, sizeof(msg), "USB port: device attached (%s pull-up, lines=0x%x)",
                             (hprt.prtlnsts & 0x2) ? "low-speed D-" : "full-speed D+", hprt.prtlnsts);
                } else {
                    snprintf(msg, sizeof(msg), "USB port: device detached");
                }
                debuglog(msg);
            } else {
                suppressed++;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(PORT_MONITOR_PERIOD_MS));
    }
}
#endif

/**
 * @brief USB Host library handling task
 *
 * @param arg Unused
 */
static void usb_lib_task(void *arg)
{
    while (1) {
        // Start handling system events
        uint32_t event_flags;
        usb_host_lib_handle_events(portMAX_DELAY, &event_flags);
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            ESP_ERROR_CHECK(usb_host_device_free_all());
        }
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_ALL_FREE) {
            debuglog("USB: All devices freed");
            // Continue handling USB events to allow device reconnection
        }
    }
}

/**
 * @brief Log the device descriptor (VID/PID/class) of a freshly enumerated device
 *
 * Opens the device only long enough to read its descriptor, then closes it
 * again so it stays available for the CDC-ACM / VCP drivers.
 */
static void log_device_descriptor(uint8_t dev_addr)
{
    usb_device_handle_t dev_hdl;
    if (usb_host_device_open(info_client_hdl, dev_addr, &dev_hdl) != ESP_OK) {
        return;
    }

    const usb_device_desc_t *desc;
    if (usb_host_get_device_descriptor(dev_hdl, &desc) == ESP_OK) {
        last_enum_vid = desc->idVendor;
        last_enum_pid = desc->idProduct;
        const char *chip;
        switch (desc->idVendor) {
            case VCP_FTDI_VID:                chip = "FTDI";              break;
            case SILICON_LABS_VID:            chip = "CP210x";            break;
            case NANJING_QINHENG_MICROE_VID:  chip = "CH34x";             break;
            default:                          chip = "generic/CDC-ACM?";  break;
        }

        // Product string (UTF-16LE, ASCII subset is enough for a log) and speed
        char product[40] = "";
        const char *speed = "?";
        usb_device_info_t info;
        if (usb_host_device_info(dev_hdl, &info) == ESP_OK) {
            speed = (info.speed == USB_SPEED_LOW) ? "LS" : "FS";
            if (info.str_desc_product) {
                const int n = (info.str_desc_product->bLength - 2) / 2;
                int j = 0;
                for (int i = 0; i < n && j < (int)sizeof(product) - 1; i++) {
                    const uint16_t c = info.str_desc_product->wData[i];
                    product[j++] = (c >= 0x20 && c < 0x7f) ? (char)c : '?';
                }
                product[j] = '\0';
            }
        }

        // Interface classes, e.g. "02/0A" for CDC-ACM comm+data, "08" for mass storage
        char classes[32] = "";
        const usb_config_desc_t *config_desc;
        bool non_serial = false;
        if (usb_host_get_active_config_descriptor(dev_hdl, &config_desc) == ESP_OK) {
            int len = 0;
            int n_intf = 0;
            int n_non_serial = 0;
            for (int i = 0; i < config_desc->bNumInterfaces && i < 8; i++) {
                int offset = 0;
                const usb_intf_desc_t *intf = usb_parse_interface_descriptor(config_desc, i, 0, &offset);
                if (intf) {
                    n_intf++;
                    if (is_non_serial_class(intf->bInterfaceClass)) {
                        n_non_serial++;
                    }
                    if (len < (int)sizeof(classes)) {
                        len += snprintf(classes + len, sizeof(classes) - len, "%s%02X", len ? "/" : "", intf->bInterfaceClass);
                    }
                }
            }
            non_serial = (n_intf > 0 && n_non_serial == n_intf);
        }
        last_enum_non_serial = non_serial;

        taskENTER_CRITICAL(&diag_mux);
        snprintf(last_device_info, sizeof(last_device_info), "VID=0x%04X PID=0x%04X \"%s\" %s ifclass=%s",
                 desc->idVendor, desc->idProduct, product, speed, classes);
        taskEXIT_CRITICAL(&diag_mux);

        // Local buffer: this runs on the info task, the shared logmessage
        // buffer belongs to the connect task.
        char msg[180];
        snprintf(msg, sizeof(msg), "USB device enumerated: VID=0x%04X PID=0x%04X class=0x%02X ifclass=%s %s \"%s\" (%s)",
                 desc->idVendor, desc->idProduct, desc->bDeviceClass, classes, speed, product, chip);
        debuglog(msg);
        if (desc->bDeviceClass == USB_CLASS_HUB) {
            debuglog("USB hint: this is a USB hub - hubs are not supported, connect the board directly");
        } else if (non_serial) {
            debuglog("USB hint: this is not a serial device (e.g. USB stick, keyboard) - it will not be opened");
        }
    }

    usb_host_device_close(info_client_hdl, dev_hdl);
}

/**
 * @brief Event callback for the descriptor-logging client
 */
static void info_client_event_cb(const usb_host_client_event_msg_t *event_msg, void *arg)
{
    switch (event_msg->event) {
        case USB_HOST_CLIENT_EVENT_NEW_DEV:
            log_device_descriptor(event_msg->new_dev.address);
            break;
        case USB_HOST_CLIENT_EVENT_DEV_GONE:
            // Only delivered for devices this client holds open, which it
            // never does for long; detaches are logged by the port monitor.
        default:
            break;
    }
}

/**
 * @brief Descriptor-logging client task
 */
static void usb_device_info_task(void *arg)
{
    const usb_host_client_config_t client_config = {
        .is_synchronous = false,
        .max_num_event_msg = 5,
        .async = {
            .client_event_callback = info_client_event_cb,
            .callback_arg = NULL,
        },
    };
    ESP_ERROR_CHECK(usb_host_client_register(&client_config, &info_client_hdl));

    // NEW_DEV events are only delivered for devices that enumerate after we
    // register, so log any device that was already present at startup.
    uint8_t dev_addr_list[8];
    int num_devs = 0;
    usb_host_device_addr_list_fill(sizeof(dev_addr_list), dev_addr_list, &num_devs);
    for (int i = 0; i < num_devs; i++) {
        log_device_descriptor(dev_addr_list[i]);
    }

    while (true) {
        usb_host_client_handle_events(info_client_hdl, portMAX_DELAY);
    }
}

/**
 * @brief Data received callback
 *
 * @param[in] data     Pointer to received data
 * @param[in] data_len Length of received data in bytes
 * @param[in] arg      Argument we passed to the device open function
 * @return
 *   true:  We have processed the received data
 *   false: We expect more data
 */
static bool handle_rx(const uint8_t *data, size_t data_len, void *arg)
{
    ESP_LOG_BUFFER_HEXDUMP("From USB", data, data_len, ESP_LOG_INFO);
    uart_send_data(data, data_len);
    return true;
}

/**
 * @brief Device event callback
 *
 * Apart from handling device disconnection it doesn't do anything useful
 *
 * @param[in] event    Device event type and data
 * @param[in] user_ctx Argument we passed to the device open function
 */
static void handle_event(const cdc_acm_host_dev_event_data_t *event, void *user_ctx)
{
    switch (event->type) {
        case CDC_ACM_HOST_ERROR:
            debuglog("CDC-ACM error has occurred");
            break;
        case CDC_ACM_HOST_DEVICE_DISCONNECTED:
            debuglog("Device suddenly disconnected");
            ESP_ERROR_CHECK(cdc_acm_host_close(event->data.cdc_hdl));
            xSemaphoreGive(device_disconnected_sem);
            break;
        case CDC_ACM_HOST_SERIAL_STATE:
            ESP_LOGI(TAG, "Serial state notif 0x%04X", event->data.serial_state.val);
            break;
        case CDC_ACM_HOST_NETWORK_CONNECTION:
        default:
            ESP_LOGW(TAG, "Unsupported CDC event: %i", event->type);
            break;
    }
}

//---------------------- Send data over USB ------------------------
void usb_send_data(const uint8_t *data, size_t data_len)
{
    if(isUsbConnected) {
        if(data_len > MAX_USB_DATA_LEN) {
            usb_send_data(data, MAX_USB_DATA_LEN);
            usb_send_data(data + MAX_USB_DATA_LEN, data_len - MAX_USB_DATA_LEN);
        } else {
            uint8_t buf[sizeof(size_t) + MAX_USB_DATA_LEN];
            memcpy(buf, &data_len, sizeof(size_t));
            memcpy(buf + sizeof(size_t), data, data_len);
            xQueueSend(usb_send_queue, buf, 0);
        }
    }
}

//---------------------- USB send task ------------------------
static void usb_send_task(void *arg)
{
    uint8_t buf[sizeof(size_t) + MAX_USB_DATA_LEN];
    while (true) {
        if(!isUsbConnected) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        } else {
            if (xQueueReceive(usb_send_queue, buf, portMAX_DELAY) == pdTRUE) {
                size_t data_len;
                memcpy(&data_len, buf, sizeof(size_t));
                const uint8_t *data = buf + sizeof(size_t);
                ESP_LOG_BUFFER_HEXDUMP("To USB", data, data_len, ESP_LOG_INFO);
                // Don't panic on TX errors: the device may disconnect between the
                // isUsbConnected check and the transfer. Local log buffer: the
                // shared logmessage buffer belongs to the connect task.
                esp_err_t tx_err = cdc_acm_host_data_tx_blocking(cdc_dev, data, data_len, TX_TIMEOUT_MS);
                if (tx_err != ESP_OK) {
                    char msg[80];
                    snprintf(msg, sizeof(msg), "USB TX failed: %s (0x%x)", esp_err_to_name(tx_err), tx_err);
                    debuglog(msg);
                }
            }
        }
    }
}

//---------------------- Try all supported USB-serial drivers ------------------------
// A DGT board may enumerate as a generic CDC-ACM device (newer boards) or behind an
// FTDI / CP210x / CH34x USB-serial chip (older boards). Each *_open returns the same
// cdc_acm_dev_hdl_t, so the rest of the bridge stays driver-agnostic.
//
// The generic CDC-ACM open accepts any device with bulk IN/OUT endpoints
// ("non-compliant" fallback), so it must never claim an FTDI/CP210x/CH34x chip:
// those need their vendor-specific initialization, or the chip is never set to
// 9600 baud. *_PID_AUTO lets each vendor driver accept any of its known PIDs.
//
// The vendor drivers are VID-gated and each waits for a matching device, which
// cost ~8 s per connect for CDC boards. So the VID of the enumerated device
// (recorded by the info client) picks the driver directly; only if it is not
// known yet are all drivers probed, vendor drivers first.
static esp_err_t open_vendor_driver(uint16_t vid, const cdc_acm_host_device_config_t *vcp_config)
{
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (vid == 0 || vid == VCP_FTDI_VID) {
        debuglog("Trying FTDI driver...");
        err = ftdi_vcp_open(FTDI_PID_AUTO, 0, vcp_config, &cdc_dev);
        if (err == ESP_OK) { debuglog("Connected via FTDI driver"); return ESP_OK; }
    }
    if (vid == 0 || vid == SILICON_LABS_VID) {
        debuglog("Trying CP210x driver...");
        err = cp210x_vcp_open(CP210X_PID_AUTO, 0, vcp_config, &cdc_dev);
        if (err == ESP_OK) { debuglog("Connected via CP210x driver"); return ESP_OK; }
    }
    if (vid == 0 || vid == NANJING_QINHENG_MICROE_VID) {
        debuglog("Trying CH34x driver...");
        err = ch34x_vcp_open(CH34X_PID_AUTO, 0, vcp_config, &cdc_dev);
        if (err == ESP_OK) { debuglog("Connected via CH34x driver"); return ESP_OK; }
    }
    return err;
}

static esp_err_t try_open_board(const cdc_acm_host_device_config_t *dev_config)
{
    esp_err_t err;

    // Short timeout for the vendor probes: they only match an already enumerated
    // device with the right VID, so there is no point waiting long per PID. A late
    // enumerating device is picked up by the next retry cycle.
    cdc_acm_host_device_config_t vcp_config = *dev_config;
    vcp_config.connection_timeout_ms = 1000;

    const uint16_t vid = last_enum_vid;
    if (vid == VCP_FTDI_VID || vid == SILICON_LABS_VID || vid == NANJING_QINHENG_MICROE_VID) {
        // Known USB-serial chip: only its own driver, never the CDC fallback.
        return open_vendor_driver(vid, &vcp_config);
    }
    if (vid == 0) {
        // VID not known yet: probe the vendor drivers first, as before.
        err = open_vendor_driver(0, &vcp_config);
        if (err == ESP_OK) {
            return ESP_OK;
        }
    }
    // Any other VID cannot match a vendor driver: generic CDC-ACM right away.

    // Never let the CDC fallback claim a device that is clearly no serial port
    // (it accepts anything with bulk endpoints, e.g. a USB stick).
    if (last_enum_non_serial) {
        return ESP_ERR_NOT_SUPPORTED;
    }

    // Generic CDC-ACM: probe multiple interface indices like 1.6 did — composite
    // devices don't always have their CDC function on interface 0.
    for (int interface_idx = 0; interface_idx < MAX_USB_INTERFACE_PROBE; interface_idx++) {
        sprintf(logmessage, "Trying CDC-ACM on interface %d...", interface_idx);
        debuglog(logmessage);
        err = cdc_acm_host_open(CDC_HOST_ANY_VID, CDC_HOST_ANY_PID, interface_idx, dev_config, &cdc_dev);
        if (err == ESP_OK) {
            sprintf(logmessage, "Connected via CDC-ACM driver on interface %d", interface_idx);
            debuglog(logmessage);
            return ESP_OK;
        }
    }

    return err;
}

//---------------------- USB connect to board task ------------------------
static void usb_connect_to_board_task(void *) {
    device_disconnected_sem = xSemaphoreCreateBinary();
    assert(device_disconnected_sem);

    const cdc_acm_host_device_config_t dev_config = {
        .connection_timeout_ms = 5000,  // Increased timeout for older boards
        .out_buffer_size = 512,
        .in_buffer_size = 512,
        .user_arg = NULL,
        .event_cb = handle_event,
        .data_cb = handle_rx
    };

    int retry_count = 0;
    int64_t last_no_device_report_ms = -NO_DEVICE_REPORT_INTERVAL_MS;
    bool last_port_attached = false;
    uint32_t last_stack_errors = 0;
    uint32_t non_serial_reported_attach = UINT32_MAX;
    while(true) {
        // Give USB stack time to enumerate devices
        vTaskDelay(pdMS_TO_TICKS(500));

        // Without any enumerated device every driver probe is bound to fail
        // (and takes ~25 s). Instead of flooding the log with "Trying ..."
        // lines, wait for a device and report a diagnosis when the port state
        // changes or every NO_DEVICE_REPORT_INTERVAL_MS.
        if (count_enumerated_devices() == 0) {
            const int64_t now_ms = esp_timer_get_time() / 1000;
            const bool changed = (port_attached != last_port_attached) || (stack_error_count != last_stack_errors);
            // Give a freshly attached device time to enumerate before judging it
            const bool settling = port_attached && (now_ms - port_attached_since_ms < ENUM_SETTLE_MS);
            if (!settling && (changed || now_ms - last_no_device_report_ms >= NO_DEVICE_REPORT_INTERVAL_MS)) {
                usb_diag_log_summary();
                last_no_device_report_ms = now_ms;
                last_port_attached = port_attached;
                last_stack_errors = stack_error_count;
            }
            continue;
        }

        // A non-serial device (USB stick, ...) stays unopened until it is unplugged;
        // the LED shows "attached, not connected". Report only once per attach.
        if (last_enum_non_serial) {
            if (non_serial_reported_attach != port_attach_count) {
                non_serial_reported_attach = port_attach_count;
                usb_diag_log_summary();
            }
            continue;
        }

        // Try to connect to the board across all supported USB-serial drivers.
        debuglog("Trying to connect to board... (" VERSION ")");
        esp_err_t err = try_open_board(&dev_config);

        if (ESP_OK != err) {
            // Distinguish "no board enumerated at all" (power/cable/USB-OTG wiring)
            // from "board present but on an unsupported chip".
            const int num_devs = count_enumerated_devices();
            if (num_devs == 0) {
                // Device vanished during the probe
                usb_diag_log_summary();
            } else {
                sprintf(logmessage, "USB device present (count=%d, last VID=0x%04X PID=0x%04X) but no serial driver matched",
                        num_devs, last_enum_vid, last_enum_pid);
                debuglog(logmessage);
            }

            sprintf(logmessage, "Failed to open board on any driver: %s (0x%x)", esp_err_to_name(err), err);
            debuglog(logmessage);

            // Use exponential backoff for retries, up to 5 seconds
            retry_count++;
            int delay_ms = (retry_count < 5) ? (500 * retry_count) : 5000;
            vTaskDelay(pdMS_TO_TICKS(delay_ms));
            continue;
        }
        
        retry_count = 0;  // Reset retry counter on success
        debuglog("Device opened successfully");

        // Always set the line coding directly. FTDI/CH34x provide no line_coding_get
        // (the FTDI driver even initializes the chip to 115200), so gating the set on
        // a successful get would leave those chips at the wrong baud rate.
        cdc_acm_line_coding_t line_coding = {
            .dwDTERate = 9600,
            .bCharFormat = 0,
            .bParityType = 0,
            .bDataBits = 8,
        };
        esp_err_t line_err = cdc_acm_host_line_coding_set(cdc_dev, &line_coding);
        if (line_err == ESP_OK) {
            sprintf(logmessage, "Line Set: Rate: %"PRIu32", Stop bits: %"PRIu8", Parity: %"PRIu8", Databits: %"PRIu8"",
                    line_coding.dwDTERate, line_coding.bCharFormat, line_coding.bParityType, line_coding.bDataBits);
            debuglog(logmessage);
        } else {
            // Non-compliant CDC devices without a set function keep their defaults.
            sprintf(logmessage, "Line coding set not supported/failed: %s (0x%x)", esp_err_to_name(line_err), line_err);
            debuglog(logmessage);
        }

        esp_err_t ctrl_err = cdc_acm_host_set_control_line_state(cdc_dev, true, false);
        if (ctrl_err != ESP_OK) {
            sprintf(logmessage, "Control line setup not supported/failed: %s (0x%x)", esp_err_to_name(ctrl_err), ctrl_err);
            debuglog(logmessage);
        }

        // Wait until device disconnects
        isUsbConnected = true;
        update_status_led();
        xSemaphoreTake(device_disconnected_sem, portMAX_DELAY);
        isUsbConnected = false;
        debuglog("Device disconnected");
        update_status_led();
    }
}

bool is_usb_connected()
{
    return isUsbConnected;
}

bool is_usb_device_attached()
{
    return port_attached;
}

//---------------------- USB initialization ------------------------
void init_usb(void)
{
    if(isUsbInitialized) {
        return;
    }
    isUsbInitialized = true;

    usb_send_queue = xQueueCreate(10, sizeof(size_t) + MAX_USB_DATA_LEN);

    // Install USB Host driver. Should only be called once in entire application
    ESP_LOGI(TAG, "Installing USB Host");
    const usb_host_config_t host_config = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
    };
    ESP_ERROR_CHECK(usb_host_install(&host_config));

    xTaskCreate(usb_lib_task, "usb_lib", 4096, xTaskGetCurrentTaskHandle(), USB_HOST_PRIORITY, NULL);

    ESP_LOGI(TAG, "Installing CDC-ACM driver");
    ESP_ERROR_CHECK(cdc_acm_host_install(NULL));

    xTaskCreate(usb_device_info_task, "usb_dev_info", 4096, NULL, USB_HOST_PRIORITY, NULL);
#if SOC_USB_OTG_SUPPORTED
    // Low priority: only samples a register and logs on change
    xTaskCreate(usb_port_monitor_task, "usb_port_mon", 3072, NULL, 2, NULL);
#endif
    xTaskCreate(usb_connect_to_board_task, "usb_connect_to_board", 4096, xTaskGetCurrentTaskHandle(), USB_HOST_PRIORITY, NULL);
    xTaskCreate(usb_send_task, "usb_send", 4096, xTaskGetCurrentTaskHandle(), USB_HOST_PRIORITY, NULL);
}

