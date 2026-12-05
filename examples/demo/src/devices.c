/**
 * @file devices.c
 * @brief 设备数据 + 一条采集线程。
 *
 * 采集线程**只写总线、不碰 UI**:数据住 dbus,GUI 订它 —— 采集方不认识 ref,
 * 也不受「ref_set 在 UI 线程」那条约束(那是搬运方的事)。
 */
#include "devices.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

demo_device_t demo_devices[DEMO_DEVICE_COUNT];

static pthread_t g_thread;
static _Atomic int g_running; /* §15:stop 从别的线程写,别当普通 int */
static shrewd_basic_dbus_t *g_bus;
static shrewd_lv_view_watch_t g_watch;
static char g_paths[DEMO_DEVICE_COUNT][32];

/*
 * 采集线程**自己的**电量镜像:电量槽位是 UI 线程在写,采集线程去读就是数据
 * 竞争(§15)。要「在上一次的基础上动」就得有自己那份。
 */
static int32_t s_shadow[DEMO_DEVICE_COUNT];

/* xorshift32:小、快、同一个 seed 就是同一串 —— demo 要能复现。 */
static uint32_t g_rng;

static uint32_t rng_next(void) {
    uint32_t x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = (0 != x) ? x : 0x9e3779b9u;
    return g_rng;
}

void demo_devices_init(void) {
    static const char *names[DEMO_DEVICE_COUNT] = {
        "gateway",
        "sensor-a",
        "sensor-b",
        "sensor-c",
        "relay-1",
        "relay-2",
        "meter-1",
        "meter-2",
    };
    for (int i = 0; i < DEMO_DEVICE_COUNT; ++i) {
        demo_device_t *d = &demo_devices[i];
        d->id = i + 1;
        (void)snprintf(d->name_buf, sizeof(d->name_buf), "%s", names[i]);
        /* 0..100 之内:slider / gauge 的量程就是它,出去了会顶满。 */
        d->battery_val = 20 + (10 * i);
        s_shadow[i] = d->battery_val;
        (void)shrewd_basic_reflect_ref_bind_raw(&d->name, d->name_buf, sizeof(d->name_buf));
        (void)shrewd_basic_reflect_ref_bind_raw(
            &d->battery, &d->battery_val, sizeof(d->battery_val));
    }
}

/*
 * 每一轮投**一到多条**,顺序乱、数量不定:
 *
 *   - **乱序**:设备号随机 —— 真实采集谁先到不一定,不是一路从上往下;
 *   - **偶发批量**:多数时候一条,隔三差五一次推 2..8 条 —— 真实设备是
 *     「周期到了推一批」,这也能把 **drain 一次落一批 ref** 那条路径演到;
 *   - **随机游走**:在上一次的基础上 ±5,比纯随机像真的遥测,眼睛也追得上。
 *
 * 全部由 seed 决定,所以同一串能复现(demo 的 `--seed`)。
 */
static void *feed_main(void *arg) {
    (void)arg;
    while (0 != g_running) {
        uint32_t burst = (0u == (rng_next() % 4u)) ? (2u + (rng_next() % 7u)) : 1u;
        /*
         * 一批里**各台不重复**:起一个随机点、走一个奇数步长 —— 设备数是 2 的
         * 幂,奇数步长在模它之下两两不同,所以一批最多 8 台就是 8 台各一次。
         * 一轮采集本来就是「每台各读一个数」,同台连抖看着像 bug。
         */
        uint32_t start = rng_next() % DEMO_DEVICE_COUNT;
        uint32_t step = (rng_next() % DEMO_DEVICE_COUNT) | 1u;
        for (uint32_t k = 0; k < burst; ++k) {
            uint32_t i = (start + (k * step)) % DEMO_DEVICE_COUNT;
            /* **不读共享的 battery_val** —— UI 线程也在写它(§15),
               基准取自己那份镜像。 */
            int32_t next = s_shadow[i] + ((int32_t)(rng_next() % 11u) - 5);
            if (0 > next) {
                next = 0;
            }
            if (100 < next) {
                next = 100;
            }
            s_shadow[i] = next;
            /* **写总线** —— 数据住那儿,采集线程不认识 ref、不认识 GUI。 */
            (void)shrewd_basic_dbus_set(g_bus, g_paths[i], &next, sizeof(next), NULL);
        }
        usleep(200 * 1000);
    }
    return NULL;
}

int demo_devices_mount(shrewd_basic_dbus_t *bus) {
    if (NULL == bus) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    for (int i = 0; i < DEMO_DEVICE_COUNT; ++i) {
        (void)snprintf(g_paths[i], sizeof(g_paths[i]), "/dev/%d/battery", demo_devices[i].id);
        shrewd_basic_dbus_mount_t mount;
        (void)memset(&mount, 0, sizeof(mount));
        mount.type = &shrewd_basic_reflect_int32;
        mount.store = SHREWD_BASIC_DBUS_STORE_OWNED;
        shrewd_basic_dbus_handle_t *h = NULL;
        int status = shrewd_basic_dbus_mount(bus, g_paths[i], &mount, &h);
        if (SHREWD_BASIC_ERR_OK != status) {
            return status;
        }
    }
    return SHREWD_LV_VIEW_ERR_OK;
}

/** GUI 侧:通知落到 UI 的 ref 上(**回调已在 UI 线程**)。 */
static int on_battery(void *ctx, const shrewd_basic_dbus_note_t *note) {
    (void)ctx;
    if ((NULL == note->value) || (sizeof(int32_t) != note->size) || (NULL == note->path)) {
        return 0;
    }
    /* path 形如 /dev/<id>/battery —— 用 id 对回 demo_devices。 */
    int id = 0;
    if (1 != sscanf(note->path, "/dev/%d/battery", &id)) {
        return 0;
    }
    if ((1 <= id) && (id <= DEMO_DEVICE_COUNT)) {
        (void)shrewd_basic_reflect_ref_set(&demo_devices[id - 1].battery,
                                           (const void *)note->value);
    }
    return 0;
}

int demo_devices_watch(shrewd_lv_view_app_t *app, shrewd_basic_dbus_t *bus) {
    return shrewd_lv_view_watch(app, &g_watch, bus, "/dev/*/battery", on_battery, NULL);
}

int demo_feed_start(shrewd_basic_dbus_t *bus, uint32_t seed) {
    if (NULL == bus) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    /* seed 0 给个固定缺省:xorshift 不能从 0 起步,demo 也不该默认真随机。 */
    g_rng = (0 != seed) ? seed : 0x2545F491u;
    g_bus = bus;
    /*
     * **先置 1 再建线程** —— 反过来的话,新线程可能先跑起来读到 0,
     * 循环一次都不进就退出了(§15)。失败再退回 0,并让 stop 别去 join。
     */
    g_running = 1;
    if (0 != pthread_create(&g_thread, NULL, feed_main, NULL)) {
        g_running = 0;
        g_bus = NULL;
        return SHREWD_LV_VIEW_ERR_FULL;
    }
    return SHREWD_LV_VIEW_ERR_OK;
}

void demo_feed_stop(void) {
    if (0 == g_running) {
        return;
    }
    g_running = 0;
    (void)pthread_join(g_thread, NULL);
    shrewd_lv_view_unwatch(&g_watch);
    g_bus = NULL;
}
