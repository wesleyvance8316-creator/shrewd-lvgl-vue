# arm32(ARMv7 hard-float)交叉编译工具链 —— 配合 qemu-user 在 x86 上编译并**跑测试**。
#
#   cmake -S . -B build-armhf \
#         -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-armhf.cmake \
#         -DCMAKE_PREFIX_PATH=<armhf 依赖的前缀>
#   cmake --build build-armhf
#   ctest --test-dir build-armhf      # 测试被 qemu 包一层,直接跑
#
# **这条架构比 arm64 更值得跑**:这里 `long` 只有 **4 字节**(x86-64 / arm64 上是 8),
# 把 `long` 当 `size_t` / 指针用的地方会现形。`sizeof(long) != sizeof(void*)`
# 是最容易埋、也最难自己发现的一类。
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

set(CMAKE_C_COMPILER arm-linux-gnueabihf-gcc)
set(CMAKE_CXX_COMPILER arm-linux-gnueabihf-g++)

# **C 和 C++ 都要钉** —— lvgl 是 `project(lvgl LANGUAGES C CXX)`,必然启用 C++。
# 只钉 C 的话 CMake 会捞到**宿主的 x86 g++**,然后:
#   - 编译用 ARM(库是对的),
#   - 而 `CMAKE_SIZEOF_VOID_P` 按启用的语言算,拿到 8,
#   - 于是 `lvglConfigVersion.cmake` 烧进 "8",32 位的消费者**找不到这个包**。
# 静默到只有 arm32 才暴露 —— arm64 碰巧也是 8 字节,一路绿灯过去。

set(CMAKE_FIND_ROOT_PATH /usr/arm-linux-gnueabihf)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)

# `-L` 指到目标 sysroot,让 qemu 找得到 ARM 的动态加载器与 libc。
set(CMAKE_CROSSCOMPILING_EMULATOR qemu-arm;-L;/usr/arm-linux-gnueabihf)
