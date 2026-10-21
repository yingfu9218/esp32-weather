#include "ui_usage_widgets.h"

#include <stdio.h>
#include <time.h>

#include "assets/ui_assets.h"
#include "ui_fonts.h"
#include "ui_theme.h"

#define COLOR_OK   0x11D977
#define COLOR_WARN 0xFFB020
#define COLOR_HOT  0xFF4D4F

lv_color_t ui_usage_color(int pct, int used_mode) {
    int danger = used_mode ? pct : 100 - pct;   // 越大越危险
    return lv_color_hex(danger >= 90 ? COLOR_HOT : danger >= 70 ? COLOR_WARN : COLOR_OK);
}

void ui_reset_blk_create(lv_obj_t *parent, ui_reset_blk_t *b, const lv_image_dsc_t *icon,
                         const char *title, int y0) {
    ui_img_size(parent, icon, 309, y0 + 6, 34, 34);
    ui_label(parent, title, 351, y0, 106, &font_ui_11_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
    b->countdown = ui_label(parent, "", 351, y0 + 18, 106, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    b->at = ui_label(parent, "", 351, y0 + 42, 106, &font_ui_11_500, C_TXT3, LV_TEXT_ALIGN_LEFT);
    b->reset_at = 0;
}

void ui_reset_blk_tick(ui_reset_blk_t *b) {
    char t[40];
    time_t now = time(NULL);
    struct tm tm;
    if (!b->countdown) return;
    if (b->reset_at <= 0 || now < 1704067200) {   // 2024-01-01 之前视为时间未同步
        lv_label_set_text(b->countdown, "--");
        lv_label_set_text(b->at, "");
        return;
    }
    long long left = b->reset_at - (long long)now;
    if (left <= 0) {
        lv_label_set_text(b->countdown, "已重置");
    } else if (left >= 86400) {
        snprintf(t, sizeof t, "%lld 天 %lld 小时", left / 86400, left % 86400 / 3600);
        lv_label_set_text(b->countdown, t);
    } else if (left >= 3600) {
        snprintf(t, sizeof t, "%lld 小时 %lld 分", left / 3600, left % 3600 / 60);
        lv_label_set_text(b->countdown, t);
    } else {
        snprintf(t, sizeof t, "%lld 分", (left + 59) / 60);
        lv_label_set_text(b->countdown, t);
    }
    time_t a = (time_t)b->reset_at;
    localtime_r(&a, &tm);
    snprintf(t, sizeof t, "%d月%d日 %02d:%02d", tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
    lv_label_set_text(b->at, t);
}

void ui_reset_blk_set(ui_reset_blk_t *b, long long reset_at) {
    b->reset_at = reset_at;
    ui_reset_blk_tick(b);
}

lv_obj_t *ui_usage_bar(lv_obj_t *p, int x, int y, int w, int h) {
    lv_obj_t *b = lv_bar_create(p);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_bar_set_range(b, 0, 100);
    lv_obj_set_style_radius(b, 5, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x18304A), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(b, 5, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(b, lv_color_hex(COLOR_OK), LV_PART_INDICATOR);
    return b;
}
