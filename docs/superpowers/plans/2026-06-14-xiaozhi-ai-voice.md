# 小智 AI 语音对话对接 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 让 `ui_page12_xiaozhi_ai` 成为可用的小智语音助手：按住麦克风图标/IO1 录音→Opus 流式上传本机 xiaozhi-esp32-server→显示识别与回复文本→喇叭播放 TTS。

**Architecture:** UI 层（`ui/`）平台无关、模拟器可独立验证动画与聊天；固件层（`src/`）三个新模块 `bsp_audio`(双 I2S 驱动) → `app_opus`(编解码) → `app_xiaozhi`(OTA 激活 + WebSocket 协议状态机)，通过 `ui_data.h` 的 setter + 注册回调与页面解耦。

**Tech Stack:** ESP-IDF 5.x（PlatformIO）、LVGL v9、`driver/i2s_std`、托管组件 `78/esp-opus` 与 `espressif/esp_websocket_client`、cJSON（IDF 自带 `json`）、NVS。设计依据见 `docs/superpowers/specs/2026-06-14-xiaozhi-ai-voice-design.md` 与 `原理图分析记录v2.md`。

---

## 测试方式说明（本仓库无单元测试框架）

- **固件编译**：`pio run`（在 `/Users/yingfu/test/esp32-weather` 下；当前工作树根 `CMakeLists.txt` 已是 ESP-IDF 工程）。
- **真机运行**：`pio run -t upload && pio device monitor -b 115200`，按计划观察串口日志/屏幕/声音。需要你插板子并操作（按键、说话）。
- **模拟器（仅 UI 任务）**：先用 `git show HEAD:CMakeLists.txt > /tmp/sim_cmake` 思路恢复 sim 工程（见 CLAUDE.md「Two build systems」与记忆 `sim-build-broken-at-head`），`cmake -B build && cmake --build build -j`，`./build/weather_sim` 交互或 `--shoot 12 out.ppm` 截图回归。
- 含"🔌 真机"标记的步骤需要硬件在场；含"🖥 模拟器"的可在 PC 验证；其余为纯编译验证。

---

## 文件结构

| 文件 | 职责 | 动作 |
|---|---|---|
| `src/idf_component.yml` | 声明 esp-opus / esp_websocket_client 依赖 | 改 |
| `src/CMakeLists.txt` | 注册新源文件 + REQUIRES | 改 |
| `src/app_config.h/.c` | 新增 `xiaozhi_ota_url` 字段 + `client_id` 持久化 | 改 |
| `src/web/bg.html` | web 配置表单新增 OTA 地址输入 | 改 |
| `src/app_httpd.c` | `/api/config` GET/POST 增加 `xiaozhiOtaUrl` | 改 |
| `ui/ui_data.h` | 小智状态枚举 + 新 setter 声明 | 改 |
| `ui/pages/ui_page12_xiaozhi_ai.c` | 按压事件、四态动画、实时聊天、模拟器 demo 回退 | 改（大改） |
| `src/bsp_audio.h/.c` | 双 I2S：麦克风 RX / 功放 TX / 使能控制 | 建 |
| `src/app_opus.h/.c` | Opus 编码器/解码器封装 | 建 |
| `src/app_xiaozhi.h/.c` | OTA 激活 + WebSocket + 协议状态机 + 会话控制 | 建 |
| `src/app_button.c` | 新增 IO1 全局按住说话 | 改 |
| `src/main.c` | 初始化新模块 | 改 |

---

## Phase A — 依赖与配置脚手架

### Task 1: 添加托管组件依赖

**Files:**
- Modify: `src/idf_component.yml`
- Modify: `src/CMakeLists.txt:41-57`

- [ ] **Step 1: 改写 `src/idf_component.yml`**

```yaml
dependencies:
  espressif/esp_lcd_st7796: "^1.4.0"
  espressif/esp_websocket_client: "^1.2.0"
  78/esp-opus: "^1.0.5"
  idf:
    version: ">=5.0"
```

- [ ] **Step 2: 在 `src/CMakeLists.txt` 的 `PRIV_REQUIRES` 末尾（`lvgl` 前一行，第 56 行附近）追加两行**

```cmake
        nvs_flash
        esp_websocket_client
        esp-opus
        lvgl
```

- [ ] **Step 3: 编译，确认组件下载成功**

Run: `pio run`
Expected: 首次会拉取 `esp_websocket_client` 与 `esp-opus`，构建成功（暂未用到，仅验证依赖可解析）。若 `78/esp-opus` 解析失败，备选 `esphome/micro-opus`（同为 libopus API，`opus.h`）。

- [ ] **Step 4: Commit**

```bash
git add src/idf_component.yml src/CMakeLists.txt
git commit -m "build: add esp_websocket_client and esp-opus dependencies"
```

---

### Task 2: app_config 增加 OTA 地址与 client_id

**Files:**
- Modify: `src/app_config.h:6-12`
- Modify: `src/app_config.c`

- [ ] **Step 1: `src/app_config.h` 的 `app_config_t` 增加字段**

在 `char host_ip[128];` 后加一行：
```c
    char xiaozhi_ota_url[128];
```

- [ ] **Step 2: `src/app_config.h` 末尾（`#endif` 前）增加声明**

```c
// 读取设备 client-id（UUID）；不存在则生成并持久化。buf 至少 37 字节。
esp_err_t app_config_get_client_id(char *buf, size_t len);
```

- [ ] **Step 3: `src/app_config.c` 增加 NVS 键宏（第 17 行 `K_HOST_IP` 下）**

```c
#define K_XZ_OTA  "xz_ota"
#define K_CLIENTID "client_id"
```

- [ ] **Step 4: `app_config_load()` 增加加载（第 67 行 `load_str(h, K_HOST_IP, ...)` 下）**

```c
    load_str(h, K_XZ_OTA, out->xiaozhi_ota_url, sizeof(out->xiaozhi_ota_url));
```

- [ ] **Step 5: `app_config_save()` 增加保存（第 89 行 `nvs_set_str(h, K_HOST_IP, ...)` 那条链后插入）**

把第 89 行
```c
    if (err == ESP_OK) err = nvs_set_str(h, K_HOST_IP, in->host_ip);
```
改为
```c
    if (err == ESP_OK) err = nvs_set_str(h, K_HOST_IP, in->host_ip);
    if (err == ESP_OK) err = nvs_set_str(h, K_XZ_OTA, in->xiaozhi_ota_url);
```

- [ ] **Step 6: `src/app_config.c` 末尾追加 `app_config_get_client_id` 实现**

```c
esp_err_t app_config_get_client_id(char *buf, size_t len)
{
    if (!buf || len < 37) return ESP_ERR_INVALID_ARG;
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");
    nvs_handle_t h = 0;
    ESP_RETURN_ON_ERROR(nvs_open(CFG_NS, NVS_READWRITE, &h), TAG, "open");

    size_t l = len;
    esp_err_t err = nvs_get_str(h, K_CLIENTID, buf, &l);
    if (err == ESP_OK) { nvs_close(h); return ESP_OK; }

    uint8_t r[16];
    esp_fill_random(r, sizeof(r));           // 需要 #include "esp_random.h"
    r[6] = (r[6] & 0x0F) | 0x40;             // version 4
    r[8] = (r[8] & 0x3F) | 0x80;             // variant
    snprintf(buf, len,
        "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        r[0],r[1],r[2],r[3],r[4],r[5],r[6],r[7],
        r[8],r[9],r[10],r[11],r[12],r[13],r[14],r[15]);
    err = nvs_set_str(h, K_CLIENTID, buf);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}
```

