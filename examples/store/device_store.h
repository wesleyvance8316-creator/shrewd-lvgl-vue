/**
 * @file device_store.h
 * @brief 数据中心的**参考实现**(不是 API,不承诺兼容,照抄改就是了)。
 *
 * 它回答一件事:**dbus 数据过总线时,UI 怎么零拷贝地跟着变。**
 *
 *   采集线程 ──写──▶ 本表(ref) ──绑──▶ UI
 *                      ▲
 *                      └── 一次 `ref_set`,所有绑着的界面一起变
 *
 * **没有第二份数据** —— 页面不持有副本,只持有 `shrewd_basic_reflect_ref_t *`。
 * 那个"页面持有副本"的写法是反模式,见 docs/guide.md §3.3。
 *
 * 这里**故意不做**的:类型系统、字符串 key、批量提交、持久化、线程安全。
 * 数据怎么组织和业务强相关,框架不猜(设计不变式 I5)—— 所以它只是一份
 * 「按 id 索引的 ref 数组」,业务自己把 id 映射到设备号。
 *
 * 用法:
 *     device_store_t store;
 *     device_store_init(&store);
 *
 *     // 采集线程(只写)
 *     shrewd_basic_reflect_ref_set_i32(device_store_ref(&store, id, DEV_BATTERY), v);
 *
 *     // UI(只绑,不抄)
 *     shrewd_lv_view_bind_label_int(label, device_store_ref(&store, id, DEV_BATTERY));
 */
#ifndef DEVICE_STORE_H
#define DEVICE_STORE_H

#include <stdint.h>

#include "shrewd-basic/reflect/react.h"

#define DEVICE_STORE_MAX 64
#define DEVICE_STORE_FIELD_COUNT 4

/** 采集到的字段。业务要加字段就改这里 + `device_store_init`。 */
typedef enum device_store_field {
    DEV_BATTERY = 0, /**< int32_t 0..100 */
    DEV_ONLINE,      /**< int32_t 0/1 */
    DEV_RSSI,        /**< int32_t dBm */
    DEV_ALARM,       /**< int32_t 0/1 */
} device_store_field_t;

/** 一台设备一份;整张表就是 `DEVICE_STORE_MAX` 份。 */
typedef struct {
    shrewd_basic_reflect_ref_t fields[DEVICE_STORE_FIELD_COUNT];
} device_row_t;

typedef struct {
    device_row_t rows[DEVICE_STORE_MAX];
    int ready;
} device_store_t;

/**
 * 建表:每台每字段一个 ref,**`own`** —— 数据归 ref 自己持有。
 * 生命周期就是 @p store 的生命周期,调用方不用另外管一份内存。
 */
static inline int device_store_init(device_store_t *store) {
    if (NULL == store) {
        return -1;
    }
    for (int r = 0; r < DEVICE_STORE_MAX; ++r) {
        for (int f = 0; f < DEVICE_STORE_FIELD_COUNT; ++f) {
            /* 字段宽度都是 int32_t;要别的宽度就在这儿分。 */
            int status
                = shrewd_basic_reflect_ref_own_raw(&store->rows[r].fields[f], sizeof(int32_t));
            if (0 != status) {
                return status;
            }
        }
    }
    store->ready = 1;
    return 0;
}

/** 还表(应用退出时)。 */
static inline void device_store_dispose(device_store_t *store) {
    if (NULL == store) {
        return;
    }
    for (int r = 0; r < DEVICE_STORE_MAX; ++r) {
        for (int f = 0; f < DEVICE_STORE_FIELD_COUNT; ++f) {
            shrewd_basic_reflect_ref_dispose(&store->rows[r].fields[f]);
        }
    }
    store->ready = 0;
}

/**
 * 取一个 ref。越界返回 NULL —— **调用方要自己认 id**,这里只管不越界。
 * UI 拿它去 bind,采集线程拿它去 set。
 */
static inline shrewd_basic_reflect_ref_t *device_store_ref(device_store_t *store,
                                                           int32_t id,
                                                           device_store_field_t field) {
    if ((NULL == store) || (0 == store->ready) || (1 > id) || (DEVICE_STORE_MAX < id)
        || (0 > (int)field) || (DEVICE_STORE_FIELD_COUNT <= (int)field)) {
        return NULL;
    }
    return &store->rows[id - 1].fields[field];
}

/**
 * 采集线程的入口:写一个值并通知。**只此一个入口**,别去摸裸指针。
 * @return 0 成功;-1 参数越界。
 */
static inline int device_store_set_i32(device_store_t *store,
                                       int32_t id,
                                       device_store_field_t field,
                                       int32_t value) {
    shrewd_basic_reflect_ref_t *ref = device_store_ref(store, id, field);
    return (NULL != ref) ? shrewd_basic_reflect_ref_set_i32(ref, value) : -1;
}

#endif /* DEVICE_STORE_H */
