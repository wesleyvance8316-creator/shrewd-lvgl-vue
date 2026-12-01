#!/bin/sh
# 给 demo 生成**中文字体子集**(LVGL 的 `lv_font_t`)。
#
# LVGL 自带的 Montserrat 只有拉丁字形,中文一律渲染成方块。中日韩字形有
# 几万个,整套塞进嵌入式里不现实,所以做**子集**:把源码里真正会显示出来的
# 字挑出来,生成一个小字体。
#
# 三个外部工具,缺哪个都得先装(见下):
#   - fontTools   从 .ttc 里抽出 SC 那一面  → sudo apt install python3-fonttools
#   - lv_font_conv 生成 LVGL 字体          → npm install -g lv_font_conv
#   - Noto Sans CJK 字体文件               → sudo apt install fonts-noto-cjk
#
# 用法:
#   tools/build-font.sh
#
# 环境变量(都有默认值,一般不用管):
#   SHREWD_CJK_TTC   源字体(Noto 的 .ttc 打包)
#   SHREWD_FONT_SRC  扫描哪些源码(取里面的**字符串字面量**)
#   SHREWD_FONT_OUT  输出目录(demo_cjk_font.c/.h)
#   SHREWD_FONT_NAME 生成的符号名
#
# **改了界面文案就重跑一次** —— 字符集是扫描出来的,新字不在源码里就没得渲染。
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(dirname "$here")
cd "$root"

TTC="${SHREWD_CJK_TTC:-/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc}"
SRC="${SHREWD_FONT_SRC:-examples/demo/src}"
OUT="${SHREWD_FONT_OUT:-examples/demo/src/font}"
NAME="${SHREWD_FONT_NAME:-demo_cjk_font}"
SIZE="${SHREWD_FONT_SIZE:-16}"

die() {
    echo "build-font: $*" >&2
    exit 1
}

[ -f "$TTC" ] || die "找不到源字体: $TTC(装 fonts-noto-cjk,或设 SHREWD_CJK_TTC)"
command -v lv_font_conv >/dev/null 2>&1 ||
    die "lv_font_conv 没装。请执行: npm install -g lv_font_conv"
python3 -c 'import fontTools' 2>/dev/null ||
    die "fontTools 没装。请执行: sudo apt install -y python3-fonttools"

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# --- 1. 从 .ttc 里抽出 SC 那一面 -------------------------------------------
# lv_font_conv 认不了 .ttc(TrueType Collection 的签名是 'ttcf'),
# 得先导成普通 .ttf。挑简体那一面:简繁字形不同(如「返/返」「设/設」)。
ttf="$tmp/noto-sc.ttf"
TTTC="$TTC" TTTTF="$ttf" python3 - <<'PY'
import os
from fontTools.ttLib import TTCollection

coll = TTCollection(os.environ["TTTC"])
pick = None
for f in coll.fonts:
    name = f["name"].getDebugName(1) or ""
    if "Noto Sans CJK SC" == name:
        pick = f
        break
if pick is None:  # 没有严格匹配就退回第一个,总比失败强
    print("build-font: 没找到 'Noto Sans CJK SC' 面,用 .ttc 的第一个")
    pick = coll.fonts[0]
else:
    print("build-font: 字体面 =", pick["name"].getDebugName(1))
pick.save(os.environ["TTTTF"])
PY

# --- 2. 扫出源码里真正会显示的字 -------------------------------------------
# 只取**字符串字面量** —— 注释不会被渲染,没必要进字体。转义写法(如
# "\344\270\255")认不出来;源码里直接写 UTF-8 就没问题。
chars="$tmp/chars.txt"
SRCPATH="$SRC" python3 - <<'PY' > "$chars"
import os
import re

seen = set()
for root, _, files in os.walk(os.environ["SRCPATH"]):
    for name in sorted(files):
        if not name.endswith((".c", ".h")):
            continue
        if ".gen." in name:  # 生成物自己也在这个目录里,不能喂回字符集(会自增)
            continue
        with open(os.path.join(root, name), encoding="utf-8") as fh:
            text = fh.read()
        for m in re.finditer(r'"(?:[^"\\\n]|\\.)*"', text):
            seen |= {ch for ch in m.group(0) if ord(ch) > 0x7F}
print("".join(sorted(seen)), end="")
PY

n=$(python3 -c "print(len(open('$chars',encoding='utf-8').read()))")
echo "build-font: 字符集 $n 个非 ASCII 字符(来自 $SRC 的字符串字面量)"

# --- 3. 生成 -------------------------------------------------------------
# **必须 --no-compress** —— lv_font_conv 默认把字形位图压成 COMPRESSED 格式
# (`bitmap_format = 1`),而那要 LVGL 打开 `LV_USE_FONT_COMPRESSED`。本工程的
# lv_conf.h 没开,于是字形全被解成空:文字排得出位置,却一个像素都不画
# (`LV_USE_FONT_PLACEHOLDER` 也是 0,连方块都不给)。不压缩就没事。
mkdir -p "$OUT"
lv_font_conv \
    --font "$ttf" \
    --range 0x20-0x7E \
    --symbols "$(cat "$chars")" \
    --size "$SIZE" \
    --bpp 4 \
    --no-compress \
    --format lvgl \
    --lv-font-name "$NAME" \
    -o "$OUT/$NAME.gen.c"

# 生成完再确认一次:压缩位图是**静默**失效(不报错、不给方块),只能自己拦。
if grep -q 'bitmap_format = [12]' "$OUT/$NAME.gen.c"; then
    die "$OUT/$NAME.gen.c 还是压缩位图,字形会一个像素都画不出来(检查 --no-compress)"
fi

# lv_font_conv 只出 .c,头自己写 —— 符号名与上面的 --lv-font-name 一致。
cat > "$OUT/$NAME.gen.h" <<EOF
/**
 * @file $NAME.gen.h
 * @brief demo 的中文字体子集(**生成物,别手改**)。
 *
 * 由 \`tools/build-font.sh\` 生成 —— 改了界面文案就重跑一次,
 * 否则新字渲染成方块。
 */
#ifndef DEMO_CJK_FONT_H
#define DEMO_CJK_FONT_H

#include "lvgl/lvgl.h"

extern const lv_font_t $NAME;

#endif /* DEMO_CJK_FONT_H */
EOF

echo "build-font: $OUT/$NAME.gen.c(+.gen.h)  字号 $SIZE"
