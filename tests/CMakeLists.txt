# Smoke test: the facade header and version surface.
add_executable(shrewd-lv-view-smoke test_smoke.c)

target_link_libraries(shrewd-lv-view-smoke
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

# 版本一致性:把 CMake 的 PROJECT_VERSION 交给用例,和 view.h 里的
# SHREWD_LV_VIEW_VERSION_STRING 对拍 —— 两处漂了就是忘了改另一处。
target_compile_definitions(shrewd-lv-view-smoke
        PRIVATE
            SHREWD_LV_VIEW_CMAKE_VERSION="${PROJECT_VERSION}")

add_test(NAME shrewd-lv-view.smoke COMMAND shrewd-lv-view-smoke)

# Dependency wiring: shrewd-basic and lvgl arrive as imported packages
# (find_package off the dependency prefix) - this proves the headers and
# the archives really resolve. It links shrewd-lv-view rather than the
# two packages directly, so the transitive usage requirements are what
# is under test.
add_executable(shrewd-lv-view-deps test_deps.c)

target_link_libraries(shrewd-lv-view-deps
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.deps COMMAND shrewd-lv-view-deps)

# 绑定机制的单测:无头 LVGL 夹具 + 机制断言(design.md §13)。
add_executable(shrewd-lv-view-bind
        test_bind.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-bind
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.bind COMMAND shrewd-lv-view-bind)


# 导航栈的单测:四阶段、释放策略、pop_until、上限、守卫(design.md §8)。
add_executable(shrewd-lv-view-nav
        test_nav.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-nav
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.nav COMMAND shrewd-lv-view-nav)

# 栈恢复的单测:快照往返、未知页面、坏快照(design.md §8.6)。
add_executable(shrewd-lv-view-restore
        test_restore.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-restore
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.restore COMMAND shrewd-lv-view-restore)

# 分支与模态栈的单测(architecture.md §6.9)。
add_executable(shrewd-lv-view-branch
        test_branch.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-branch
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.branch COMMAND shrewd-lv-view-branch)

# 列表对账的单测(design.md §10)。
add_executable(shrewd-lv-view-list
        test_list.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-list
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.list COMMAND shrewd-lv-view-list)

# 跨线程桥的单测(design.md §11):批量、多线程、sb_dbus 合流。
add_executable(shrewd-lv-view-bridge
        test_bridge.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-bridge
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.bridge COMMAND shrewd-lv-view-bridge)

# 壳的单测(architecture.md §6.9)。
add_executable(shrewd-lv-view-shell
        test_shell.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-shell
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.shell COMMAND shrewd-lv-view-shell)

# 错误码跨仓约定(design.md §12):shrewd-basic 的失败原样透传、error_name 回落。
add_executable(shrewd-lv-view-errors
        test_errors.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-errors
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.errors COMMAND shrewd-lv-view-errors)

# 性能/内存基线(design.md §16):**打印绝对数,只断言相对关系**。
add_executable(shrewd-lv-view-bench
        bench.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-bench
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.bench COMMAND shrewd-lv-view-bench)


# 分配失败路径的单测(§15)。注入器**直接定义** malloc/calloc/realloc,
# 静态库里来的调用也会解析到这里 —— 不用改那个预编译好的库。
#
# **ASAN 构建里不建它**:注入器的强符号会压过 ASAN 自己的分配器,两边打架。
# 故障注入测的是"分配失败之后的行为",不是内存错误,ASAN 那边不缺它。
if(NOT CMAKE_C_FLAGS MATCHES "fsanitize")
add_executable(shrewd-lv-view-fault
        test_fault.c
        fault_alloc.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-fault
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)
add_test(NAME shrewd-lv-view.fault COMMAND shrewd-lv-view-fault)
endif()

# Test binaries return non-zero on failure, so a plain COMMAND run is enough.

# 焦点组的单测(按键 / 编码器导航)。
add_executable(shrewd-lv-view-focus
        test_focus.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-focus
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.focus COMMAND shrewd-lv-view-focus)

# 界面文案多语言的单测。
add_executable(shrewd-lv-view-i18n
        test_i18n.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-i18n
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.i18n COMMAND shrewd-lv-view-i18n)

# 过渡动画的单测(导航状态立刻变,动画只管画面)。
add_executable(shrewd-lv-view-transition
        test_transition.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-transition
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.transition COMMAND shrewd-lv-view-transition)

# 订阅 + 线程搬运:回调必须在 UI 线程。
add_executable(shrewd-lv-view-watch
        test_watch.c
        lvgl_fixture.c)

target_link_libraries(shrewd-lv-view-watch
        PRIVATE
            shrewd-lv-view
            shrewd-lv-view-warnings)

add_test(NAME shrewd-lv-view.watch COMMAND shrewd-lv-view-watch)
