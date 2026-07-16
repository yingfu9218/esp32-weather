#include "ui_page17_audiobook_player.h"

#include <stdio.h>
#include <string.h>

#include "../ui.h"
#include "../ui_audiobook.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"
#include "ui_audiobook_widgets.h"

static lv_obj_t *s_screen;
static lv_obj_t *s_cover_box;
static lv_obj_t *s_book_label;
static lv_obj_t *s_chapter_label;
static lv_obj_t *s_state_label;
static lv_obj_t *s_current_time;
static lv_obj_t *s_total_time;
static lv_obj_t *s_slider;
static lv_obj_t *s_play_icon;
static char s_book[UI_AUDIOBOOK_TITLE_MAX];
static char s_chapter[UI_AUDIOBOOK_TITLE_MAX];
static char s_cover[UI_AUDIOBOOK_PATH_MAX];
static char s_rendered_cover[UI_AUDIOBOOK_PATH_MAX];
static bool s_cover_ready;
static int s_chapter_index;
static int s_position;
static int s_duration;
static int s_playing;

static void previous_cb(lv_event_t *e) {
    (void)e;
    ui_audiobook_previous_notify();
}

static void toggle_cb(lv_event_t *e) {
    (void)e;
    ui_audiobook_toggle_notify();
}

static void next_cb(lv_event_t *e) {
    (void)e;
    ui_audiobook_next_notify();
}

static void seek_cb(lv_event_t *e) {
    (void)e;
    ui_audiobook_seek_notify((int)lv_slider_get_value(s_slider));
}

