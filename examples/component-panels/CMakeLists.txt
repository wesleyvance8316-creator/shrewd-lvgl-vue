# demo-panels —— **第二个**组件库,演示"多个组件库怎么协作"。
#
# 与 demo-components 的关系:
#   - 各自是**独立的 CMake 包**,各自 `find_package` 导入;
#   - 本库**依赖** demo-components(它的片段里嵌了对方的片段、用了对方的控件);
#   - 命名前缀各用各的(`panel_` vs `demo_`),不占用 `shrewd_`,也不互相抢。
#
# 主题:**各库各装一层**,用 `lv_theme_set_parent(th, lv_display_get_theme(disp))`
# 接在当前主题之上 —— 应用按顺序装,谁都不会盖掉谁。
#
#     cmake -S . -B build -DCMAKE_PREFIX_PATH=<prefix>
#     cmake --build build && cmake --install build --prefix <同一个 prefix>
cmake_minimum_required(VERSION 3.20)
project(demo-panels VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(DEMO_PANELS_BUILD_TESTS "Build the tests" ON)

add_library(demo-panels-warnings INTERFACE)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(demo-panels-warnings INTERFACE
            -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

find_package(shrewd-lv-view CONFIG REQUIRED)
# **跨包依赖**:和应用消费组件库的方式一模一样。
find_package(demo-components CONFIG REQUIRED)

add_library(demo-panels STATIC
        library/summary.c)
add_library(demo-panels::demo-panels ALIAS demo-panels)

target_include_directories(demo-panels PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)
target_link_libraries(demo-panels
        PUBLIC
            demo-components::demo-components
            shrewd-lv-view::shrewd-lv-view
        PRIVATE
            $<BUILD_INTERFACE:demo-panels-warnings>)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

install(TARGETS demo-panels
        EXPORT demo-panels-targets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/panel"
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

install(EXPORT demo-panels-targets
        FILE demo-panels-targets.cmake
        NAMESPACE demo-panels::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/demo-panels)
configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/demo-panels-config.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/demo-panels-config.cmake"
        INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/demo-panels)
write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/demo-panels-config-version.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion)
install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/demo-panels-config.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/demo-panels-config-version.cmake"
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/demo-panels)

if(DEMO_PANELS_BUILD_TESTS)
    enable_testing()
    add_executable(demo-panels-test-summary tests/test_summary.c)
    target_link_libraries(demo-panels-test-summary
            PRIVATE demo-panels demo-panels-warnings)
    add_test(NAME demo-panels.summary COMMAND demo-panels-test-summary)
endif()