- [ ] **Step 7: `src/app_config.c` 顶部增加 include（第 10 行 `#include "nvs_flash.h"` 下）**

```c
#include "esp_random.h"
#include <stdio.h>
```

- [ ] **Step 8: 编译**

Run: `pio run`
Expected: 构建成功。

- [ ] **Step 9: Commit**

```bash
git add src/app_config.h src/app_config.c
git commit -m "feat(config): add xiaozhi_ota_url field and persistent client_id"
```

---

### Task 3: web 配置表单接入 OTA 地址

**Files:**
- Modify: `src/web/bg.html:160` 附近, `:195`, `:204`
- Modify: `src/app_httpd.c:83-90`(GET) 与 `:116-119`(POST)

- [ ] **Step 1: `src/web/bg.html` 在 `hostIp` 输入块（第 160 行那条 `<input ... id="hostIp" ...>`）之后，复制其外层结构新增一个输入**

```html
      <input type="text" id="xiaozhiOtaUrl" placeholder="例如：http://192.168.1.100:8003/xiaozhi/ota/" />
```
（外层 label/div 仿照 hostIp 的那一组，文案写「小智 OTA 地址」。）

- [ ] **Step 2: `src/web/bg.html` 加载回填（第 195 行 `document.getElementById("hostIp").value = s.hostIp || "";` 下）**

```javascript
    document.getElementById("xiaozhiOtaUrl").value = s.xiaozhiOtaUrl || "";
```

- [ ] **Step 3: `src/web/bg.html` 保存 payload（第 204 行 `hostIp: ...trim()` 后加逗号并新增一行）**

```javascript
    hostIp: document.getElementById("hostIp").value.trim(),
    xiaozhiOtaUrl: document.getElementById("xiaozhiOtaUrl").value.trim()
```

- [ ] **Step 4: `src/app_httpd.c` `config_get()` 增加输出（第 86 行 `cJSON_AddStringToObject(o, "hostIp", cfg.host_ip);` 下）**

```c
    cJSON_AddStringToObject(o, "xiaozhiOtaUrl", cfg.xiaozhi_ota_url);
```

- [ ] **Step 5: `src/app_httpd.c` `config_post()` 增加解析（第 119 行 `copy_json_str(root, "hostIp", ...)` 下）**

```c
    copy_json_str(root, "xiaozhiOtaUrl", cfg.xiaozhi_ota_url, sizeof(cfg.xiaozhi_ota_url));
```

- [ ] **Step 6: 编译**

Run: `pio run`
Expected: 构建成功。

- [ ] **Step 7: 🔌 真机验证（可与后续合并）**

Flash 后浏览器开 `http://<设备IP>:8080`，登录→填小智 OTA 地址→保存→刷新页面应回显。
Expected: 串口出现 `POST /api/config -> ok`。

- [ ] **Step 8: Commit**

```bash
git add src/web/bg.html src/app_httpd.c
git commit -m "feat(web): configure xiaozhi OTA url via admin page"
```

---

## Phase B — UI 层（可在模拟器验证）

### Task 4: ui_data.h 扩展小智接口

**Files:**
- Modify: `ui/ui_data.h:118-141`

- [ ] **Step 1: `ui/ui_data.h` 调整常量并新增枚举（把第 123-124 行的两个 `#define` 改值，并在 `xiaozhi_message_role_t` 枚举后新增状态枚举）**

将：
```c
#define XIAOZHI_MESSAGE_MAX 4
#define XIAOZHI_MESSAGE_TEXT_MAX 160
```
改为：
```c
#define XIAOZHI_MESSAGE_MAX 16
#define XIAOZHI_MESSAGE_TEXT_MAX 256
```
并在 `} xiaozhi_message_role_t;` 之后新增：
```c
typedef enum {
    XIAOZHI_STATE_UNCONFIGURED,
    XIAOZHI_STATE_ACTIVATING,
    XIAOZHI_STATE_IDLE,
    XIAOZHI_STATE_LISTENING,
    XIAOZHI_STATE_THINKING,
    XIAOZHI_STATE_SPEAKING,
} xiaozhi_state_t;
```

- [ ] **Step 2: `ui/ui_data.h` 在 `void ui_xiaozhi_update(xiaozhi_chat_t *d);` 后新增声明**

```c
void ui_xiaozhi_set_state(xiaozhi_state_t state);
void ui_xiaozhi_append_message(xiaozhi_message_role_t role,
                               const char *text, const char *time);
void ui_xiaozhi_update_last_text(const char *text);
void ui_xiaozhi_show_activation(const char *code);
void ui_xiaozhi_set_press_handler(void (*press)(void *user),
                                  void (*release)(void *user), void *user);
```

- [ ] **Step 3: 编译（此时 page12 尚未实现新函数，预期链接报错，仅验证头文件语法）**

Run: `pio run 2>&1 | head -30`
Expected: 编译通过、链接阶段报 `undefined reference to ui_xiaozhi_*`（下一个任务补齐）。属预期。

- [ ] **Step 4: Commit**

```bash
git add ui/ui_data.h
git commit -m "feat(ui-data): add xiaozhi state enum and live chat/press API"
```

---

### Task 5: page12 实时聊天 + 状态文字 + 按压事件 + 模拟器 demo

**Files:**
- Modify: `ui/pages/ui_page12_xiaozhi_ai.c`（整体改写）

本任务把页面从「静态 demo」改为「数据驱动 + 可按压 + 模拟器自演示」。动画在 Task 6 加。

- [ ] **Step 1: 在 `ui/pages/ui_page12_xiaozhi_ai.c` 顶部 include 区后，替换静态状态区（第 33-36 行）为完整状态 + 环形缓冲**

将：
```c
static lv_obj_t *s_chat;
static lv_obj_t *s_voice_label;
static const lv_image_dsc_t *s_user_avatar = &xiaozhi_user_avatar;
static const lv_image_dsc_t *s_assistant_avatar = &xiaozhi_robot_avatar;
```
改为：
```c
static lv_obj_t *s_chat;
static lv_obj_t *s_voice_label;
static lv_obj_t *s_mic_img;
static const lv_image_dsc_t *s_user_avatar = &xiaozhi_user_avatar;
static const lv_image_dsc_t *s_assistant_avatar = &xiaozhi_robot_avatar;

static xiaozhi_message_t s_msgs[XIAOZHI_MESSAGE_MAX];
static int s_msg_count;
static xiaozhi_state_t s_state = XIAOZHI_STATE_IDLE;

static void (*s_press_cb)(void *user);
static void (*s_release_cb)(void *user);
static void *s_press_user;

/* 模拟器自演示（未注册固件回调时启用） */
static lv_timer_t *s_demo_timer;
```

- [ ] **Step 2: 增加重渲染辅助（在 `ui_xiaozhi_update` 函数之前新增）**

