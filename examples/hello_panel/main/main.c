// A device with a screen: Wi-Fi setup, the settings page and updates from Habitaculum, shown
// on one LVGL screen, on whichever board was chosen in menuconfig.
//
// First start: scan the QR code on screen (or join "Hello-Setup-XXXX") with a phone; the setup
// page opens. After that the screen shows the settings address. Hold a finger still on the
// screen, or hold the board's setup button (BOOT on the CrowPanel and the Waveshare 2.1), for
// 8 seconds to open setup again; a countdown shows from 2 seconds in. The slider sets the
// backlight. On a board with buttons and no touch screen (the StickS3), the button that presses
// (KEY1) installs an offered update, and the screen is laid out small.
#include "hab_board.h"
#include "hab_board_display.h"
#include "hab_settings.h"
#include "hab_time.h"
#include "hab_updates.h"
#include "hab_web.h"
#include "hab_wifi.h"

#include <stdio.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

static const char *TAG = "hello";

static lv_obj_t *s_status;   // one line: what's happening
static lv_obj_t *s_qr;       // setup QR code
static lv_obj_t *s_info;     // how to join, or the settings address
static lv_obj_t *s_badge;    // "Update available"
static lv_obj_t *s_badge_label;
static bool s_badge_armed;   // tapped once; the next tap installs
static bool s_touch;         // a touch screen; otherwise buttons press the focused widget
static char s_status_text[32] = "Starting";  // what s_status says when no setup countdown is showing
static bool s_counting;      // the setup countdown is in s_status

static void set_status(const char *status, const char *info, const char *qr)
{
    if (!hab_board_display_lock(1000)) {
        return;
    }
    strlcpy(s_status_text, status, sizeof(s_status_text));
    if (!s_counting) {
        lv_label_set_text(s_status, status);
    }
    lv_label_set_text(s_info, info ? info : "");
    if (qr) {
        lv_qrcode_update(s_qr, qr, strlen(qr));
        lv_obj_remove_flag(s_qr, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_qr, LV_OBJ_FLAG_HIDDEN);
    }
    hab_board_display_unlock();
}

// Held for setup: count down in the status line, and put it back when the hold ends.
static void setup_countdown(uint32_t seconds_left)
{
    if (!hab_board_display_lock(1000)) {
        return;
    }
    s_counting = seconds_left > 0;
    if (s_counting) {
        lv_label_set_text_fmt(s_status, "Keep holding for setup  %u", (unsigned)seconds_left);
    } else {
        lv_label_set_text(s_status, s_status_text);
    }
    hab_board_display_unlock();
}

// --- Library events (they arrive in the event task)

static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    char text[160];
    if (id == HAB_WIFI_EVENT_SETUP_STARTED || id == HAB_WIFI_EVENT_SETUP_PHONE_LEFT) {
        const hab_wifi_setup_info_t *s = data;
        snprintf(text, sizeof(text), "Scan to join %s,\nthen open " HAB_WIFI_SETUP_URL, s->ssid);
        set_status("Wi-Fi setup", text, s->qr);
    } else if (id == HAB_WIFI_EVENT_SETUP_PHONE_JOINED) {
        const hab_wifi_setup_info_t *s = data;
        snprintf(text, sizeof(text), "If the setup page doesn't open,\ntap %s in Wi-Fi settings\nor open " HAB_WIFI_SETUP_URL, s->ssid);
        set_status("Phone connected", text, NULL);
    } else if (id == HAB_WIFI_EVENT_GOT_IP) {
        const hab_wifi_conn_info_t *c = data;
        snprintf(text, sizeof(text), "Settings at\nhttp://%s.local\nhttp://%s", c->hostname, c->ip);
        set_status("Online", text, NULL);
    }
}

static void on_web(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == HAB_WEB_EVENT_SETUP_SAVED) {
        const hab_web_setup_saved_t *s = data;
        char text[96];
        snprintf(text, sizeof(text), "http://%s.local\nRestarting shortly", s->hostname);
        set_status("Connected", text, NULL);
    }
}

