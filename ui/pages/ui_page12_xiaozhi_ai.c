#include "ui_page12_xiaozhi_ai.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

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
static lv_obj_t *s_mic_img;
static const lv_image_dsc_t *s_user_avatar = &xiaozhi_user_avatar;
static const lv_image_dsc_t *s_assistant_avatar = &xiaozhi_robot_avatar;

static xiaozhi_message_t s_msgs[XIAOZHI_MESSAGE_MAX];
static int s_msg_count;
static int s_chat_next_y = CHAT_TOP_PAD;
static xiaozhi_state_t s_state = XIAOZHI_STATE_IDLE;

/* 每条消息对应的 4 个 LVGL 对象 + 它占的纵向区间。留着句柄是为了在历史满了以后
 * 只回收最早一条，而不是把整页 clean 掉重建——见 drop_oldest_row()。 */
typedef struct {
    lv_obj_t *bubble;
    lv_obj_t *avatar;
    lv_obj_t *text;
    lv_obj_t *time;
    int y;   /* 气泡顶部 y（其余三个对象按各自偏移跟随） */
    int h;   /* 气泡高度 */
} chat_row_t;

static chat_row_t s_rows[XIAOZHI_MESSAGE_MAX];
static int s_row_count;   /* 恒等于已渲染的行数，与 s_msgs 前 s_msg_count 项一一对应 */

static void (*s_press_cb)(void *user);
static void (*s_release_cb)(void *user);
static void *s_press_user;

/* Task 6: 动画对象句柄 */
#define RIPPLE_COUNT 3
static lv_obj_t *s_ripple[RIPPLE_COUNT];
static lv_anim_t s_mic_anim;

#if !defined(ESP_PLATFORM)
/* 模拟器自演示（未注册固件回调时启用） */
static lv_timer_t *s_demo_timer;

