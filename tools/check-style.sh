#!/bin/sh
# Style gate for shrewd-lvgl-vue.
#
#   1. clang-format - every .c/.h must match .clang-format (*.h.in and
#      template/ are excluded: they carry @VAR@ placeholders, and clang-format
#      mangles those).
#   2. clang-tidy  - .clang-tidy rules (initializer completeness,
#      braces around statements).
#   3. condition parens - a multi-operand condition wraps each
#      sub-condition in parentheses (tools/check-condition-parens.py).
#
# Usage: tools/check-style.sh
#   BUILD=<dir>          compile database for clang-tidy (default: build)
#   CLANG_FORMAT=<bin>   formatter to use (default: clang-format)
#   CLANG_TIDY=<bin>     checker to use   (default: clang-tidy)
#
# The two overrides exist because clang-format's output is version-specific:
# CI pins the same version that produced the committed formatting, otherwise
# the gate reports "drift" that is really just a toolchain difference.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(dirname "$here")
build="${BUILD:-build}"
fail=0

cd "$root"

echo "== clang-format"
for f in $(find library include tests tools \
               \( -name '*.c' -o -name '*.h' \) | sort); do
    case "$f" in
        *.in) continue ;;
        tools/reflect_gen_golden*) continue ;;  # machine output, not hand code
        *.gen.c|*.gen.h) continue ;;             # 机器生成(如字体子集)
        template/*) continue ;;  # 带 @VAR@ 占位符,clang-format 会改坏它
    esac
    if ! "${CLANG_FORMAT:-clang-format}" --dry-run --Werror "$f" > /dev/null 2>&1; then
        echo "format drift: $f"
        fail=1
    fi
done

echo "== clang-tidy"
tidy_args=""
if [ -f "$build/compile_commands.json" ]; then
    tidy_args="-p $build"
fi
for f in $(find library tests tools -name '*.c' | sort); do
    case "$f" in
        tools/reflect_gen_golden*) continue ;;  # machine output, not hand code
        *.gen.c|*.gen.h) continue ;;             # 机器生成(如字体子集)
    esac
    out=$("${CLANG_TIDY:-clang-tidy}" $tidy_args "$f" -- \
              -Iinclude -Iinclude/shrewd-basic-internal -Ilibrary/reflect \
              -std=c11 2> /dev/null \
          | grep -E 'warning: .*\[(cppcoreguidelines-init-variables|readability-braces-around-statements)\]' \
          || true)
    if [ -n "$out" ]; then
        echo "$out"
        fail=1
    fi
done

echo "== doc-api"
# 文档里的接口必须真的存在 —— 抓「文档还写着 ref_init」这类。
# 重构改名时文档漏改过三处,靠人记是记不住的。
if ! python3 tools/check-docs.py; then
    fail=1
fi

echo "== doxygen"
# 公开接口必须带 doxygen —— 参数、返回、所有权语义都在那里面写。
# 缺就红:这条不靠自觉(以前只查格式和括号,注释一直没人管)。
if ! python3 tools/check-doxygen.py; then
    fail=1
fi

echo "== condition parens"
if ! python3 "$here/check-condition-parens.py"; then
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    echo "style check FAILED"
    exit 1
fi
echo "style check passed"
