#ifndef UI_THEME_H
#define UI_THEME_H

#include "lvgl.h"

#define C_BG     lv_color_hex(0x010814)
#define C_PANEL  lv_color_hex(0x051628)
#define C_BORDER lv_color_hex(0x1D3D5D)
#define C_TXT    lv_color_hex(0xFFFFFF)
#define C_TXT2   lv_color_hex(0xCAD5E4)
#define C_TXT3   lv_color_hex(0xD6DEEA)

lv_obj_t *ui_img(lv_obj_t *parent, const lv_image_dsc_t *src, int x, int y);
lv_obj_t *ui_img_size(lv_obj_t *parent, const lv_image_dsc_t *src, int x, int y,
                      int w, int h);
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, int x, int y, int w,
                   const lv_font_t *font, lv_color_t color,
                   lv_text_align_t align);
lv_obj_t *ui_hotzone(lv_obj_t *parent, int x, int y, int w, int h,
                     lv_event_cb_t cb, void *user);
lv_obj_t *ui_panel(lv_obj_t *parent, int x, int y, int w, int h,
                   int radius, lv_color_t fill, lv_color_t border, int bw);
void ui_screen_base(lv_obj_t *screen);

#endif
