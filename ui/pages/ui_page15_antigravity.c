#include "ui_page15_antigravity.h"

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

#define BUCKET_N 5

typedef struct {
    lv_obj_t *pct;
    lv_obj_t *bar;
    lv_obj_t *used;
    lv_obj_t *reset;
    lv_obj_t *at;          // 仅左侧大卡使用，右侧紧凑卡为 NULL
    long long reset_at;
    int valid;
} agy_row_t;

// 0=Gemini 5h, 1=Gemini 1w, 2=Claude&GPT 5h, 3=Claude&GPT 1w, 4=Argon 1w
static agy_row_t s_rows[BUCKET_N];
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

static void update_row_reset(const agy_row_t *r) {
    char t[40];
    if (!r->reset) return;
    if (!r->valid) {
        lv_label_set_text(r->reset, "");
        if (r->at) lv_label_set_text(r->at, "");
        return;
    }
    time_t now = time(NULL);
    if (r->reset_at <= 0 || now < 1704067200) {
        lv_label_set_text(r->reset, "重置 --");
        if (r->at) lv_label_set_text(r->at, "");
        return;
    }
    long long left = r->reset_at - (long long)now;
    if (left <= 0) {
        lv_label_set_text(r->reset, "已重置");
    } else if (left >= 86400) {
        snprintf(t, sizeof t, "%lld 天 %lld 小时后重置", left / 86400, (left % 86400) / 3600);
        lv_label_set_text(r->reset, t);
    } else if (left >= 3600) {
        snprintf(t, sizeof t, "%lld 小时 %lld 分后重置", left / 3600, (left % 3600) / 60);
        lv_label_set_text(r->reset, t);
    } else {
        snprintf(t, sizeof t, "%lld 分后重置", (left + 59) / 60);
        lv_label_set_text(r->reset, t);
    }
    if (r->at) {
        struct tm tm;
        time_t a = (time_t)r->reset_at;
        localtime_r(&a, &tm);
        snprintf(t, sizeof t, "%d月%d日 %02d:%02d", tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
        lv_label_set_text(r->at, t);
    }
}

static void timer_cb(lv_timer_t *timer) {
    (void)timer;
    update_elapsed_label();
    for (int i = 0; i < BUCKET_N; i++) update_row_reset(&s_rows[i]);
}

static void set_row(agy_row_t *r, const agy_bucket_t *b) {
    char t[32];
    if (!b || !b->valid) {
        r->valid = 0;
        r->reset_at = 0;
        lv_label_set_text(r->pct, "--");
        lv_obj_set_style_text_color(r->pct, C_TXT, 0);
        lv_bar_set_value(r->bar, 0, LV_ANIM_OFF);
        if (r->used) lv_label_set_text(r->used, "");
        update_row_reset(r);
        return;
    }
    int remain = b->remain_pct;
    if (remain < 0) remain = 0;
    if (remain > 100) remain = 100;
    lv_color_t c = ui_usage_color(remain, 0);
    r->valid = 1;
    r->reset_at = b->reset_at;
    snprintf(t, sizeof t, "%d%%", remain);
    lv_label_set_text(r->pct, t);
    lv_obj_set_style_text_color(r->pct, c, 0);
    lv_bar_set_value(r->bar, remain, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(r->bar, c, LV_PART_INDICATOR);
    if (r->used) {
        snprintf(t, sizeof t, "已用 %d%%", 100 - remain);
        lv_label_set_text(r->used, t);
    }
    update_row_reset(r);
}

void ui_antigravity_update(const antigravity_usage_t *d) {
    if (!d || !s_rows[0].pct) return;
    if (d->valid) {
        set_row(&s_rows[0], &d->gemini_5h);
        set_row(&s_rows[1], &d->gemini_7d);
        set_row(&s_rows[2], &d->claude_5h);
        set_row(&s_rows[3], &d->claude_7d);
        set_row(&s_rows[4], &d->argon_7d);
        s_last_update_tick = lv_tick_get();
        s_has_update = true;
    } else {
        for (int i = 0; i < BUCKET_N; i++) set_row(&s_rows[i], NULL);
        s_has_update = false;
    }
    update_elapsed_label();
}

static void screen_event_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCREEN_LOADED) ui_antigravity_active_notify(true);
    else if (code == LV_EVENT_SCREEN_UNLOADED) ui_antigravity_active_notify(false);
}

static void refresh_cb(lv_event_t *e) {
    (void)e;
    ui_antigravity_active_notify(true);
}

static void draw_header_logo(lv_obj_t *s, int x, int y) {
    ui_panel(s, x, y, 34, 34, 9, lv_color_hex(0x0B2342), lv_color_hex(0x38BDF8), 1);
    lv_obj_t *arc = lv_arc_create(s);
    lv_obj_remove_style_all(arc);
    lv_obj_set_pos(arc, x + 4, y + 4);
    lv_obj_set_size(arc, 26, 26);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_angles(arc, 210, 120);
    lv_obj_set_style_arc_width(arc, 2, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x1D3D5D), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 2, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x38BDF8), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    ui_label(s, "A", x, y + 7, 34, &font_ui_16_700, lv_color_hex(0x70E6FF), LV_TEXT_ALIGN_CENTER);
}

