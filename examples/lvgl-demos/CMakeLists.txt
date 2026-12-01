# 把 **LVGL 官方 demo** 跑在本框架之上 —— 用 SDL 开窗看画面。
#
# 这是"能看见画面"的那一条:LVGL 自带的 `lv_demo_widgets()`(控件总览)
# 挂在我们的 SDL 显示/输入接入上跑起来。框架只认 `lv_display_t` / `lv_indev_t`,
# 窗口、像素、事件都在 `src/platform/sdl_port.c` —— 那正是接自己的屏和触摸时
# 要写的那层(design.md §7.7)。
#
#     cmake -S . -B build -DCMAKE_PREFIX_PATH=<prefix>
#     cmake --build build
#     ./build/lvgl-demos                       # 开窗
#     ./build/lvgl-demos --shot frame.ppm      # 截一帧
cmake_minimum_required(VERSION 3.20)
project(shrewd-lv-view-lvgl-demos LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

find_package(shrewd-lv-view CONFIG REQUIRED)
# 官方 demo 是 `lvgl_demos` 这个独立目标 —— 它由 `LV_USE_DEMO_*` 门控,
# config/lv_conf.h 打开了 `LV_USE_DEMO_WIDGETS` 才会被编出来。
find_package(lvgl CONFIG REQUIRED)
# lvglConfig.cmake **没有 include `lvglDemosTargets.cmake`** —— 官方 demo 的
# imported target 得自己引。等上游补上这行就可以删掉这段。
include("${lvgl_DIR}/lvglDemosTargets.cmake")

# SDL2 只有这个示例要,框架不要 —— 走 pkg-config,不进框架的依赖链。
find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)

add_executable(lvgl-demos
        src/main.c
        src/platform/sdl_port.c)

target_include_directories(lvgl-demos PRIVATE src ${SDL2_INCLUDE_DIRS})
target_link_libraries(lvgl-demos PRIVATE
        shrewd-lv-view::shrewd-lv-view
        lvgl::lvgl_demos
        ${SDL2_LIBRARIES})
target_compile_options(lvgl-demos PRIVATE ${SDL2_CFLAGS_OTHER})
