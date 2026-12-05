/**
 * @file test_watch.c
 * @brief 订阅 + 线程搬运的单测。
 *
 * `shrewd_lv_view_watch` 的契约是:**回调跑在 UI 线程**,哪怕通知是别的线程
 * 投进来的。这里验四件事:
 *
 *   1. 订阅后写入能到 `fn`(经队列、drain 之后);
 *   2. **写入那一刻 `fn` 还没被调** —— 搬运是异步的,不是同步直调;
 *   3. `app_step` 之后 `fn` 才跑,而且**一次 drain 落一批**;
 *   4. `unwatch` 之后不再进。
 */
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "lvgl_fixture.h"
#include "shrewd-basic/dbus/dbus.h"
#include "shrewd-lv-view/view.h"

static int g_calls;
static int32_t g_last;
static char g_path[64];

static int on_note(void *ctx, const shrewd_basic_dbus_note_t *note) {
    (void)ctx;
    g_calls += 1;
    if ((NULL != note->value) && (sizeof(int32_t) == note->size)) {
        g_last = *(const int32_t *)note->value;
    }
    if (NULL != note->path) {
        (void)snprintf(g_path, sizeof(g_path), "%s", note->path);
    }
    return SHREWD_BASIC_ERR_OK;
}

int main(void) {
    lvgl_fixture_init();

    shrewd_basic_dbus_options_t options;
    (void)memset(&options, 0, sizeof(options));
    options.sync_notify = 1; /* 通知内联派发:测试要确定性 */
    shrewd_basic_dbus_t *bus = NULL;
    check(SHREWD_BASIC_ERR_OK == shrewd_basic_dbus_create(&options, &bus), "dbus create");

    shrewd_lv_view_app_t app;
    (void)memset(&app, 0, sizeof(app));
    shrewd_lv_view_bridge_t bridge;
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_bridge_init(&bridge), "bridge init");
    app.bridge = &bridge;

    /* 总线上的节点要先 **mount** 出来(带类型),`dbus_set` 才写得进去。 */
    static const char *const paths[]
        = {"/dev/3/battery", "/dev/4/battery", "/dev/5/battery", "/dev/6/battery", "/other/3/temp"};
    shrewd_basic_dbus_mount_t mount;
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        (void)memset(&mount, 0, sizeof(mount));
        mount.type = &shrewd_basic_reflect_int32;
        mount.store = SHREWD_BASIC_DBUS_STORE_OWNED;
        shrewd_basic_dbus_handle_t *h = NULL;
        check(SHREWD_BASIC_ERR_OK == shrewd_basic_dbus_mount(bus, paths[i], &mount, &h), "mount");
    }

    shrewd_lv_view_watch_t w;
    (void)memset(&w, 0, sizeof(w));
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_watch(&app, &w, bus, "/dev/*/battery", on_note, NULL),
          "watch");

    /* --- 1. 写入那一刻 fn 还没跑(搬运是异步的) ------------------- */
    int32_t v = 42;
    check(SHREWD_BASIC_ERR_OK == shrewd_basic_dbus_set(bus, "/dev/3/battery", &v, sizeof(v), NULL),
          "dbus_set");
    check_eq_i32(g_calls, 0, "**写入那一刻 fn 还没跑** —— 搬运是异步的");

    /* --- 2. app_step 之后才落,而且是整批 -------------------------- */
    (void)shrewd_lv_view_watch_drain(&w);
    check_eq_i32(g_calls, 1, "drain 之后跑了一次");
    check_eq_i32(g_last, 42, "值到手");
    check(0 == strcmp("/dev/3/battery", g_path), "path 到手");

    /* --- 3. 多条一次 drain --------------------------------------- */
    v = 43;
    (void)shrewd_basic_dbus_set(bus, "/dev/4/battery", &v, sizeof(v), NULL);
    v = 44;
    (void)shrewd_basic_dbus_set(bus, "/dev/5/battery", &v, sizeof(v), NULL);
    check_eq_i32(g_calls, 1, "两条都还在队列里");
    (void)shrewd_lv_view_watch_drain(&w);
    check_eq_i32(g_calls, 3, "一次 drain 落一批");
    check_eq_i32(g_last, 44, "按序落地,最后一条是 44");

    /* --- 4. 不匹配的 path 不进 ----------------------------------- */
    v = 9;
    (void)shrewd_basic_dbus_set(bus, "/other/3/temp", &v, sizeof(v), NULL);
    (void)shrewd_lv_view_watch_drain(&w);
    check_eq_i32(g_calls, 3, "不匹配的 path 不进");

    /* --- 5. unwatch 之后不再进 ----------------------------------- */
    shrewd_lv_view_unwatch(&w);
    v = 50;
    (void)shrewd_basic_dbus_set(bus, "/dev/6/battery", &v, sizeof(v), NULL);
    (void)shrewd_lv_view_watch_drain(&w);
    check_eq_i32(g_calls, 3, "unwatch 之后不再进");

    (void)shrewd_lv_view_bridge_dispose(&bridge);
    return test_done("test_watch");
}