lv_obj_t *ui_page15_antigravity_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);

    // 顶栏（与 Claude / Codex 消耗页风格统一）
    ui_img_size(s, &icon_back, 12, 8, 38, 40);
    draw_header_logo(s, 56, 11);
    ui_label(s, "Antigravity 消耗", 98, 18, 214, &font_ui_18_700, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_upd = ui_label(s, "", 316, 24, 108, &font_ui_12_600, C_TXT2, LV_TEXT_ALIGN_RIGHT);
    ui_img_size(s, &icon_refresh, 434, 12, 30, 30);

    // 左侧主卡：Gemini Models（5 小时 + 1 周）
    ui_panel(s, 16, 62, 218, 244, 12, C_PANEL, C_BORDER, 1);
    ui_panel(s, 28, 77, 8, 8, 4, lv_color_hex(0x38BDF8), lv_color_hex(0x38BDF8), 0);
    ui_label(s, "Gemini Models", 42, 72, 180, &font_ui_15_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    ui_panel(s, 28, 98, 194, 1, 0, C_BORDER, C_BORDER, 0);

    static const char *const gemini_names[2] = {"5 小时", "1 周"};
    for (int i = 0; i < 2; i++) {
        int y0 = 108 + i * 96;
        ui_label(s, gemini_names[i], 28, y0 + 3, 90, &font_ui_16_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
        s_rows[i].pct = ui_label(s, "", 120, y0, 102, &font_ui_20_700, C_TXT, LV_TEXT_ALIGN_RIGHT);
        s_rows[i].bar = ui_usage_bar(s, 28, y0 + 30, 194, 9);
        s_rows[i].used = ui_label(s, "", 28, y0 + 46, 66, &font_ui_11_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
        s_rows[i].reset = ui_label(s, "", 94, y0 + 46, 128, &font_ui_11_500, C_TXT2, LV_TEXT_ALIGN_RIGHT);
        s_rows[i].at = ui_label(s, "", 28, y0 + 64, 194, &font_ui_11_500, C_TXT3, LV_TEXT_ALIGN_RIGHT);
        if (i == 0) ui_panel(s, 28, 194, 194, 1, 0, C_BORDER, C_BORDER, 0);
    }

    // 右上卡：Claude & GPT（5 小时 + 1 周）
    ui_panel(s, 246, 62, 218, 154, 12, C_PANEL, C_BORDER, 1);
    ui_panel(s, 258, 77, 8, 8, 4, lv_color_hex(0xA78BFA), lv_color_hex(0xA78BFA), 0);
    ui_label(s, "Claude & GPT", 272, 72, 180, &font_ui_15_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    ui_panel(s, 258, 96, 194, 1, 0, C_BORDER, C_BORDER, 0);

    static const char *const claude_names[2] = {"5 小时", "1 周"};
    for (int i = 0; i < 2; i++) {
        int idx = 2 + i;
        int y0 = 104 + i * 54;
        ui_label(s, claude_names[i], 258, y0 + 1, 80, &font_ui_13_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
        s_rows[idx].pct = ui_label(s, "", 358, y0 - 2, 94, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_RIGHT);
        s_rows[idx].bar = ui_usage_bar(s, 258, y0 + 21, 194, 8);
        s_rows[idx].used = ui_label(s, "", 258, y0 + 33, 66, &font_ui_11_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
        s_rows[idx].reset = ui_label(s, "", 324, y0 + 33, 128, &font_ui_11_500, C_TXT2, LV_TEXT_ALIGN_RIGHT);
        s_rows[idx].at = NULL;
    }

    // 右下卡：Gemini 4 Argon（1 周）
    ui_panel(s, 246, 224, 218, 82, 12, C_PANEL, C_BORDER, 1);
    ui_panel(s, 258, 240, 8, 8, 4, lv_color_hex(0x34D399), lv_color_hex(0x34D399), 0);
    ui_label(s, "Gemini 4 Argon", 272, 236, 120, &font_ui_14_700, C_TXT, LV_TEXT_ALIGN_LEFT);
    s_rows[4].pct = ui_label(s, "", 392, 233, 60, &font_ui_18_700, C_TXT, LV_TEXT_ALIGN_RIGHT);
    s_rows[4].bar = ui_usage_bar(s, 258, 263, 194, 8);
    s_rows[4].used = ui_label(s, "", 258, 278, 72, &font_ui_11_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
    s_rows[4].reset = ui_label(s, "", 330, 278, 122, &font_ui_11_500, C_TXT2, LV_TEXT_ALIGN_RIGHT);
    s_rows[4].at = NULL;

    ui_hotzone(s, 12, 8, 38, 40, ui_back_cb, (void *)(intptr_t)15);
    ui_hotzone(s, 430, 8, 40, 40, refresh_cb, NULL);
    lv_obj_add_event_cb(s, screen_event_cb, LV_EVENT_SCREEN_LOADED, NULL);
    lv_obj_add_event_cb(s, screen_event_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
    if (!s_timer) s_timer = lv_timer_create(timer_cb, 1000, NULL);

    antigravity_usage_t none = {0};
    ui_antigravity_update(&none);
    return s;
}
