# arm64(AArch64)交叉编译工具链 —— 配合 qemu-user 在 x86 上编译并**跑测试**。
#
#   cmake -S . -B build-arm64 \
#         -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-arm64.cmake \
#         -DCMAKE_PREFIX_PATH=<arm64 依赖的前缀>
#   cmake --build build-arm64
#   ctest --test-dir build-arm64      # 测试被 qemu 包一层,直接跑
#
# 依赖要先交叉出来(shrewd-basic / lvgl 也得是 ARM 的):
#   tools/build-deps.sh --toolchain cmake/toolchain-arm64.cmake \
#                       --prefix build-arm64/prefix --build-tree build-arm64/deps
#
# **验得到**:ARM 上编译得过(换个编译器警告就冒出来)、测试在 ARM 上真的跑得对、
# ARM 的严格对齐(x86 宽松 / ARM 严格)。
# **验不到**:内核 / 驱动 / fbdev / evdev / 触摸屏 —— 那是板子 BSP 的事,框架只认
# `lv_display_t` / `lv_indev_t`(design.md §7.7);大端 —— ARM 是小端,和 x86 一样。
# 想验到内核那一层得 qemu-system + ARM 发行版镜像,那是验 BSP 不是验框架。
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)

# **C 和 C++ 都要钉** —— lvgl 是 `project(lvgl LANGUAGES C CXX)`,必然启用 C++。
# 只钉 C 的话 CMake 会捞到**宿主的 x86 g++**,然后:
#   - 编译用 ARM(库是对的),
#   - 而 `CMAKE_SIZEOF_VOID_P` 按启用的语言算,拿到 8,
#   - 于是 `lvglConfigVersion.cmake` 烧进 "8",32 位的消费者**找不到这个包**。
# 静默到只有 arm32 才暴露 —— arm64 碰巧也是 8 字节,一路绿灯过去。

set(CMAKE_FIND_ROOT_PATH /usr/aarch64-linux-gnu)
# 找程序用宿主的(交叉 gcc 自己、cmake 都是 x86);
# 找库/头文件**只认目标 sysroot** —— 免得误链到 x86 的 .so,那是最典型的交叉事故;
# 找包两者都认 —— 我们自己的前缀(build-arm64/prefix)不在 sysroot 里,靠
# CMAKE_PREFIX_PATH 传进来。
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)

# 测试是 ARM 二进制,宿主跑不起来 —— 交给 qemu 包一层,ctest 不用改任何东西。
# `-L` 指到目标 sysroot,让 qemu 找得到 ARM 的动态加载器与 libc。
set(CMAKE_CROSSCOMPILING_EMULATOR qemu-aarch64;-L;/usr/aarch64-linux-gnu)
