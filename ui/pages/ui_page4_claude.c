#include "ui_page4_claude.h"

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

#define ROW_N 3
#define ROW_X 32
#define ROW_W 244

typedef struct {
    lv_obj_t *cost, *bar, *pct, *remain;
} usage_row_t;

static lv_obj_t *l_upd;
static usage_row_t s_row[ROW_N];     // 0=今天 1=5 小时 2=本周
static ui_reset_blk_t s_rst[2];     // 0=5 小时重置 1=每周重置
static lv_timer_t *s_update_timer;
static uint32_t s_last_update_tick;
static bool s_has_update;

static int calc_pct(double used, double limit) {
    if (limit <= 0.0) return 0;
    int p = (int)(used / limit * 100.0 + 0.5);
    return p < 0 ? 0 : (p > 100 ? 100 : p);
}

static void fmt_money(char *out, size_t cap, double v) {
    if (v == (double)(long long)v) snprintf(out, cap, "$%lld", (long long)v);
    else snprintf(out, cap, "$%.2f", v);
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
    ui_reset_blk_tick(&s_rst[0]);
    ui_reset_blk_tick(&s_rst[1]);
}

static void set_row(const usage_row_t *r, double used, double limit) {
    char t[56], l[24];
    int pct = calc_pct(used, limit);
    lv_color_t c = ui_usage_color(pct, 1);
    if (limit > 0.0) {
        fmt_money(l, sizeof l, limit);
        snprintf(t, sizeof t, "$%.2f / %s", used, l);
    } else {
        snprintf(t, sizeof t, "$%.2f / --", used);
    }
    lv_label_set_text(r->cost, t);
    lv_bar_set_value(r->bar, pct, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(r->bar, c, LV_PART_INDICATOR);
    if (limit > 0.0) {
        snprintf(t, sizeof t, "%d%%", pct);
        lv_label_set_text(r->pct, t);
        double left = limit - used;
        fmt_money(l, sizeof l, left < 0.0 ? 0.0 : left);
        snprintf(t, sizeof t, "剩余 %s", l);
        lv_label_set_text(r->remain, t);
    } else {
        lv_label_set_text(r->pct, "--");
        lv_label_set_text(r->remain, "无限额");
    }
    lv_obj_set_style_text_color(r->pct, c, 0);
}

static void clear_row(const usage_row_t *r) {
    lv_label_set_text(r->cost, "--");
    lv_bar_set_value(r->bar, 0, LV_ANIM_OFF);
    lv_label_set_text(r->pct, "");
    lv_label_set_text(r->remain, "");
}

void ui_claude_update(const claude_usage_t *d) {
    if (!d || !s_row[0].cost) return;
    if (d->valid) {
        set_row(&s_row[0], d->usage_1d, d->limit_1d);
        set_row(&s_row[1], d->usage_5h, d->limit_5h);
        set_row(&s_row[2], d->usage_7d, d->limit_7d);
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

    // 左面板：今天 / 5 小时 / 本周 三行消耗（金额 / 限额 + 进度条 + 剩余）
    static const char *const names[ROW_N] = {"今天消耗", "5 小时窗口", "本周消耗"};
    for (int i = 0; i < ROW_N; i++) {
        int y0 = 68 + i * 78;
        ui_label(s, names[i], ROW_X, y0, 120, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
        s_row[i].cost = ui_label(s, "", ROW_X + 100, y0 + 1, ROW_W - 100, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_RIGHT);
        s_row[i].bar = ui_usage_bar(s, ROW_X, y0 + 30, 196, 10);
        s_row[i].pct = ui_label(s, "", ROW_X + 204, y0 + 27, 40, &font_ui_14_700, C_TXT3, LV_TEXT_ALIGN_RIGHT);
        s_row[i].remain = ui_label(s, "", ROW_X, y0 + 46, ROW_W, &font_ui_11_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
        if (i < ROW_N - 1) ui_panel(s, ROW_X, y0 + 68, ROW_W, 1, 0, C_BORDER, C_BORDER, 0);
    }

    // 右面板：5 小时重置 / 每周重置 倒计时 + 重置时刻
    static const char *const rnames[2] = {"5 小时额度重置", "每周额度重置"};
    ui_reset_blk_create(s, &s_rst[0], &icon_clock_blue, rnames[0], 82);
    ui_reset_blk_create(s, &s_rst[1], &icon_calendar, rnames[1], 182);
    ui_panel(s, 309, 175, 140, 1, 0, C_BORDER, C_BORDER, 0);
    ui_hotzone(s, 12, 8, 38, 40, ui_back_cb, (void *)(intptr_t)4);
    ui_hotzone(s, 430, 8, 40, 40, claude_refresh_cb, NULL);   // 右上角刷新图标热区
    lv_obj_add_event_cb(s, claude_screen_event_cb, LV_EVENT_SCREEN_LOADED, NULL);
    lv_obj_add_event_cb(s, claude_screen_event_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
    if (!s_update_timer) s_update_timer = lv_timer_create(update_timer_cb, 1000, NULL);
    claude_usage_t demo = {0};   // valid=0 → "--" 占位，等固件拉取
    ui_claude_update(&demo);
    return s;
}