static void on_update(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    char text[96];
    if (id == HAB_UPDATE_EVENT_AVAILABLE) {
        bool available = *(const bool *)data;
        if (hab_board_display_lock(1000)) {
            s_badge_armed = false;
            lv_label_set_text(s_badge_label, s_touch ? "Update available: tap" : "Update: press");
            if (available) {
                lv_obj_remove_flag(s_badge, LV_OBJ_FLAG_HIDDEN);
                if (!s_touch) {
                    lv_group_focus_obj(s_badge);  // so the button that presses reaches it
                }
            } else {
                lv_obj_add_flag(s_badge, LV_OBJ_FLAG_HIDDEN);
            }
            hab_board_display_unlock();
        }
    } else if (id == HAB_UPDATE_EVENT_PROGRESS) {
        const hab_update_progress_t *p = data;
        snprintf(text, sizeof(text), "%s\n%d%%", p->version, p->percent < 0 ? 0 : p->percent);
        set_status("Updating", text, NULL);
    } else if (id == HAB_UPDATE_EVENT_INSTALLED) {
        set_status("Updating", "Installed. Restarting...", NULL);
    } else if (id == HAB_UPDATE_EVENT_FAILED) {
        set_status("Update failed", "", NULL);
    }
}

// --- The screen (LVGL task)

static void badge_clicked(lv_event_t *e)
{
    if (!s_badge_armed) {
        s_badge_armed = true;
        lv_label_set_text(s_badge_label, s_touch ? "Tap again to install" : "Press again");
        return;
    }
    lv_obj_add_flag(s_badge, LV_OBJ_FLAG_HIDDEN);
    hab_updates_request(true);
}

static void slider_changed(lv_event_t *e)
{
    int v = lv_slider_get_value(lv_event_get_target_obj(e));
    hab_board_backlight_set((uint8_t)v);
}

