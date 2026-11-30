/**
 * @file devices.c
 * @brief 设备数据 + 一条采集线程。
 *
 * 采集线程**只 post 不碰 UI**(design.md §11 的铁律):改动经桥送到 UI 线程,
 * 由 `app_step` 里的 drain 统一落 ref。
 */
#include "devices.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

demo_device_t demo_devices[DEMO_DEVICE_COUNT];

static pthread_t g_thread;
static _Atomic int g_running; /* §15:stop 从别的线程写,别当普通 int */
static shrewd_lv_view_bridge_t *g_bridge;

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
        d->battery_val = 20 + (17 * i);
        (void)shrewd_basic_reflect_ref_init(&d->name, d->name_buf, sizeof(d->name_buf));
        (void)shrewd_basic_reflect_ref_init(&d->battery, &d->battery_val, sizeof(d->battery_val));
    }
}

static void *feed_main(void *arg) {
    (void)arg;
    int round = 0;
    while (0 != g_running) {
        int i = round % DEMO_DEVICE_COUNT;
        /* **不读共享的 battery_val** —— UI 线程也在写它,那是数据竞争(§15)。
           采集线程用自己的计数决定这一轮给多少。 */
        int32_t next = (int32_t)(10 + ((round * 3) % 90));
        /* 数据侧只投递:UI 线程的 drain 会去 ref_set。 */
        (void)shrewd_lv_view_bridge_post(g_bridge, &demo_devices[i].battery, &next, sizeof(next));
        round += 1;
        usleep(200 * 1000);
    }
    return NULL;
}

int demo_feed_start(shrewd_lv_view_bridge_t *bridge) {
    if (NULL == bridge) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    g_bridge = bridge;
    /*
     * **先置 1 再建线程** —— 反过来的话,新线程可能先跑起来读到 0,
     * 循环一次都不进就退出了(§15)。失败再退回 0,并让 stop 别去 join。
     */
    g_running = 1;
    if (0 != pthread_create(&g_thread, NULL, feed_main, NULL)) {
        g_running = 0;
        g_bridge = NULL;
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
    g_bridge = NULL;
}
