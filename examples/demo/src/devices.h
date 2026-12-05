/**
 * @file devices.h
 * @brief 演示用的设备数据:ref 就是状态(design.md §5)。
 *
 * 数据在**数据侧线程**里被改(模拟采集),经桥送进 UI 线程 —— 这就是
 * architecture.md §6.8 的两主体形状。
 */
#ifndef DEMO_DEVICES_H
#define DEMO_DEVICES_H

#include <stdint.h>

#include "shrewd-lv-view/view.h"

typedef struct {
    int32_t id;
    shrewd_basic_reflect_ref_t name;
    char name_buf[24];
    shrewd_basic_reflect_ref_t battery;
    int32_t battery_val;
} demo_device_t;

#define DEMO_DEVICE_COUNT 8

extern demo_device_t demo_devices[DEMO_DEVICE_COUNT];

void demo_devices_init(void);

/**
 * 在总线上挂出电量节点(`/dev/<id>/battery`)。**写入前必须挂**,
 * 否则 `dbus_set` 写不进去。
 */
int demo_devices_mount(shrewd_basic_dbus_t *bus);

/**
 * 起一条采集线程:写 `dbus_set` —— **数据住总线,采集线程不认识 ref**。
 *
 * @p seed 决定这一串数据:**同一个 seed 就是同一串**,截图 / CI 复现得起
 * (demo 的 `--seed`)。给 0 就用一个固定缺省值 —— demo 默认要能复现。
 */
int demo_feed_start(shrewd_basic_dbus_t *bus, uint32_t seed);

/**
 * GUI 侧订阅:把总线上变过来的电量落到 UI 的 ref 上。
 * **回调保证跑在 UI 线程**(`shrewd_lv_view_watch` 兜住)。
 */
int demo_devices_watch(shrewd_lv_view_app_t *app, shrewd_basic_dbus_t *bus);

void demo_feed_stop(void);

#endif /* DEMO_DEVICES_H */
