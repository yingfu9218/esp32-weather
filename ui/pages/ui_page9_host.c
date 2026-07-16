#include "ui_page9_host.h"

#include <stdint.h>
#include <stdio.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static lv_obj_t *a_cpu, *a_mem, *a_disk, *l_cpu, *l_mem, *l_disk;
static lv_obj_t *l_cpus, *l_mems, *l_disks, *l_up, *l_down, *l_uptime;

static lv_obj_t *ring(lv_obj_t *p, int x, int y, uint32_t col) {
    lv_obj_t *a = lv_arc_create(p);
    lv_obj_set_pos(a, x, y);
    lv_obj_set_size(a, 70, 70);
    lv_arc_set_rotation(a, 270);
    lv_arc_set_bg_angles(a, 0, 360);
    lv_arc_set_range(a, 0, 100);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(a, 6, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(0x193653), LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, 6, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_hex(col), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(a, 0, LV_PART_KNOB);
    return a;
}

void ui_host_update(host_monitor_t *d) {
    char b[16];
    lv_arc_set_value(a_cpu, d->cpu_pct);
    snprintf(b, sizeof b, "%d%%", d->cpu_pct);
    lv_label_set_text(l_cpu, b);
    lv_arc_set_value(a_mem, d->mem_pct);
    snprintf(b, sizeof b, "%d%%", d->mem_pct);
    lv_label_set_text(l_mem, b);
    lv_arc_set_value(a_disk, d->disk_pct);
    snprintf(b, sizeof b, "%d%%", d->disk_pct);
    lv_label_set_text(l_disk, b);
    lv_label_set_text(l_cpus, d->cpu_sub);
    lv_label_set_text(l_mems, d->mem_sub);
    lv_label_set_text(l_disks, d->disk_sub);
    lv_label_set_text(l_up, d->up_speed);
    lv_label_set_text(l_down, d->down_speed);
    lv_label_set_text(l_uptime, d->uptime);
}

static void host_screen_event_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCREEN_LOADED) ui_host_active_notify(true);
    else if (code == LV_EVENT_SCREEN_UNLOADED) ui_host_active_notify(false);
}

static void host_refresh_cb(lv_event_t *e) {
    (void)e;
    ui_host_active_notify(true);
}

lv_obj_t *ui_page9_host_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_img(s, &static_page_9, 0, 0);
    ui_img_size(s, &icon_back, 18, 14, 36, 40);
    ui_img_size(s, &icon_refresh, 438, 14, 30, 30);
    ui_label(s, "主机监控", 190, 24, 120, &font_ui_20_800, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "CPU", 66, 78, 50, &font_ui_15_500, C_TXT, LV_TEXT_ALIGN_CENTER);
    a_cpu = ring(s, 56, 114, 0x2E9BFF);
    l_cpu = ui_label(s, "", 68, 146, 48, &font_ui_16_600, C_TXT, LV_TEXT_ALIGN_CENTER);
    l_cpus = ui_label(s, "", 58, 212, 68, &font_ui_13_500, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "内存", 172, 78, 50, &font_ui_15_500, C_TXT, LV_TEXT_ALIGN_CENTER);
    a_mem = ring(s, 162, 114, 0x27DAC6);
    l_mem = ui_label(s, "", 174, 146, 48, &font_ui_16_600, C_TXT, LV_TEXT_ALIGN_CENTER);
    l_mems = ui_label(s, "", 164, 212, 68, &font_ui_13_500, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "磁盘", 278, 78, 50, &font_ui_15_500, C_TXT, LV_TEXT_ALIGN_CENTER);
    a_disk = ring(s, 268, 114, 0x2E7DFF);
    l_disk = ui_label(s, "", 280, 146, 48, &font_ui_16_600, C_TXT, LV_TEXT_ALIGN_CENTER);
    l_disks = ui_label(s, "", 270, 212, 68, &font_ui_13_500, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "网络", 352, 78, 50, &font_ui_15_500, C_TXT, LV_TEXT_ALIGN_CENTER);
    l_up = ui_label(s, "", 344, 126, 95, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_down = ui_label(s, "", 344, 184, 95, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_uptime = ui_label(s, "", 146, 284, 220, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)9);
    ui_hotzone(s, 434, 10, 40, 40, host_refresh_cb, NULL);
    lv_obj_add_event_cb(s, host_screen_event_cb, LV_EVENT_SCREEN_LOADED, NULL);
    lv_obj_add_event_cb(s, host_screen_event_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
    host_monitor_t initial = {0, "-- GHz", 0, "-- / -- GB", 0, "-- / -- GB",
                              "↑ 0.0 Mbps", "↓ 0.0 Mbps", "运行时间：--"};
    ui_host_update(&initial);
    return s;
}