static xiaozhi_chat_t s_demo_chat = {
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
#endif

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

/* 渲染一条消息，返回下一条的起始 y。row 非空时回填本条的对象句柄供后续回收。 */
static int add_message(lv_obj_t *parent, const xiaozhi_message_t *msg, int y,
                       chat_row_t *row) {
    bool is_user = msg->role == XIAOZHI_MSG_USER;
    const lv_font_t *font = &font_ui_16_500;
    const char *text = msg->text[0] ? msg->text : " ";
    const char *time = msg->time[0] ? msg->time : "--:--";
    int max_w = is_user ? USER_BUBBLE_MAX_W : ASSISTANT_BUBBLE_MAX_W;
    int min_w = is_user ? USER_BUBBLE_MIN_W : ASSISTANT_BUBBLE_MIN_W;
    int text_w = clamp_int(text_width(text, font), 44, max_w - 26);
    int bubble_w = clamp_int(text_w + 26, min_w, max_w);
    int label_w = bubble_w - 26;
    int label_h = text_height(text, font, label_w);
    /* 上限随 16px 字放宽：110 只够 4 行 14px；124 可容 5 行 16px（5×19+28） */
    int bubble_h = clamp_int(label_h + 28, 44, 124);
    int bubble_x = is_user ? USER_BUBBLE_RIGHT - bubble_w : ASSISTANT_BUBBLE_X;
    int avatar_x = is_user ? USER_AVATAR_X : ROBOT_AVATAR_X;
    int avatar_w = is_user ? USER_AVATAR_W : ROBOT_AVATAR_W;
    int avatar_h = is_user ? USER_AVATAR_H : ROBOT_AVATAR_H;
    int avatar_y = y + (is_user ? 1 : -2);
    const lv_image_dsc_t *avatar = msg->avatar ? msg->avatar :
        (is_user ? s_user_avatar : s_assistant_avatar);

    lv_obj_t *b = bubble_panel(parent, bubble_x, y, bubble_w, bubble_h,
                 is_user ? 10 : 9,
                 is_user ? lv_color_hex(0x00638F) : lv_color_hex(0x0B2038),
                 is_user ? lv_color_hex(0x00D5FF) : lv_color_hex(0x6E94C2),
                 0xDD, is_user ? LV_OPA_COVER : 0x88);
    lv_obj_t *a = ui_img_size(parent, avatar, avatar_x, avatar_y, avatar_w, avatar_h);

    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    label_style(l, font, C_TXT);
    lv_obj_set_pos(l, bubble_x + 13, y + 8);
    lv_obj_set_size(l, label_w, label_h);

    lv_obj_t *t = lv_label_create(parent);
    lv_label_set_text(t, time);
    lv_label_set_long_mode(t, LV_LABEL_LONG_CLIP);
    label_style(t, &font_ui_11_500, lv_color_hex(0x9EB3D3));
    lv_obj_set_pos(t, bubble_x + bubble_w - 34, y + bubble_h - 16);
    lv_obj_set_size(t, 31, 13);

    if (row) {
        row->bubble = b;
        row->avatar = a;
        row->text = l;
        row->time = t;
        row->y = y;
        row->h = bubble_h;
    }
    return y + bubble_h + CHAT_GAP;
}

static void destroy_row(chat_row_t *row)
{
    if (row->bubble) lv_obj_delete(row->bubble);
    if (row->avatar) lv_obj_delete(row->avatar);
    if (row->text)   lv_obj_delete(row->text);
    if (row->time)   lv_obj_delete(row->time);
    memset(row, 0, sizeof(*row));
}

/* 历史满了：只回收最早一条的 4 个对象，其余整体上移空出来的高度。
 *
 * 从前这里走的是 lv_obj_clean(s_chat) + 全量重建 32 个对象。对象数是有上限的，
 * 但"每来一句话就析构重建 32 个对象"让分配次数随对话轮数线性增长，是长时间聊天
 * 后 LVGL 堆碎片化、最终 lv_malloc 失败的主要来源。增量回收把每条消息的分配从
 * 32 个对象降到 4 个，且释放的正是刚腾出的同规格块，碎片不再累积。 */
static void drop_oldest_row(void)
{
    if (s_row_count <= 0) return;

    int dy = s_rows[0].h + CHAT_GAP;
    destroy_row(&s_rows[0]);

    for (int i = 1; i < s_row_count; i++) {
        chat_row_t *r = &s_rows[i];
        /* 逐对象平移，保留各自相对气泡的偏移（头像、时间戳都不与气泡同 y） */
        if (r->bubble) lv_obj_set_y(r->bubble, lv_obj_get_y(r->bubble) - dy);
        if (r->avatar) lv_obj_set_y(r->avatar, lv_obj_get_y(r->avatar) - dy);
        if (r->text)   lv_obj_set_y(r->text,   lv_obj_get_y(r->text)   - dy);
        if (r->time)   lv_obj_set_y(r->time,   lv_obj_get_y(r->time)   - dy);
        r->y -= dy;
        s_rows[i - 1] = *r;
    }
    s_row_count--;
    memset(&s_rows[s_row_count], 0, sizeof(s_rows[0]));
    s_chat_next_y -= dy;
}

static void scroll_to_bottom(void)
{
    lv_obj_update_layout(s_chat);
    lv_obj_scroll_to_y(s_chat, LV_COORD_MAX, LV_ANIM_OFF);
}

/* 全量重建。只在整批替换历史时用（ui_xiaozhi_update / set_press_handler 的清空），
 * 逐条追加走 ui_xiaozhi_append_message 的增量路径。 */
static void chat_render(void)
{
    if (!s_chat) return;
    lv_obj_clean(s_chat);
    memset(s_rows, 0, sizeof(s_rows));   /* clean 已删光子对象，句柄一并失效 */
    int y = CHAT_TOP_PAD;
    int n = clamp_int(s_msg_count, 0, XIAOZHI_MESSAGE_MAX);
    for (int i = 0; i < n; i++) y = add_message(s_chat, &s_msgs[i], y, &s_rows[i]);
    s_row_count = n;
    s_chat_next_y = y;
    scroll_to_bottom();
}

/* 返回 true 表示丢弃了最早一条，现有对象需要重排。 */
static bool push_message(xiaozhi_message_role_t role, const char *text, const char *time)
{
    bool shifted = false;
    if (s_msg_count >= XIAOZHI_MESSAGE_MAX) {
        for (int i = 1; i < XIAOZHI_MESSAGE_MAX; i++) s_msgs[i - 1] = s_msgs[i];
        s_msg_count = XIAOZHI_MESSAGE_MAX - 1;
        shifted = true;
    }
    xiaozhi_message_t *m = &s_msgs[s_msg_count++];
    memset(m, 0, sizeof(*m));
    m->role = role;
    lv_strlcpy(m->text, text ? text : "", sizeof(m->text));
    lv_strlcpy(m->time, time ? time : "", sizeof(m->time));
    m->avatar = NULL;
    return shifted;
}

static const char *state_label_text(xiaozhi_state_t st)
{
    switch (st) {
        case XIAOZHI_STATE_LISTENING: return "聆听中…";
        case XIAOZHI_STATE_THINKING:  return "思考中…";
        case XIAOZHI_STATE_SPEAKING:  return "说话中…";
        case XIAOZHI_STATE_ACTIVATING:return "待激活";
        case XIAOZHI_STATE_CONNECTING:return "连接中…";
        case XIAOZHI_STATE_UNCONFIGURED: return "未配置服务器";
        default: return "按住说话";
    }
}

void ui_xiaozhi_update(xiaozhi_chat_t *d)
{
    if (!s_chat || !d) return;
    s_user_avatar = d->user_avatar ? d->user_avatar : &xiaozhi_user_avatar;
    s_assistant_avatar = d->assistant_avatar ? d->assistant_avatar : &xiaozhi_robot_avatar;
    if (s_voice_label)
        lv_label_set_text(s_voice_label, d->voice_label[0] ? d->voice_label : "按住说话");

    int n = clamp_int(d->message_count, 0, XIAOZHI_MESSAGE_MAX);
    s_msg_count = n;
    for (int i = 0; i < n; i++) s_msgs[i] = d->messages[i];
    chat_render();
}

/* Task 6: 动画工具函数 */
#define MIC_CX 240          /* 麦克风图标中心 X（页面坐标） */
#define MIC_CY 245          /* 中心 Y */

static void ripple_size_exec(void *obj, int32_t v)   /* v: 直径 px */
{
    lv_obj_set_size(obj, v, v);
    lv_obj_set_pos((lv_obj_t *)obj, MIC_CX - v / 2, MIC_CY - v / 2);
    lv_obj_set_style_radius((lv_obj_t *)obj, v / 2, 0);
    lv_opa_t op = (lv_opa_t)(v < 40 ? 0 : 180 - (v - 40));   /* 越大越淡 */
    lv_obj_set_style_border_opa((lv_obj_t *)obj, v > 200 ? 0 : op, 0);
}

static void ripples_set_running(bool on, lv_color_t color)
{
    for (int i = 0; i < RIPPLE_COUNT; i++) {
        if (!s_ripple[i]) continue;
        lv_anim_delete(s_ripple[i], ripple_size_exec);
        lv_obj_set_style_border_color(s_ripple[i], color, 0);
        if (!on) { lv_obj_add_flag(s_ripple[i], LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_remove_flag(s_ripple[i], LV_OBJ_FLAG_HIDDEN);
        lv_anim_t a; lv_anim_init(&a);
        lv_anim_set_var(&a, s_ripple[i]);
        lv_anim_set_exec_cb(&a, ripple_size_exec);
        lv_anim_set_values(&a, 40, 210);
        lv_anim_set_duration(&a, 1200);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_delay(&a, i * 400);     /* 错相位 */
        lv_anim_start(&a);
    }
}

static void mic_pulse_exec(void *obj, int32_t v)     /* v: 缩放 256=100% */
{
    lv_image_set_scale((lv_obj_t *)obj, v);
}

static void mic_set_pulsing(bool on)
{
    if (!s_mic_img) return;
    lv_anim_delete(s_mic_img, mic_pulse_exec);
    if (!on) { lv_image_set_scale(s_mic_img, 256); return; }
    lv_anim_init(&s_mic_anim);
    lv_anim_set_var(&s_mic_anim, s_mic_img);
    lv_anim_set_exec_cb(&s_mic_anim, mic_pulse_exec);
    lv_anim_set_values(&s_mic_anim, 256, 287);          /* 100%↔112% */
    lv_anim_set_duration(&s_mic_anim, 600);
    lv_anim_set_playback_duration(&s_mic_anim, 600);
    lv_anim_set_repeat_count(&s_mic_anim, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&s_mic_anim);
}

void ui_xiaozhi_set_state(xiaozhi_state_t state)
{
    s_state = state;
    if (s_voice_label) lv_label_set_text(s_voice_label, state_label_text(state));

    lv_color_t cyan = lv_color_hex(0x25F4FF);
    lv_color_t warm = lv_color_hex(0x00D5FF);
    switch (state) {
        case XIAOZHI_STATE_LISTENING:
            ripples_set_running(true, cyan); mic_set_pulsing(true); break;
        case XIAOZHI_STATE_SPEAKING:
            ripples_set_running(true, warm); mic_set_pulsing(true); break;
        case XIAOZHI_STATE_THINKING:
        default:
            ripples_set_running(false, cyan); mic_set_pulsing(false); break;
    }
}

void ui_xiaozhi_append_message(xiaozhi_message_role_t role, const char *text, const char *time)
{
    bool shifted = push_message(role, text, time);
    if (!s_chat) return;

    /* 无论是否达到上限，每条消息都只新建 4 个对象：满了就先回收最早一条并把
     * 其余上移（drop_oldest_row），不再 clean 整页重建。 */
    if (shifted) drop_oldest_row();

    /* s_rows 与 s_msgs 若因异常路径失配，退回全量重建保证一致 */
    if (s_row_count != s_msg_count - 1) { chat_render(); return; }

    s_chat_next_y = add_message(s_chat, &s_msgs[s_msg_count - 1], s_chat_next_y,
                                &s_rows[s_row_count]);
    s_row_count++;
    scroll_to_bottom();
}

void ui_xiaozhi_update_last_text(const char *text)
{
    if (s_msg_count == 0) {
        ui_xiaozhi_append_message(XIAOZHI_MSG_ASSISTANT, text, "");
        return;
    }
    xiaozhi_message_t *m = &s_msgs[s_msg_count - 1];
    lv_strlcpy(m->text, text ? text : "", sizeof(m->text));

    if (!s_chat) return;
    if (s_row_count != s_msg_count) { chat_render(); return; }

    /* 只重建最后一行：文本变了高度可能跟着变，故从它原来的 y 重排并更新 next_y */
    int idx = s_row_count - 1;
    int y = s_rows[idx].y;
    destroy_row(&s_rows[idx]);
    s_chat_next_y = add_message(s_chat, &s_msgs[idx], y, &s_rows[idx]);
    scroll_to_bottom();
}

void ui_xiaozhi_show_activation(const char *code)
{
    char buf[32];
    lv_snprintf(buf, sizeof(buf), "验证码 %s", code ? code : "------");
    s_state = XIAOZHI_STATE_ACTIVATING;
    if (s_voice_label) lv_label_set_text(s_voice_label, buf);
}

void ui_xiaozhi_set_press_handler(void (*press)(void *user),
                                  void (*release)(void *user), void *user)
{
    s_press_cb = press;
    s_release_cb = release;
    s_press_user = user;
    s_msg_count = 0;
    chat_render();
}

static void mic_pressed_cb(lv_event_t *e)
{
    (void)e;
    if (s_press_cb) { s_press_cb(s_press_user); return; }
#if defined(ESP_PLATFORM)
    ui_xiaozhi_set_state(XIAOZHI_STATE_CONNECTING);
#else
    /* 模拟器回退：进入聆听并启动 demo */
    ui_xiaozhi_set_state(XIAOZHI_STATE_LISTENING);
#endif
}

#if !defined(ESP_PLATFORM)
static void demo_timer_cb(lv_timer_t *t)
{
    /* 模拟器无固件回调时，按一次走一轮假对话，便于可视化各状态 */
    int *step = (int *)lv_timer_get_user_data(t);
    switch ((*step)++) {
        case 0: ui_xiaozhi_set_state(XIAOZHI_STATE_THINKING); break;
        case 1: ui_xiaozhi_append_message(XIAOZHI_MSG_USER, "今天天气怎么样？", "10:20"); break;
        case 2: ui_xiaozhi_set_state(XIAOZHI_STATE_SPEAKING);
                ui_xiaozhi_append_message(XIAOZHI_MSG_ASSISTANT, "今天多云，气温 26°C。", "10:20"); break;
        default:
            ui_xiaozhi_set_state(XIAOZHI_STATE_IDLE);
            lv_timer_del(t); s_demo_timer = NULL; lv_free(step); break;
    }
}
#endif

static void mic_released_cb(lv_event_t *e)
{
    (void)e;
    if (s_release_cb) { s_release_cb(s_press_user); return; }
#if !defined(ESP_PLATFORM)
    if (s_demo_timer) return;
    int *step = lv_malloc(sizeof(int)); *step = 0;
    s_demo_timer = lv_timer_create(demo_timer_cb, 700, step);
#endif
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

    /* Task 6: 创建波纹对象（在麦克风图标下层） */
    for (int i = 0; i < RIPPLE_COUNT; i++) {
        s_ripple[i] = lv_obj_create(s);
        lv_obj_remove_style_all(s_ripple[i]);
        lv_obj_add_flag(s_ripple[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_ripple[i], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_border_width(s_ripple[i], 2, 0);
        lv_obj_set_style_border_color(s_ripple[i], lv_color_hex(0x25F4FF), 0);
        lv_obj_set_style_bg_opa(s_ripple[i], LV_OPA_TRANSP, 0);
    }

    s_mic_img = ui_img_size(s, &xiaozhi_mic_voice, 34, 202, 412, 87);
    s_voice_label = ui_label(s, "按住说话", 210, 292, 62, &font_ui_11_500,
                             lv_color_hex(0x25F4FF), LV_TEXT_ALIGN_CENTER);

    ui_hotzone(s, 12, 14, 38, 40, ui_back_cb, (void *)(intptr_t)12);

    lv_obj_t *mic_zone = lv_obj_create(s);
    lv_obj_remove_style_all(mic_zone);
    lv_obj_remove_flag(mic_zone, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(mic_zone, 34, 202);
    lv_obj_set_size(mic_zone, 412, 108);
    lv_obj_add_flag(mic_zone, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(mic_zone, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(mic_zone, mic_pressed_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(mic_zone, mic_released_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(mic_zone, mic_released_cb, LV_EVENT_PRESS_LOST, NULL);

#if defined(ESP_PLATFORM)
    chat_render();
    ui_xiaozhi_set_state(s_state);
#else
    ui_xiaozhi_update(&s_demo_chat);
#endif
    return s;
}