```c
static void chat_render(void)
{
    if (!s_chat) return;
    lv_obj_clean(s_chat);
    int y = CHAT_TOP_PAD;
    int n = clamp_int(s_msg_count, 0, XIAOZHI_MESSAGE_MAX);
    for (int i = 0; i < n; i++) y = add_message(s_chat, &s_msgs[i], y);
    lv_obj_update_layout(s_chat);
    lv_obj_scroll_to_y(s_chat, LV_COORD_MAX, LV_ANIM_OFF);  /* 滚到底 */
}

static void push_message(xiaozhi_message_role_t role, const char *text, const char *time)
{
    if (s_msg_count >= XIAOZHI_MESSAGE_MAX) {
        for (int i = 1; i < XIAOZHI_MESSAGE_MAX; i++) s_msgs[i - 1] = s_msgs[i];
        s_msg_count = XIAOZHI_MESSAGE_MAX - 1;
    }
    xiaozhi_message_t *m = &s_msgs[s_msg_count++];
    memset(m, 0, sizeof(*m));
    m->role = role;
    lv_strlcpy(m->text, text ? text : "", sizeof(m->text));
    lv_strlcpy(m->time, time ? time : "", sizeof(m->time));
    m->avatar = NULL;
}

static const char *state_label_text(xiaozhi_state_t st)
{
    switch (st) {
        case XIAOZHI_STATE_LISTENING: return "聆听中…";
        case XIAOZHI_STATE_THINKING:  return "思考中…";
        case XIAOZHI_STATE_SPEAKING:  return "说话中…";
        case XIAOZHI_STATE_ACTIVATING:return "待激活";
        case XIAOZHI_STATE_UNCONFIGURED: return "未配置服务器";
        default: return "按住说话";
    }
}
```

- [ ] **Step 3: 替换 `ui_xiaozhi_update()`（第 124-136 行）为既维护本地缓冲又重渲染的版本**

```c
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
```

- [ ] **Step 4: 新增四个数据层 setter 实现（放在 `ui_xiaozhi_update` 之后）**

```c
void ui_xiaozhi_set_state(xiaozhi_state_t state)
{
    s_state = state;
    if (s_voice_label) lv_label_set_text(s_voice_label, state_label_text(state));
    /* 动画在 Task 6 接入 */
}

void ui_xiaozhi_append_message(xiaozhi_message_role_t role, const char *text, const char *time)
{
    push_message(role, text, time);
    chat_render();
}

void ui_xiaozhi_update_last_text(const char *text)
{
    if (s_msg_count == 0) { push_message(XIAOZHI_MSG_ASSISTANT, text, ""); chat_render(); return; }
    xiaozhi_message_t *m = &s_msgs[s_msg_count - 1];
    lv_strlcpy(m->text, text ? text : "", sizeof(m->text));
    chat_render();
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
}
```

- [ ] **Step 4b: 文件顶部增加 `#include <string.h>`（memset 用）**

- [ ] **Step 5: 新增麦克风按压热区回调 + 模拟器 demo（放在 `ui_page12_xiaozhi_ai_create` 之前）**

```c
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

static void mic_pressed_cb(lv_event_t *e)
{
    (void)e;
    if (s_press_cb) { s_press_cb(s_press_user); return; }
    /* 模拟器回退：进入聆听并启动 demo */
    ui_xiaozhi_set_state(XIAOZHI_STATE_LISTENING);
}

static void mic_released_cb(lv_event_t *e)
{
    (void)e;
    if (s_release_cb) { s_release_cb(s_press_user); return; }
    if (s_demo_timer) return;
    int *step = lv_malloc(sizeof(int)); *step = 0;
    s_demo_timer = lv_timer_create(demo_timer_cb, 700, step);
}
```

- [ ] **Step 6: 在 `ui_page12_xiaozhi_ai_create()` 中，记录 mic 图片对象并加按压热区**

把第 156 行
```c
    ui_img_size(s, &xiaozhi_mic_voice, 34, 202, 412, 87);
```
改为
```c
    s_mic_img = ui_img_size(s, &xiaozhi_mic_voice, 34, 202, 412, 87);
```
并在 `ui_hotzone(s, 12, 14, 38, 40, ui_back_cb, (void *)(intptr_t)12);`（第 160 行）之后新增一个按压热区（覆盖麦克风图标中心区域，约 120×120）：
```c
    lv_obj_t *mic_zone = lv_obj_create(s);
    lv_obj_remove_style_all(mic_zone);
    lv_obj_set_pos(mic_zone, 180, 200);
    lv_obj_set_size(mic_zone, 120, 110);
    lv_obj_add_flag(mic_zone, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(mic_zone, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(mic_zone, mic_pressed_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(mic_zone, mic_released_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(mic_zone, mic_released_cb, LV_EVENT_PRESS_LOST, NULL);
```

- [ ] **Step 7: 保留首屏 demo 数据**（第 162-174 行不动；真机由 `app_xiaozhi` 在注册回调后清空，见 Task 13）。

- [ ] **Step 8: 编译固件**

Run: `pio run`
Expected: 构建成功（链接不再报 `ui_xiaozhi_*` 未定义）。

- [ ] **Step 9: 🖥 模拟器验证**

恢复 sim 工程后 `cmake -B build && cmake --build build -j`，运行 `./build/weather_sim`，进入第 12 页，用鼠标按住麦克风区域→松开。
Expected: 文字在「聆听中…→思考中…→说话中…→按住说话」间切换；聊天区追加两条消息并滚动到底。

- [ ] **Step 10: Commit**

```bash
git add ui/pages/ui_page12_xiaozhi_ai.c
git commit -m "feat(page12): data-driven chat, state label, press events, sim demo"
```

---

### Task 6: page12 波纹 + 麦克风图标动画

**Files:**
- Modify: `ui/pages/ui_page12_xiaozhi_ai.c`

- [ ] **Step 1: 在状态区新增动画对象句柄（Task 5 Step 1 的状态块里追加）**

```c
#define RIPPLE_COUNT 3
static lv_obj_t *s_ripple[RIPPLE_COUNT];
static lv_anim_t s_mic_anim;
```

- [ ] **Step 2: 新增动画工具函数（放在 `ui_xiaozhi_set_state` 之前）**

```c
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
```

- [ ] **Step 3: 在 `ui_xiaozhi_set_state` 里按状态驱动动画**（替换 Task 5 里该函数体的「动画在 Task 6 接入」注释）

```c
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
```

- [ ] **Step 4: 在 `ui_page12_xiaozhi_ai_create()` 创建波纹对象（在创建 `s_mic_img` 那行之前插入，使波纹在图标下层）**

```c
    for (int i = 0; i < RIPPLE_COUNT; i++) {
        s_ripple[i] = lv_obj_create(s);
        lv_obj_remove_style_all(s_ripple[i]);
        lv_obj_add_flag(s_ripple[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_ripple[i], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_border_width(s_ripple[i], 2, 0);
        lv_obj_set_style_border_color(s_ripple[i], lv_color_hex(0x25F4FF), 0);
        lv_obj_set_style_bg_opa(s_ripple[i], LV_OPA_TRANSP, 0);
    }
```

- [ ] **Step 5: 编译**

Run: `pio run`
Expected: 构建成功。

- [ ] **Step 6: 🖥 模拟器验证**

`./build/weather_sim`，第 12 页按住麦克风。
Expected: 出现向外扩散并渐隐的同心圆环（3 圈错相位），麦克风图标轻微呼吸缩放；松开进入思考态时波纹停止。

- [ ] **Step 7: Commit**

```bash
git add ui/pages/ui_page12_xiaozhi_ai.c
git commit -m "feat(page12): ripple and mic pulse animations driven by state"
```

---

## Phase C — 音频驱动

### Task 7: bsp_audio 双 I2S（麦克风 RX + 功放 TX）

**Files:**
- Create: `src/bsp_audio.h`
- Create: `src/bsp_audio.c`
- Modify: `src/CMakeLists.txt`（SRCS 加 `bsp_audio.c`）

引脚（来自 `原理图分析记录v2.md`）：麦克风 WS=IO6 BCLK=IO16 DIN=IO15；功放 WS=IO18 BCLK=IO21 DOUT=IO3 CTRL=IO17。

