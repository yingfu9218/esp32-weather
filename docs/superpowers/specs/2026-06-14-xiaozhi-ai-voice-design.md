# 小智 AI 语音对话对接设计

> 日期：2026-06-14
> 目标：把 `ui_page12_xiaozhi_ai` 静态页面变成可用的小智 AI 语音助手，对接本机部署的开源
> `xiaozhi-esp32-server`（全模块：manager-api + manager-web + xiaozhi-server）。

## 1. 背景与目标

`ui/pages/ui_page12_xiaozhi_ai.c` 当前是一个静态页面：聊天气泡是写死的 4 条 demo，麦克风图标
`xiaozhi_mic_voice` 是一张静态图，没有任何交互或网络逻辑。

本设计实现以下四项需求：

1. **按住说话录音上传**：按住小智页的麦克风图标时，启动 ICS-43434 麦克风录音、Opus 编码、通过
   WebSocket 实时流式上传 xiaozhi-server；录音期间页面有波纹 + 麦克风图标动画。
2. **IO1 物理按键**：ESP32-S3 的 IO1（U8 轻触开关）按下时，与按住麦克风图标等效（**全局生效**：
   非小智页时先自动跳转到小智页再开始录音）。
3. **对接 xiaozhi-server**：通过标准 OTA 握手获取 WebSocket 地址 + 首次激活验证码，绑定后进行
   完整语音对话（ASR → LLM → TTS），TTS 语音用 NS4168 功放 + 喇叭播放出来。
4. **聊天记录实时展示**：用 WebSocket 下发的 `stt`（用户语音识别文本）和 `tts`（小智回复文本）
   实时替换写死的假数据。

### 范围

- ✅ 完整语音对话闭环：录音上行 + 文字显示 + TTS 语音播放。
- ✅ 标准 OTA 激活握手 + 设备绑定。
- ✅ 推送说话（push-to-talk，manual 模式），无需设备端唤醒词/VAD。
- ❌ 不做：设备端唤醒词、连续对话/实时打断的复杂 VAD（仅保留 SPEAKING 时按下打断的简单 barge-in）、
  从 manager-api 拉取历史聊天记录（仅展示本次会话 WebSocket 下发的内容）、固件 OTA 升级（OTA 握手
  预留了 firmware 字段但本期不实现升级动作）。

## 2. 硬件前提（来自 `原理图分析记录v2.md`，已实测确认）

- 主控：ESP32-S3-WROOM-1-N16R8（16MB Flash / 8MB Octal PSRAM）。
- **麦克风 ICS-43434**（I2S MEMS）：WS=IO6，SCK/BCLK=IO16，SD/DIN=IO15，LR=GND（左声道），VDD=3V3。
- **功放 NS4168**（I2S D 类）：CTRL=IO17（使能），LRCLK/WS=IO18，BCLK=IO21，SDATA/DOUT=IO3，VDD=VSYS。
- 两条独立 I2S（S3 共 2 个 I2S 控制器，麦克风/功放各占一个）。
- **按键 IO1**：U8 经 R12(10k) → IO1，当前固件未使用（现有 `app_button.c` 用的是 IO38/U9）。
- microSD（1-bit）可用作可选缓冲，本期不用。

## 3. 服务器前提（来自 `~/python/xiaozhi-esp32-server`）

- 部署模式：**全模块**。`xiaozhi-server` 从 manager-api 读取每设备配置
  （`data/.config.yaml` 中 `manager-api.url = http://127.0.0.1:8002/xiaozhi`，已配 secret）。
- 端口：WebSocket `server.port = 8000`，路径 `/xiaozhi/v1/`；HTTP/OTA `server.http_port = 8003`，
  OTA 路径 `/xiaozhi/ota/`；manager-api `8002`。
