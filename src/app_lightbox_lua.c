#include "app_lightbox_lua.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app_wifi.h"
#include "bsp_display.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
#include "lvgl_port.h"
#include "ui.h"
#include "ui_fonts.h"
#include "ui_theme.h"

#define LUA_HEAP_LIMIT (512U * 1024U)
#define DATA_LIMIT (16U * 1024U)
#define DRAW_OBJECT_LIMIT 220
#define INPUT_CAP 32

typedef struct {
    const char *name;
    const char *button;
    int x, y, x2, y2, ms;
} input_t;

typedef struct {
    char *source;
    size_t size;
    size_t heap;
    unsigned epoch;
    unsigned objects;
    size_t bitmap_pixels;
    unsigned last_data;
    bool frame_presented;
    unsigned hooks;
    int layer;
    bool intercept_esc;
    cJSON *decoded;
} runtime_t;

typedef struct {
    lv_obj_t *object;
    unsigned epoch;
} label_t;

typedef struct {
    lv_image_dsc_t descriptor;
    uint8_t bytes[];
} bitmap_t;

static lv_obj_t *s_screen;
static lv_obj_t *s_layers[2];
static lv_obj_t *s_notice;
static lv_obj_t *s_return;
static const char *s_script;
static size_t s_script_size;
static TaskHandle_t s_task;
static bool s_restart;
static bool s_paused;
static atomic_bool s_stop;
static int s_visible_layer = -1;
static lightbox_lua_status_t s_status;
static char *s_data;
static unsigned s_data_revision;
static char s_app_key[128];
static char s_op_type[65];
static char s_op_json[513];
static input_t s_input[INPUT_CAP];
static unsigned s_input_head, s_input_count;

static void queue_input(input_t input)
{
    if (!s_task || !s_status.foreground) return;
    if (s_input_count == INPUT_CAP) {
        s_input_head = (s_input_head + 1) % INPUT_CAP;
        s_input_count--;
    }
    s_input[(s_input_head + s_input_count) % INPUT_CAP] = input;
    s_input_count++;
    xTaskNotifyGive(s_task);
}