- [ ] **Step 1: 创建 `src/bsp_audio.h`**

```c
#ifndef BSP_AUDIO_H
#define BSP_AUDIO_H

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define BSP_MIC_SAMPLE_RATE 16000

esp_err_t bsp_audio_init(void);                 // 初始化两路 I2S（默认禁用，省电）

esp_err_t bsp_audio_mic_start(void);            // 使能麦克风通道
esp_err_t bsp_audio_mic_stop(void);
// 读取 PCM16 单声道样本，返回实际样本数；阻塞至多 timeout_ms
int bsp_audio_mic_read(int16_t *dst, int max_samples, int timeout_ms);

esp_err_t bsp_audio_spk_start(int sample_rate); // 按播放采样率使能功放（拉高 CTRL）
esp_err_t bsp_audio_spk_stop(void);             // 关闭功放（拉低 CTRL，消爆音）
// 写入 PCM16 单声道样本，全部写完返回 ESP_OK
esp_err_t bsp_audio_spk_write(const int16_t *src, int samples);

#endif
```

- [ ] **Step 2: 创建 `src/bsp_audio.c`**

```c
#include "bsp_audio.h"

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_log.h"

#define MIC_WS   GPIO_NUM_6
#define MIC_BCLK GPIO_NUM_16
#define MIC_DIN  GPIO_NUM_15
#define SPK_WS   GPIO_NUM_18
#define SPK_BCLK GPIO_NUM_21
#define SPK_DOUT GPIO_NUM_3
#define SPK_CTRL GPIO_NUM_17

static const char *TAG = "bsp_audio";
static i2s_chan_handle_t s_rx, s_tx;
static bool s_mic_on, s_spk_on;
static int s_spk_rate;

esp_err_t bsp_audio_init(void)
{
    /* CTRL 脚：默认拉低关闭功放 */
    gpio_config_t io = { .pin_bit_mask = 1ULL << SPK_CTRL, .mode = GPIO_MODE_OUTPUT };
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "ctrl gpio");
    gpio_set_level(SPK_CTRL, 0);

    /* 麦克风 I2S0 RX：32bit slot 取高 16bit，单声道左 */
    i2s_chan_config_t rxc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ESP_RETURN_ON_ERROR(i2s_new_channel(&rxc, NULL, &s_rx), TAG, "rx chan");
    i2s_std_config_t rxs = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(BSP_MIC_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = { .mclk = I2S_GPIO_UNUSED, .bclk = MIC_BCLK, .ws = MIC_WS,
                      .dout = I2S_GPIO_UNUSED, .din = MIC_DIN },
    };
    rxs.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx, &rxs), TAG, "rx init");

    /* 功放 I2S1 TX：16bit 单声道，采样率运行时按需重配 */
    i2s_chan_config_t txc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    ESP_RETURN_ON_ERROR(i2s_new_channel(&txc, &s_tx, NULL), TAG, "tx chan");
    i2s_std_config_t txs = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(24000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = { .mclk = I2S_GPIO_UNUSED, .bclk = SPK_BCLK, .ws = SPK_WS,
                      .dout = SPK_DOUT, .din = I2S_GPIO_UNUSED },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &txs), TAG, "tx init");
    s_spk_rate = 24000;
    ESP_LOGI(TAG, "audio ready (mic %dHz / spk default 24kHz)", BSP_MIC_SAMPLE_RATE);
    return ESP_OK;
}

esp_err_t bsp_audio_mic_start(void)
{
    if (s_mic_on) return ESP_OK;
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_rx), TAG, "rx en");
    s_mic_on = true;
    return ESP_OK;
}

esp_err_t bsp_audio_mic_stop(void)
{
    if (!s_mic_on) return ESP_OK;
    s_mic_on = false;
    return i2s_channel_disable(s_rx);
}

int bsp_audio_mic_read(int16_t *dst, int max_samples, int timeout_ms)
{
    if (!s_mic_on || !dst || max_samples <= 0) return 0;
    int32_t raw[256];
    int got = 0;
    while (got < max_samples) {
        int batch = max_samples - got; if (batch > 256) batch = 256;
        size_t br = 0;
        if (i2s_channel_read(s_rx, raw, batch * sizeof(int32_t), &br,
                             pdMS_TO_TICKS(timeout_ms)) != ESP_OK) break;
        int n = br / sizeof(int32_t);
        for (int i = 0; i < n; i++) dst[got + i] = (int16_t)(raw[i] >> 14); /* 24bit→16bit + 增益 */
        got += n;
        if (n < batch) break;
    }
    return got;
}

esp_err_t bsp_audio_spk_start(int sample_rate)
{
    if (sample_rate <= 0) sample_rate = 24000;
    if (s_spk_on && sample_rate == s_spk_rate) return ESP_OK;
    if (s_spk_on) i2s_channel_disable(s_tx);
    if (sample_rate != s_spk_rate) {
        i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate);
        ESP_RETURN_ON_ERROR(i2s_channel_reconfig_std_clock(s_tx, &clk), TAG, "tx reclk");
        s_spk_rate = sample_rate;
    }
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_tx), TAG, "tx en");
    gpio_set_level(SPK_CTRL, 1);     /* 使能功放 */
    s_spk_on = true;
    return ESP_OK;
}

esp_err_t bsp_audio_spk_stop(void)
{
    if (!s_spk_on) return ESP_OK;
    gpio_set_level(SPK_CTRL, 0);
    s_spk_on = false;
    return i2s_channel_disable(s_tx);
}

esp_err_t bsp_audio_spk_write(const int16_t *src, int samples)
{
    if (!s_spk_on || !src || samples <= 0) return ESP_ERR_INVALID_STATE;
    size_t bw = 0;
    return i2s_channel_write(s_tx, src, samples * sizeof(int16_t), &bw, pdMS_TO_TICKS(1000));
}
```

- [ ] **Step 3: `src/CMakeLists.txt` 的 `SRCS` 中 `"bsp_touch.c"` 后加一行 `"bsp_audio.c"`**

- [ ] **Step 4: 编译**

Run: `pio run`
Expected: 构建成功。

- [ ] **Step 5: 🔌 真机自测（临时代码）— 喇叭播正弦波**

在 `main.c` `app_main` 末尾临时加：
```c
bsp_audio_init();
bsp_audio_spk_start(16000);
static int16_t sine[160];
for (int i = 0; i < 160; i++) sine[i] = (int16_t)(8000 * sinf(2*3.1415926f*440*i/16000));
for (int k = 0; k < 100; k++) bsp_audio_spk_write(sine, 160);   /* 约 1 秒 440Hz */
bsp_audio_spk_stop();
```
（需 `#include <math.h>` 与 `#include "bsp_audio.h"`）
Run: `pio run -t upload && pio device monitor`
Expected: 上电听到约 1 秒 440Hz 蜂鸣，无明显爆音。验证后删除临时代码。

- [ ] **Step 6: Commit**

```bash
git add src/bsp_audio.h src/bsp_audio.c src/CMakeLists.txt
git commit -m "feat(audio): dual-I2S bsp_audio for ICS-43434 mic and NS4168 amp"
```

---

### Task 8: 🔌 麦克风环回自测（验证录音通路）

**Files:**
- 临时修改 `src/main.c`（验证后删除）

- [ ] **Step 1: 临时环回代码**