- 服务器音频默认：Opus，TTS 输出 `sample_rate = 24000`，`channels = 1`，`frame_duration = 60`。
- **激活绑定不可绕开**：全模块模式下，未绑定设备连接时服务器返回激活验证码，需在 manager-web 后台
  输入验证码把设备绑定到一个智能体（决定人格/音色/LLM）。
- 关键消息（已读服务器源码确认）：
  - 设备→服务器：`hello`、`listen`（state=start/stop/detect，mode=manual）、`abort`、二进制 opus 帧。
  - 服务器→设备：`hello`、`stt`（`{"type":"stt","text":...,"session_id":...}`）、
    `tts`（`{"type":"tts","state":"start|sentence_start|sentence_end|stop","text":...}`）、
    `llm`（emotion）、二进制 opus 帧（TTS 音频）。

## 4. 总体架构

UI 层（`ui/`）保持平台无关、模拟器可编译；音频/网络/协议全部在固件层（`src/`）；两层通过
`ui_data.h` 的 setter + 一组注册回调解耦。页面**不直接引用任何 `app_*` 符号**，以免加重模拟器
在 HEAD 无法独立编译的问题（见记忆 `sim-build-broken-at-head`）。

```
ui/ (平台无关)
  ui_page12_xiaozhi_ai.c
    - 麦克风图标 → 可按压 (PRESSED/RELEASED/PRESS_LOST)
    - 波纹 + 图标动画 (LVGL anim, 由 state 驱动)
    - 聊天气泡列表 (实时增量)
    - 状态/验证码指示
  ui_data.h 扩展 (见 §8)
        ▲ 注册回调            │ setter ↓ (持 LVGL 锁)
src/ (仅固件)
  app_xiaozhi.c   协议状态机/会话控制器 (核心)
    · OTA 激活  · esp_websocket_client  · hello/listen/stt/tts  · 收发 opus
       ▲ press/release      ▲ PCM↔opus            ▲ json/bin
  app_button.c(+IO1)   app_opus.c        esp_websocket_client(组件)
                          ▲      ▲
                   bsp_audio_mic  bsp_audio_spk   (bsp_audio.c)
                   ICS-43434      NS4168
  app_config.c (+xiaozhi_ota_url)   main.c   src/web/bg.html
```

**新增文件**：`src/bsp_audio.c/.h`、`src/app_opus.c/.h`、`src/app_xiaozhi.c/.h`。
**改动文件**：`ui/pages/ui_page12_xiaozhi_ai.c`、`ui/ui_data.h`、`ui/ui.c`（按需暴露异步跳转/热区扩展）、
`src/app_button.c`、`src/app_config.c/.h`、`src/main.c`、`src/CMakeLists.txt`、`src/web/bg.html`。
**新增托管组件**：`espressif/esp_websocket_client`、Opus 编解码组件（实现期确认具体包，候选
`esp-libopus` / `78/esp_opus_encoder`）；cJSON 用 IDF 自带。

## 5. 音频管线（`bsp_audio.c` + `app_opus.c`）

用 ESP-IDF 新版 `i2s_std` 驱动，两个 I2S 控制器：

| | 麦克风 ICS-43434 | 喇叭功放 NS4168 |
|---|---|---|
| I2S 控制器 | `I2S_NUM_0`（RX） | `I2S_NUM_1`（TX） |
| 引脚 | WS=IO6, BCLK=IO16, DIN=IO15 | WS=IO18, BCLK=IO21, DOUT=IO3 |
| 使能 | LR=GND | CTRL=IO17：录/放拉高，空闲拉低（省电+消爆音） |
| 格式 | 32-bit slot 取高 16-bit → PCM16 | PCM16 |
| 采样率 | 16000Hz 单声道 | 24000Hz 单声道（按服务器 hello 返回值初始化） |

Opus（`app_opus.c`）：
- 上行编码：16kHz / 单声道 / 帧长 60ms（960 样本）/ application=VOIP / 码率 ~24kbps / 低复杂度。
- 下行解码：按服务器 hello 的 `audio_params.sample_rate`（默认 24000）初始化解码器。
- Opus 帧 ~100–240 字节，PCM 60ms@16k 单声道 = 1920 字节；缓冲区走 PSRAM。

