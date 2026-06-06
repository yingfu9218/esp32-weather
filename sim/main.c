#include "lvgl.h"
#include "ui/ui.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void write_ppm(const char *path, lv_draw_buf_t *snap) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int w = snap->header.w, h = snap->header.h;
    uint32_t stride = snap->header.stride;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = 0; y < h; y++) {
        const uint8_t *row = snap->data + (size_t)y * stride;
        for (int x = 0; x < w; x++) {
            /* lv_snapshot RGB888 buffer is stored B,G,R in memory; emit R,G,B */
            uint8_t b = row[x*3+0], g = row[x*3+1], r = row[x*3+2];
            fputc(r, f); fputc(g, f); fputc(b, f);
        }
    }
    fclose(f);
}

int main(int argc, char **argv) {
    lv_init();
    lv_tick_set_cb((lv_tick_get_cb_t)SDL_GetTicks);
    lv_sdl_window_create(480, 320);
    lv_sdl_mouse_create();
    lv_indev_t *keyboard = lv_sdl_keyboard_create();
    lv_group_t *input_group = lv_group_create();
    lv_group_set_default(input_group);
    lv_indev_set_group(keyboard, input_group);
    ui_init();

    if (argc >= 4 && strcmp(argv[1], "--shoot") == 0) {
        int page = atoi(argv[2]);
        const char *out = argv[3];
        lv_obj_t *scr = ui_screen_get(page);
        lv_screen_load(scr);
        lv_timer_handler();                 /* render a frame */
        lv_draw_buf_t *snap = lv_snapshot_take(scr, LV_COLOR_FORMAT_RGB888);
        if (snap) { write_ppm(out, snap); lv_draw_buf_destroy(snap); }
        return snap ? 0 : 1;
    }

    lv_screen_load(ui_screen_get(1));

    while (1) {
        uint32_t idle = lv_timer_handler();
        SDL_Delay(idle > 5 ? 5 : idle);
    }
    return 0;
}
