#ifndef UI_USAGE_WIDGETS_H
#define UI_USAGE_WIDGETS_H

#include "lvgl.h"

// 用量页（Claude Code / Codex）右侧面板共用的"额度重置"块：
// 图标 + 标题 + 重置倒计时 + 重置时刻。
typedef struct {
    lv_obj_t *countdown, *at;
    long long reset_at;   // Unix 秒，<=0 表示未知
} ui_reset_blk_t;

void ui_reset_blk_create(lv_obj_t *parent, ui_reset_blk_t *b, const lv_image_dsc_t *icon,
                         const char *title, int y0);
void ui_reset_blk_set(ui_reset_blk_t *b, long long reset_at);   // 设置并立即刷新
void ui_reset_blk_tick(ui_reset_blk_t *b);                      // 每秒调用刷新倒计时

// 进度条颜色：used_mode=1 按已用（越高越危险），=0 按剩余（越低越危险）。
lv_color_t ui_usage_color(int pct, int used_mode);

lv_obj_t *ui_usage_bar(lv_obj_t *parent, int x, int y, int w, int h);

#endif