static void *lua_alloc(void *arg, void *ptr, size_t old_size, size_t size)
{
    runtime_t *rt = arg;
    size_t previous = ptr ? old_size : 0;
    if (!size) {
        free(ptr);
        rt->heap -= previous;
        return NULL;
    }
    if (size > LUA_HEAP_LIMIT - (rt->heap - previous)) return NULL;
    void *block = heap_caps_realloc(ptr, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (block) rt->heap = rt->heap - previous + size;
    return block;
}

static runtime_t *runtime(lua_State *L)
{
    void *ctx;
    lua_getallocf(L, &ctx);
    return ctx;
}

static void check_stop(lua_State *L)
{
    if (atomic_load(&s_stop)) luaL_error(L, "LightBox stopped");
}

static void instruction_hook(lua_State *L, lua_Debug *debug)
{
    (void)debug;
    if (atomic_load(&s_stop)) {
        lua_yield(L, 0);
        return;
    }
    runtime_t *rt = runtime(L);
    if (++rt->hooks % 20 == 0) vTaskDelay(1);
}

static int coordinate(lua_State *L, int index, const char *key, int fallback)
{
    lua_getfield(L, index, key);
    lua_Integer value = luaL_optinteger(L, -1, fallback);
    lua_pop(L, 1);
    if (value < -2048) return -2048;
    if (value > 2048) return 2048;
    return (int)value;
}

static bool field_bool(lua_State *L, const char *key)
{
    lua_getfield(L, 2, key);
    bool value = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return value;
}

static lv_color_t field_color(lua_State *L)
{
    lua_getfield(L, 2, "color");
    const char *name = lua_tostring(L, -1);
    lv_color_t color = name && strcmp(name, "white") == 0 ? lv_color_white() : lv_color_black();
    lua_pop(L, 1);
    return color;
}

static const lv_font_t *get_font(const char *name)
{
    if (name && (strcmp(name, "caption_cn") == 0 || strcmp(name, "en_12") == 0 ||
                 strcmp(name, "mono_12") == 0)) return &font_ui_11_500;
    if (name && strcmp(name, "large_cn") == 0) return &font_ui_16_500;
    if (name && strcmp(name, "en_32") == 0) return &font_ui_36_800;
    if (name && strcmp(name, "en_48") == 0) return &font_ui_52_800;
    return &font_ui_16_500;
}

static const lv_font_t *field_font(lua_State *L)
{
    lua_getfield(L, 2, "font");
    const lv_font_t *font = get_font(lua_tostring(L, -1));
    lua_pop(L, 1);
    return font;
}

static lv_obj_t *draw_layer(lua_State *L)
{
    check_stop(L);
    runtime_t *rt = runtime(L);
    if (++rt->objects > DRAW_OBJECT_LIMIT) luaL_error(L, "LightBox frame object limit");
    return s_layers[rt->layer];
}

static int init_display(lua_State *L) { (void)L; return 0; }
static int display_width(lua_State *L) { lua_pushinteger(L, BSP_LCD_H_RES); return 1; }
static int display_height(lua_State *L) { lua_pushinteger(L, BSP_LCD_V_RES); return 1; }

static int clear_display(lua_State *L)
{
    check_stop(L);
    runtime_t *rt = runtime(L);
    lvgl_port_lock();
    rt->layer = s_visible_layer == 0 ? 1 : 0;
    lv_obj_clean(s_layers[rt->layer]);
    rt->epoch++;
    rt->objects = 0;
    rt->bitmap_pixels = 0;
    lvgl_port_unlock();
    return 0;
}

static int flush_display(lua_State *L)
{
    check_stop(L);
    runtime_t *rt = runtime(L);
    lvgl_port_lock();
    if (s_status.foreground && !s_paused) {
        if (s_visible_layer >= 0 && s_visible_layer != rt->layer) {
            lv_obj_add_flag(s_layers[s_visible_layer], LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_remove_flag(s_layers[rt->layer], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_notice, LV_OBJ_FLAG_HIDDEN);
        s_visible_layer = rt->layer;
        if (!s_status.running) {
            s_status.running = true;
            s_status.generation++;
            rt->frame_presented = true;
        }
    }
    lvgl_port_unlock();
    if (rt->frame_presented) {
        rt->frame_presented = false;
        ESP_LOGI("lightbox_lua", "first home frame committed");
    }
    vTaskDelay(1);
    return 0;
}

static int draw_shape(lua_State *L)
{
    int kind = (int)lua_tointeger(L, lua_upvalueindex(1));
    int x = coordinate(L, 2, "x", 0), y = coordinate(L, 2, "y", 0);
    int w = 1, h = 1, radius = 0;
    if (kind == 1) {
        w = coordinate(L, 2, "w", 0);
        h = coordinate(L, 2, "h", 0);
    } else if (kind == 2) {
        radius = coordinate(L, 2, "r", 0);
        if (radius < 0) return 0;
        w = h = radius * 2 + 1;
        x -= radius;
        y -= radius;
    }
    if (w <= 0 || h <= 0) return 0;
    bool fill = kind == 0 || field_bool(L, "fill");
    lv_color_t color = field_color(L);
    lv_obj_t *parent = draw_layer(L);
    lvgl_port_lock();
    lv_obj_t *obj = ui_panel(parent, x, y, w, h, radius, color, color, fill ? 0 : 1);
    if (!fill) lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lvgl_port_unlock();
    return 0;
}

static void free_draw_data(lv_event_t *e)
{
    free(lv_event_get_user_data(e));
}

static int draw_line(lua_State *L)
{
    int x1 = coordinate(L, 2, "x1", 0), y1 = coordinate(L, 2, "y1", 0);
    int x2 = coordinate(L, 2, "x2", 0), y2 = coordinate(L, 2, "y2", 0);
    lv_color_t color = field_color(L);
    lv_obj_t *parent = draw_layer(L);
    lv_point_precise_t *points = malloc(2 * sizeof(*points));
    if (!points) return luaL_error(L, "LightBox line allocation failed");
    int x = x1 < x2 ? x1 : x2, y = y1 < y2 ? y1 : y2;
    points[0] = (lv_point_precise_t){x1 - x, y1 - y};
    points[1] = (lv_point_precise_t){x2 - x, y2 - y};
    lvgl_port_lock();
    lv_obj_t *line = lv_line_create(parent);
    lv_line_set_points(line, points, 2);
    lv_obj_set_pos(line, x, y);
    lv_obj_set_style_line_color(line, color, 0);
    lv_obj_set_style_line_width(line, 1, 0);
    lv_obj_add_event_cb(line, free_draw_data, LV_EVENT_DELETE, points);
    lvgl_port_unlock();
    return 0;
}

static int draw_bitmap(lua_State *L)
{
    int x = coordinate(L, 1, "x", 0), y = coordinate(L, 1, "y", 0);
    int w = coordinate(L, 1, "w", 0), h = coordinate(L, 1, "h", 0);
    if (w <= 0 || h <= 0 || w > BSP_LCD_H_RES || h > BSP_LCD_V_RES) return 0;
    lua_getfield(L, 1, "data");
    size_t length;
    const uint8_t *bits = (const uint8_t *)luaL_checklstring(L, -1, &length);
    size_t stride = (w + 7) / 8;
    if (length < stride * h) return luaL_error(L, "LightBox bitmap data too short");
    lua_getfield(L, 1, "color");
    const char *name = lua_tostring(L, -1);
    lv_color_t color = name && strcmp(name, "white") == 0 ? lv_color_white() : lv_color_black();
    lv_obj_t *parent = draw_layer(L);
    runtime_t *rt = runtime(L);
    uint32_t image_stride = lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_A8);
    size_t bytes = image_stride * h;
    if (rt->bitmap_pixels + bytes > BSP_LCD_H_RES * BSP_LCD_V_RES) return luaL_error(L, "LightBox frame bitmap limit");
    bitmap_t *bitmap = heap_caps_calloc(1, sizeof(*bitmap) + bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!bitmap) return luaL_error(L, "LightBox bitmap allocation failed");
    rt->bitmap_pixels += bytes;
    bitmap->descriptor.header = (lv_image_header_t){ .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8,
                                                     .w = w, .h = h, .stride = image_stride };
    bitmap->descriptor.data_size = bytes;
    bitmap->descriptor.data = bitmap->bytes;
    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col++) {
            if (bits[row * stride + col / 8] & (0x80 >> (col & 7))) bitmap->bytes[row * image_stride + col] = 255;
        }
    }
    lvgl_port_lock();
    lv_obj_t *image = ui_img(parent, &bitmap->descriptor, x, y);
    lv_obj_set_style_image_recolor(image, color, 0);
    lv_obj_set_style_image_recolor_opa(image, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(image, free_draw_data, LV_EVENT_DELETE, bitmap);
    lvgl_port_unlock();
    return 0;
}

static int label_set_text(lua_State *L)
{
    label_t *label = luaL_checkudata(L, 1, "LightBox label");
    size_t size;
    const char *text = luaL_checklstring(L, 2, &size);
    if (size > 1024) return luaL_error(L, "LightBox text limit");
    if (label->epoch != runtime(L)->epoch) return 0;
    lvgl_port_lock();
    lv_label_set_text(label->object, text);
    lvgl_port_unlock();
    return 0;
}

static int label_set_pos(lua_State *L)
{
    label_t *label = luaL_checkudata(L, 1, "LightBox label");
    lua_Integer x = luaL_checkinteger(L, 2), y = luaL_checkinteger(L, 3);
    if (label->epoch != runtime(L)->epoch || x < -2048 || x > 2048 || y < -2048 || y > 2048) return 0;
    lvgl_port_lock();
    lv_obj_set_pos(label->object, (int)x, (int)y);
    lvgl_port_unlock();
    return 0;
}

static int draw_text(lua_State *L)
{
    int x = coordinate(L, 2, "x", 0), y = coordinate(L, 2, "y", 0);
    const lv_font_t *font = field_font(L);
    lv_color_t color = field_color(L);
    lua_getfield(L, 2, "text");
    size_t size;
    const char *text = luaL_optlstring(L, -1, "", &size);
    if (size > 1024) return luaL_error(L, "LightBox text limit");
    lv_obj_t *parent = draw_layer(L);
    bool keep = lua_toboolean(L, lua_upvalueindex(1));
    label_t *label = keep ? lua_newuserdatauv(L, sizeof(*label), 0) : NULL;
    if (label) luaL_setmetatable(L, "LightBox label");
    lvgl_port_lock();
    lv_obj_t *object = ui_label(parent, text, x, y, 0, font, color, LV_TEXT_ALIGN_LEFT);
    if (label) *label = (label_t){object, runtime(L)->epoch};
    lvgl_port_unlock();
    return keep ? 1 : 0;
}

static int text_width(lua_State *L)
{
    size_t size;
    const char *text = luaL_checklstring(L, 1, &size);
    const lv_font_t *font = get_font(luaL_optstring(L, 2, NULL));
    if (size > 1024) return luaL_error(L, "LightBox text limit");
    lvgl_port_lock();
    lv_point_t bounds;
    lv_text_get_size(&bounds, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lvgl_port_unlock();
    lua_pushinteger(L, bounds.x);
    return 1;
}

static int delay_ms(lua_State *L)
{
    lua_Integer remaining = luaL_checkinteger(L, 1);
    if (remaining > 60000) remaining = 60000;
    do {
        check_stop(L);
        unsigned ms = remaining > 25 ? 25 : remaining > 0 ? (unsigned)remaining : 0;
        TickType_t ticks = pdMS_TO_TICKS(ms);
        vTaskDelay(ticks ? ticks : 1);
        remaining -= ms;
    } while (remaining > 0);
    return 0;
}

static int delay_wait(lua_State *L)
{
    lua_Integer ms = luaL_checkinteger(L, 1);
    if (ms > 60000) ms = 60000;
    int64_t deadline = esp_timer_get_time() + (ms > 0 ? ms * 1000 : 0);
    for (;;) {
        check_stop(L);
        lvgl_port_lock();
        bool data = runtime(L)->last_data != s_data_revision;
        bool touch = s_input_count != 0;
        lvgl_port_unlock();
        if (data || touch || esp_timer_get_time() >= deadline) {
            lua_pushstring(L, data ? "appdata" : touch ? "input" : "timeout");
            return 1;
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
    }
}

static int delay_time(lua_State *L)
{
    lua_pushinteger(L, esp_timer_get_time() / 1000);
    return 1;
}

static void table_integer(lua_State *L, const char *name, lua_Integer value)
{
    lua_pushinteger(L, value);
    lua_setfield(L, -2, name);
}

static void push_json(lua_State *L, const cJSON *item)
{
    if (cJSON_IsBool(item)) lua_pushboolean(L, cJSON_IsTrue(item));
    else if (cJSON_IsNumber(item)) {
        double value = item->valuedouble;
        if (value >= -0x1p63 && value < 0x1p63 && value == (double)(int64_t)value) lua_pushinteger(L, (int64_t)value);
        else lua_pushnumber(L, value);
    } else if (cJSON_IsString(item)) lua_pushstring(L, item->valuestring);
    else if (cJSON_IsArray(item) || cJSON_IsObject(item)) {
        lua_newtable(L);
        const cJSON *child;
        int index = 1;
        cJSON_ArrayForEach(child, item) {
            push_json(L, child);
            if (child->string) lua_setfield(L, -2, child->string);
            else lua_rawseti(L, -2, index++);
        }
    } else lua_pushnil(L);
}

static int data_get(lua_State *L)
{
    runtime_t *rt = runtime(L);
    lvgl_port_lock();
    char *json = s_data ? strdup(s_data) : NULL;
    rt->last_data = s_data_revision;
    lvgl_port_unlock();
    cJSON_Delete(rt->decoded);
    rt->decoded = json ? cJSON_ParseWithOpts(json, NULL, true) : NULL;
    free(json);
    if (!lua_checkstack(L, 32)) return luaL_error(L, "LightBox data stack limit");
    push_json(L, rt->decoded);
    cJSON_Delete(rt->decoded);
    rt->decoded = NULL;
    return 1;
}

static int data_updated(lua_State *L)
{
    lvgl_port_lock();
    bool updated = runtime(L)->last_data != s_data_revision;
    lvgl_port_unlock();
    lua_pushboolean(L, updated);
    return 1;
}

static int data_report(lua_State *L)
{
    check_stop(L);
    size_t type_len, json_len;
    const char *type = luaL_checklstring(L, 1, &type_len);
    const char *json = luaL_checklstring(L, 2, &json_len);
    bool accepted = false;
    lvgl_port_lock();
    size_t key_len = strlen(s_app_key);
    if (key_len && type_len == key_len + 3 && type_len < sizeof(s_op_type) &&
        json_len < sizeof(s_op_json) && !s_op_type[0] && !memchr(json, 0, json_len) &&
        memcmp(type, s_app_key, key_len) == 0 && memcmp(type + key_len, "_op", 3) == 0) {
        strlcpy(s_op_type, type, sizeof(s_op_type));
        strlcpy(s_op_json, json, sizeof(s_op_json));
        accepted = true;
    }
    lvgl_port_unlock();
    lua_pushboolean(L, accepted);
    return 1;
}

static int device_now(lua_State *L)
{
    time_t now = time(NULL);
    struct tm local;
    if (now < 1700000000 || !localtime_r(&now, &local)) { lua_pushnil(L); return 1; }
    lua_newtable(L);
    table_integer(L, "year", local.tm_year + 1900);
    table_integer(L, "month", local.tm_mon + 1);
    table_integer(L, "day", local.tm_mday);
    table_integer(L, "hour", local.tm_hour);
    table_integer(L, "min", local.tm_min);
    table_integer(L, "sec", local.tm_sec);
    table_integer(L, "weekday", local.tm_wday);
    table_integer(L, "yday", local.tm_yday + 1);
    table_integer(L, "unix", now);
    return 1;
}

static int device_info(lua_State *L)
{
    lua_newtable(L);
    lua_pushboolean(L, app_wifi_is_connected());
    lua_setfield(L, -2, "wifi_connected");
    lua_pushliteral(L, "esp32s3");
    lua_setfield(L, -2, "chip");
    table_integer(L, "free_heap_kb", heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024);
    return 1;
}

static int input_on(lua_State *L)
{
    const char *name = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    lua_pushvalue(L, 3);
    lua_setfield(L, lua_upvalueindex(1), name);
    return 0;
}

static int input_off(lua_State *L)
{
    if (!lua_isnoneornil(L, 2)) {
        const char *name = luaL_checkstring(L, 2);
        lua_pushnil(L);
        lua_setfield(L, lua_upvalueindex(1), name);
    } else {
        lua_pushnil(L);
        while (lua_next(L, lua_upvalueindex(1))) {
            lua_pop(L, 1);
            lua_pushvalue(L, -1);
            lua_pushnil(L);
            lua_rawset(L, lua_upvalueindex(1));
        }
    }
    return 0;
}

static int input_poll(lua_State *L)
{
    for (unsigned i = 0; i < INPUT_CAP; i++) {
        lvgl_port_lock();
        if (s_input_count == 0) { lvgl_port_unlock(); break; }
        input_t event = s_input[s_input_head];
        s_input_head = (s_input_head + 1) % INPUT_CAP;
        s_input_count--;
        lvgl_port_unlock();
        if (event.button && strcmp(event.button, "esc") == 0 && !runtime(L)->intercept_esc) {
            if (strcmp(event.name, "single_click") == 0) {
                lvgl_port_lock();
                ui_nav_to_async(1);
                lvgl_port_unlock();
            }
            continue;
        }
        lua_getfield(L, LUA_REGISTRYINDEX, event.button ? "LightBox buttons" : "LightBox touch");
        lua_getfield(L, -1, event.button ? event.button : event.name);
        if (!lua_isfunction(L, -1)) { lua_pop(L, 2); continue; }
        if (event.button) lua_pushstring(L, event.name);
        else {
            lua_newtable(L);
            table_integer(L, "x", event.x);
            table_integer(L, "y", event.y);
            if (strcmp(event.name, "long_press") == 0 || strcmp(event.name, "swipe") == 0) table_integer(L, "ms", event.ms);
            if (strcmp(event.name, "swipe") == 0) {
                int dx = event.x2 - event.x, dy = event.y2 - event.y;
                table_integer(L, "x2", event.x2);
                table_integer(L, "y2", event.y2);
                lua_pushstring(L, abs(dx) >= abs(dy) ? (dx < 0 ? "left" : "right") : (dy < 0 ? "up" : "down"));
                lua_setfield(L, -2, "dir");
            }
        }
        lua_call(L, 1, 0);
        lua_pop(L, 1);
    }
    return 0;
}

static int intercept_esc(lua_State *L) { runtime(L)->intercept_esc = lua_toboolean(L, 1); return 0; }
static int button_keys(lua_State *L) { lua_newtable(L); return 1; }
static int touch_available(lua_State *L) { lua_pushboolean(L, true); return 1; }
static int return_nil(lua_State *L) { lua_pushnil(L); return 1; }

static void set_closure(lua_State *L, const char *name, lua_CFunction cb, int mode)
{
    lua_pushinteger(L, mode);
    lua_pushcclosure(L, cb, 1);
    lua_setfield(L, -2, name);
}

static void register_input(lua_State *L, const char *name, const char *registry_key, const luaL_Reg *api)
{
    lua_newtable(L);
    luaL_setfuncs(L, api, 0);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_setfield(L, LUA_REGISTRYINDEX, registry_key);
    lua_pushvalue(L, -1);
    lua_pushcclosure(L, input_on, 1);
    lua_setfield(L, -3, "on");
    lua_pushcclosure(L, input_off, 1);
    lua_setfield(L, -2, "off");
    lua_setfield(L, -2, name);
}

static int require_module(lua_State *L)
{
    const char *name = luaL_checkstring(L, 1);
    lua_getfield(L, lua_upvalueindex(1), name);
    if (lua_isnil(L, -1)) return luaL_error(L, "LightBox module '%s' unavailable", name);
    return 1;
}

static int open_sandbox(lua_State *L)
{
    static const luaL_Reg display[] = {
        {"init", init_display}, {"clear", clear_display}, {"flush", flush_display},
        {"width", display_width}, {"height", display_height}, {"line", draw_line},
        {"bitmap", draw_bitmap}, {"text_width", text_width}, {NULL, NULL},
    };
    static const luaL_Reg labels[] = {{"set_text", label_set_text}, {"set_pos", label_set_pos}, {NULL, NULL}};
    static const luaL_Reg buttons[] = {
        {"keys", button_keys}, {"intercept_esc", intercept_esc}, {"lock_ui", init_display},
        {"poll", input_poll}, {NULL, NULL},
    };
    static const luaL_Reg touch[] = {{"available", touch_available}, {"poll", input_poll}, {NULL, NULL}};
    static const luaL_Reg delay[] = {{"ms", delay_ms}, {"wait", delay_wait}, {"time_ms", delay_time}, {NULL, NULL}};
    static const luaL_Reg data[] = {{"get", data_get}, {"updated", data_updated}, {"report", data_report}, {NULL, NULL}};
    static const luaL_Reg device[] = {{"now", device_now}, {"info", device_info}, {"weather", return_nil}, {NULL, NULL}};
    static const char *const removed[] = {"load", "loadfile", "dofile", "loadstring", "collectgarbage", "print", "warn", "setmetatable", "getmetatable"};
    luaL_requiref(L, "_G", luaopen_base, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(L, 4);
    for (size_t i = 0; i < sizeof(removed) / sizeof(removed[0]); i++) {
        lua_pushnil(L);
        lua_setglobal(L, removed[i]);
    }
    luaL_newmetatable(L, "LightBox label");
    luaL_newlib(L, labels);
    lua_setfield(L, -2, "__index");
    lua_pop(L, 1);

    lua_newtable(L);
    luaL_newlib(L, display);
    table_integer(L, "WIDTH", 300);
    table_integer(L, "HEIGHT", 400);
    set_closure(L, "point", draw_shape, 0);
    set_closure(L, "rect", draw_shape, 1);
    set_closure(L, "circle", draw_shape, 2);
    set_closure(L, "text", draw_text, 0);
    set_closure(L, "label", draw_text, 1);
    lua_setfield(L, -2, "lvgl");
    luaL_newlib(L, delay);
    lua_setfield(L, -2, "delay");
    luaL_newlib(L, data);
    lua_setfield(L, -2, "appdata");
    luaL_newlib(L, device);
    lua_setfield(L, -2, "device");
    register_input(L, "button", "LightBox buttons", buttons);
    register_input(L, "touch", "LightBox touch", touch);
    lua_pushcclosure(L, require_module, 1);
    lua_setglobal(L, "require");
    lua_gc(L, LUA_GCINC);
    lua_newthread(L);
    return 1;
}

static void start_script_locked(void);

static void run_script(void *arg)
{
    runtime_t *rt = arg;
    char error[sizeof(s_status.error)] = "";
    lua_State *L = lua_newstate(lua_alloc, rt, esp_random());
    if (L) {
        lua_pushcfunction(L, open_sandbox);
        int result = lua_pcall(L, 0, 1, 0);
        lua_State *thread = NULL;
        if (result == LUA_OK) {
            thread = lua_tothread(L, -1);
            result = luaL_loadbufferx(thread, rt->source, rt->size, "@main.lua", "t");
        }
        if (result == LUA_OK) {
            int nresults;
            lua_sethook(thread, instruction_hook, LUA_MASKCOUNT, 100);
            result = lua_resume(thread, NULL, 0, &nresults);
        }
        if (!atomic_load(&s_stop)) {
            const char *reason = result == LUA_OK ? "LightBox script exited" : lua_tostring(thread ? thread : L, -1);
            strlcpy(error, reason ? reason : "LightBox script failed", sizeof(error));
        }
        lua_close(L);
    } else strlcpy(error, "LightBox Lua allocation failed", sizeof(error));
    cJSON_Delete(rt->decoded);
    free(rt->source);
    free(rt);

    lvgl_port_lock();
    s_task = NULL;
    s_input_count = 0;
    s_visible_layer = -1;
    for (unsigned i = 0; i < 2; i++) {
        lv_obj_add_flag(s_layers[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_clean(s_layers[i]);
    }
    s_status.running = false;
    if (error[0]) {
        ESP_LOGW("lightbox_lua", "%s", error);
        strlcpy(s_status.error, error, sizeof(s_status.error));
        lv_label_set_text(s_notice, error);
        lv_obj_remove_flag(s_notice, LV_OBJ_FLAG_HIDDEN);
    }
    s_status.generation++;
    if (s_restart) start_script_locked();
    lvgl_port_unlock();
    vTaskDeleteWithCaps(NULL);
}

static void start_script_locked(void)
{
    if (!s_screen || !s_status.foreground || s_paused) return;
    if (s_task) {
        s_restart = true;
        atomic_store(&s_stop, true);
        xTaskNotifyGive(s_task);
        return;
    }
    s_restart = false;
    s_status.error[0] = 0;
    lv_obj_remove_flag(s_notice, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_notice, s_script ? "LightBox…" : "LightBox\n请在云端控制台应用首页");
    if (!s_script) return;
    runtime_t *rt = calloc(1, sizeof(*rt));
    char *copy = heap_caps_malloc(s_script_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (rt && copy) {
        memcpy(copy, s_script, s_script_size);
        rt->source = copy;
        rt->size = s_script_size;
        rt->last_data = s_data ? s_data_revision - 1 : s_data_revision;
        atomic_store(&s_stop, false);
        if (xTaskCreatePinnedToCoreWithCaps(run_script, "lightbox_lua", 12288, rt, 2, &s_task,
                                         tskNO_AFFINITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
            s_status.launch++;
            return;
        }
    }
    free(copy);
    free(rt);
    strlcpy(s_status.error, "LightBox Lua task unavailable", sizeof(s_status.error));
    s_status.generation++;
    lv_label_set_text(s_notice, s_status.error);
}

static void screen_event(lv_event_t *e)
{
    bool loaded = lv_event_get_code(e) == LV_EVENT_SCREEN_LOADED;
    s_status.foreground = loaded;
    s_status.generation++;
    if (loaded) start_script_locked();
    else {
        s_restart = false;
        atomic_store(&s_stop, true);
    }
}

static void exit_screen(lv_event_t *e)
{
    (void)e;
    ui_nav_to_async(1);
}

static void classify_touch(int x, int y, int x2, int y2, int ms)
{
    const char *name = abs(x2 - x) > 8 || abs(y2 - y) > 8 ? "swipe" : ms >= 500 ? "long_press" : "tap";
    queue_input((input_t){ .name = name, .x = x, .y = y, .x2 = x2, .y2 = y2, .ms = ms });
}

static void local_touch(lv_event_t *e)
{
    static lv_point_t start, previous;
    static uint32_t started;
    static bool down;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t point;
    lv_indev_get_point(indev, &point);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        started = lv_tick_get();
        start = previous = point;
        down = true;
        queue_input((input_t){ .name = "down", .x = point.x, .y = point.y });
    } else if (down && code == LV_EVENT_PRESSING && (point.x != previous.x || point.y != previous.y)) {
        previous = point;
        queue_input((input_t){ .name = "move", .x = point.x, .y = point.y });
    } else if (down && (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST)) {
        down = false;
        queue_input((input_t){ .name = "up", .x = previous.x, .y = previous.y });
        classify_touch(start.x, start.y, previous.x, previous.y, lv_tick_elaps(started));
    }
}

lv_obj_t *lightbox_lua_screen_create(void)
{
    s_screen = lv_obj_create(NULL);
    ui_screen_base(s_screen);
    lv_obj_set_style_bg_color(s_screen, lv_color_white(), 0);
    for (unsigned i = 0; i < 2; i++) {
        s_layers[i] = lv_obj_create(s_screen);
        lv_obj_remove_style_all(s_layers[i]);
        lv_obj_set_size(s_layers[i], BSP_LCD_H_RES, BSP_LCD_V_RES);
        lv_obj_remove_flag(s_layers[i], LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_layers[i], LV_OBJ_FLAG_HIDDEN);
    }
    s_notice = ui_label(s_screen, "", 28, 125, BSP_LCD_H_RES - 56, &font_ui_16_500, lv_color_black(), LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(s_notice, LV_LABEL_LONG_WRAP);
    lv_obj_t *touch = ui_hotzone(s_screen, 0, 0, BSP_LCD_H_RES, BSP_LCD_V_RES, NULL, NULL);
    lv_obj_remove_flag(touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(touch, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(touch, local_touch, LV_EVENT_ALL, NULL);
    s_return = ui_hotzone(s_screen, 0, 0, 36, 32, exit_screen, NULL);
    lv_obj_remove_flag(s_return, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(s_return, LV_OPA_70, 0);
    lv_obj_set_style_bg_color(s_return, lv_color_white(), 0);
    lv_obj_t *arrow = ui_label(s_return, LV_SYMBOL_LEFT, 8, 5, 22, LV_FONT_DEFAULT, lv_color_black(), LV_TEXT_ALIGN_CENTER);
    lv_obj_remove_flag(arrow, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_screen, screen_event, LV_EVENT_SCREEN_LOADED, NULL);
    lv_obj_add_event_cb(s_screen, screen_event, LV_EVENT_SCREEN_UNLOADED, NULL);
    return s_screen;
}

void lightbox_lua_set_script(const char *script, size_t size)
{
    lvgl_port_lock();
    s_script = script;
    s_script_size = size;
    start_script_locked();
    lvgl_port_unlock();
}

bool lightbox_lua_set_data(const char *json)
{
    char *copy = NULL;
    if (json && strlen(json) <= DATA_LIMIT) {
        size_t size = strlen(json) + 1;
        copy = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!copy) return false;
        memcpy(copy, json, size);
    }
    lvgl_port_lock();
    free(s_data);
    s_data = copy;
    s_data_revision++;
    if (s_task) xTaskNotifyGive(s_task);
    lvgl_port_unlock();
    return true;
}

void lightbox_lua_set_app_key(const char *key)
{
    lvgl_port_lock();
    strlcpy(s_app_key, key ? key : "", sizeof(s_app_key));
    s_op_type[0] = 0;
    lvgl_port_unlock();
}

bool lightbox_lua_take_op(char *type, size_t type_size, char *json, size_t json_size)
{
    lvgl_port_lock();
    bool available = s_op_type[0] != 0;
    if (available) {
        strlcpy(type, s_op_type, type_size);
        strlcpy(json, s_op_json, json_size);
        s_op_type[0] = 0;
    }
    lvgl_port_unlock();
    return available;
}

void lightbox_lua_status(lightbox_lua_status_t *status)
{
    lvgl_port_lock();
    *status = s_status;
    lvgl_port_unlock();
}

void lightbox_lua_set_paused(bool paused)
{
    lvgl_port_lock();
    bool changed = s_paused != paused;
    s_paused = paused;
    if (changed && paused) {
        s_restart = false;
        atomic_store(&s_stop, true);
    } else if (changed) {
        start_script_locked();
    }
    lvgl_port_unlock();
}

void lightbox_lua_touch(const char *gesture, int x, int y, int x2, int y2, int ms)
{
    lvgl_port_lock();
    queue_input((input_t){ .name = "down", .x = x, .y = y });
    if (strcmp(gesture, "swipe") == 0) queue_input((input_t){ .name = "move", .x = x2, .y = y2 });
    queue_input((input_t){ .name = "up", .x = x2, .y = y2 });
    classify_touch(x, y, x2, y2, ms);
    lvgl_port_unlock();
}

void lightbox_lua_button(const char *key, bool long_press)
{
    static const char *const keys[] = {"up", "down", "left", "right", "ok", "esc"};
    const char *name = NULL;
    if (strcmp(key, "back") == 0) key = "esc";
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) if (strcmp(key, keys[i]) == 0) name = keys[i];
    if (!name) return;
    lvgl_port_lock();
    queue_input((input_t){ .name = "press_down", .button = name });
    if (!long_press) {
        bool direction = strcmp(name, "ok") != 0 && strcmp(name, "esc") != 0;
        if (direction) queue_input((input_t){ .name = "single_click", .button = name });
        queue_input((input_t){ .name = "press_up", .button = name });
        if (!direction) queue_input((input_t){ .name = "single_click", .button = name });
    }
    lvgl_port_unlock();
}
