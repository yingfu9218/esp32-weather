/**
 * @file lv_assert_handler.h
 *
 * LVGL 断言处理器。由 sdkconfig 的
 *   CONFIG_LV_ASSERT_HANDLER_INCLUDE="../../../../lv_assert_handler.h"
 * 指定，被 third_party/lvgl/src/misc/lv_assert.h 包含（路径相对该文件所在目录，
 * 逐级上溯 misc→src→lvgl→third_party 正好落到项目根）。
 *
 * 注意 sdkconfig 里 CONFIG_LV_CONF_SKIP=y，固件构建**不读** lv_conf.h，LVGL 的
 * 配置全部来自 Kconfig。所以改 lv_conf.h 里的 LV_ASSERT_HANDLER 对固件无效，
 * 只有这个文件说了算（lv_conf.h 那份只服务 SDL2 模拟器）。
 *
 * 为什么必须覆盖掉默认的 while(1)：
 * 断言失败点几乎都在 lv_timer_handler() 内部，而 lvgl_task 是持着
 * lvgl_port_lock() 的递归互斥锁调用它的（见 src/lvgl_port.c）。就地死循环 =
 * 锁永不释放 = 全部调 lvgl_port_lock 的模块连锁堵死。表现为屏幕不刷新、
 * powersave 的 exit_low_power 再也跑不到（面板保持关闭）、按键也拿不到锁，
 * 也就是"黑屏且完全无响应、必须断电"。
 *
 * 改成 abort()：走 ESP-IDF panic handler 打印 backtrace，再按
 * CONFIG_ESP_SYSTEM_PANIC_* 策略重启。故障从"永久变砖"降级为"重启一次"，
 * 而且串口上留下能定位的现场。
 */

#ifndef LV_ASSERT_HANDLER_H
#define LV_ASSERT_HANDLER_H

#include <stdlib.h>   /* abort() */

#ifdef ESP_PLATFORM
#include "esp_rom_sys.h"

/* sdkconfig 里 LV_USE_LOG 是关的，断言宏里的 LV_LOG_ERROR 全部编译为空——不自己
 * 打这一行的话，串口上只会看到一个没有来由的 panic backtrace，分不出是 LVGL
 * 断言还是别的崩溃。esp_rom_printf 不依赖堆和 esp_log，断言现场用它最安全。*/
#undef LV_ASSERT_HANDLER
#define LV_ASSERT_HANDLER                                                  \
    do {                                                                   \
        esp_rom_printf("LVGL assert at %s:%d\n", __FILE__, __LINE__);      \
        abort();                                                           \
    } while(0);

#else /* 模拟器等非 ESP 平台 */

#undef LV_ASSERT_HANDLER
#define LV_ASSERT_HANDLER abort();

#endif /* ESP_PLATFORM */

#endif /* LV_ASSERT_HANDLER_H */