```c
bsp_audio_init();
bsp_audio_mic_start();
bsp_audio_spk_start(16000);
static int16_t buf[320];
for (int k = 0; k < 500; k++) {            /* 约 10 秒环回 */
    int n = bsp_audio_mic_read(buf, 320, 100);
    if (n > 0) bsp_audio_spk_write(buf, n);
}
bsp_audio_mic_stop(); bsp_audio_spk_stop();
```

- [ ] **Step 2: 🔌 运行**

Run: `pio run -t upload && pio device monitor`
Expected: 对着麦克风说话，喇叭实时放出（可能有啸叫，正常）。若声音过小/过大，调 `bsp_audio_mic_read` 里的移位量（`>>14` 改 `>>12` 增益或 `>>16` 减益）。

- [ ] **Step 3: 删除临时代码并 Commit（如调整了增益）**

```bash
git add src/bsp_audio.c
git commit -m "tune(audio): mic gain shift verified by loopback"
```

---

## Phase D — Opus 编解码

### Task 9: app_opus 编解码封装

**Files:**
- Create: `src/app_opus.h`
- Create: `src/app_opus.c`
- Modify: `src/CMakeLists.txt`（SRCS 加 `app_opus.c`）

参数：上行 16kHz/单声道/60ms(960 样本)；下行按服务器采样率（默认 24kHz）。

- [ ] **Step 1: 创建 `src/app_opus.h`**

```c
#ifndef APP_OPUS_H
#define APP_OPUS_H

#include <stdint.h>
#include "esp_err.h"

#define OPUS_ENC_RATE     16000
#define OPUS_FRAME_MS     60
#define OPUS_ENC_SAMPLES  (OPUS_ENC_RATE / 1000 * OPUS_FRAME_MS)   // 960

esp_err_t app_opus_init(void);                 // 创建编码器（16k）
esp_err_t app_opus_decoder_reset(int sample_rate);  // 按服务器采样率建/重建解码器

// 编码 960 个 PCM16 样本 → opus 包，返回字节数(<0 失败)
int app_opus_encode(const int16_t *pcm, uint8_t *out, int out_cap);
// 解码一个 opus 包 → PCM16，返回样本数(<0 失败)
int app_opus_decode(const uint8_t *in, int in_len, int16_t *pcm, int max_samples);

#endif
```

- [ ] **Step 2: 创建 `src/app_opus.c`**

```c
#include "app_opus.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "opus.h"

static const char *TAG = "app_opus";
static OpusEncoder *s_enc;
static OpusDecoder *s_dec;
static int s_dec_rate;

esp_err_t app_opus_init(void)
{
    if (s_enc) return ESP_OK;
    int err = 0;
    int size = opus_encoder_get_size(1);
    s_enc = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_enc) return ESP_ERR_NO_MEM;
    err = opus_encoder_init(s_enc, OPUS_ENC_RATE, 1, OPUS_APPLICATION_VOIP);
    if (err != OPUS_OK) { ESP_LOGE(TAG, "enc init %d", err); return ESP_FAIL; }
    opus_encoder_ctl(s_enc, OPUS_SET_BITRATE(24000));
    opus_encoder_ctl(s_enc, OPUS_SET_COMPLEXITY(3));
    opus_encoder_ctl(s_enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    return ESP_OK;
}

esp_err_t app_opus_decoder_reset(int sample_rate)
{
    if (sample_rate <= 0) sample_rate = 24000;
    if (s_dec && sample_rate == s_dec_rate) return ESP_OK;
    if (s_dec) { heap_caps_free(s_dec); s_dec = NULL; }
    int size = opus_decoder_get_size(1);
    s_dec = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_dec) return ESP_ERR_NO_MEM;
    int err = opus_decoder_init(s_dec, sample_rate, 1);
    if (err != OPUS_OK) { ESP_LOGE(TAG, "dec init %d", err); return ESP_FAIL; }
    s_dec_rate = sample_rate;
    return ESP_OK;
}

int app_opus_encode(const int16_t *pcm, uint8_t *out, int out_cap)
{
    if (!s_enc) return -1;
    return opus_encode(s_enc, pcm, OPUS_ENC_SAMPLES, out, out_cap);
}

int app_opus_decode(const uint8_t *in, int in_len, int16_t *pcm, int max_samples)
{
    if (!s_dec) return -1;
    return opus_decode(s_dec, in, in_len, pcm, max_samples, 0);
}
```

- [ ] **Step 3: `src/CMakeLists.txt` SRCS 加 `"app_opus.c"`**

- [ ] **Step 4: 编译**

Run: `pio run`
Expected: 构建成功（`opus.h` 来自 `78/esp-opus`）。若头文件路径报错，确认组件已在 `idf_component.yml`。

- [ ] **Step 5: 🔌 真机自测（临时）— 编码再解码播放**

`app_main` 临时：生成 960 样本 440Hz 正弦 → encode → decode → spk_write，应听到一声短促音；串口打印 encode 返回字节数（应 50~200）。验证后删。

- [ ] **Step 6: Commit**

```bash
git add src/app_opus.h src/app_opus.c src/CMakeLists.txt
git commit -m "feat(opus): encoder/decoder wrappers over 78/esp-opus"
```

---

## Phase E — 协议状态机 + OTA

### Task 10: app_xiaozhi 骨架 + OTA 激活

**Files:**
- Create: `src/app_xiaozhi.h`
- Create: `src/app_xiaozhi.c`
- Modify: `src/CMakeLists.txt`（SRCS 加 `app_xiaozhi.c`）

- [ ] **Step 1: 创建 `src/app_xiaozhi.h`**

```c
#ifndef APP_XIAOZHI_H
#define APP_XIAOZHI_H

#include "esp_err.h"

esp_err_t app_xiaozhi_init(void);   // 注册 wifi/config 观察者与 UI 按压回调
void app_xiaozhi_press(void);       // 开始说话（IO1 或图标）
void app_xiaozhi_release(void);     // 结束说话

#endif
```

- [ ] **Step 2: 创建 `src/app_xiaozhi.c`（本步先做：状态、身份、OTA POST、配置/联网触发）**

