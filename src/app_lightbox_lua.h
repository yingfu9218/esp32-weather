#ifndef APP_LIGHTBOX_LUA_H
#define APP_LIGHTBOX_LUA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lvgl.h"

typedef struct {
    unsigned generation;
    unsigned launch;
    bool foreground;
    bool running;
    char error[256];
} lightbox_lua_status_t;

lv_obj_t *lightbox_lua_screen_create(void);
void lightbox_lua_set_script(const char *script, size_t size);
bool lightbox_lua_set_data(const char *json);
void lightbox_lua_status(lightbox_lua_status_t *status);
void lightbox_lua_touch(const char *gesture, int x, int y, int x2, int y2, int ms);
void lightbox_lua_button(const char *key, bool long_press);
void lightbox_lua_set_paused(bool paused);

// 由同步任务提取 Lua 提交的操作；不持有 LVGL 锁发送 MQTT。
bool lightbox_lua_take_op(char *type, size_t type_size, char *json, size_t json_size);
void lightbox_lua_set_app_key(const char *key);

#endif
