#include "ui_page16_audiobook_detail.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../ui.h"
#include "../ui_audiobook.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"
#include "ui_audiobook_widgets.h"

#define CHAPTER_ROW_HEIGHT 31
#define CHAPTER_ROW_POOL 7

typedef struct {
    lv_obj_t *row;
    lv_obj_t *number;
    lv_obj_t *title;
    lv_obj_t *duration;
    int index;
} chapter_row_t;

static lv_obj_t *s_screen;
static lv_obj_t *s_header;
static lv_obj_t *s_chapter_list;
static lv_obj_t *s_book_title;
static lv_obj_t *s_book_info;
static lv_obj_t *s_count_label;
static lv_obj_t *s_progress;
static const uint8_t *s_chapter_source;
static size_t s_chapter_stride;
static chapter_row_t s_rows[CHAPTER_ROW_POOL];
static char s_title[UI_AUDIOBOOK_TITLE_MAX];
static char s_author[UI_AUDIOBOOK_AUTHOR_MAX];
static char s_cover[UI_AUDIOBOOK_PATH_MAX];
static char s_status[96];
static uint32_t s_chapter_revision;
static int s_count;
static int s_current = -1;
static int s_position;
static int s_playing;
static int s_first_visible = -1;
static bool s_chapters_dirty = true;
static bool s_rebuilding_rows;

static const ui_audiobook_chapter_t *chapter_at(int index) {
    if (!s_chapter_source || index < 0 || index >= s_count) return NULL;
    return (const ui_audiobook_chapter_t *)
        (s_chapter_source + (size_t)index * s_chapter_stride);
}

static void chapter_cb(lv_event_t *e) {
    chapter_row_t *slot = (chapter_row_t *)lv_event_get_user_data(e);
    int index = slot ? slot->index : -1;
    if (index < 0 || index >= s_count) return;
    ui_nav_to(17);
    ui_audiobook_play_notify(index);
}

static void continue_cb(lv_event_t *e) {
    (void)e;
    /* 续播章节与秒数由固件依据 history.json 决定，这里只切换到播放页并
     * 触发续播。区别于点击具体章节（chapter_cb 从头播放）。 */
    if (s_count <= 0) return;
    ui_nav_to(17);
    ui_audiobook_continue_notify();
}

