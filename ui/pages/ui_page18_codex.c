#include "ui_page18_codex.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"
#include "../ui_usage_widgets.h"

#define ROW_N 2
#define ROW_X 32
#define ROW_W 244

typedef struct {
    lv_obj_t *pct, *bar, *used, *reset;
} codex_row_t;

static codex_row_t s_row[ROW_N];      // 0=5 小时 1=1 周
static ui_reset_blk_t s_rst[2];       // 0=5 小时重置 1=每周重置
static lv_obj_t *l_upd;
static lv_timer_t *s_timer;
static uint32_t s_last_update_tick;
static bool s_has_update;

static void update_elapsed_label(void) {
    char t[40];
    if (!l_upd) return;
    if (!s_has_update) {
        lv_label_set_text(l_upd, "更新：--");
        return;
    }
    uint32_t sec = lv_tick_elaps(s_last_update_tick) / 1000;
    if (sec < 60) snprintf(t, sizeof t, "更新：%lu 秒前", (unsigned long)sec);
    else if (sec < 3600) snprintf(t, sizeof t, "更新：%lu 分钟前", (unsigned long)(sec / 60));
    else snprintf(t, sizeof t, "更新：%lu 小时前", (unsigned long)(sec / 3600));
    lv_label_set_text(l_upd, t);
}

static void timer_cb(lv_timer_t *timer) {
    (void)timer;
    update_elapsed_label();
    ui_reset_blk_tick(&s_rst[0]);
    ui_reset_blk_tick(&s_rst[1]);
}

// 重置时刻：24 小时内显示 HH:MM，更远显示 M月D日（与 Codex 官方"剩余用量"一致）。
static void fmt_reset(char *out, size_t cap, long long at) {
    time_t now = time(NULL);
    struct tm tm;
    if (at <= 0 || now < 1704067200) {
        snprintf(out, cap, "重置 --");
        return;
    }
    if (at <= (long long)now) {   // 窗口已过期（账号长时间未用，服务器侧数据未刷新）
        snprintf(out, cap, "已重置");
        return;
    }
    time_t a = (time_t)at;
    localtime_r(&a, &tm);
    if (at - (long long)now < 86400) snprintf(out, cap, "%02d:%02d 重置", tm.tm_hour, tm.tm_min);
    else snprintf(out, cap, "%d月%d日 重置", tm.tm_mon + 1, tm.tm_mday);
}

static void set_row(const codex_row_t *r, int remain, long long reset_at) {
    char t[32];
    if (remain < 0) remain = 0;
    if (remain > 100) remain = 100;
    lv_color_t c = ui_usage_color(remain, 0);
    snprintf(t, sizeof t, "%d%%", remain);
    lv_label_set_text(r->pct, t);
    lv_obj_set_style_text_color(r->pct, c, 0);
    lv_bar_set_value(r->bar, remain, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(r->bar, c, LV_PART_INDICATOR);
    snprintf(t, sizeof t, "已用 %d%%", 100 - remain);
    lv_label_set_text(r->used, t);
    fmt_reset(t, sizeof t, reset_at);
    lv_label_set_text(r->reset, t);
}

static void clear_row(const codex_row_t *r) {
    lv_label_set_text(r->pct, "--");
    lv_obj_set_style_text_color(r->pct, C_TXT, 0);
    lv_bar_set_value(r->bar, 0, LV_ANIM_OFF);
    lv_label_set_text(r->used, "");
    lv_label_set_text(r->reset, "");
}

void ui_codex_update(const codex_usage_t *d) {
    if (!d || !s_row[0].pct) return;
    if (d->valid) {
        set_row(&s_row[0], d->remain_5h_pct, d->reset_5h_at);
        set_row(&s_row[1], d->remain_7d_pct, d->reset_7d_at);
        ui_reset_blk_set(&s_rst[0], d->reset_5h_at);
        ui_reset_blk_set(&s_rst[1], d->reset_7d_at);
        s_last_update_tick = lv_tick_get();
        s_has_update = true;
    } else {
        for (int i = 0; i < ROW_N; i++) clear_row(&s_row[i]);
        ui_reset_blk_set(&s_rst[0], 0);
        ui_reset_blk_set(&s_rst[1], 0);
        s_has_update = false;
    }
    update_elapsed_label();
}

static void screen_event_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCREEN_LOADED) ui_codex_active_notify(true);
    else if (code == LV_EVENT_SCREEN_UNLOADED) ui_codex_active_notify(false);
}

static void refresh_cb(lv_event_t *e) {
    (void)e;
    ui_codex_active_notify(true);   // 复用活跃通知 → 固件立即重抓
}

lv_obj_t *ui_page18_codex_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_img(s, &static_page_4, 0, 0);          // 与 Claude 页同款两块面板底图
    ui_img_size(s, &icon_back, 12, 8, 38, 40);
    ui_img_size(s, &icon_refresh, 434, 12, 30, 30);
    ui_img(s, &icon_codex_logo, 56, 11);
    ui_label(s, "Codex 消耗情况", 104, 18, 190, &font_ui_18_700, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_upd = ui_label(s, "", 326, 24, 92, &font_ui_12_600, C_TXT2, LV_TEXT_ALIGN_LEFT);

    // 左面板：剩余用量（5 小时 / 1 周），大号剩余百分比 + 进度条 + 已用/重置时刻
    ui_label(s, "剩余用量", ROW_X, 68, 160, &font_ui_16_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
    ui_panel(s, ROW_X, 96, ROW_W, 1, 0, C_BORDER, C_BORDER, 0);
    static const char *const names[ROW_N] = {"5 小时", "1 周"};
    for (int i = 0; i < ROW_N; i++) {
        int y0 = 112 + i * 92;
        ui_label(s, names[i], ROW_X, y0 + 6, 110, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
        s_row[i].pct = ui_label(s, "", ROW_X + 100, y0, ROW_W - 100, &font_ui_26_700, C_TXT, LV_TEXT_ALIGN_RIGHT);
        s_row[i].bar = ui_usage_bar(s, ROW_X, y0 + 38, ROW_W, 10);
        s_row[i].used = ui_label(s, "", ROW_X, y0 + 56, 100, &font_ui_11_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
        s_row[i].reset = ui_label(s, "", ROW_X + 100, y0 + 56, ROW_W - 100, &font_ui_11_500, C_TXT2, LV_TEXT_ALIGN_RIGHT);
        if (i < ROW_N - 1) ui_panel(s, ROW_X, y0 + 78, ROW_W, 1, 0, C_BORDER, C_BORDER, 0);
    }

    // 右面板：与 Claude 页相同的重置倒计时
    ui_reset_blk_create(s, &s_rst[0], &icon_clock_blue, "5 小时额度重置", 82);
    ui_reset_blk_create(s, &s_rst[1], &icon_calendar, "每周额度重置", 182);
    ui_panel(s, 309, 175, 140, 1, 0, C_BORDER, C_BORDER, 0);

    ui_hotzone(s, 12, 8, 38, 40, ui_back_cb, (void *)(intptr_t)18);
    ui_hotzone(s, 430, 8, 40, 40, refresh_cb, NULL);   // 右上角刷新图标热区
    lv_obj_add_event_cb(s, screen_event_cb, LV_EVENT_SCREEN_LOADED, NULL);
    lv_obj_add_event_cb(s, screen_event_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
    if (!s_timer) s_timer = lv_timer_create(timer_cb, 1000, NULL);

    codex_usage_t none = {0};   // valid=0 → "--" 占位，等固件拉取
    ui_codex_update(&none);
    return s;
}
