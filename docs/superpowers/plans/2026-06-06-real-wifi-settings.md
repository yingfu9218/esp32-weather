# Real WiFi Settings Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace static WiFi demo screens with real ESP32-S3 scanning, connection, password entry, credential saving, and boot auto-connect.

**Architecture:** Add a focused `app_wifi` module that owns ESP-IDF WiFi, NVS persistence, scan cache, selected AP state, and LVGL-safe UI refresh scheduling. Keep page 6 and page 7 as UI consumers that call the module through small callbacks.

**Tech Stack:** ESP-IDF WiFi STA APIs, NVS, `esp_netif`, ESP event loop, LVGL 9 widgets, PlatformIO ESP-IDF build.

---

## File Structure

- Create `src/app_wifi.h`: public API used by `main.c` and WiFi pages.
- Create `src/app_wifi.c`: ESP-IDF WiFi implementation, scan result mapping, NVS persistence, UI refresh scheduling.
- Modify `src/main.c`: initialize app WiFi before LVGL so saved credentials can auto-connect.
- Modify `src/CMakeLists.txt`: compile `app_wifi.c` and add `esp_wifi`, `esp_netif`, `nvs_flash` requirements.
- Modify `ui/pages/ui_page6_wifi.c`: remove demo data, add refresh-row callbacks, call `app_wifi`.
- Modify `ui/pages/ui_page7_wifi_pw.c`: remove demo data, add `lv_keyboard`, connect button calls `app_wifi`.
- Modify `ui/ui_data.h`: add a status update function for the password page.

## Task 1: Add WiFi Module API

**Files:**
- Create: `src/app_wifi.h`
- Modify: `src/CMakeLists.txt`

- [ ] **Step 1: Add the API header**

Create `src/app_wifi.h` with:

```c
#ifndef APP_WIFI_H
#define APP_WIFI_H

#include <stdbool.h>

#include "esp_err.h"

esp_err_t app_wifi_init(void);
void app_wifi_refresh_ui(void);
void app_wifi_scan(void);
void app_wifi_select_ap(int index);
void app_wifi_connect_selected(const char *password, bool save);

#endif
```

- [ ] **Step 2: Add build references**

Update `src/CMakeLists.txt` so `app_wifi.c` is in `SRCS` and `PRIV_REQUIRES` includes `esp_wifi`, `esp_netif`, `esp_event`, and `nvs_flash`.

## Task 2: Implement WiFi State and ESP-IDF Integration

**Files:**
- Create: `src/app_wifi.c`
- Modify: `src/main.c`

- [ ] **Step 1: Implement `app_wifi.c`**

Implement:

- NVS initialization and saved credential load/store.
- `esp_netif`, event loop, default STA netif, WiFi init/start.
- WiFi/IP event handlers.
- Async scan start and `WIFI_EVENT_SCAN_DONE` result collection.
- RSSI/auth mapping into `wifi_settings_t`.
- Selected AP handling.
- `lv_async_call` handoff for UI updates.

- [ ] **Step 2: Initialize WiFi from `app_main`**

Call `app_wifi_init()` before `lvgl_port_init()` and log non-fatal failures.

## Task 3: Wire WiFi Settings Page

**Files:**
- Modify: `ui/pages/ui_page6_wifi.c`

- [ ] **Step 1: Include `app_wifi.h`**

Include the module header from the page.

- [ ] **Step 2: Replace row callback**

Make each row pass its row index to `app_wifi_select_ap(index)`.

- [ ] **Step 3: Add refresh callback**

Make the refresh icon hotzone call `app_wifi_scan()`.

- [ ] **Step 4: Remove demo data**

Remove static demo data and call `app_wifi_refresh_ui()` after UI objects are created.

## Task 4: Wire WiFi Password Page and Keyboard

**Files:**
- Modify: `ui/pages/ui_page7_wifi_pw.c`
- Modify: `ui/ui_data.h`

- [ ] **Step 1: Add status update declaration**

Declare `void ui_wifi_connect_status_set(const char *status);` in `ui/ui_data.h`.

- [ ] **Step 2: Add `lv_keyboard`**

Create a hidden keyboard on page 7, bind it to `ta_pw` on focus/click, and hide it on ready/cancel/defocus.

- [ ] **Step 3: Connect through `app_wifi`**

Make the connect button read textarea text and checkbox state, then call `app_wifi_connect_selected(password, save)`.

- [ ] **Step 4: Remove demo data**

Remove the hard-coded `Office_5G` password update.

## Task 5: Build Verification and Fix Compile Errors

**Files:**
- Modify only files touched by Tasks 1-4 unless compiler output points to a required dependency/config issue.

- [ ] **Step 1: Run build**

Run:

```sh
pio run -e esp32-s3-devkitm-1
```

Expected: build succeeds or reports concrete compiler errors.

- [ ] **Step 2: If build fails, investigate root cause**

Read the first compiler error completely, compare against existing LVGL/ESP-IDF APIs in the project, make the smallest targeted fix, and rerun the full build.

- [ ] **Step 3: Final verification**

Run:

```sh
pio run -e esp32-s3-devkitm-1
```

Expected: exit code 0.

## Self-Review

- Spec coverage: initialization, real scan list, direct open-network connect, password page navigation, LVGL keyboard input, NVS save, boot auto-connect, and build verification are covered.
- Placeholder scan: no placeholders remain.
- Type consistency: public API names are consistent across tasks and page wiring.
