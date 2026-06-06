#include "lvgl.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    lv_init();
    lv_tick_set_cb((lv_tick_get_cb_t)SDL_GetTicks);
    lv_display_t *disp = lv_sdl_window_create(480, 320);
    (void)disp;
    lv_sdl_mouse_create();
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x010814), 0);
    while (1) {
        uint32_t idle = lv_timer_handler();
        SDL_Delay(idle > 5 ? 5 : idle);
    }
    return 0;
}