```c
#include "app_xiaozhi.h"

#include <string.h>
#include "app_config.h"
#include "app_wifi.h"
#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl_port.h"
#include "ui_data.h"

static const char *TAG = "app_xiaozhi";

static char s_ota_url[128];
static char s_ws_url[160];
static char s_ws_token[96];
static char s_mac[18];
static char s_client_id[40];
static bool s_activating;

static void set_ui_state(xiaozhi_state_t st)
{
    lvgl_port_lock(-1);
    ui_xiaozhi_set_state(st);
    lvgl_port_unlock();
}

static void show_activation(const char *code)
{
    lvgl_port_lock(-1);
    ui_xiaozhi_show_activation(code);
    lvgl_port_unlock();
}

/* POST {ota_url}，解析 websocket.url/token 与 activation.code。
 * 返回 ESP_OK 且 s_activating=false 表示已激活、s_ws_url 可用。 */
static esp_err_t ota_check(void)
{
    char body[256];
    snprintf(body, sizeof(body),
        "{\"mac_address\":\"%s\",\"uuid\":\"%s\","
        "\"application\":{\"name\":\"esp32-weather\",\"version\":\"1.0.0\"},"
        "\"board\":{\"type\":\"esp32-weather\"}}", s_mac, s_client_id);

    char resp[1024]; int rlen = 0;
    esp_http_client_config_t cfg = { .url = s_ota_url, .method = HTTP_METHOD_POST,
                                     .timeout_ms = 8000 };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    esp_http_client_set_header(c, "Content-Type", "application/json");
    esp_http_client_set_header(c, "Device-Id", s_mac);
    esp_http_client_set_header(c, "Client-Id", s_client_id);
    esp_err_t err = esp_http_client_open(c, strlen(body));
    if (err == ESP_OK && esp_http_client_write(c, body, strlen(body)) >= 0) {
        esp_http_client_fetch_headers(c);
        rlen = esp_http_client_read_response(c, resp, sizeof(resp) - 1);
    } else err = ESP_FAIL;
    esp_http_client_cleanup(c);
    if (err != ESP_OK || rlen <= 0) { ESP_LOGW(TAG, "OTA POST failed"); return ESP_FAIL; }
    resp[rlen] = '\0';
    ESP_LOGI(TAG, "OTA resp: %s", resp);

    cJSON *root = cJSON_Parse(resp);
    if (!root) return ESP_FAIL;
    cJSON *ws = cJSON_GetObjectItem(root, "websocket");
    if (ws) {
        cJSON *u = cJSON_GetObjectItem(ws, "url");
        cJSON *t = cJSON_GetObjectItem(ws, "token");
        if (cJSON_IsString(u)) lv_strlcpy(s_ws_url, u->valuestring, sizeof(s_ws_url));
        if (cJSON_IsString(t)) lv_strlcpy(s_ws_token, t->valuestring, sizeof(s_ws_token));
    }
    cJSON *act = cJSON_GetObjectItem(root, "activation");
    if (act) {
        cJSON *code = cJSON_GetObjectItem(act, "code");
        if (cJSON_IsString(code)) { s_activating = true; show_activation(code->valuestring); }
    } else {
        s_activating = false;
    }
    cJSON_Delete(root);
    return s_ws_url[0] ? ESP_OK : ESP_FAIL;
}

/* OTA 任务：未配置→提示；激活中→定时重试直到绑定 */
static void xiaozhi_task(void *arg)
{
    (void)arg;
    while (1) {
        app_config_t cfg;
        app_config_load(&cfg);
        lv_strlcpy(s_ota_url, cfg.xiaozhi_ota_url, sizeof(s_ota_url));
        if (s_ota_url[0] == '\0') {
            set_ui_state(XIAOZHI_STATE_UNCONFIGURED);
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        if (!app_wifi_is_connected()) { vTaskDelay(pdMS_TO_TICKS(2000)); continue; }

        if (ota_check() == ESP_OK && !s_activating) {
            ESP_LOGI(TAG, "activated, ws=%s", s_ws_url);
            set_ui_state(XIAOZHI_STATE_IDLE);
            /* Task 11 起在此连接 WebSocket，本步先停在这里 */
            vTaskDelay(pdMS_TO_TICKS(10000));
        } else {
            vTaskDelay(pdMS_TO_TICKS(5000));  /* 等后台绑定后重试 */
        }
    }
}

void app_xiaozhi_press(void) {}      /* Task 12 实现 */
void app_xiaozhi_release(void) {}

esp_err_t app_xiaozhi_init(void)
{
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_mac, sizeof(s_mac), "%02x:%02x:%02x:%02x:%02x:%02x",
             mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
    app_config_get_client_id(s_client_id, sizeof(s_client_id));
    ESP_LOGI(TAG, "device-id=%s client-id=%s", s_mac, s_client_id);

    xTaskCreate(xiaozhi_task, "xiaozhi", 6144, NULL, 4, NULL);
    return ESP_OK;
}
```

- [ ] **Step 3: `src/CMakeLists.txt` SRCS 加 `"app_xiaozhi.c"`**

- [ ] **Step 4: `src/main.c` 增加 include 与初始化调用**

`#include "app_host_monitor.h"` 下加 `#include "bsp_audio.h"`、`#include "app_opus.h"`、`#include "app_xiaozhi.h"`；在 `app_host_monitor_init();` 之后追加：
```c
    bsp_audio_init();
    app_opus_init();
    app_xiaozhi_init();
```

- [ ] **Step 5: 编译**

Run: `pio run`
Expected: 构建成功。

- [ ] **Step 6: 🔌 真机验证 OTA**

先在 web 配置页填好 OTA 地址（如 `http://<服务器IP>:8003/xiaozhi/ota/`），重启。
Run: `pio device monitor`
Expected: 串口打印 `OTA resp: {...}`；首次未绑定时屏幕第 12 页显示「验证码 XXXXXX」。到 manager-web 用该验证码绑定设备到一个智能体后，串口出现 `activated, ws=ws://...`，屏幕回「按住说话」。

- [ ] **Step 7: Commit**

```bash
git add src/app_xiaozhi.h src/app_xiaozhi.c src/CMakeLists.txt src/main.c
git commit -m "feat(xiaozhi): device identity and OTA activation handshake"
```

---

### Task 11: WebSocket 连接 + hello 握手 + 收消息分发

**Files:**
- Modify: `src/app_xiaozhi.c`

- [ ] **Step 1: 顶部增加 include**

```c
#include "esp_websocket_client.h"
#include "app_opus.h"
#include "bsp_audio.h"
#include "app_time.h"
```

- [ ] **Step 2: 增加状态变量（`static bool s_activating;` 下）**

```c
static esp_websocket_client_handle_t s_ws;
static int s_spk_rate = 24000;
static volatile bool s_ws_ready;
```

- [ ] **Step 3: 增加助手消息累积与时间戳辅助、消息分发（放在 `ota_check` 之后）**