static void round_button(lv_obj_t *parent, int x, int y, int size,
                         const char *icon, const lv_font_t *font,
                         lv_event_cb_t callback, lv_obj_t **label_out) {
    lv_obj_t *button = ui_panel(parent, x, y, size, size, size / 2,
                                lv_color_hex(size > 40 ? 0x00638F : 0x071D38),
                                lv_color_hex(size > 40 ? 0x00D5FF : 0x5C9BCE), 2);
    lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *label = ui_label(button, icon, 0, size > 40 ? 8 : 4, size,
                               font, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_hotzone(button, 0, 0, size, size, callback, NULL);
    if (label_out) *label_out = label;
}

void ui_page17_audiobook_player_refresh(void) {
    if (!s_screen) return;
    if (!s_cover_ready || strcmp(s_rendered_cover, s_cover) != 0) {
        lv_obj_clean(s_cover_box);
        ui_audiobook_cover(s_cover_box, s_cover, 4, 4, 100, 100, true);
        strlcpy(s_rendered_cover, s_cover, sizeof(s_rendered_cover));
        s_cover_ready = true;
    }
    lv_label_set_text(s_book_label, s_book[0] ? s_book : "请选择一个章节");
    char chapter[UI_AUDIOBOOK_TITLE_MAX + 24];
    snprintf(chapter, sizeof(chapter), "%02d  %s", s_chapter_index + 1,
             s_chapter[0] ? s_chapter : "尚未播放");
    lv_label_set_text(s_chapter_label, chapter);
    char state[64];
    snprintf(state, sizeof(state), "%s · 1.0x",
             s_playing ? "正在播放" : "已暂停");
    lv_label_set_text(s_state_label, state);
    lv_label_set_text(s_play_icon, s_playing ? "II" : ">");
    char current[16], total[16];
    ui_audiobook_time_text(current, sizeof(current), s_position);
    ui_audiobook_time_text(total, sizeof(total), s_duration);
    lv_label_set_text(s_current_time, current);
    lv_label_set_text(s_total_time, total);
    int max = s_duration > 0 ? s_duration : 1;
    int value = s_position;
    if (value < 0) value = 0;
    if (value > max) value = max;
    lv_slider_set_range(s_slider, 0, max);
    lv_slider_set_value(s_slider, value, LV_ANIM_OFF);
}

void ui_audiobook_player_update(const ui_audiobook_player_t *player) {
    if (!player) return;
    strlcpy(s_book, player->book_title ? player->book_title : "", sizeof(s_book));
    strlcpy(s_chapter, player->chapter_title ? player->chapter_title : "", sizeof(s_chapter));
    strlcpy(s_cover, player->cover_path ? player->cover_path : "", sizeof(s_cover));
    s_chapter_index = player->chapter_index;
    s_position = player->position_seconds;
    s_duration = player->duration_seconds;
    s_playing = player->playing;
    ui_page17_audiobook_player_refresh();
}

lv_obj_t *ui_page17_audiobook_player_create(void) {
    s_screen = lv_obj_create(NULL);
    ui_audiobook_page_base(s_screen, "正在播放", 17);
    ui_audiobook_content_panel(s_screen);

    ui_panel(s_screen, 186, 54, 108, 108, 16,
             lv_color_hex(0x0E4D72), lv_color_hex(0x25F4FF), 1);
    s_cover_box = lv_obj_create(s_screen);
    lv_obj_remove_style_all(s_cover_box);
    lv_obj_set_pos(s_cover_box, 186, 54);
    lv_obj_set_size(s_cover_box, 108, 108);
    lv_obj_remove_flag(s_cover_box, LV_OBJ_FLAG_SCROLLABLE);

    s_book_label = ui_label(s_screen, "请选择一个章节", 92, 160, 296,
                            &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_CENTER);
    s_chapter_label = ui_label(s_screen, "01  尚未播放", 92, 187, 296,
                               &font_ui_16_500, lv_color_hex(0xCAD5E4),
                               LV_TEXT_ALIGN_CENTER);
    s_state_label = ui_label(s_screen, "已暂停 · 1.0x", 174, 208, 132,
                             &font_ui_11_500, lv_color_hex(0x25F4FF),
                             LV_TEXT_ALIGN_CENTER);

    s_slider = lv_slider_create(s_screen);
    lv_obj_set_pos(s_slider, 46, 230);
    lv_obj_set_size(s_slider, 388, 6);
    lv_obj_set_style_bg_color(s_slider, lv_color_hex(0x15314F), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_slider, lv_color_hex(0x25F4FF), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_slider, C_TXT, LV_PART_KNOB);
    lv_obj_set_style_border_width(s_slider, 2, LV_PART_KNOB);
    lv_obj_set_style_border_color(s_slider, lv_color_hex(0x25F4FF), LV_PART_KNOB);
    lv_obj_add_event_cb(s_slider, seek_cb, LV_EVENT_RELEASED, NULL);
    s_current_time = ui_label(s_screen, "00:00", 46, 240, 54,
                              &font_ui_11_500, lv_color_hex(0x9EB3D3),
                              LV_TEXT_ALIGN_LEFT);
    s_total_time = ui_label(s_screen, "00:00", 380, 240, 54,
                            &font_ui_11_500, lv_color_hex(0x9EB3D3),
                            LV_TEXT_ALIGN_RIGHT);

    round_button(s_screen, 112, 264, 38, "<<", &font_ui_18_800,
                 previous_cb, NULL);
    round_button(s_screen, 204, 252, 58, "II", &font_ui_20_800,
                 toggle_cb, &s_play_icon);
    round_button(s_screen, 330, 264, 38, ">>", &font_ui_18_800,
                 next_cb, NULL);
    ui_label(s_screen, "上一章", 94, 250, 74, &font_ui_11_500,
             lv_color_hex(0xCAD5E4), LV_TEXT_ALIGN_CENTER);
    ui_label(s_screen, "播放/暂停", 196, 236, 74, &font_ui_11_500,
             lv_color_hex(0xCAD5E4), LV_TEXT_ALIGN_CENTER);
    ui_label(s_screen, "下一章", 312, 250, 74, &font_ui_11_500,
             lv_color_hex(0xCAD5E4), LV_TEXT_ALIGN_CENTER);
    ui_page17_audiobook_player_refresh();
    return s_screen;
}
