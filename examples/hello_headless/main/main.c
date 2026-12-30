// A device without a screen: Wi-Fi setup, the settings page and updates from Habitaculum.
//
// First start: join the open network "Hello-Setup-XXXX" from a phone; the setup page opens
// (or browse to http://192.168.4.1/). After that the settings page is at
// http://hello-xxxx.local/. Hold the BOOT button for 5 seconds to open setup again.
// What the library reports (setup started, phone joined, address, updates) goes to the log,
// where a device with a screen or an LED would show it.
#include "hab_settings.h"
#include "hab_time.h"
#include "hab_updates.h"
#include "hab_web.h"
#include "hab_wifi.h"

#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "hello";

#define HOLD_MS 5000

static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == HAB_WIFI_EVENT_SETUP_STARTED || id == HAB_WIFI_EVENT_SETUP_PHONE_LEFT) {
        const hab_wifi_setup_info_t *s = data;
        ESP_LOGI(TAG, "Setup: join \"%s\", then open " HAB_WIFI_SETUP_URL, s->ssid);
    } else if (id == HAB_WIFI_EVENT_SETUP_PHONE_JOINED) {
        ESP_LOGI(TAG, "Setup: a phone joined");
    } else if (id == HAB_WIFI_EVENT_GOT_IP) {
        const hab_wifi_conn_info_t *c = data;
        ESP_LOGI(TAG, "Settings at http://%s.local/ or http://%s/", c->hostname, c->ip);
    }
}

static void on_web(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == HAB_WEB_EVENT_SETUP_SAVED) {
        const hab_web_setup_saved_t *s = data;
        ESP_LOGI(TAG, "Setup done: http://%s.local/ after the restart", s->hostname);
    }
}

static void on_update(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == HAB_UPDATE_EVENT_AVAILABLE) {
        ESP_LOGI(TAG, "Update %savailable", *(const bool *)data ? "" : "no longer ");
    } else if (id == HAB_UPDATE_EVENT_PROGRESS) {
        const hab_update_progress_t *p = data;
        ESP_LOGI(TAG, "Installing %s: %d%%", p->version, p->percent);
    } else if (id == HAB_UPDATE_EVENT_FAILED) {
        ESP_LOGW(TAG, "Update failed");
    }
}

// Hold the button for HOLD_MS to open setup.
static void button_task(void *arg)
{
    const gpio_num_t pin = (gpio_num_t)CONFIG_HELLO_BUTTON_GPIO;
    gpio_config_t io = {.pin_bit_mask = 1ULL << pin, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_config(&io);
    int held = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(100));
        held = gpio_get_level(pin) == 0 ? held + 100 : 0;
        if (held == HOLD_MS && !hab_wifi_in_setup()) {
            ESP_LOGI(TAG, "Button held: opening setup");
            hab_wifi_setup_request();
        }
    }
}

void app_main(void)
{
    hab_settings_init("hello");
    char tz[HAB_TZ_LEN];
    hab_settings_get_tz(tz);
    hab_time_init(tz, NULL, NULL);  // no real-time clock on this board

    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_event_handler_register(HAB_WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(HAB_WEB_EVENT, ESP_EVENT_ANY_ID, on_web, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(HAB_UPDATE_EVENT, ESP_EVENT_ANY_ID, on_update, NULL));

    const hab_wifi_config_t wifi = {.product = "Hello"};
    hab_wifi_start(&wifi);
    hab_time_start_sntp();
    const hab_web_config_t web = {.device = "device", .setup_hint = "hold its BOOT button for 5 seconds"};
    hab_web_start(&web);
    const hab_updates_config_t updates = {.firmware_file = "hello_headless.bin", .user_agent = "hab-hello"};
    hab_updates_start(&updates);
    hab_updates_confirm_when_healthy();

    if (CONFIG_HELLO_BUTTON_GPIO >= 0) {
        xTaskCreate(button_task, "button", 2048, NULL, 3, NULL);
    }
}
