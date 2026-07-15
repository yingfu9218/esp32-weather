#include "ui_page15_audiobook_list.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../ui.h"
#include "../ui_audiobook.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"
#include "ui_audiobook_widgets.h"

static lv_obj_t *s_screen;
static lv_obj_t *s_list;
static lv_obj_t *s_status;
static ui_audiobook_book_t *s_books;
static int s_count;
static char s_status_text[96] = "正在读取 SD 卡…";

static void row_cb(lv_event_t *e) {
    int index = (int)(intptr_t)lv_event_get_user_data(e);
    ui_nav_to(16);
    ui_audiobook_open_notify(index);
}

static void create_row(int index) {
    const ui_audiobook_book_t *book = &s_books[index];
    int y = index * 45;
    lv_obj_t *row = ui_panel(s_list, 12, y, 432, 40, 8,
                             lv_color_hex(index == 0 ? 0x0B2038 : 0x071D38),
                             lv_color_hex(index == 0 ? 0x25F4FF : 0x2D6EA0), 1);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    ui_audiobook_cover(row, book->cover_path, 12, 6, 29, 28, index == 0);
    ui_label(row, book->title, 56, 2, 310, &font_ui_14_500,
             C_TXT, LV_TEXT_ALIGN_LEFT);
    char info[128];
    if (book->author[0])
        snprintf(info, sizeof(info), "%s · %d 章", book->author, book->chapter_count);
    else
        snprintf(info, sizeof(info), "%d 章", book->chapter_count);
    ui_label(row, info, 56, 22, 290, &font_ui_11_500,
             lv_color_hex(0x9EB3D3), LV_TEXT_ALIGN_LEFT);
    ui_label(row, "›", 388, 4, 24, &font_ui_26_700,
             C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_hotzone(row, 0, 0, 432, 40, row_cb, (void *)(intptr_t)index);
}

void ui_page15_audiobook_list_refresh(void) {
    if (!s_screen || !s_list) return;
    lv_obj_clean(s_list);
    lv_label_set_text(s_status, s_status_text);
    lv_obj_set_style_text_color(s_status,
                                s_count ? lv_color_hex(0x9EB3D3)
                                        : lv_color_hex(0xCAD5E4), 0);
    for (int i = 0; i < s_count; i++) create_row(i);
}

void ui_audiobook_library_update(const ui_audiobook_book_t *books,
                                 size_t book_stride, int count,
                                 const char *status) {
    if (count < 0) count = 0;
    ui_audiobook_book_t *copy = NULL;
    if (books && count > 0) {
        copy = lv_malloc((size_t)count * sizeof(*copy));
        if (copy) {
            for (int i = 0; i < count; i++) {
                const ui_audiobook_book_t *src = (const ui_audiobook_book_t *)
                    ((const uint8_t *)books + (size_t)i * book_stride);
                copy[i] = *src;
            }
        } else count = 0;
    }
    lv_free(s_books);
    s_books = copy;
    s_count = count;
    strlcpy(s_status_text, status ? status : "", sizeof(s_status_text));
    ui_page15_audiobook_list_refresh();
}

lv_obj_t *ui_page15_audiobook_list_create(void) {
    s_screen = lv_obj_create(NULL);
    ui_audiobook_page_base(s_screen, "有声书", 15);
    ui_audiobook_content_panel(s_screen);
    s_status = ui_label(s_screen, s_status_text, 30, 53, 360,
                        &font_ui_11_500, lv_color_hex(0x9EB3D3),
                        LV_TEXT_ALIGN_LEFT);
    s_list = lv_obj_create(s_screen);
    lv_obj_remove_style_all(s_list);
    lv_obj_set_pos(s_list, 12, 68);
    lv_obj_set_size(s_list, 456, 232);
    lv_obj_add_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_AUTO);
    ui_page15_audiobook_list_refresh();
    return s_screen;
}