static void build_screen(void)
{
    const hab_board_info_t *b = hab_board_info();
    // The size as LVGL has it, so a turned screen (hab_board_display_set_rotation) lays out right.
    const int w = lv_display_get_horizontal_resolution(NULL);
    const int h = lv_display_get_vertical_resolution(NULL);
    const int side = w < h ? w : h;
    const bool small = side < 200;  // e.g. the StickS3's 240x135: smaller text, no title or footer
    const bool beside = small && w > h;  // too short for a column: QR code left, text right
    const lv_font_t *text_font = small ? &lv_font_montserrat_14 : &lv_font_montserrat_20;
    s_touch = b->inputs & HAB_IN_TOUCH;

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x10141C), 0);
    lv_obj_set_style_text_color(scr, lv_color_hex(0xE8ECF2), 0);
    lv_obj_set_flex_flow(scr, beside ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(scr, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    // A round screen is narrow near the top and bottom: keep everything closer to the middle.
    lv_obj_set_style_pad_row(scr, small ? 4 : b->round ? 6 : 12, 0);
    lv_obj_set_style_pad_column(scr, 4, 0);
    lv_obj_set_style_pad_all(scr, small ? 4 : 0, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    // A small screen gives the QR code nearly its whole width (or height), so a phone can still
    // read it.
    int qr_size = small ? side - 16 : b->round ? side / 3 : side * 2 / 5;
    s_qr = lv_qrcode_create(scr);
    lv_qrcode_set_size(s_qr, qr_size);
    lv_qrcode_set_dark_color(s_qr, lv_color_black());
    lv_qrcode_set_light_color(s_qr, lv_color_white());
    lv_obj_set_style_border_color(s_qr, lv_color_white(), 0);
    lv_obj_set_style_border_width(s_qr, small ? 4 : 6, 0);
    lv_obj_add_flag(s_qr, LV_OBJ_FLAG_HIDDEN);

    // The text: in a column of its own beside the QR code, or straight on the screen (where the
    // QR code moves below the status line).
    lv_obj_t *col = scr;
    if (beside) {
        col = lv_obj_create(scr);
        lv_obj_remove_style_all(col);
        lv_obj_set_flex_grow(col, 1);  // all the width the QR code leaves, all of it when it's hidden
        lv_obj_set_height(col, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(col, 4, 0);
    }

    if (!small) {
        lv_obj_t *title = lv_label_create(col);
        lv_obj_set_style_text_font(title, &lv_font_montserrat_28, 0);
        lv_label_set_text(title, "Hello");
    }

    s_status = lv_label_create(col);
    lv_obj_set_style_text_font(s_status, text_font, 0);
    lv_obj_set_style_text_color(s_status, lv_color_hex(0x7FC8F8), 0);
    lv_label_set_text(s_status, "Starting");
    if (!beside) {
        lv_obj_move_to_index(s_qr, -1);  // after the status line
    }

    s_info = lv_label_create(col);
    lv_obj_set_style_text_font(s_info, text_font, 0);
    lv_obj_set_style_text_align(s_info, LV_TEXT_ALIGN_CENTER, 0);
    if (small) {  // wrap long lines (addresses, network names) to the space there is
        lv_obj_set_width(s_info, beside ? LV_PCT(100) : w - 8);
        lv_label_set_long_mode(s_info, LV_LABEL_LONG_MODE_WRAP);
    }
    lv_label_set_text(s_info, "");

    s_badge = lv_button_create(col);
    lv_obj_set_style_bg_color(s_badge, lv_color_hex(0xE0A030), 0);
    s_badge_label = lv_label_create(s_badge);
    lv_obj_set_style_text_font(s_badge_label, text_font, 0);
    lv_obj_set_style_text_color(s_badge_label, lv_color_black(), 0);
    lv_obj_add_event_cb(s_badge, badge_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(s_badge, LV_OBJ_FLAG_HIDDEN);

    if (s_touch) {
        lv_obj_t *slider = lv_slider_create(col);
        lv_obj_set_width(slider, w / 3);
        lv_slider_set_range(slider, 5, 100);
        lv_slider_set_value(slider, 100, LV_ANIM_OFF);
        lv_obj_add_event_cb(slider, slider_changed, LV_EVENT_VALUE_CHANGED, NULL);
    }

    if (!small) {
        const esp_app_desc_t *app = esp_app_get_description();
        lv_obj_t *foot = lv_label_create(col);
        lv_obj_set_style_text_font(foot, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(foot, lv_color_hex(0x8A93A6), 0);
        lv_obj_set_style_text_align(foot, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text_fmt(foot, b->round ? "%s\n%s" : "%s  %s", b->name, app->version);
    }
}

void app_main(void)
{
    hab_settings_init("hello");
    ESP_ERROR_CHECK(hab_board_init());
    const hab_board_info_t *b = hab_board_info();
    ESP_LOGI(TAG, "Board: %s (%ux%u)", b->name, b->w, b->h);

    char tz[HAB_TZ_LEN];
    hab_settings_get_tz(tz);
    if (b->has & HAB_HAS_RTC) {
        hab_time_init(tz, hab_board_rtc_read, hab_board_rtc_write);
    } else {
        hab_time_init(tz, NULL, NULL);
    }

    hab_board_display_start();
    hab_board_display_lock(0);
    build_screen();
    hab_board_display_unlock();
    vTaskDelay(pdMS_TO_TICKS(100));  // let the first frame reach the panel before lighting it
    hab_board_backlight_set(100);

    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_event_handler_register(HAB_WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(HAB_WEB_EVENT, ESP_EVENT_ANY_ID, on_web, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(HAB_UPDATE_EVENT, ESP_EVENT_ANY_ID, on_update, NULL));

    const hab_wifi_config_t wifi = {.product = "Hello"};
    hab_wifi_start(&wifi);
    hab_time_start_sntp();
    const hab_web_config_t web = {
        .device = "panel",
        .setup_hint = (b->inputs & HAB_IN_TOUCH) ? "hold a finger on its screen for 8 seconds"
                                                 : "hold its setup button for 8 seconds",
    };
    hab_web_start(&web);
    const hab_updates_config_t updates = {.firmware_file = "hello_panel.bin", .user_agent = "hab-hello"};
    hab_updates_start(&updates);
    hab_updates_confirm_when_healthy();

    hab_board_watch_setup(8000, hab_wifi_setup_request, setup_countdown);
}
