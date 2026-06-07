# 图片/图标/字体 C 文件重新生成说明

当前工程里主要有两类会生成 `.c` 的资源：

- 字体 `.c`：`ui/assets/font_ui_*.c`
- 图片/图标 `.c`：`ui/assets/icon_*.c`、`ui/assets/static_page_*.c`、`ui/assets/background.c`

## 1. 新中文文字显示异常：重新生成字体 `.c`

当前字体是“子集字体”，只把 `tools/glyphs.py` 收集到的字符写进 `ui/assets/font_ui_*.c`。如果后续新增中文、符号、英文字符但没有加入字体子集，界面显示时可能出现缺字或乱码。

### 添加新的中文字符

编辑：

```text
tools/glyphs.py
```

把新文字中可能出现的中文字符加入 `common = (...)` 字符串。例如：

```python
common = (
    ...
    "连接失败密码错误正在连接连接成功"
)
```

如果新增的是英文、数字或符号，也要确认 `ascii_subset` 中包含对应字符。例如 `+`、`_`、`#`、`?` 等符号当前不一定都有。

### 重新生成字体 C 文件

执行：

```bash
bash tools/gen_fonts.sh
cmake --build build -j
```

会更新：

```text
ui/assets/font_ui_*.c
ui/ui_fonts.h
```

## 2. 新天气图标或图片资源：重新生成图片 `.c`

当前天气图标资源在：

```text
assets/icon_wx_*.png
```

当前天气枚举在：

```text
ui/ui_data.h
```

当前天气图标映射在：

```text
ui/assets/ui_assets.c
ui/assets/ui_assets.h
```

### 添加新的 PNG 图片

把新 PNG 放到 `assets/` 目录，例如：

```text
assets/icon_wx_fog.png
assets/icon_wx_haze.png
assets/icon_wx_windy.png
assets/icon_wx_night.png
```

### 修改资源生成脚本

编辑：

```text
tools/gen_assets.py
```

把新图片的文件名 stem 加到 `ICON` 列表中：

```python
"icon_wx_fog",
"icon_wx_haze",
"icon_wx_windy",
"icon_wx_night",
```

### 重新生成图片 C 文件

执行：

```bash
python3 tools/gen_assets.py
```

会生成或更新：

```text
ui/assets/icon_wx_fog.c
ui/assets/icon_wx_haze.c
ui/assets/icon_wx_windy.c
ui/assets/icon_wx_night.c
```

## 3. 扩展天气枚举和映射

如果新增的是天气图标，还需要让业务数据能引用它。

### 修改天气枚举

编辑：

```text
ui/ui_data.h
```

在 `weather_icon_t` 中增加枚举值，例如：

```c
typedef enum {
    WX_SUNNY,
    WX_PARTLY,
    WX_CLOUDY,
    WX_RAIN,
    WX_THUNDER,
    WX_SNOW,
    WX_FOG,
    WX_HAZE,
    WX_WINDY,
    WX_NIGHT
} weather_icon_t;
```

### 增加图片声明

编辑：

```text
ui/assets/ui_assets.h
```

增加：

```c
LV_IMAGE_DECLARE(icon_wx_fog);
LV_IMAGE_DECLARE(icon_wx_haze);
LV_IMAGE_DECLARE(icon_wx_windy);
LV_IMAGE_DECLARE(icon_wx_night);
```

### 增加枚举到图片的映射

编辑：

```text
ui/assets/ui_assets.c
```

在 `ui_weather_icon()` 中增加：

```c
case WX_FOG:   return &icon_wx_fog;
case WX_HAZE:  return &icon_wx_haze;
case WX_WINDY: return &icon_wx_windy;
case WX_NIGHT: return &icon_wx_night;
```

## 4. 编译验证

资源和字体重新生成后，执行：

```bash
cmake --build build -j
```

如果要做页面截图回归，可以执行：

```bash
for p in $(seq 1 10); do
  ./build/weather_sim --shoot "$p" "/tmp/weather_p$p.ppm"
  python3 tools/cmp_shot.py "$p" "/tmp/weather_p$p.ppm"
done
```

## 5. 使用方式

天气时钟页和天气预报页都通过 `weather_icon_t icon` 更新图标。

真实天气数据接入时，只需要把数据结构里的 `icon` 设置为对应枚举值，例如：

```c
forecast_data_t data = {
    .day = {
        {"06/06", "今天", "雾", WX_FOG, "25°C / 20°C", "80%"},
        {"06/07", "明天", "霾", WX_HAZE, "27°C / 21°C", "72%"},
        {"06/08", "后天", "大风", WX_WINDY, "26°C / 19°C", "60%"},
    }
};

ui_forecast_update(&data);
```

如果文字里出现了新的中文，比如“雾”“霾”“大风”，也要先把这些字加入 `tools/glyphs.py` 并重新执行 `bash tools/gen_fonts.sh`。