```c
static void ui_append(xiaozhi_message_role_t role, const char *text)
{
    char hhmm[8] = "";
    app_time_now_hhmm(hhmm, sizeof(hhmm));   /* Task 11b 提供，没有则留空 */
    lvgl_port_lock(-1);
    ui_xiaozhi_append_message(role, text, hhmm);
    lvgl_port_unlock();
}

static void handle_text_json(const char *data, int len)
{
    cJSON *root = cJSON_ParseWithLength(data, len);
    if (!root) return;
    const cJSON *type = cJSON_GetObjectItem(root, "type");
    if (cJSON_IsString(type)) {
        if (strcmp(type->valuestring, "hello") == 0) {
            const cJSON *ap = cJSON_GetObjectItem(root, "audio_params");
            const cJSON *sr = ap ? cJSON_GetObjectItem(ap, "sample_rate") : NULL;
            if (cJSON_IsNumber(sr)) s_spk_rate = sr->valueint;
            app_opus_decoder_reset(s_spk_rate);
            s_ws_ready = true;
        } else if (strcmp(type->valuestring, "stt") == 0) {
            const cJSON *t = cJSON_GetObjectItem(root, "text");
            if (cJSON_IsString(t)) ui_append(XIAOZHI_MSG_USER, t->valuestring);
        } else if (strcmp(type->valuestring, "tts") == 0) {
            const cJSON *st = cJSON_GetObjectItem(root, "state");
            const cJSON *t = cJSON_GetObjectItem(root, "text");
            if (cJSON_IsString(st)) {
                if (strcmp(st->valuestring, "start") == 0) {
                    bsp_audio_spk_start(s_spk_rate);
                    set_ui_state(XIAOZHI_STATE_SPEAKING);
                } else if (strcmp(st->valuestring, "sentence_start") == 0 && cJSON_IsString(t)) {
                    ui_append(XIAOZHI_MSG_ASSISTANT, t->valuestring);
                } else if (strcmp(st->valuestring, "stop") == 0) {
                    bsp_audio_spk_stop();
                    set_ui_state(XIAOZHI_STATE_IDLE);
                }
            }
        }
    }
    cJSON_Delete(root);
}

static void handle_bin_opus(const uint8_t *data, int len)
{
    static int16_t pcm[2048];
    int n = app_opus_decode(data, len, pcm, sizeof(pcm) / sizeof(pcm[0]));
    if (n > 0) bsp_audio_spk_write(pcm, n);
}

static void ws_event_cb(void *arg, esp_event_base_t base, int32_t id, void *event_data)
{
    esp_websocket_event_data_t *d = event_data;
    switch (id) {
        case WEBSOCKET_EVENT_CONNECTED: {
            const char *hello =
                "{\"type\":\"hello\",\"version\":1,\"transport\":\"websocket\","
                "\"audio_params\":{\"format\":\"opus\",\"sample_rate\":16000,"
                "\"channels\":1,\"frame_duration\":60}}";
            esp_websocket_client_send_text(s_ws, hello, strlen(hello), portMAX_DELAY);
            break;
        }
        case WEBSOCKET_EVENT_DATA:
            if (d->op_code == 0x01 && d->data_len > 0)        /* text */
                handle_text_json(d->data_ptr, d->data_len);
            else if (d->op_code == 0x02 && d->data_len > 0)   /* binary */
                handle_bin_opus((const uint8_t *)d->data_ptr, d->data_len);
            break;
        case WEBSOCKET_EVENT_DISCONNECTED:
        case WEBSOCKET_EVENT_CLOSED:
            s_ws_ready = false;
            break;
        default: break;
    }
}

static esp_err_t ws_connect(void)
{
    if (s_ws) { esp_websocket_client_destroy(s_ws); s_ws = NULL; }
    char headers[256];
    snprintf(headers, sizeof(headers),
        "Authorization: Bearer %s\r\nProtocol-Version: 1\r\n"
        "Device-Id: %s\r\nClient-Id: %s\r\n",
        s_ws_token[0] ? s_ws_token : "test-token", s_mac, s_client_id);
    esp_websocket_client_config_t cfg = {
        .uri = s_ws_url,
        .headers = headers,
        .reconnect_timeout_ms = 3000,
        .network_timeout_ms = 8000,
        .buffer_size = 4096,
    };
    s_ws = esp_websocket_client_init(&cfg);
    if (!s_ws) return ESP_FAIL;
    esp_websocket_register_events(s_ws, WEBSOCKET_EVENT_ANY, ws_event_cb, NULL);
    return esp_websocket_client_start(s_ws);
}
```

- [ ] **Step 4: 在 `xiaozhi_task` 已激活分支接入连接**（把 Step（Task10）里 `/* Task 11 起在此连接 */ vTaskDelay(10000)` 替换）

```c
        if (ota_check() == ESP_OK && !s_activating) {
            ESP_LOGI(TAG, "activated, ws=%s", s_ws_url);
            if (!s_ws_ready) ws_connect();
            set_ui_state(XIAOZHI_STATE_IDLE);
            vTaskDelay(pdMS_TO_TICKS(10000));   /* 保持；断线由组件自动重连 */
        } else {
```

- [ ] **Step 4b: 增加 `app_time_now_hhmm`（`src/app_time.c` + `src/app_time.h`）**

`src/app_time.h` 加：
```c
void app_time_now_hhmm(char *buf, size_t len);   // 写入 "HH:MM"，需 #include <stddef.h>
```
`src/app_time.c` 末尾加：
```c
void app_time_now_hhmm(char *buf, size_t len)
{
    time_t now = time(NULL);
    struct tm tm; localtime_r(&now, &tm);
    strftime(buf, len, "%H:%M", &tm);
}
```

- [ ] **Step 5: 编译**

Run: `pio run`
Expected: 构建成功。

- [ ] **Step 6: 🔌 真机验证连接**

Run: `pio device monitor`
Expected: 激活后串口出现 WebSocket 连接日志；服务器返回 `hello` 后 `s_ws_ready` 置位（可加日志确认）。暂不能说话（上行在 Task 12）。

- [ ] **Step 7: Commit**

```bash
git add src/app_xiaozhi.c src/app_time.c src/app_time.h
git commit -m "feat(xiaozhi): websocket connect, hello handshake, stt/tts/audio dispatch"
```

---

### Task 12: 上行录音流 + 按压控制

**Files:**
- Modify: `src/app_xiaozhi.c`

- [ ] **Step 1: 增加录音任务与控制变量（状态变量区追加）**

```c
static TaskHandle_t s_mic_task;
static volatile bool s_recording;
```

- [ ] **Step 2: 录音任务（放在 `ws_connect` 之后）**

```c
static void send_listen(const char *state)
{
    if (!s_ws) return;
    char m[96];
    snprintf(m, sizeof(m), "{\"type\":\"listen\",\"state\":\"%s\",\"mode\":\"manual\"}", state);
    esp_websocket_client_send_text(s_ws, m, strlen(m), portMAX_DELAY);
}

static void mic_task(void *arg)
{
    (void)arg;
    int16_t pcm[OPUS_ENC_SAMPLES];
    uint8_t enc[512];
    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);   /* 等待 press */
        bsp_audio_mic_start();
        send_listen("start");
        while (s_recording) {
            int n = bsp_audio_mic_read(pcm, OPUS_ENC_SAMPLES, 100);
            if (n < OPUS_ENC_SAMPLES) continue;
            int len = app_opus_encode(pcm, enc, sizeof(enc));
            if (len > 0 && s_ws)
                esp_websocket_client_send_bin(s_ws, (const char *)enc, len, portMAX_DELAY);
        }
        send_listen("stop");
        bsp_audio_mic_stop();
        set_ui_state(XIAOZHI_STATE_THINKING);
    }
}
```

- [ ] **Step 3: 实现 press/release（替换 Task 10 的空函数）**

```c
void app_xiaozhi_press(void)
{
    if (!s_ws_ready) return;
    if (s_recording) return;
    /* SPEAKING 时按下 → 打断 */
    if (s_ws) {
        const char *abort = "{\"type\":\"abort\"}";
        esp_websocket_client_send_text(s_ws, abort, strlen(abort), portMAX_DELAY);
    }
    s_recording = true;
    set_ui_state(XIAOZHI_STATE_LISTENING);
    if (s_mic_task) xTaskNotifyGive(s_mic_task);
}

void app_xiaozhi_release(void)
{
    s_recording = false;   /* mic_task 循环退出后自动发 stop */
}
```

- [ ] **Step 4: 在 `app_xiaozhi_init` 创建录音任务并注册 UI 按压回调**

在 `xTaskCreate(xiaozhi_task, ...)` 前加：
```c
    xTaskCreate(mic_task, "xz_mic", 8192, NULL, 5, &s_mic_task);
    lvgl_port_lock(-1);
    ui_xiaozhi_set_press_handler((void (*)(void *))app_xiaozhi_press,
                                 (void (*)(void *))app_xiaozhi_release, NULL);
    lvgl_port_unlock();
```
（`app_xiaozhi_press/release` 签名为 `void(void)`，转成 `void(void*)` 形参忽略；如告警可写薄封装 `static void press_cb(void*u){app_xiaozhi_press();}`。）

- [ ] **Step 5: 编译**

Run: `pio run`
Expected: 构建成功。

- [ ] **Step 6: 🔌 真机全链路验证**

Run: `pio device monitor`，进第 12 页，按住麦克风图标说一句话再松开。
Expected:
1. 串口可见发出 `listen start` → 二进制帧 → `listen stop`；
2. 收到 `{"type":"stt",...}` → 用户气泡出现你说的话；
3. 收到 `tts sentence_start` → 助手气泡出现回复；
4. 收到二进制 opus → 喇叭播放小智语音；
5. 文字标签随状态切换，波纹/脉冲动画正确。

