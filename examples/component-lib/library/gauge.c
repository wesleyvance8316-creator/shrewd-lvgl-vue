/**
 * @file demo_gauge.c
 * @brief 控件(widget class)样板的实现(design.md §7.3)。
 *
 * 照 lvgl 自己 widget 的写法:类描述符 + 属性表 + 自定义事件 id。
 */
#include "demo/gauge.h"

#include <string.h>

uint32_t demo_gauge_event_value_changed;

/* 声明式 emits(§7.8):名字是编译期常量,id 在 init 里填。 */
static shrewd_lv_view_event_t g_events[1];
shrewd_lv_view_emits_t demo_gauge_emits = {
    .component = "demo_gauge",
    .events = g_events,
    .count = 1,
};

int demo_gauge_init(void) {
    if (0 == demo_gauge_event_value_changed) {
        demo_gauge_event_value_changed = lv_event_register_id();
        g_events[0].name = "value_changed";
        g_events[0].id = demo_gauge_event_value_changed;
    }
    return SHREWD_LV_VIEW_ERR_OK;
}

/* --- 类:构造 / 析构 ----------------------------------------------- */

static void demo_gauge_constructor(const lv_obj_class_t *class_p, lv_obj_t *obj) {
    (void)class_p;
    demo_gauge_t *g = (demo_gauge_t *)obj;
    g->value = 0;
    g->max = 100;
    /* **没有子 widget**:控件自己画(见下面的 DRAW_MAIN)。 */
}

static void demo_gauge_destructor(const lv_obj_class_t *class_p, lv_obj_t *obj) {
    (void)class_p;
    (void)obj;
}

/* --- 画法:LV_EVENT_DRAW_MAIN 里用 lv_draw_rect 画(§7.3)----------- */

static size_t g_draw_calls;

size_t demo_gauge_draw_count(void) {
    return g_draw_calls;
}

static void demo_gauge_draw(lv_event_t *e) {
    lv_obj_t *obj = lv_event_get_current_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    demo_gauge_t *g = (demo_gauge_t *)obj;
    if ((NULL == obj) || (NULL == layer)) {
        return;
    }
    g_draw_calls += 1;

    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);

    /* 轨道:整条都是底色。样式(圆角/描边)从主题来。 */
    lv_draw_rect_dsc_t track;
    lv_draw_rect_dsc_init(&track);
    lv_obj_init_draw_rect_dsc(obj, LV_PART_MAIN, &track);
    track.bg_color = lv_color_hex(0xe0e0e0);
    lv_draw_rect(layer, &track, &coords);

    /* 水位:按 value/max 占一段。 */
    if ((0 < g->max) && (0 < g->value)) {
        lv_area_t fill = coords;
        int32_t w = (lv_area_get_width(&coords) * g->value) / g->max;
        if (w < 1) {
            w = 1;
        }
        fill.x2 = (lv_coord_t)(fill.x1 + w - 1);
        lv_draw_rect_dsc_t dsc = track;
        dsc.bg_color = lv_color_hex(0x2a6df4);
        lv_draw_rect(layer, &dsc, &fill);
    }
}

static void demo_gauge_event_cb(const lv_obj_class_t *class_p, lv_event_t *e) {
    (void)class_p;
    if (LV_EVENT_DRAW_MAIN == lv_event_get_code(e)) {
        demo_gauge_draw(e);
    }
}

/* --- 属性:LVGL property(props,§7.4)----------------------------- */

void demo_gauge_set_value(lv_obj_t *obj, int32_t value) {
    demo_gauge_t *g = (demo_gauge_t *)obj;
    if (0 > value) {
        value = 0;
    }
    if (value > g->max) {
        value = g->max;
    }
    if (value == g->value) {
        return;
    }
    g->value = value;
    /* 自己画的控件:改了状态就让 LVGL 重画这一块。 */
    lv_obj_invalidate(obj);
    if (0 != demo_gauge_event_value_changed) {
        lv_obj_send_event(obj, demo_gauge_event_value_changed, NULL);
    }
}

int32_t demo_gauge_get_value(const lv_obj_t *obj) {
    return ((const demo_gauge_t *)obj)->value;
}

/*
 * 属性表**必须叫 `lv_<widget>_properties`** —— `LV_PROPERTY_CLASS_FIELDS`
 * 就是这么找的(§7.3 的坑之一)。widget 取 gauge,所以是 lv_gauge_properties。
 *
 * `lv_property_ops_t` 的 setter/getter 是 `void *`,而 **ISO C 不许函数指针与
 * 对象指针互转**(POSIX 才允许),`-Wpedantic` 必叫。lvgl 自己的 widget 也这么写,
 * 所以这是第三档作者都会撞的一处,就地压掉而不是改签名。
 */
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
static const lv_property_ops_t lv_gauge_properties[] = {
    {
        .id = LV_PROPERTY_GAUGE_VALUE,
        .setter = demo_gauge_set_value,
        .getter = demo_gauge_get_value,
    },
    {
        .id = LV_PROPERTY_GAUGE_MAX,
        .setter = NULL,
        .getter = NULL,
    },
};
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

const lv_obj_class_t demo_gauge_class = {
    .base_class = &lv_obj_class,
    .constructor_cb = demo_gauge_constructor,
    .destructor_cb = demo_gauge_destructor,
    .event_cb = demo_gauge_event_cb,
    .instance_size = sizeof(demo_gauge_t),
    .name = "demo_gauge",
    .theme_inheritable = 1, /* 走 LVGL 主题(§7.6),不自造 */
    LV_PROPERTY_CLASS_FIELDS(gauge, GAUGE),
};

/* --- 绑定胶水(§6:新增属性 = 一张 target 表 + 一个便捷函数)---------- */

static void gauge_value_write(void *obj, const void *value, size_t size, void *ctx) {
    (void)ctx;
    if (sizeof(int32_t) == size) {
        demo_gauge_set_value((lv_obj_t *)obj, *(const int32_t *)value);
    }
}

static int gauge_value_read(void *obj, void *out, size_t size, void *ctx) {
    (void)ctx;
    if (sizeof(int32_t) != size) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    *(int32_t *)out = demo_gauge_get_value((const lv_obj_t *)obj);
    return SHREWD_LV_VIEW_ERR_OK;
}

int demo_bind_gauge_value(lv_obj_t *g, shrewd_basic_reflect_ref_t *ref) {
    int status = demo_gauge_init();
    if (SHREWD_LV_VIEW_ERR_OK != status) {
        return status;
    }
    /*
     * target **按值拷贝**进绑定,所以直接在栈上拼一个就行 —— 不需要
     * 一个比绑定活得久的静态表,也不需要 `const` 例外。
     * 写回挂的自定义事件 id 是运行时注册的,正好在这里填。
     */
    shrewd_lv_view_target_t target;
    memset(&target, 0, sizeof(target));
    target.write = gauge_value_write;
    target.read = gauge_value_read;
    target.changed_event = demo_gauge_event_value_changed;
    return shrewd_lv_view_bind(g, &target, ref);
}

lv_obj_t *demo_gauge_create(lv_obj_t *parent) {
    /* **两步**:`create_obj` 只分配,`init_obj` 才跑构造 + 套主题(§7.3)。
       少了第二步,constructor 不跑、属性全落在零值上 —— 实测 8 条断言齐红。 */
    lv_obj_t *obj = lv_obj_class_create_obj(&demo_gauge_class, parent);
    if (NULL == obj) {
        return NULL;
    }
    lv_obj_class_init_obj(obj);
    return obj;
}
