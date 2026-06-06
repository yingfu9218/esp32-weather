# Real WiFi Settings Design

## Goal

Replace the static WiFi demo data with real ESP32-S3 STA behavior:

- Show the currently connected SSID and IPv4 address on the WiFi settings page.
- Scan nearby APs and show up to five connectable networks.
- Connect directly when the selected AP is open.
- Navigate to the password page when the selected AP requires credentials.
- Let the password textarea receive real input through an LVGL keyboard.
- Save credentials to NVS when "保存密码" is checked and auto-connect on next boot.

## Architecture

Add a small application WiFi module under `src/app_wifi.c` and `src/app_wifi.h`.

The module owns ESP-IDF WiFi initialization and state:

- `nvs_flash_init`
- `esp_netif_init`
- default event loop creation
- STA netif creation
- `esp_wifi_init`, `esp_wifi_set_mode(WIFI_MODE_STA)`, `esp_wifi_start`
- WiFi and IP event handlers
- saved credential load/store
- scan result cache
- selected AP cache

The UI remains a consumer of simplified data structs from `ui/ui_data.h`.
Page code should not call ESP-IDF WiFi APIs directly.

## Public API

`app_wifi_init()` initializes WiFi and tries to connect saved credentials if present.

`app_wifi_scan()` starts an async scan. When it completes, the module updates page 6 with real AP data.

`app_wifi_select_ap(index)` selects one scanned AP. It returns whether a password is required. Open APs are connected immediately. Secured APs update page 7 data and navigate there.

`app_wifi_connect_selected(password, save)` connects to the selected AP using the password from the textarea. On success, credentials are saved only when `save` is true.

`app_wifi_refresh_ui()` pushes the current connected state and cached scan list into page 6.

## UI Behavior

### WiFi Settings Page

On creation, remove demo data. The page should call into `app_wifi_refresh_ui()` after UI objects exist.

The refresh icon hotzone calls `app_wifi_scan()`.

Each AP row calls `app_wifi_select_ap(row_index)`.

When not connected, the connected section shows:

- SSID: `未连接`
- IP: `0.0.0.0`

When scanning, the AP list can show `扫描中...` in the first row. If no AP is found, show `未发现网络`.

### WiFi Password Page

Remove demo data. The page receives the selected AP through `ui_wifi_connect_update`.

Create an `lv_keyboard` object on the password page:

- Bind it to `ta_pw` when the textarea is focused or clicked.
- Hide it when the textarea is defocused, cancelled, or accepted.
- Use a compact LVGL keyboard layout suitable for SSID passwords.

The connect button reads:

- `lv_textarea_get_text(ta_pw)`
- `lv_obj_has_state(cb_save, LV_STATE_CHECKED)`

Then it calls `app_wifi_connect_selected`.

Connection status should update the button label:

- `连接`
- `正在连接`
- `连接成功`
- `连接失败`
- `密码错误`

On successful connection, navigate back to page 6 and refresh the connected section.

## Data Mapping

ESP-IDF scan results are mapped to `wifi_ap_t`:

- SSID is copied from `wifi_ap_record_t.ssid`, truncated to 32 bytes.
- `locked` is false only for `WIFI_AUTH_OPEN`; all other auth modes are locked.
- Signal level is derived from RSSI:
  - `>= -55`: 4
  - `>= -67`: 3
  - `>= -80`: 2
  - otherwise: 1

The list is sorted by RSSI descending before truncating to five entries.

The password page encryption label maps auth modes to short text such as `OPEN`, `WPA/WPA2`, `WPA2/WPA3`, or `WPA3`.

## Persistence

Saved credentials live in an NVS namespace owned by the app, for example `wifi_cfg`.

Keys:

- `ssid`
- `password`

On boot, if `ssid` exists, the module attempts to connect. Empty password is valid for open networks.

Credentials are written after a successful connection when save is enabled. Failed attempts do not overwrite saved credentials.

## Threading

ESP-IDF WiFi and IP event handlers must not mutate LVGL objects directly unless they are already executing on the LVGL thread.

Use `lv_async_call` or an equivalent LVGL-safe handoff so UI updates happen from LVGL context.

The WiFi module keeps plain C state internally; event handlers update this state and schedule UI refreshes.

## Error Handling

Initialization failures are logged and returned from `app_wifi_init`.

Scan failure leaves the previous list intact when available, otherwise shows an empty/no-network state.

Disconnect events clear the connected SSID/IP unless a reconnect is in progress.

Connection failure updates the password page label and keeps the user on the password page for editing.

## Verification

Compile with:

```sh
pio run -e esp32-s3-devkitm-1
```

Hardware verification on ESP32-S3:

- Boot with no saved credentials and confirm page 6 shows disconnected state.
- Tap refresh and confirm real APs appear.
- Tap an open AP and confirm direct connection.
- Tap a secured AP and confirm page 7 opens.
- Enter a custom password through the LVGL keyboard.
- Connect with save enabled, reboot, and confirm auto-connect.
- Try a wrong password and confirm credentials are not saved.
