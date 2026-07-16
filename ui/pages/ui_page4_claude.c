#include "ui_page4_claude.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static lv_obj_t *l_upd, *l_dlabel, *l_dcost, *b_daily, *l_dpct;
static lv_obj_t *l_mname, *l_mcost, *b_model, *l_mpct, *l_rh, *l_rhp, *l_rw, *l_rwd, *l_rwp;
static lv_timer_t *s_update_timer;
static uint32_t s_last_update_tick;
static bool s_has_update;

static lv_obj_t *bar(lv_obj_t *p, int x, int y, int w, int h) {
    lv_obj_t *b = lv_bar_create(p);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_bar_set_range(b, 0, 100);
    lv_obj_set_style_radius(b, 5, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x18304A), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(b, 5, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x11D977), LV_PART_INDICATOR);
    return b;
}

static void update_elapsed_label(void) {
    char t[40];
    if (!l_upd) return;
    if (!s_has_update) {
        lv_label_set_text(l_upd, "更新：--");
        return;
    }
    uint32_t sec = lv_tick_elaps(s_last_update_tick) / 1000;
    if (sec < 60) {
        snprintf(t, sizeof t, "更新：%lu 秒前", (unsigned long)sec);
    } else if (sec < 3600) {
        snprintf(t, sizeof t, "更新：%lu 分钟前", (unsigned long)(sec / 60));
    } else {
        snprintf(t, sizeof t, "更新：%lu 小时前", (unsigned long)(sec / 3600));
    }
    lv_label_set_text(l_upd, t);
}

static void update_timer_cb(lv_timer_t *timer) {
    (void)timer;
    update_elapsed_label();
}

void ui_claude_update(claude_usage_t *d) {
    char t[40];
    lv_label_set_text(l_upd, d->update_time);
    lv_label_set_text(l_dlabel, d->daily_label);
    lv_label_set_text(l_dcost, d->daily_cost);
    lv_bar_set_value(b_daily, d->daily_pct, LV_ANIM_OFF);
    snprintf(t, sizeof t, "%d%%", d->daily_pct);
    lv_label_set_text(l_dpct, t);
    lv_label_set_text(l_mname, d->model_name);
    lv_label_set_text(l_mcost, d->model_cost);
    lv_bar_set_value(b_model, d->model_pct, LV_ANIM_OFF);
    snprintf(t, sizeof t, "%d%%", d->model_pct);
    lv_label_set_text(l_mpct, t);
    lv_label_set_text(l_rh, d->remain_hours);
    snprintf(t, sizeof t, "%d%%", d->remain_hours_pct);
    lv_label_set_text(l_rhp, t);
    lv_label_set_text(l_rw, d->remain_week);
    lv_label_set_text(l_rwd, d->remain_week_date);
    snprintf(t, sizeof t, "%d%%", d->remain_week_pct);
    lv_label_set_text(l_rwp, t);
}

void ui_claude_usage_update(const char *daily_cost, int daily_pct,
                            const char *week_cost, int week_pct,
                            int window_pct, const char *week_date) {
    char t[40];
    if (l_dcost) lv_label_set_text(l_dcost, daily_cost);
    if (b_daily) lv_bar_set_value(b_daily, daily_pct, LV_ANIM_OFF);
    if (l_dpct) { snprintf(t, sizeof t, "%d%%", daily_pct); lv_label_set_text(l_dpct, t); }
    if (l_mcost) lv_label_set_text(l_mcost, week_cost);
    if (b_model) lv_bar_set_value(b_model, week_pct, LV_ANIM_OFF);
    if (l_mpct) { snprintf(t, sizeof t, "%d%%", week_pct); lv_label_set_text(l_mpct, t); }
    if (l_rhp) { snprintf(t, sizeof t, "%d%%", window_pct); lv_label_set_text(l_rhp, t); }
    if (l_rwd && week_date) lv_label_set_text(l_rwd, week_date);
    if (l_rwp) { snprintf(t, sizeof t, "%d%%", week_pct); lv_label_set_text(l_rwp, t); }
    s_last_update_tick = lv_tick_get();
    s_has_update = true;
    update_elapsed_label();
}

static void claude_screen_event_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCREEN_LOADED) ui_claude_active_notify(true);
    else if (code == LV_EVENT_SCREEN_UNLOADED) ui_claude_active_notify(false);
}

static void claude_refresh_cb(lv_event_t *e) {
    (void)e;
    ui_claude_active_notify(true);  // 复用活跃通知 → 固件立即重抓
}

lv_obj_t *ui_page4_claude_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_img(s, &static_page_4, 0, 0);
    ui_img_size(s, &icon_back, 12, 8, 38, 40);
    ui_img(s, &icon_claude_logo, 54, 10);
    ui_img_size(s, &icon_refresh, 434, 12, 30, 30);
    ui_label(s, "Claude Code 消耗情况", 104, 18, 190, &font_ui_18_700, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_upd = ui_label(s, "", 326, 24, 92, &font_ui_12_600, C_TXT2, LV_TEXT_ALIGN_LEFT);
    l_dlabel = ui_label(s, "", 32, 88, 140, &font_ui_14_600, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_dcost = ui_label(s, "", 32, 118, 240, &font_ui_20_700, C_TXT, LV_TEXT_ALIGN_LEFT);
    b_daily = bar(s, 32, 154, 188, 11);
    l_dpct = ui_label(s, "", 228, 154, 50, &font_ui_12_500, C_TXT3, LV_TEXT_ALIGN_LEFT);
    ui_panel(s, 32, 183, 240, 1, 0, C_BORDER, C_BORDER, 0);
    l_mname = ui_label(s, "", 32, 212, 240, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_mcost = ui_label(s, "", 32, 244, 240, &font_ui_20_700, C_TXT, LV_TEXT_ALIGN_LEFT);
    b_model = bar(s, 32, 280, 188, 11);
    l_mpct = ui_label(s, "", 228, 280, 50, &font_ui_12_500, C_TXT3, LV_TEXT_ALIGN_LEFT);
    ui_img_size(s, &icon_clock_blue, 313, 116, 34, 34);
    l_rh = ui_label(s, "", 354, 128, 70, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_rhp = ui_label(s, "", 424, 130, 46, &font_ui_14_700, lv_color_hex(0x37F18F), LV_TEXT_ALIGN_LEFT);
    ui_img_size(s, &icon_calendar, 313, 199, 34, 34);
    l_rw = ui_label(s, "", 354, 204, 70, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_rwd = ui_label(s, "", 354, 236, 70, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_rwp = ui_label(s, "", 426, 224, 46, &font_ui_14_700, lv_color_hex(0xB15DFF), LV_TEXT_ALIGN_LEFT);
    ui_hotzone(s, 12, 8, 38, 40, ui_back_cb, (void *)(intptr_t)4);
    ui_hotzone(s, 430, 8, 40, 40, claude_refresh_cb, NULL);   // 右上角刷新图标热区
    lv_obj_add_event_cb(s, claude_screen_event_cb, LV_EVENT_SCREEN_LOADED, NULL);
    lv_obj_add_event_cb(s, claude_screen_event_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
    if (!s_update_timer) s_update_timer = lv_timer_create(update_timer_cb, 1000, NULL);
    claude_usage_t demo = {"更新：--", "每日费用限制", "--", 0,
                           "Claude 模型周费用限制", "--", 0,
                           "5 小时", 0, "1 周", "--", 0};
    ui_claude_update(&demo);
    return s;
}
