# 小智 AI 语音对话 — 硬件 & 模拟器手动验证清单

> 代码已全部实现并编译通过（`pio run` SUCCESS，Flash ~75%）。以下步骤需要**真机/模拟器运行时**，
> 无法由自动化完成，请逐项验证。对应计划：`2026-06-14-xiaozhi-ai-voice.md`。

## 前置：配置服务器地址

1. `pio run -t upload && pio device monitor -b 115200` 烧录并看日志。
2. 浏览器打开 `http://<设备IP>:8080`，登录（web 密钥），在 **“小智 OTA 地址”** 填
   `http://<服务器IP>:8003/xiaozhi/ota/`，保存。串口应出现 `POST /api/config -> ok`。重启设备。

## A. OTA 激活与绑定（Task 10）

- [ ] 串口出现 `device-id=.. client-id=..` 和 `OTA resp: {...}`。
- [ ] 首次未绑定：第 12 页（小智AI）麦克风文字区显示 **“验证码 XXXXXX”**。
- [ ] 到 manager-web 后台用该验证码把设备绑定到一个智能体。
- [ ] 绑定后串口出现 `activated, ws=ws://...`，屏幕文字回到“按住说话”。
  - ⚠ 若 OTA 响应字段名与代码假设不符（`websocket.url/token`、`activation.code`、请求里
    `mac_address`/`uuid`），按串口实际打印的 `OTA resp:` JSON 调整 `src/app_xiaozhi.c` `ota_check()`。

## B. WebSocket 与握手（Task 11）

- [ ] 串口可见 WebSocket 连接成功、收到服务器 `hello`（`s_ws_ready` 置位）。
- [ ] 断开网络再恢复，能自动重连并重新握手。

## C. 录音上行与识别（Task 12）

- [ ] 进第 12 页，**按住**麦克风图标说一句话：串口可见发 `listen start` → 二进制帧 → 松开发 `listen stop`。
- [ ] 收到 `{"type":"stt",...}`，聊天区出现**你说的话**（用户气泡，带时间）。
- [ ] 文字标签按 聆听中→思考中 切换。

## D. 回复文字与语音播放（Task 11/12）

- [ ] 收到 `tts sentence_start`，聊天区出现**小智回复**（助手气泡）。
- [ ] 收到二进制 opus，**喇叭播放**小智语音；播放时文字“说话中…”，结束回“按住说话”。
- [ ] CTRL(IO17) 在录/放时使能、空闲关闭，**无明显爆音**。
- [ ] 若播放静音：查串口是否出现 `opus decode failed`（采样率/缓冲问题）；确认服务器 TTS 采样率。

## E. IO1 物理按键（Task 14）

- [ ] 在**其它页面**按住 IO1：自动跳到第 12 页并开始录音；松开停止。与按图标行为一致。
- [ ] IO38 原“切屏幕亮灭”功能不受影响。

## F. 动画与聊天（Task 5/6/13）— 可在模拟器验证

- [ ] 真机进第 12 页只显示一条欢迎语（“你好，我是小智…”），不再是 4 条假对话。
- [ ] 录音时麦克风周围有**向外扩散+渐隐的同心圆波纹**（3 圈错相位）+ 图标呼吸脉冲。
- [ ] 多轮对话后聊天区能滚动、自动滚到底；超过 16 条时最旧的滚出。

### 模拟器（纯 UI 动画/聊天，不需服务器）
1. 恢复 sim 工程根 CMakeLists：`git show HEAD:CMakeLists.txt`（参照 CLAUDE.md「Two build systems」与
   记忆 `sim-build-broken-at-head` 的 shim 配方处理页面对固件符号的依赖）。
2. `cmake -B build && cmake --build build -j && ./build/weather_sim`
3. 第 12 页用鼠标按住麦克风区域→松开：应看到 聆听→思考→说话→空闲 的文字与动画切换、假对话追加。
4. 截图回归：`./build/weather_sim --shoot 12 /tmp/p12.ppm && python3 tools/cmp_shot.py 12 /tmp/p12.ppm`
   （若 UI 较基准有意改动而失败，重生成 `assets/preview_page_12.png` 基准并提交。）

## G. 音频驱动底层自测（Task 7/8/9，可选，便于排障）

如某环节不通，可临时在 `app_main` 末尾加自测代码（验证后删除）：
- 喇叭正弦波（Task 7 Step 5）：播 1 秒 440Hz，确认功放/喇叭通路。
- 麦克风环回（Task 8）：mic→spk 实时回放，确认麦克风通路；声音过大/小调 `bsp_audio.c` 的 `>> 14` 移位。
- Opus 编解码（Task 9 Step 5）：正弦→encode→decode→播放，串口看 encode 字节数（50~200）。

## 已知待真机调优项（来自最终代码 review）

- **麦克风增益 `>>14`**：偏激进可能削顶，按环回效果调整（`>>16` 减益 / `>>13` 增益）。
- **`s_ws` 并发**：已做句柄快照 + 录音中不重建的缓解；若高频断连压测出问题，再加互斥锁彻底消除。
- **WS 回调内 I2S 阻塞写**：长音频帧可能短暂占用 WS 事件循环；如有卡顿，改为 ringbuffer + 独立播放任务。
- **OTA 请求/响应字段名**：以服务器实际为准（见 A 节注意项）。
