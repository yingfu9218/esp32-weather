#include "ui_audiobook_widgets.h"

#include <stdint.h>
#include <stdio.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

void ui_audiobook_page_base(lv_obj_t *screen, const char *title, int current_page) {
    ui_screen_base(screen);
    ui_img(screen, &background, 0, 0);
    lv_obj_t *overlay = ui_panel(screen, 0, 0, 480, 320, 0,
                                 lv_color_hex(0x000000), lv_color_hex(0), 0);
    lv_obj_set_style_bg_opa(overlay, 0x88, 0);
    ui_img_size(screen, &icon_back, 18, 14, 36, 40);
    ui_label(screen, title, 160, 22, 160, &font_ui_20_800,
             C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_hotzone(screen, 18, 14, 36, 40, ui_back_cb,
               (void *)(intptr_t)current_page);
}

lv_obj_t *ui_audiobook_content_panel(lv_obj_t *screen) {
    lv_obj_t *panel = ui_panel(screen, 12, 48, 456, 260, 12,
                               lv_color_hex(0x061A33),
                               lv_color_hex(0x1E8ED0), 1);
    lv_obj_set_style_bg_opa(panel, 0xEF, 0);
    lv_obj_set_style_border_opa(panel, 0xAA, 0);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    return panel;
}

void ui_audiobook_cover(lv_obj_t *parent, const char *path,
                        int x, int y, int w, int h, bool active) {
    lv_color_t accent = active ? lv_color_hex(0x25F4FF) : lv_color_hex(0x5C9BCE);
    int spine = w / 4;
    if (spine < 6) spine = 6;
    ui_panel(parent, x, y, spine, h, 3, accent, accent, 0);
    ui_panel(parent, x + spine - 1, y, w - spine + 1, h, 4,
             lv_color_hex(0x0B2038), accent, 1);
    ui_panel(parent, x + spine + 5, y + h / 3, w - spine - 10, 2, 1,
             lv_color_hex(0xCAD5E4), lv_color_hex(0), 0);
    ui_panel(parent, x + spine + 5, y + h / 3 + 6, w - spine - 13, 2, 1,
             lv_color_hex(0x8295AF), lv_color_hex(0), 0);

    if (path && path[0]) {
        lv_obj_t *image = lv_image_create(parent);
        lv_image_set_src(image, path);
        lv_obj_set_pos(image, x, y);
        lv_obj_set_size(image, w, h);
        lv_image_set_inner_align(image, LV_IMAGE_ALIGN_CONTAIN);
        lv_obj_set_style_radius(image, 4, 0);
    }
}

void ui_audiobook_time_text(char *dst, size_t size, int seconds) {
    if (seconds < 0) seconds = 0;
    snprintf(dst, size, "%02d:%02d", seconds / 60, seconds % 60);
}