static void update_chapter_row(chapter_row_t *slot, int index) {
    const ui_audiobook_chapter_t *chapter = chapter_at(index);
    if (!chapter) {
        slot->index = -1;
        lv_obj_add_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    bool active = index == s_current;
    slot->index = index;
    lv_obj_remove_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_pos(slot->row, 12, index * CHAPTER_ROW_HEIGHT);
    lv_obj_set_style_bg_color(slot->row,
                              lv_color_hex(active ? 0x00638F : 0x071D38), 0);
    lv_obj_set_style_border_color(slot->row,
                                  lv_color_hex(active ? 0x00D5FF : 0x2D6EA0), 0);
    char number[16];
    snprintf(number, sizeof(number), "%02d", index + 1);
    lv_label_set_text(slot->number, number);
    lv_obj_set_style_text_color(slot->number,
                                lv_color_hex(active ? 0x25F4FF : 0x9EB3D3), 0);
    lv_label_set_text(slot->title, chapter->title);
    char duration[16];
    ui_audiobook_time_text(duration, sizeof(duration),
                           chapter->duration_seconds);
    lv_label_set_text(slot->duration, duration);
}

static void update_visible_rows(bool force) {
    if (!s_chapter_list || s_count <= 0) return;
    int scroll_y = lv_obj_get_scroll_y(s_chapter_list);
    if (scroll_y < 0) scroll_y = 0;
    int first = scroll_y / CHAPTER_ROW_HEIGHT - 1;
    if (first < 0) first = 0;
    if (!force && first == s_first_visible) return;
    s_first_visible = first;
    for (int i = 0; i < CHAPTER_ROW_POOL; i++)
        update_chapter_row(&s_rows[i], first + i);
}

static void scroll_cb(lv_event_t *e) {
    (void)e;
    if (s_rebuilding_rows) return;
    update_visible_rows(false);
}

static void rebuild_chapter_rows(void) {
    s_rebuilding_rows = true;
    lv_obj_clean(s_chapter_list);
    memset(s_rows, 0, sizeof(s_rows));
    s_first_visible = -1;
    s_chapters_dirty = false;
    if (s_count <= 0) {
        ui_label(s_chapter_list,
                 s_status[0] ? s_status : "未读取到章节信息",
                 12, 22, 432, &font_ui_14_500,
                 lv_color_hex(0xCAD5E4), LV_TEXT_ALIGN_CENTER);
        s_rebuilding_rows = false;
        return;
    }

    lv_obj_t *spacer = lv_obj_create(s_chapter_list);
    lv_obj_remove_style_all(spacer);
    lv_obj_set_pos(spacer, 0, s_count * CHAPTER_ROW_HEIGHT - 1);
    lv_obj_set_size(spacer, 1, 1);
    lv_obj_remove_flag(spacer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    for (int i = 0; i < CHAPTER_ROW_POOL; i++) {
        chapter_row_t *slot = &s_rows[i];
        slot->row = ui_panel(s_chapter_list, 12, 0, 432, 27, 7,
                             lv_color_hex(0x071D38), lv_color_hex(0x2D6EA0), 1);
        lv_obj_remove_flag(slot->row, LV_OBJ_FLAG_SCROLLABLE);
        slot->number = ui_label(slot->row, "", 14, 4, 28, &font_ui_13_700,
                                lv_color_hex(0x9EB3D3), LV_TEXT_ALIGN_LEFT);
        slot->title = ui_label(slot->row, "", 52, 3, 292, &font_ui_14_500,
                               C_TXT, LV_TEXT_ALIGN_LEFT);
        slot->duration = ui_label(slot->row, "", 350, 4, 58, &font_ui_12_600,
                                  lv_color_hex(0xCAD5E4), LV_TEXT_ALIGN_RIGHT);
        ui_hotzone(slot->row, 0, 0, 432, 27, chapter_cb, slot);
        slot->index = -1;
    }
    lv_obj_scroll_to_y(s_chapter_list, 0, LV_ANIM_OFF);
    s_rebuilding_rows = false;
    update_visible_rows(true);
}

void ui_page16_audiobook_detail_refresh(void) {
    if (!s_screen || !s_header || !s_chapter_list) return;
    lv_obj_clean(s_header);
    ui_audiobook_cover(s_header, s_cover, 16, 15, 29, 28, true);
    s_book_title = ui_label(s_header, s_title[0] ? s_title : "正在读取书籍信息…",
                            62, 4, 260, &font_ui_14_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    char info[128];
    if (s_author[0] && s_current >= 0)
        snprintf(info, sizeof(info), "%s · 已听至第 %02d 章", s_author, s_current + 1);
    else if (s_author[0])
        snprintf(info, sizeof(info), "%s · 尚未播放", s_author);
    else
        snprintf(info, sizeof(info), "%d 章", s_count);
    s_book_info = ui_label(s_header, info, 62, 31, 260, &font_ui_11_500,
                           lv_color_hex(0x9EB3D3), LV_TEXT_ALIGN_LEFT);
    ui_label(s_header, s_playing ? "正在播放" : "继续播放", 326, 19, 82,
             &font_ui_11_500, lv_color_hex(0x25F4FF), LV_TEXT_ALIGN_CENTER);
    ui_hotzone(s_header, 316, 4, 108, 50, continue_cb, NULL);

    if (s_chapters_dirty) rebuild_chapter_rows();
    else update_visible_rows(true);
    char count[32];
    if (s_count > 0) snprintf(count, sizeof(count), "共 %d 章", s_count);
    else if (s_status[0]) snprintf(count, sizeof(count), "读取状态");
    else snprintf(count, sizeof(count), "共 0 章");
    lv_label_set_text(s_count_label, count);
    int pct = 0;
    const ui_audiobook_chapter_t *current = chapter_at(s_current);
    if (current && current->duration_seconds > 0) {
        pct = s_position * 100 / current->duration_seconds;
    }
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    lv_bar_set_value(s_progress, pct, LV_ANIM_OFF);
}

void ui_audiobook_detail_update(const ui_audiobook_detail_t *detail) {
    if (!detail) return;
    strlcpy(s_title, detail->title ? detail->title : "", sizeof(s_title));
    strlcpy(s_author, detail->author ? detail->author : "", sizeof(s_author));
    strlcpy(s_cover, detail->cover_path ? detail->cover_path : "", sizeof(s_cover));
    strlcpy(s_status, detail->status ? detail->status : "", sizeof(s_status));
    if (detail->chapter_revision != s_chapter_revision) {
        s_chapter_source = detail->chapters
                               ? (const uint8_t *)detail->chapters : NULL;
        s_chapter_stride = detail->chapter_stride
                               ? detail->chapter_stride
                               : sizeof(ui_audiobook_chapter_t);
        s_count = s_chapter_source && detail->chapter_count > 0
                      ? detail->chapter_count : 0;
        s_chapter_revision = detail->chapter_revision;
        s_chapters_dirty = true;
    }
    s_current = detail->current_chapter;
    s_position = detail->position_seconds;
    s_playing = detail->playing;
    ui_page16_audiobook_detail_refresh();
}

lv_obj_t *ui_page16_audiobook_detail_create(void) {
    s_screen = lv_obj_create(NULL);
    ui_audiobook_page_base(s_screen, "书籍详情", 16);
    ui_audiobook_content_panel(s_screen);
    s_header = ui_panel(s_screen, 24, 58, 432, 58, 10,
                        lv_color_hex(0x0B2038), lv_color_hex(0x25F4FF), 1);
    lv_obj_remove_flag(s_header, LV_OBJ_FLAG_SCROLLABLE);
    ui_label(s_screen, "章节列表", 30, 127, 120, &font_ui_16_700,
             C_TXT, LV_TEXT_ALIGN_LEFT);
    s_count_label = ui_label(s_screen, "共 0 章", 344, 129, 90,
                             &font_ui_11_500, lv_color_hex(0x9EB3D3),
                             LV_TEXT_ALIGN_RIGHT);
    s_chapter_list = lv_obj_create(s_screen);
    lv_obj_remove_style_all(s_chapter_list);
    lv_obj_set_pos(s_chapter_list, 12, 147);
    lv_obj_set_size(s_chapter_list, 456, 145);
    lv_obj_add_flag(s_chapter_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s_chapter_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_chapter_list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_event_cb(s_chapter_list, scroll_cb, LV_EVENT_SCROLL, NULL);

    s_progress = lv_bar_create(s_screen);
    lv_obj_set_pos(s_progress, 46, 296);
    lv_obj_set_size(s_progress, 388, 5);
    lv_bar_set_range(s_progress, 0, 100);
    lv_obj_set_style_bg_color(s_progress, lv_color_hex(0x15314F), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_progress, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_progress, lv_color_hex(0x25F4FF), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_progress, LV_OPA_COVER, LV_PART_INDICATOR);
    ui_page16_audiobook_detail_refresh();
    return s_screen;
}