- [ ] **Step 7: Commit**

```bash
git add src/app_xiaozhi.c
git commit -m "feat(xiaozhi): push-to-talk uplink streaming and barge-in"
```

---

## Phase F — 集成

### Task 13: 真机进入小智页时清空 demo

**Files:**
- Modify: `src/app_xiaozhi.c`（`app_xiaozhi_init` 末尾）

- [ ] **Step 1: 注册回调后清空首屏 demo（在 Task 12 Step 4 的 lock 块内、设置 press handler 后追加）**

```c
    ui_xiaozhi_append_message(XIAOZHI_MSG_ASSISTANT, "你好，我是小智，按住说话和我聊天吧。", "");
```
（先清空：调用前加一行重置——在 `ui_data` 已有逻辑下，append 在空缓冲上即为首条；为确保清空 demo，可在 page12 的 `set_press_handler` 实现里把 `s_msg_count=0; chat_render();` 一并执行。回到 `ui/pages/ui_page12_xiaozhi_ai.c` 的 `ui_xiaozhi_set_press_handler` 末尾加：）

```c
    s_msg_count = 0;
    chat_render();
```

- [ ] **Step 2: 编译**

Run: `pio run`
Expected: 构建成功。

- [ ] **Step 3: 🔌 真机验证**：进第 12 页不再显示 4 条假对话，只有一条欢迎语。

- [ ] **Step 4: Commit**

```bash
git add src/app_xiaozhi.c ui/pages/ui_page12_xiaozhi_ai.c
git commit -m "feat(xiaozhi): clear demo chat on firmware attach"
```

---

### Task 14: IO1 物理按键全局按住说话

**Files:**
- Modify: `src/app_button.c`

现有 `button_task` 监 IO38（切屏）。新增 IO1（U8）按下/松开 → 小智 press/release + 自动跳转第 12 页。

- [ ] **Step 1: `src/app_button.c` 顶部增加宏与 include**

`#define BUTTON_PIN 38` 下加：
```c
#define MIC_BUTTON_PIN 1
#define MIC_BUTTON_ACTIVE_LEVEL 0
```
include 区加：
```c
#include "app_xiaozhi.h"
#include "ui.h"
```

- [ ] **Step 2: 配置 IO1（`app_button_init` 的 `gpio_config` 之后追加）**

```c
    gpio_config_t mic_cfg = {
        .pin_bit_mask = 1ULL << MIC_BUTTON_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&mic_cfg), TAG, "mic button gpio config failed");
```

- [ ] **Step 3: 在 `button_task` 内增加 IO1 边沿检测（与现有 IO38 防抖逻辑并行；在 `while(1)` 循环顶部、`vTaskDelay` 后加一段独立扫描）**

```c
        /* IO1 麦克风按键：按下→开始说话(并跳转第12页)，松开→结束 */
        static bool mic_last, mic_stable;
        static uint32_t mic_changed;
        bool mic_sample = gpio_get_level(MIC_BUTTON_PIN) == MIC_BUTTON_ACTIVE_LEVEL;
        if (mic_sample != mic_last) { mic_last = mic_sample; mic_changed = 0; }
        else if (mic_changed < BUTTON_DEBOUNCE_MS) { mic_changed += BUTTON_POLL_MS; }
        else if (mic_sample != mic_stable) {
            mic_stable = mic_sample;
            if (mic_stable) { ui_nav_to_async(12); app_xiaozhi_press(); }
            else { app_xiaozhi_release(); }
        }
```

- [ ] **Step 4: 编译**

Run: `pio run`
Expected: 构建成功。

- [ ] **Step 5: 🔌 真机验证**

在任意页面按住 IO1 说话再松开。
Expected: 自动跳到第 12 页并开始录音；松开结束；与按图标行为一致。

- [ ] **Step 6: Commit**

```bash
git add src/app_button.c
git commit -m "feat(button): IO1 global push-to-talk with auto-nav to xiaozhi page"
```

---

## Phase G — 回归

### Task 15: 🖥 模拟器视觉回归 + 收尾

**Files:**
- 可能修改 `assets/preview_page_12.png`（如需更新基准）

- [ ] **Step 1: 恢复模拟器工程并编译**

参照 CLAUDE.md「Two build systems」与记忆 `sim-build-broken-at-head`：用 `git show HEAD:CMakeLists.txt` 还原 sim 版根 CMakeLists（或按记忆中的 shim 配方），`cmake -B build && cmake --build build -j`。
Expected: `./build/weather_sim` 可运行。

- [ ] **Step 2: 第 12 页 IDLE 态截图回归**

Run:
```bash
./build/weather_sim --shoot 12 /tmp/weather_p12.ppm
python3 tools/cmp_shot.py 12 /tmp/weather_p12.ppm
```
Expected: 若已有 `assets/preview_page_12.png` 基准则 mean diff < 40 通过；若 UI 较初版有意改动导致失败，重新生成基准图并提交（与既有页面流程一致）。

- [ ] **Step 3: 交互验证四态动画**：`./build/weather_sim` 手动按麦克风，确认波纹/脉冲/聊天滚动正常（无固件时走 demo 回退）。

- [ ] **Step 4: 全量编译确认固件仍 OK**

Run: `pio run`
Expected: 构建成功。

- [ ] **Step 5: Commit（如更新了基准图）**

```bash
git add assets/preview_page_12.png
git commit -m "test(page12): update visual regression baseline"
```

---

## 完成标准（对照 spec §1 需求）

- [ ] 需求 1：按住麦克风图标录音并 Opus 流式上传，录音期间有波纹+图标动画（Task 5/6/12）。
- [ ] 需求 2：IO1 按键等效按住说话，全局生效+自动跳转（Task 14）。
- [ ] 需求 3：OTA 握手获取 ws 地址+验证码，绑定后完整对话，TTS 喇叭播放（Task 10/11/12）。
- [ ] 需求 4：stt/tts 实时替换写死假数据（Task 5/11/13）。

## 自审记录

- **spec 覆盖**：§5 音频→Task7；§5 Opus→Task9；§6 OTA/状态机/连接/listen/收发→Task10-12；
  §7 UI/动画/聊天→Task5-6/13；§7 IO1→Task14；§8 数据层→Task4；§9 配置→Task2-3；§10 启动→Task10 Step4；
  §11 测试→各任务 🔌/🖥 步骤 + Task15。全部有对应任务。
- **类型一致**：`xiaozhi_state_t`/`ui_xiaozhi_set_state`/`ui_xiaozhi_append_message`/`ui_xiaozhi_update_last_text`/
  `ui_xiaozhi_show_activation`/`ui_xiaozhi_set_press_handler`（Task4 声明 = Task5 实现 = Task10-12 调用）一致；
  `bsp_audio_*`（Task7 头 = Task8/12 调用）一致；`app_opus_*`（Task9 头 = Task11/12 调用）一致；
  `app_xiaozhi_press/release`（Task10 声明 = Task12 实现 = Task14 调用）一致；`app_config_get_client_id`（Task2 = Task10）一致。
- **已知外部不确定项**：OTA 响应 JSON 字段名（`websocket.url/token`、`activation.code`）与 `mac_address/uuid` 请求字段
  以实际 xiaozhi-server 返回为准，Task10 Step6 用串口实测响应校正；Opus 组件若 `78/esp-opus` 不可用则换 `esphome/micro-opus`（同 API）。
