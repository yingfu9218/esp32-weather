#include "ui_page12_xiaozhi_ai.h"

#include <stdint.h>
#include <stdio.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

#define CHAT_X 0
#define CHAT_Y 39
#define CHAT_W 480
#define CHAT_H 160
#define CHAT_TOP_PAD 11
#define CHAT_GAP 8

#define USER_AVATAR_X 429
#define USER_AVATAR_W 31
#define USER_AVATAR_H 31
#define ROBOT_AVATAR_X 33
#define ROBOT_AVATAR_W 38
#define ROBOT_AVATAR_H 38

#define USER_BUBBLE_RIGHT 427
#define USER_BUBBLE_MIN_W 92
#define USER_BUBBLE_MAX_W 236
#define ASSISTANT_BUBBLE_X 75
#define ASSISTANT_BUBBLE_MIN_W 132
#define ASSISTANT_BUBBLE_MAX_W 306

static lv_obj_t *s_chat;
static lv_obj_t *s_voice_label;
static const lv_image_dsc_t *s_user_avatar = &xiaozhi_user_avatar;
static const lv_image_dsc_t *s_assistant_avatar = &xiaozhi_robot_avatar;

static int clamp_int(int v, int min, int max) {
    if (v < min) return min;
    if (v > max) return max;
    return v;
}

static lv_obj_t *bubble_panel(lv_obj_t *parent, int x, int y, int w, int h,
                              int radius, lv_color_t fill, lv_color_t stroke,
                              lv_opa_t bg_opa, lv_opa_t stroke_opa) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, fill, 0);
    lv_obj_set_style_bg_opa(o, bg_opa, 0);
    lv_obj_set_style_border_color(o, stroke, 0);
    lv_obj_set_style_border_opa(o, stroke_opa, 0);
    lv_obj_set_style_border_width(o, 1, 0);
    return o;
}

static void label_style(lv_obj_t *label, const lv_font_t *font, lv_color_t color) {
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_obj_set_style_text_letter_space(label, 0, 0);
    lv_obj_set_style_text_line_space(label, 2, 0);
}

static int text_height(const char *text, const lv_font_t *font, int width) {
    lv_point_t p;
    lv_text_get_size(&p, text ? text : "", font, 0, 2, width, LV_TEXT_FLAG_NONE);
    return p.y;
}

