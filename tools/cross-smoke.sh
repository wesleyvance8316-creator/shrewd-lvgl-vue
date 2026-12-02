#!/bin/sh
# 交叉编译 + qemu 跑测试:arm64 与 arm32 各一轮。
#
#   tools/cross-smoke.sh              # 两个架构都跑
#   tools/cross-smoke.sh arm64        # 只跑一个
#   tools/cross-smoke.sh armhf --clean
#
# 每一轮四步:交叉编译依赖 → 交叉编译框架与测试 → **qemu 下跑 ctest**。
# 测试被 `CMAKE_CROSSCOMPILING_EMULATOR` 包一层,所以 `ctest` 一行不用改。
#
# 这验的是「框架在 ARM 上编译得过、跑得对」,不是板子 BSP(内核 / 驱动 / 触摸屏
# 那些要真板子或 qemu-system + 发行版镜像,验的是 BSP 不是框架)。
# 详见 cmake/toolchain-*.cmake 的说明。
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(dirname "$here")

want=""
clean=0
for arg in "$@"; do
    case "$arg" in
        arm64 | aarch64 | armhf | arm32)
            want=$arg
            ;;
        --clean)
            clean=1
            ;;
        -h | --help)
            echo "usage: tools/cross-smoke.sh [arm64|armhf] [--clean]"
            exit 0
            ;;
        *)
            echo "cross-smoke: unknown option: $arg" >&2
            exit 2
            ;;
    esac
done

# 标准化:arm64/aarch64 一个,armhf/arm32 一个。
case "$want" in
    aarch64) want=arm64 ;;
    arm32) want=armhf ;;
esac

fail=0
done_list=""

# 预检:缺工具就直说缺什么、怎么装 —— 别等到链接期才报一堆「file in wrong format」。
# 这里点名 **g++**:lvgl 是 `LANGUAGES C CXX`,不钉 C++ 编译器就会捞到宿主的
# x86 g++,`CMAKE_SIZEOF_VOID_P` 随之变成 8(见 cmake/toolchain-*.cmake)。
check_tool() {
    if ! command -v "$1" >/dev/null 2>&1; then
        echo "cross-smoke: 缺工具 $1" >&2
        echo "  请执行: sudo apt install -y $2" >&2
        return 1
    fi
}

preflight() {
    arch=$1
    bad=0
    case "$arch" in
        arm64)
            check_tool aarch64-linux-gnu-gcc gcc-aarch64-linux-gnu || bad=1
            check_tool aarch64-linux-gnu-g++ g++-aarch64-linux-gnu || bad=1
            check_tool qemu-aarch64 qemu-user || bad=1
            ;;
        armhf)
            check_tool arm-linux-gnueabihf-gcc gcc-arm-linux-gnueabihf || bad=1
            check_tool arm-linux-gnueabihf-g++ g++-arm-linux-gnueabihf || bad=1
            check_tool qemu-arm qemu-user || bad=1
            ;;
    esac
    return "$bad"
}

# run_one <arch>
run_one() {
    arch=$1
    tc="$root/cmake/toolchain-$arch.cmake"
    prefix="$root/build-$arch/prefix"
    tree="$root/build-$arch/deps"
    build="$root/build-$arch"

    echo "================ $arch ================"
    if ! preflight "$arch"; then
        done_list="$done_list $arch:SKIP(缺工具)"
        fail=1
        return
    fi
    if [ "$clean" -eq 1 ]; then
        rm -rf "$root/build-$arch"
    fi

    # 源码可能还没拉(只缓存 build/prefix 的场合,比如 CI)—— 先补上。
    if [ ! -f "$root/deps/shrewd-basic/CMakeLists.txt" ]; then
        echo "== $arch: fetch-deps"
        # --basic-from git:不一定有 ../shrewd-basic 这个兄弟目录(CI 就没有),
        # 那就按 deps/versions.lock 钉的 commit 从 git 取 —— 和 CI 一个取法。
        sh "$root/tools/fetch-deps.sh" --basic-from git
    fi

    # 依赖也得是 ARM 的:lvgl / shrewd-basic 各建各的,装进这个架构自己的前缀。
    echo "== $arch: dependencies"
    sh "$root/tools/build-deps.sh" \
        --toolchain "$tc" \
        --prefix "$prefix" \
        --build-tree "$tree"

    echo "== $arch: framework + tests"
    # **每次丢掉框架的 CMake 缓存**:`find_package` 的结果(shrewd-basic_DIR
    # 之类)是缓存住的,一旦记成宿主那份 x86 的 .a 就一直链它,报
    # 「file in wrong format」。框架本身很小,重配比重查这个坑便宜;
    # 依赖的构建树在 $tree 里,不受影响。
    rm -rf "$build/CMakeCache.txt" "$build/CMakeFiles"

    # **必须给 DEPS_PREFIX** —— 顶层默认指向 build/prefix(宿主的 x86 依赖),
    # 且它排在 CMAKE_PREFIX_PATH 最前,不换掉就会误链到 x86 的 .a。
    cmake -S "$root" -B "$build" \
        -DCMAKE_TOOLCHAIN_FILE="$tc" \
        -DSHREWD_LV_VIEW_DEPS_PREFIX="$prefix" \
        -DCMAKE_PREFIX_PATH="$prefix"

    cmake --build "$build" --parallel

    echo "== $arch: ctest under qemu"
    if ctest --test-dir "$build" --output-on-failure; then
        done_list="$done_list $arch:ok"
    else
        done_list="$done_list $arch:FAIL"
        fail=1
    fi
}

if [ -n "$want" ]; then
    run_one "$want"
else
    run_one arm64
    run_one armhf
fi

echo
echo "================ 汇总 ================"
echo "$done_list"
if [ "$fail" -ne 0 ]; then
    echo "cross-smoke: FAILED"
    exit 1
fi
echo "cross-smoke: ok"
