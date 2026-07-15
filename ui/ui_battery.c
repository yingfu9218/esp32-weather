#include "ui_battery.h"

#include "assets/ui_assets.h"
#include "ui_data.h"
#include "ui_theme.h"

/* 各页面右上角电池图标统一位置/尺寸（与 battery.pen 页面2 一致）。
 * 切图源尺寸 74x36，按此处显示尺寸缩放（约 0.5x）。*/
#define BAT_X 398
#define BAT_Y 21
#define BAT_W 37
#define BAT_H 18

#define BAT_MAX_SLOTS 20

static lv_obj_t *s_imgs[BAT_MAX_SLOTS];
static int s_count;

/* 当前电量状态：模拟器无后端时以此演示，固件由 app_battery 周期更新。*/
static int s_percent = 75;
static int s_charging = 0;

static int clamp_pct(int p) { return p < 0 ? 0 : (p > 100 ? 100 : p); }

void ui_battery_attach(lv_obj_t *screen) {
    if (!screen || s_count >= BAT_MAX_SLOTS) return;
    const lv_image_dsc_t *src = ui_battery_icon(s_percent, s_charging);
    lv_obj_t *o = ui_img_size(screen, src, BAT_X, BAT_Y, BAT_W, BAT_H);
    s_imgs[s_count++] = o;
}

void ui_battery_update(int percent, int charging) {
    s_percent = clamp_pct(percent);
    s_charging = charging ? 1 : 0;
    const lv_image_dsc_t *src = ui_battery_icon(s_percent, s_charging);
    for (int i = 0; i < s_count; i++) {
        if (s_imgs[i]) lv_image_set_src(s_imgs[i], src);
    }
}
