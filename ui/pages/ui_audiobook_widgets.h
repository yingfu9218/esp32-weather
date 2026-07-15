#ifndef UI_AUDIOBOOK_WIDGETS_H
#define UI_AUDIOBOOK_WIDGETS_H

#include "lvgl.h"

void ui_audiobook_page_base(lv_obj_t *screen, const char *title, int current_page);
lv_obj_t *ui_audiobook_content_panel(lv_obj_t *screen);
void ui_audiobook_cover(lv_obj_t *parent, const char *path,
                        int x, int y, int w, int h, bool active);
void ui_audiobook_time_text(char *dst, size_t size, int seconds);

#endif
