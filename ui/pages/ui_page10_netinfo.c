#include "ui_page10_netinfo.h"

#include <stdint.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static lv_obj_t *v[5];

void ui_netinfo_update(netinfo_t *d) {
    lv_label_set_text(v[0], d->wifi_name);
    lv_label_set_text(v[1], d->ip);
    lv_label_set_text(v[2], d->gateway);
    lv_label_set_text(v[3], d->netmask);
    lv_label_set_text(v[4], d->dns);
}

lv_obj_t *ui_page10_netinfo_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_img(s, &static_page_10, 0, 0);
    ui_img_size(s, &icon_back, 18, 14, 36, 40);
    ui_label(s, "网络信息", 190, 24, 120, &font_ui_20_800, C_TXT, LV_TEXT_ALIGN_CENTER);
    const char *keys[5] = {"WiFi 名称", "IP 地址", "网关", "子网掩码", "DNS"};
    int y[5] = {75, 124, 173, 222, 271};
    for (int i = 0; i < 5; i++) {
        ui_label(s, keys[i], 32, y[i], 110, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
        v[i] = ui_label(s, "", 312, y[i], 130, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    }
    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)10);
    netinfo_t demo = {"MyHome_5G", "192.168.1.100", "192.168.1.1", "255.255.255.0", "192.168.1.1"};
    ui_netinfo_update(&demo);
    return s;
}
