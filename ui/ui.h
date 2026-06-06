#ifndef UI_H
#define UI_H

#include "lvgl.h"

void ui_init(void);
lv_obj_t *ui_screen_get(int page);
void ui_nav_to(int page);
void ui_back_cb(lv_event_t *e);

#endif