线程模型（更新 UI 一律持 `lvgl_port_lock`）：
- `mic_task`：录音激活时循环 读 I2S → Opus 编码 → WebSocket 发二进制帧；松开即停。
- 播放：WebSocket 收到二进制 opus → 解码 → 写播放 ringbuffer → I2S TX（独立 `spk_task` 消费）。
- WebSocket 收发在 `esp_websocket_client` 自带事件任务里。

## 6. 协议状态机与 OTA 激活（`app_xiaozhi.c`）

### 设备身份
- `Device-Id` = WiFi MAC（`esp_read_mac`，`aa:bb:cc:dd:ee:ff`）。
- `Client-Id` = 首次开机生成的 UUID，存 NVS（经 `app_config`）。

### OTA 激活流程（联网后执行）
```
1. 读 NVS xiaozhi_ota_url；空 → UNCONFIGURED，页面提示"请在 web 配置页填服务器地址"
2. HTTP POST {ota_url}
     headers: Device-Id, Client-Id
     body(cJSON): { mac, board, application{version} ... }
   解析响应:
     · websocket.url / websocket.token → 暂存
     · 若含 activation.code → ACTIVATING, ui_xiaozhi_show_activation(code)
3. ACTIVATING：屏幕显示验证码 → 用户在 manager-web 输入绑定到智能体；
   设备每隔数秒重试 POST OTA，直到响应不再带 activation → 转 4
4. 已激活：用 websocket.url + token 连接
```

### WebSocket 连接
- 连 `ws://<ip>:8000/xiaozhi/v1/`（来自 OTA 响应）。
- headers：`Authorization: Bearer <token>`、`Device-Id`、`Client-Id`、`Protocol-Version: 1`。
- 连上发 `hello`：
  ```json
  {"type":"hello","version":1,"transport":"websocket",
   "audio_params":{"format":"opus","sample_rate":16000,"channels":1,"frame_duration":60}}
  ```
- 收服务器 `hello`，取 `session_id` 与 TTS `sample_rate`（用于喇叭解码/播放）。断线自动重连。

### 状态机

| 状态 | 含义 | 进入动作 |
|---|---|---|
| `UNCONFIGURED` | 没配服务器地址 | 提示配置 |
| `ACTIVATING` | 等待后台绑定 | 显示验证码 |
| `IDLE` | 已连接就绪 | 麦克风图标静止 |
| `LISTENING` | 录音上传中 | 波纹+图标动画；发 `listen start (manual)` |
| `THINKING` | 等服务器识别/回复 | 图标"思考"动画 |
| `SPEAKING` | 播放 TTS | 播放动画 |

### 按压语义（IO1 与图标共用同一对回调）
- `IDLE` 按下 → `LISTENING`；松开 → 发 `{"type":"listen","state":"stop"}` → `THINKING`。
  按下时发 `{"type":"listen","state":"start","mode":"manual"}` 并启动 mic_task。
- 收 `tts start` → `SPEAKING`；收 `tts stop` → `IDLE`。
- `SPEAKING` 时按下 → 发 `{"type":"abort"}` 打断，立即开始新一轮 `LISTENING`（简单 barge-in）。
- `PRESS_LOST`（手指划出热区）等同松开处理，避免卡在 LISTENING。

### 收到消息 → 动作

| 消息 | 动作 |
|---|---|
| `{"type":"stt","text":...}` | `ui_xiaozhi_append_message(USER, text, HH:MM)` |
| `{"type":"tts","state":"sentence_start","text":...}` | 追加/累积到当前助手气泡 |
| `{"type":"tts","state":"stop"}` | 本轮结束 → IDLE |
| `{"type":"llm","emotion":...}` | 本期忽略（预留） |
| 二进制帧 | Opus 解码 → 喇叭播放 |

