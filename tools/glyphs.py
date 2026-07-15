#!/usr/bin/env python3
"""Print LVGL font subsets: line 1 ASCII-ish, line 2 CJK subset, line 3 full GB2312 CJK."""
import json
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
used = set()


def walk(node):
    if node.get("type") == "text":
        used.update(node.get("content", ""))
    for child in node.get("children", []):
        walk(child)


for filename in ("design.pen", "book.pen"):
    path = os.path.join(ROOT, filename)
    if not os.path.exists(path):
        continue
    with open(path, encoding="utf-8") as f:
        design = json.load(f)
    for page in design.get("children", []):
        walk(page)

common = (
    "北上广深圳市杭州成都重庆天津南京武汉西安苏州青岛沈阳长春哈尔滨"
    "星期一二三四五六日天今明后年月号时分秒"
    "晴多云阴小中大雨雪雷阵雾霾风转晴间"
    "温湿度体感室外费用模型剩余小周已正在连接可用网络名称访问地址网关子掩码代飞侠暂无"
    "设置音量屏幕亮度自动关于设备信息查看当前更新秒前消耗情况限制运行能操作息屏省式仅进入"
    "服务接口账号密码钥保存成功"
    "小智帮打开主机监控按住说话怎么样适合外出切换页面"
    "移动联通电"
    "：，。？！"
)

# CJK / fullwidth punctuation and symbols that appear in dynamic chat replies
# (Xiaozhi speech-to-text) but live in the CJK symbol rows, NOT the
# 0x4E00-0xA000 hanzi range scanned below — so they must be listed explicitly
# or they render as missing-glyph boxes (e.g. the reported "～"). Rendered by
# the Noto (CJK) font; halfwidth ASCII punctuation stays in ascii_subset.
cjk_punct = (
    "、。，；：？！…—－·～〜「」『』【】〔〕（）《》〈〉"
    "“”‘’％＃＆＊＠／＼｜＝＋℃　"
)

cjk_used = {c for c in used if "\u4e00" <= c <= "\u9fff"}
cjk = "".join(sorted(cjk_used | set(common) | set(cjk_punct)))
ascii_used = {c for c in used if c < "\u4e00"}
ascii_subset = "".join(
    sorted(
        set("0123456789 .,:;/%-°$↑↓›•()~!?@#&*+=_<>[]{}|\\^\"'")
        | ascii_used
        | set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ")
    )
)

# Full GB2312 hanzi set (6763 chars) for fonts that render dynamic Chinese
# text such as the Xiaozhi AI chat replies. Enumerated via the gb2312 codec
# and unioned with the curated subset so nothing already in use is dropped.
gb2312 = set(cjk_used) | set(common) | set(cjk_punct)
for cp in range(0x4E00, 0xA000):
    ch = chr(cp)
    try:
        ch.encode("gb2312")
    except UnicodeEncodeError:
        continue
    gb2312.add(ch)
cjk_full = "".join(sorted(gb2312))

print(ascii_subset)
print(cjk)
print(cjk_full)
