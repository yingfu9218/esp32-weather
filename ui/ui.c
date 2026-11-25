#include "ui.h"

#include <stdint.h>

#include "pages/ui_page10_netinfo.h"
#include "pages/ui_page11_service.h"
#include "pages/ui_page12_xiaozhi_ai.h"
#include "pages/ui_page13_volume.h"
#include "pages/ui_page14_powersave.h"
#include "pages/ui_page15_antigravity.h"
#include "pages/ui_page18_codex.h"
#include "pages/ui_page1_menu.h"
#include "pages/ui_page2_clock.h"
#include "pages/ui_page3_forecast.h"
#include "pages/ui_page4_claude.h"
#include "pages/ui_page5_settings.h"
#include "pages/ui_page6_wifi.h"
#include "pages/ui_page7_wifi_pw.h"
#include "pages/ui_page8_brightness.h"
#include "pages/ui_page9_host.h"
#include "ui_battery.h"

#ifdef ESP_PLATFORM
#include "app_lightbox_lua.h"
#endif

static lv_obj_t *s_screen[20];
static const int s_parent[20] = {
    0, 0, 1, 1, 1, 1, 5, 6, 5, 1, 5, 5, 1, 5, 5, 1, 0, 0, 1, 1
};

static void (*s_claude_active_cb)(bool active);

void ui_register_claude_active_cb(void (*cb)(bool active)) {
    s_claude_active_cb = cb;
}

void ui_claude_active_notify(bool active) {
    if (s_claude_active_cb) s_claude_active_cb(active);
}

static void (*s_codex_active_cb)(bool active);

void ui_register_codex_active_cb(void (*cb)(bool active)) {
    s_codex_active_cb = cb;
}

void ui_codex_active_notify(bool active) {
    if (s_codex_active_cb) s_codex_active_cb(active);
}

static void (*s_antigravity_active_cb)(bool active);

void ui_register_antigravity_active_cb(void (*cb)(bool active)) {
    s_antigravity_active_cb = cb;
}

void ui_antigravity_active_notify(bool active) {
    if (s_antigravity_active_cb) s_antigravity_active_cb(active);
}

static void (*s_host_active_cb)(bool active);

void ui_register_host_active_cb(void (*cb)(bool active)) {
    s_host_active_cb = cb;
}

void ui_host_active_notify(bool active) {
    if (s_host_active_cb) s_host_active_cb(active);
}

static void (*s_brightness_cb)(int level, int auto_brightness, int commit);

void ui_register_brightness_cb(void (*cb)(int level, int auto_brightness, int commit)) {
    s_brightness_cb = cb;
}

void ui_brightness_notify(int level, int auto_brightness, int commit) {
    if (s_brightness_cb) s_brightness_cb(level, auto_brightness, commit);
}

static void (*s_volume_cb)(int level, int commit);

void ui_register_volume_cb(void (*cb)(int level, int commit)) {
    s_volume_cb = cb;
}

void ui_volume_notify(int level, int commit) {
    if (s_volume_cb) s_volume_cb(level, commit);
}

static void (*s_powersave_cb)(int enabled, int battery_only, int minutes, int commit);

void ui_register_powersave_cb(void (*cb)(int enabled, int battery_only,
                                         int minutes, int commit)) {
    s_powersave_cb = cb;
}

void ui_powersave_notify(int enabled, int battery_only, int minutes, int commit) {
    if (s_powersave_cb) s_powersave_cb(enabled, battery_only, minutes, commit);
}

lv_obj_t *ui_screen_get(int page) {
    if (page == 11 && !s_screen[11]) {
        s_screen[11] = ui_page11_service_create();
        ui_battery_attach(s_screen[11]);
    }
    if (page == 12 && !s_screen[12]) {
        s_screen[12] = ui_page12_xiaozhi_ai_create();
        ui_battery_attach(s_screen[12]);
    }
    if (page == 13 && !s_screen[13]) {
        s_screen[13] = ui_page13_volume_create();
        ui_battery_attach(s_screen[13]);
    }
    if (page == 14 && !s_screen[14]) {
        s_screen[14] = ui_page14_powersave_create();
        ui_battery_attach(s_screen[14]);
    }
    if (page == 15 && !s_screen[15]) {
        s_screen[15] = ui_page15_antigravity_create();
        ui_battery_attach(s_screen[15]);
    }
    if (page == 18 && !s_screen[18]) {
        s_screen[18] = ui_page18_codex_create();
        ui_battery_attach(s_screen[18]);
    }
#ifdef ESP_PLATFORM
    if (page == 19 && !s_screen[19]) {
        s_screen[19] = lightbox_lua_screen_create();
    }
#endif
    if (page < 1 || page > 19 || !s_screen[page]) return s_screen[1];
    return s_screen[page];
}

int ui_active_page(void) {
    lv_obj_t *active = lv_screen_active();
    for (int page = 1; page < (int)(sizeof(s_screen) / sizeof(s_screen[0])); page++) {
        if (s_screen[page] && s_screen[page] == active) return page;
    }
    return 0;
}

void ui_nav_to(int page) {
    lv_obj_t *screen = ui_screen_get(page);
    if (screen) lv_screen_load(screen);
}

static void nav_async_cb(void *user_data) {
    ui_nav_to((int)(intptr_t)user_data);
}

void ui_nav_to_async(int page) {
    lv_async_call(nav_async_cb, (void *)(intptr_t)page);
}

void ui_back_cb(lv_event_t *e) {
    int cur = (int)(intptr_t)lv_event_get_user_data(e);
    ui_nav_to(s_parent[cur] ? s_parent[cur] : 1);
}

void ui_init(void) {
    if (s_screen[1]) return;
    s_screen[1] = ui_page1_menu_create();
    s_screen[2] = ui_page2_clock_create();
    s_screen[3] = ui_page3_forecast_create();
    s_screen[4] = ui_page4_claude_create();
    s_screen[5] = ui_page5_settings_create();
    s_screen[6] = ui_page6_wifi_create();
    s_screen[7] = ui_page7_wifi_pw_create();
    s_screen[8] = ui_page8_brightness_create();
    s_screen[9] = ui_page9_host_create();
    s_screen[10] = ui_page10_netinfo_create();
    s_screen[12] = ui_page12_xiaozhi_ai_create();
    s_screen[13] = ui_page13_volume_create();
    /* page14（节能页）懒创建：避免开机就占用稀缺的内部 RAM 而挤垮
     * websocket 任务创建（见 ui_screen_get / app_powersave）。*/

    /* 在每个已创建页面右上角统一附加电池电量图标（页面11/14 懒加载时在
     * ui_screen_get 中附加）。不改动各页面自身逻辑与 UI。*/
    for (int p = 1; p <= 13; p++) ui_battery_attach(s_screen[p]);
}