static int text_width(const char *text, const lv_font_t *font) {
    lv_point_t p;
    lv_text_get_size(&p, text ? text : "", font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return p.x;
}

static int add_message(lv_obj_t *parent, const xiaozhi_message_t *msg, int y) {
    bool is_user = msg->role == XIAOZHI_MSG_USER;
    const lv_font_t *font = is_user ? &font_ui_12_600 : &font_ui_11_500;
    const char *text = msg->text[0] ? msg->text : " ";
    const char *time = msg->time[0] ? msg->time : "--:--";
    int max_w = is_user ? USER_BUBBLE_MAX_W : ASSISTANT_BUBBLE_MAX_W;
    int min_w = is_user ? USER_BUBBLE_MIN_W : ASSISTANT_BUBBLE_MIN_W;
    int text_w = clamp_int(text_width(text, font), 44, max_w - 54);
    int bubble_w = clamp_int(text_w + 66, min_w, max_w);
    int label_w = bubble_w - 54;
    int label_h = text_height(text, font, label_w);
    int bubble_h = clamp_int(label_h + 14, 31, 88);
    int bubble_x = is_user ? USER_BUBBLE_RIGHT - bubble_w : ASSISTANT_BUBBLE_X;
    int avatar_x = is_user ? USER_AVATAR_X : ROBOT_AVATAR_X;
    int avatar_w = is_user ? USER_AVATAR_W : ROBOT_AVATAR_W;
    int avatar_h = is_user ? USER_AVATAR_H : ROBOT_AVATAR_H;
    int avatar_y = y + (is_user ? 1 : -2);
    const lv_image_dsc_t *avatar = msg->avatar ? msg->avatar :
        (is_user ? s_user_avatar : s_assistant_avatar);

    bubble_panel(parent, bubble_x, y, bubble_w, bubble_h,
                 is_user ? 10 : 9,
                 is_user ? lv_color_hex(0x00638F) : lv_color_hex(0x0B2038),
                 is_user ? lv_color_hex(0x00D5FF) : lv_color_hex(0x6E94C2),
                 0xDD, is_user ? LV_OPA_COVER : 0x88);
    ui_img_size(parent, avatar, avatar_x, avatar_y, avatar_w, avatar_h);

    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    label_style(l, font, C_TXT);
    lv_obj_set_pos(l, bubble_x + 13, y + 7);
    lv_obj_set_size(l, label_w, label_h);

    lv_obj_t *t = lv_label_create(parent);
    lv_label_set_text(t, time);
    lv_label_set_long_mode(t, LV_LABEL_LONG_CLIP);
    label_style(t, &font_ui_11_500, lv_color_hex(0x9EB3D3));
    lv_obj_set_pos(t, bubble_x + bubble_w - 34, y + bubble_h - 17);
    lv_obj_set_size(t, 31, 13);

    return y + bubble_h + CHAT_GAP;
}

void ui_xiaozhi_update(xiaozhi_chat_t *d) {
    if (!s_chat || !d) return;
    s_user_avatar = d->user_avatar ? d->user_avatar : &xiaozhi_user_avatar;
    s_assistant_avatar = d->assistant_avatar ? d->assistant_avatar : &xiaozhi_robot_avatar;
    if (s_voice_label) lv_label_set_text(s_voice_label, d->voice_label[0] ? d->voice_label : "按住说话");

    lv_obj_clean(s_chat);
    int count = clamp_int(d->message_count, 0, XIAOZHI_MESSAGE_MAX);
    int y = CHAT_TOP_PAD;
    for (int i = 0; i < count; i++) {
        y = add_message(s_chat, &d->messages[i], y);
    }
}

lv_obj_t *ui_page12_xiaozhi_ai_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    lv_obj_set_style_bg_color(s, lv_color_hex(0x000B1D), 0);
    ui_img_size(s, &xiaozhi_bg_decor, 0, 0, 480, 320);
    ui_img_size(s, &icon_back, 12, 14, 38, 40);
    ui_label(s, "小智AI", 204, 8, 72, &font_ui_18_800, C_TXT, LV_TEXT_ALIGN_CENTER);

    s_chat = lv_obj_create(s);
    lv_obj_remove_style_all(s_chat);
    lv_obj_set_pos(s_chat, CHAT_X, CHAT_Y);
    lv_obj_set_size(s_chat, CHAT_W, CHAT_H);
    lv_obj_add_flag(s_chat, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s_chat, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_chat, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_opa(s_chat, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(s_chat, 0, 0);

    ui_img_size(s, &xiaozhi_mic_voice, 34, 202, 412, 87);
    s_voice_label = ui_label(s, "按住说话", 210, 292, 62, &font_ui_11_500,
                             lv_color_hex(0x25F4FF), LV_TEXT_ALIGN_CENTER);

    ui_hotzone(s, 12, 14, 38, 40, ui_back_cb, (void *)(intptr_t)12);

    xiaozhi_chat_t demo = {
        .user_avatar = &xiaozhi_user_avatar,
        .assistant_avatar = &xiaozhi_robot_avatar,
        .voice_label = "按住说话",
        .message_count = 4,
        .messages = {
            {XIAOZHI_MSG_USER, "今天天气怎么样？", "10:18", NULL},
            {XIAOZHI_MSG_ASSISTANT, "今天多云，气温 26°C，适合外出。", "10:18", NULL},
            {XIAOZHI_MSG_USER, "帮我打开主机监控。", "10:19", NULL},
            {XIAOZHI_MSG_ASSISTANT, "好的，正在为你切换到主机监控页面。", "10:19", NULL},
        },
    };
    ui_xiaozhi_update(&demo);
    return s;
}
