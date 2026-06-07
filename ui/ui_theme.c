#include "ui_theme.h"

void ui_screen_base(lv_obj_t *screen) {
    lv_obj_remove_style_all(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(screen, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_color(screen, C_BG, 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
}

lv_obj_t *ui_img(lv_obj_t *parent, const lv_image_dsc_t *src, int x, int y) {
    lv_obj_t *o = lv_image_create(parent);
    lv_image_set_src(o, src);
    lv_obj_set_pos(o, x, y);
    return o;
}

lv_obj_t *ui_img_size(lv_obj_t *parent, const lv_image_dsc_t *src, int x, int y,
                      int w, int h) {
    lv_obj_t *o = ui_img(parent, src, x, y);
    if (src && src->header.w > 0 && src->header.h > 0) {
        lv_image_set_pivot(o, 0, 0);
        lv_image_set_scale_x(o, (uint32_t)(w * LV_SCALE_NONE / src->header.w));
        lv_image_set_scale_y(o, (uint32_t)(h * LV_SCALE_NONE / src->header.h));
    }
    return o;
}

lv_obj_t *ui_label(lv_obj_t *parent, const char *text, int x, int y, int w,
                   const lv_font_t *font, lv_color_t color,
                   lv_text_align_t align) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    if (w > 0) {
        lv_obj_set_width(l, w);
        lv_obj_set_style_text_align(l, align, 0);
    }
    lv_obj_set_pos(l, x, y);
    return l;
}

lv_obj_t *ui_hotzone(lv_obj_t *parent, int x, int y, int w, int h,
                     lv_event_cb_t cb, void *user) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, user);
    return o;
}

lv_obj_t *ui_panel(lv_obj_t *parent, int x, int y, int w, int h,
                   int radius, lv_color_t fill, lv_color_t border, int bw) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, fill, 0);
    if (bw > 0) {
        lv_obj_set_style_border_width(o, bw, 0);
        lv_obj_set_style_border_color(o, border, 0);
        lv_obj_set_style_border_opa(o, LV_OPA_COVER, 0);
    }
    return o;
}
