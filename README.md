# Habitaculum

ESP-IDF components for small Wi-Fi devices, the parts every gadget needs before it does anything of its own:

- **Wi-Fi setup** through a setup network with a captive page and a QR code;
- a **settings web page**;
- **firmware updates**, pushed over Wi-Fi or pulled from GitHub releases with branch channels;
- **internet time**;
- a **board API** for the screen, touch, backlight and buttons, with boards chosen in menuconfig.

*Habitaculum* is Latin for "a little dwelling", and the root of *binnacle*: the stand that houses a ship's compass.

It was extracted from [Porthole](https://github.com/edbarnard/porthole), a round desk clock, which is its first user. Status: **0.x**. The APIs may still change; each change will be noted in the release.

## Components

| Component | Header | What it does |
|---|---|---|
| `hab_settings_store` | `hab_settings.h` | Saved settings in NVS, under one namespace chosen by the app: Wi-Fi, device name, time zone, admin password (salted SHA-256), plus get/set helpers for the app's own values |
| `hab_wifi_setup` | `hab_wifi.h` | Joins the saved network, reconnecting automatically, or opens the setup network `<Product>-Setup-XXXX` with captive DNS. Also mDNS (`<name>.local`) |
| `hab_web_settings` | `hab_web.h` | Web server and settings page: device name, Wi-Fi, time zone, admin password, updates, Forget Wi-Fi, factory reset, `/status` (with the battery on boards that have one), firmware upload. Apps add their own blocks, form sections and URLs |
| `hab_updates` | `hab_updates.h` | Firmware upload (`POST /ota`) and updates from GitHub releases. Refuses firmware from another project or for another board. Rollback if new firmware doesn't come up |
| `hab_timekeeping` | `hab_time.h` | Time zone, NTP, and the board's real-time clock if it has one (you pass read/write functions) |
| `hab_net_fetch` | `hab_net_fetch.h` | HTTPS GET into a buffer, in PSRAM when there is some, following redirects |
| `hab_board` | `hab_board.h`, `hab_board_display.h` | One API for the board: what it has, backlight, buttons, real-time clock, buzzer, battery, the setup button, and starting the screen with LVGL. The board itself is a component under `boards/` (see *Boards*) |

None of them draws anything (`hab_board` starts the screen but leaves drawing to the app). They post **events** on the default event loop, and the app shows those on a screen, an LED or in the log:

| Event | Data | Meaning |
|---|---|---|
| `HAB_WIFI_EVENT_SETUP_STARTED` | `hab_wifi_setup_info_t` | Setup is open: show the network name and QR code |
| `HAB_WIFI_EVENT_SETUP_PHONE_JOINED` / `_LEFT` | `hab_wifi_setup_info_t` | A phone joined, or the last one left |
| `HAB_WIFI_EVENT_GOT_IP` | `hab_wifi_conn_info_t` | On the network: show the settings address |
| `HAB_WEB_EVENT_SETUP_SAVED` | `hab_web_setup_saved_t` | Setup joined the chosen network and saved; the device restarts soon |
| `HAB_UPDATE_EVENT_AVAILABLE` | `bool` | An update is, or is no longer, available. For example, show a badge that calls `hab_updates_request(true)` |
| `HAB_UPDATE_EVENT_PROGRESS` | `hab_update_progress_t` | Installing, with a percentage |
| `HAB_UPDATE_EVENT_INSTALLED` / `_FAILED` | none / `hab_update_progress_t` | Restarting into the update, or the install failed |

Handlers run in the event task. If they draw, give that task more stack: `CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE=4096`.

## Using it

In your project's `main/idf_component.yml`, list the components you use, pinned to a release tag:

```yaml
dependencies:
  idf: ">=5.5"
  hab_wifi_setup:
    git: https://github.com/edbarnard/habitaculum.git
    path: components/hab_wifi_setup
    version: v0.1.0
  hab_web_settings:
    git: https://github.com/edbarnard/habitaculum.git
    path: components/hab_web_settings
    version: v0.1.0
  # ... and hab_settings_store, hab_updates, hab_timekeeping, hab_net_fetch as needed
```

The components' outside dependencies (for example `espressif/mdns`) are downloaded automatically. Their dependencies on each other are not yet: list these too.

| If you use | Also list |
|---|---|
| `hab_wifi_setup` | `hab_settings_store` |
| `hab_updates` | `hab_settings_store`, `hab_wifi_setup`, `hab_net_fetch`, `hab_board` |
| `hab_web_settings` | `hab_settings_store`, `hab_wifi_setup`, `hab_updates`, `hab_net_fetch`, `hab_board` |

`hab_settings_store`, `hab_net_fetch` and `hab_timekeeping` stand alone. To work on the library and an app together, add `override_path: ../../habitaculum/components/<name>` to an entry. That makes the build use your local checkout. Don't commit it.

Then, in `app_main`:

```c
hab_settings_init("myapp");                        // NVS namespace
char tz[HAB_TZ_LEN];
hab_settings_get_tz(tz);
hab_time_init(tz, NULL, NULL);                     // or your RTC's read/write functions

// register your event handlers here (esp_event_loop_create_default() first)

hab_wifi_start(&(hab_wifi_config_t){.product = "Myapp"});
hab_time_start_sntp();
hab_web_start(&(hab_web_config_t){.device = "lamp", .setup_hint = "hold its button for 5 seconds"});
hab_updates_start(&(hab_updates_config_t){.firmware_file = "myapp.bin", .user_agent = "myapp-update"});
hab_updates_confirm_when_healthy();
```

[`examples/hello_headless`](examples/hello_headless) is a complete app for a board without a screen. Holding its BOOT button for 5 seconds opens setup. Settings for particular boards are in [`examples/hello_headless/boards/`](examples/hello_headless/boards), each with its build command, e.g. the M5Stack StickS3 (KEY1 opens setup; its screen stays off).

[`examples/hello_panel`](examples/hello_panel) is the same with a screen: one LVGL screen showing setup (with its QR code), the settings address and the update badge, plus a brightness slider. Build it for a board by adding the board's settings:

```sh
cd examples/hello_panel
idf.py -B build-crowpanel -D SDKCONFIG=build-crowpanel/sdkconfig \
  -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;../../boards/hab_board_elecrow_crowpanel_advance_7/sdkconfig.defaults" build
```

For the Waveshare 2.1, use `build-ws21` and `boards/hab_board_waveshare_s3_lcd_2_1/sdkconfig.defaults`; for the StickS3, `build-sticks3` and `boards/hab_board_m5stack_sticks3/sdkconfig.defaults`. On a round screen the layout moves in from the edges; on a small one the text shrinks and the QR code takes most of the screen.

### Boards

A board is a component under [`boards/`](boards), chosen in menuconfig (*Habitaculum board*). Its ID (`hab_board_info()->id`) is also written into every firmware image, at a fixed spot near the start (`hab_board_image.h`), and `hab_updates` refuses an upload or a release built for another board. Images from before board IDs, and screenless builds with no board chosen ("none"), pass. Its `sdkconfig.defaults` selects it and sets the chip, flash, PSRAM and memory options; add that file after your own in `SDKCONFIG_DEFAULTS`. In `main/idf_component.yml` list `hab_board`, the board, and the board's group code (`boards/hab_board_rgb` for RGB-panel boards). Only the chosen board is compiled.

```c
#include "hab_board.h"
#include "hab_board_display.h"   // only with a screen; you'll want lvgl.h too

ESP_ERROR_CHECK(hab_board_init());               // backlight starts off
hab_board_display_start();                       // LVGL task, screen and touch
hab_board_display_lock(0);  /* build your screen */  hab_board_display_unlock();
hab_board_backlight_set(100);
hab_board_watch_setup(8000, hab_wifi_setup_request, show_countdown);
```

**Rotation:** each board starts in its usual orientation (the StickS3 landscape). `hab_board_display_set_rotation(90)` turns the picture clockwise from there. Small SPI screens turn in hardware at no cost; RGB-panel boards only support 0. Lay out from LVGL's resolution, which follows the rotation, rather than `hab_board_info()`. On boards without touch, the buttons are LVGL keys with a default group (on the StickS3, KEY1 presses the focused widget and KEY2 moves the focus).

**Opening setup at the device:** `hab_board_watch_setup()` opens Wi-Fi setup when the board's setup button is held, or, on a touch board, when a finger is held still on the screen, so a panel whose buttons are hidden behind it can still be set up. A finger that moves more than about 20 px starts the count again, so drags and scrolls don't count. The optional `show_countdown(seconds_left)` lets the app show a countdown from 2 seconds in (0 takes it down). `hab_board_setup_hold_enable(false)` pauses the screen hold on screens where holding already means something; the button keeps working.

| Board | Component | Status |
|---|---|---|
| Elecrow CrowPanel Advance 7.0" (V1.3-V1.5): 800x480 RGB, GT911 touch | `hab_board_elecrow_crowpanel_advance_7` | Tested with `hello_panel` (V1.5): picture, touch, backlight, BOOT for setup, pushed updates |
| Waveshare ESP32-S3-Touch-LCD-2.1: 480x480 round RGB (ST7701S), CST820 touch, PCF85063 RTC | `hab_board_waveshare_s3_lcd_2_1` | Porthole's board code, moved unchanged. Tested with `hello_panel`: picture, touch, backlight, BOOT for setup, setup QR, settings page |
| M5Stack StickS3: 135x240 SPI ST7789, shown landscape (240x135), two buttons, M5PM1 power chip | `hab_board_m5stack_sticks3` (group code `boards/hab_board_spi`) | Tested with `hello_panel`: picture, KEY1 held for setup, setup QR, pushed updates; on battery, power button off and on, battery voltage and outside power. Not yet: power hold, installing with the buttons |
| None (screenless, or the app drives the hardware) | `hab_board` with `HAB_BOARD_NONE` | Default |

The M5Stack StickS3 also runs `hello_headless` with its screen off (settings in `examples/hello_headless/boards/`).

### Adding to the settings page

- **`hab_web_add_section()`:** fields inside the main form. You provide `render`, `validate` and `save` callbacks that read the posted form with `hab_web_form_get()`. They are saved together with the library's fields. In setup mode they are saved only after Wi-Fi has been joined.
- **`hab_web_add_block()`:** a block with its own form, shown above the Updates section. Pair it with your own handler, registered with `hab_web_register()`. That handler can redirect to `/?saved=<word>` to show "<Word> saved.".
- **Helpers for your handlers:** `hab_web_put/putf/put_esc`, `hab_web_read_body`, `hab_web_authorized`, `hab_web_redirect`, `hab_web_settings_page`, `hab_web_message_page`.

### Settings

| Kconfig | Default | |
|---|---|---|
| `CONFIG_HAB_DEFAULT_TIMEZONE` | `PST8PDT,M3.2.0,M11.1.0` | Until one is chosen on the settings page (POSIX TZ string) |
| `CONFIG_HAB_SNTP_SERVER` | `pool.ntp.org` | |
| `CONFIG_HAB_UPDATE_REPO` | empty | `owner/name` of the GitHub repository to pull updates from. Empty: updates only by upload |
| `CONFIG_HAB_UPDATE_BRANCHES` | `main,beta` | Branches a device can follow; the first is the default |

NVS keys the library uses in your namespace: `ssid`, `pass`, `name`, `tz`, `admin_salt`, `admin_hash`, `upd_branch`, `upd_auto`.

### Updates from GitHub

A device following branch `B` of `CONFIG_HAB_UPDATE_REPO` reads two files from the release tagged `channel-B`:
- `manifest.json`, at least `{"version": "1.2.0-B+1a2b3c4"}`;
- the firmware file named in `hab_updates_config_t`.

It installs whenever the manifest's version differs from the one it runs:
- **When:** between 3 and 4 am if automatic updates are on, or when asked.
- **Local builds:** firmware without `+` in its version is never replaced automatically.

Images from a different project are refused. You can list older project names in `also_accept`.

There is no signature check. The download is HTTPS from a repository fixed at build time, and whoever can push to that repository could sign as well. Porthole's [workflow](https://github.com/edbarnard/porthole/blob/main/.github/workflows/firmware.yml) is an example of publishing these releases.

## Chips

| Chip | Status |
|---|---|
| ESP32-S3 (with or without PSRAM) | Runs on hardware: Porthole (Waveshare ESP32-S3-Touch-LCD-2.1), `hello_headless` on the M5Stack StickS3 (ESP32-S3-PICO-1) and the CrowPanel Advance 7.0", `hello_panel` on the CrowPanel, the Waveshare 2.1 and the StickS3 |
| ESP32-C3 | Builds only, not tested on hardware. No PSRAM, so large downloads and memory sizes will need tuning |

CI builds the examples for each chip with ESP-IDF 5.5. Plans for board support, a screen kit and more chips: [docs/library-plan.md](https://github.com/edbarnard/porthole/blob/main/docs/library-plan.md) in Porthole.

## License

BSD 3-Clause. See [LICENSE](LICENSE).