时间戳用设备本地时间（`app_time`）生成 `HH:MM`。

## 7. UI 改动（`ui_page12_xiaozhi_ai.c`）

### 麦克风按压与动画
- `xiaozhi_mic_voice` 静态底图保留作静止态；在其上**叠加代码绘制的 LVGL 动画对象**，不新增美术资源：
  - 波纹：2–3 个同心圆环（`lv_obj`，仅描边、透明填充），`lv_anim` 循环放大半径 + 渐隐，错相位，
    约 1.2s/轮。
  - 麦克风图标：`lv_image_set_scale` 呼吸脉冲（100%↔112%）+ 青色辉光。
- 按压检测：扩展热区，支持 `LV_EVENT_PRESSED / RELEASED / PRESS_LOST`，分别调用注册进来的
  `press_cb / release_cb`（经 `ui_xiaozhi_set_press_handler` 注册）。

### 状态动画表

| 状态 | 波纹 | 麦克风图标 | 文字标签 |
|---|---|---|---|
| IDLE | 无 | 静止 | "按住说话" |
| LISTENING | 向外扩散循环 | 青色脉冲 | "聆听中…" |
| THINKING | 停 | 变暗 + 三点/转圈 | "思考中…" |
| SPEAKING | 同步轻脉冲（助手色） | 轻脉冲 | "说话中…" |
| ACTIVATING | 无 | 变暗 | "验证码  XXXXXX" |

### 聊天实时展示
- `XIAOZHI_MESSAGE_MAX` 4 → 16；`XIAOZHI_MESSAGE_TEXT_MAX` 160 → 256；气泡高度上限放宽并允许容器滚动。
- 新增 `ui_xiaozhi_append_message()`：环形缓冲追加 → 重渲染 → `lv_obj_scroll_to_y` 滚到底。
- 新增 `ui_xiaozhi_update_last_text()`：TTS 同一轮多句累积进同一助手气泡。
- 启动 demo 数据**仅在未注册固件回调时（模拟器）**保留；真机首次进入即清空，等真实对话。

### 按键 IO1（`app_button.c`）
- 保留现有 IO38（U9，切屏幕亮灭）逻辑不变。
- 新增 IO1（U8）轮询 + 防抖，复用现有 button_task 风格（或并入同一任务扫描两个脚）。
- 语义：**全局按住说话 + 自动跳转**——IO1 按下若不在小智页，先 `ui_nav_to_async` 跳到小智页再开始
  `LISTENING`；松开停止。通过 `app_xiaozhi` 暴露的 press/release 接口触发，与图标共用一条路径。

## 8. 数据层接口（`ui_data.h` 扩展）

```c
typedef enum {
    XIAOZHI_STATE_UNCONFIGURED,
    XIAOZHI_STATE_ACTIVATING,
    XIAOZHI_STATE_IDLE,
    XIAOZHI_STATE_LISTENING,
    XIAOZHI_STATE_THINKING,
    XIAOZHI_STATE_SPEAKING,
} xiaozhi_state_t;

void ui_xiaozhi_set_state(xiaozhi_state_t state);              // 驱动动画/文字
void ui_xiaozhi_append_message(xiaozhi_message_role_t role,
                               const char *text, const char *time);
void ui_xiaozhi_update_last_text(const char *text);           // TTS 流式累积
void ui_xiaozhi_show_activation(const char *code);            // 显示验证码
void ui_xiaozhi_set_press_handler(void (*press)(void *user),
                                  void (*release)(void *user), void *user);
```

- 现有 `ui_xiaozhi_update()` 保留（首屏/模拟器 demo 用）。
- 所有 setter 必须在持有 `lvgl_port_lock` 的上下文调用（固件侧在 WebSocket/任务回调里加锁）。

## 9. 配置（`app_config` + web 配置页）

