/**
 * @file feed.c
 */
#include "feed.h"

#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>

static pthread_t g_thread;
static _Atomic int g_running; /* stop 从别的线程写 */
static int g_started;
static shrewd_lv_view_bridge_t *g_bridge;
static device_t *g_device;

static void *feed_main(void *arg) {
    (void)arg;
    int32_t v = 50;
    while (0 != g_running) {
        v += 7;
        if (100 < v) {
            v = 0;
        }
        /* 别的线程不许 ref_set(那是 UI 线程的事),只管写总线。 */
        (void)shrewd_lv_view_bridge_post(g_bridge, &g_device->battery, &v, sizeof(v));
        usleep(20 * 1000);
    }
    return NULL;
}

int feed_start(shrewd_lv_view_bridge_t *bridge, device_t *device) {
    g_bridge = bridge;
    g_device = device;
    g_running = 1;
    if (0 != pthread_create(&g_thread, NULL, feed_main, NULL)) {
        /* 没起成:退回标志,**并让 stop 别去 join 一个空句柄**(§15)。 */
        g_running = 0;
        g_bridge = NULL;
        return SHREWD_LV_VIEW_ERR_MEM_NOMEM;
    }
    g_started = 1;
    return SHREWD_LV_VIEW_ERR_OK;
}

void feed_stop(void) {
    if (0 == g_started) {
        return;
    }
    g_running = 0;
    (void)pthread_join(g_thread, NULL);
    g_started = 0;
}
