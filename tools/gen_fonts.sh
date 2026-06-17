#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FDIR="$ROOT/tools/fonts"
OUT="$ROOT/ui/assets"
mkdir -p "$FDIR" "$OUT"

python3 -c "import fontTools" 2>/dev/null || python3 -m pip install fonttools

INTER_VAR="$FDIR/InterVar.ttf"
NOTO_VAR="$FDIR/NotoSansSCVar.ttf"

if [ ! -f "$INTER_VAR" ]; then
  curl -L --retry 5 --retry-delay 2 -o "$INTER_VAR" \
    "https://raw.githubusercontent.com/google/fonts/main/ofl/inter/Inter%5Bopsz,wght%5D.ttf"
fi

if [ ! -f "$NOTO_VAR" ]; then
  curl -L --retry 5 --retry-delay 2 -o "$NOTO_VAR" \
    "https://raw.githubusercontent.com/notofonts/noto-cjk/main/google-fonts/NotoSansSC%5Bwght%5D.ttf"
fi

inst() {
  python3 -m fontTools.varLib.instancer "$1" wght="$2" -o "$3" >/dev/null
}

for w in 500 600 700 800; do
  inst "$INTER_VAR" "$w" "$FDIR/Inter-$w.ttf"
done

for w in 500 700 900; do
  inst "$NOTO_VAR" "$w" "$FDIR/Noto-$w.ttf"
done

GLYPHS_OUT="$(python3 "$ROOT/tools/glyphs.py")"
ASCII="$(printf '%s\n' "$GLYPHS_OUT" | sed -n '1p')"
CJK="$(printf '%s\n' "$GLYPHS_OUT" | sed -n '2p')"
CJK_FULL="$(printf '%s\n' "$GLYPHS_OUT" | sed -n '3p')"

# Fonts that must render arbitrary dynamic Chinese get the full GB2312 set;
# every other font keeps the curated subset to stay small. Match against the
# "size_weight" font name.
#   font_ui_11_500 - Xiaozhi chat bubbles (both roles, dynamic speech-to-text)
#   font_ui_14_500 - WiFi SSID names (list + connected + password page title)
FULL_CJK_FONTS="font_ui_11_500 font_ui_14_500"

PAIRS="11:500:500 12:500:500 12:600:500 13:500:500 13:700:700 14:500:500 14:600:500 14:700:700 15:500:500 16:500:500 16:600:500 16:700:700 17:700:700 18:600:500 18:700:700 18:800:900 20:600:500 20:700:700 20:800:900 26:600:500 26:700:700 36:800:900 52:800:900"

HDR="$ROOT/ui/ui_fonts.h"
{
  echo "#ifndef UI_FONTS_H"
  echo "#define UI_FONTS_H"
  echo '#include "lvgl.h"'
} > "$HDR"

for pair in $PAIRS; do
  IFS=: read -r size weight noto_weight <<< "$pair"
  name="font_ui_${size}_${weight}"
  cjk_symbols="$CJK"
  case " $FULL_CJK_FONTS " in
    *" $name "*) cjk_symbols="$CJK_FULL" ;;
  esac
  lv_font_conv --size "$size" --bpp 4 --format lvgl --no-compress \
    --font "$FDIR/Inter-$weight.ttf" --symbols "$ASCII" \
    --font "$FDIR/Noto-$noto_weight.ttf" --symbols "$cjk_symbols" \
    --lv-font-name "$name" -o "$OUT/$name.c"
  echo "LV_FONT_DECLARE($name);" >> "$HDR"
done

echo "#endif" >> "$HDR"
echo "Generated 23 fonts and ui/ui_fonts.h"