- `app_config_t` 增加 `char xiaozhi_ota_url[128];`（如 `http://192.168.x.x:8003/xiaozhi/ota/`）。
- `src/web/bg.html`（端口 8080 的 web 配置表单）增加一个输入框，保存进 NVS。
- `app_xiaozhi` 注册 `app_config_register_observer`，地址变更后重新执行 OTA 流程。
- `Client-Id` UUID 单独存一个 NVS 键，首次生成。

## 10. 启动与初始化（`main.c`）

`app_main()` 在现有服务之后追加：
```c
bsp_audio_init();    // 双 I2S
app_opus_init();     // 编解码器
app_xiaozhi_init();  // 读配置→联网后跑 OTA→连 ws
app_button_init();   // 已存在，内部加 IO1
```
`app_xiaozhi` 内部等待 WiFi 获取 IP（复用 `app_wifi` 的状态/事件）后再启动 OTA。

## 11. 测试策略

无单元测试框架，回归靠可视化 + 真机分阶段联调。

### 模拟器（UI/动画）
- 加一个 sim stub（仅模拟器编译）：注册一对假的 press/release，按下后用定时器驱动
  `set_state(LISTENING→THINKING→SPEAKING→IDLE)` 并 `append_message` 假对话，验证四态动画与聊天滚动。
- 用 `./build/weather_sim --shoot 12 /tmp/p12.ppm` 对 IDLE 态截图，`tools/cmp_shot.py 12 ...` 回归。
- 注意：当前 sim 在 HEAD 需 shim 才能编译（见记忆 `sim-build-broken-at-head`）；本设计保证 page12
  不新增对固件符号的直接依赖。

### 真机（分阶段）
1. **OTA 通**：配置 OTA 地址 → 串口看 POST 成功、屏幕显示验证码 → manager-web 绑定 → 不再返回验证码。
2. **上行 ASR 通**：按住说话 → 串口看 ws 已发 listen start/opus/stop → 收到 `stt` 文本 → 用户气泡出现。
3. **TTS 文字通**：收到 `tts sentence_start` → 助手气泡出现并累积。
4. **TTS 播放通**：收到二进制 opus → 解码 → 喇叭出声；CTRL(IO17) 使能/关闭正确，无明显爆音。
5. **IO1 通**：任意页按 IO1 → 自动跳小智页并开始录音；松开停止。

## 12. 风险与注意

- **IO3 是 strapping 脚**（NS4168 SDATA）：I2S TX 推挽信号开机会翻转，原理图已如此布线，固件正常使用
  即可，但需确认上电时序不影响启动（必要时延迟使能 CTRL）。
- **Opus 组件选型**：需在实现期确认 ESP-IDF 可用的 Opus 编解码托管组件并验证编译/内存占用。
- **CPU/内存**：Opus 编解码 + WebSocket + LVGL 同跑，确认任务优先级与 PSRAM 使用，避免影响 LVGL 刷新。
- **协议细节**：`hello`/`listen`/`tts` 的确切字段以 xiaozhi-server 源码与官方协议文档为准，实现期对照联调。
- **背光电流**（与本功能无关，原理图遗留）：R5=2.2Ω 在 MOSFET 下可能超 200mA，属硬件待实测项，不阻塞本期。

## 13. 实现顺序建议

1. `bsp_audio`（双 I2S 跑通：麦克风录到 PCM、喇叭播 PCM 正弦波自测）。
2. `app_opus`（PCM↔opus 自测）。
3. `app_xiaozhi` 骨架 + OTA 激活（拿到 ws 地址/验证码，屏幕显示验证码、完成绑定）。
4. WebSocket + hello + listen + 上行 opus + 收 `stt`（用户气泡）。
5. 收 `tts` 文字（助手气泡）+ 收二进制 opus 播放。
6. `ui_page12` 按压事件 + 四态动画 + 聊天实时展示。
7. `app_button` IO1 全局按住说话 + 自动跳转。
8. `app_config` + web 表单 OTA 地址；模拟器 stub + 截图回归。
