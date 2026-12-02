/**
 * @file lv_view_bind.c
 * @brief 绑定机制的单点实现(design.md §2 / §3 / §4)。
 *
 * 一条绑定 = 一个 effect:ref 变了自动写 widget;双向时 widget 变了自动
 * 写回 ref。三件事都只在这里实现一次,便捷函数只是薄壳:
 *
 *   - **applying 抑制**(§4):写 widget 期间置位,写回回调看它就退,
 *     否则 ref_set → effect → 写 widget → 事件 → 写回 会成环。
 *   - **DELETE 自清**(§3):绑定记录随 widget 删除而释放,使用者不记不解绑。
 *   - **读回要拷贝**(§5):widget 的读回多是 LVGL 自持指针,写进 ref 槽位
 *     必须拷贝,所以每个绑定带一块 scratch。
 */

#include <stdio.h>
#include <string.h>

#include "shrewd-basic/platform/memory.h"
#include "shrewd-lv-view/view.h"

/* --- 存活绑定计数(诊断用)------------------------------------------ */

static size_t g_live_bindings;

/*
 * 活着的绑定的**单向链表**。只有 `bind_retarget` 需要它:回收 widget 树时要按
 * 「哪个 widget + 原来指向哪个 ref」找到那条绑定改指向。没别的用途,别拿它遍历。
 */
typedef struct shrewd_lv_view_binding shrewd_lv_view_binding_t;
static shrewd_lv_view_binding_t *g_bindings;

size_t shrewd_lv_view_bind_count(void) {
    return g_live_bindings;
}

struct shrewd_lv_view_binding {
    shrewd_basic_reflect_effect_t effect;
    shrewd_basic_reflect_ref_t *ref;
    shrewd_lv_view_target_t target; /* 按值存:允许每条绑定自己的 ctx */
    void *obj;
    void *scratch; /**< ref->size bytes, for target->read() */
    int applying;
    /**
     * write 的回调可能同步把 widget(连带本绑定)删掉 —— 那时**不能在回调返回后
     * 再碰 b**。DELETE 钩子发现正在写,就只标 disposed,由 binding_apply 收尾释放。
     */
    int disposed;
    void *pending_next;             /**< 待释放队列:write 回调里删 widget 时用 */
    shrewd_lv_view_binding_t *next; /**< g_bindings 链表 */
};

/*
 * **不能在 effect 运行中释放绑定** —— 绑定里嵌着 effect,而 `react_effect_run`
 * 在 fn 返回后还要写 `effect->react_flags`。所以 DELETE 钩子只把绑定挂进待释放
 * 队列,等下一个安全点(新一轮绑定开始 / `bind_gc`)再放(§15)。
 */
static shrewd_lv_view_binding_t *g_pending_free;

static void binding_free(shrewd_lv_view_binding_t *b);

static void binding_drain_pending(void) {
    while (NULL != g_pending_free) {
        shrewd_lv_view_binding_t *b = g_pending_free;
        g_pending_free = (shrewd_lv_view_binding_t *)b->pending_next;
        b->pending_next = NULL;
        binding_free(b);
    }
}

void shrewd_lv_view_bind_gc(void) {
    binding_drain_pending();
}

/** ref → widget。由 effect 驱动,ref_set 时同步跑(design.md §2)。 */
static void binding_unlink(shrewd_lv_view_binding_t *b) {
    shrewd_lv_view_binding_t **link = &g_bindings;
    while (NULL != *link) {
        if (*link == b) {
            *link = b->next;
            b->next = NULL;
            return;
        }
        link = &(*link)->next;
    }
}

static void binding_free(shrewd_lv_view_binding_t *b) {
    binding_unlink(b);
    shrewd_basic_reflect_effect_dispose(&b->effect);
    /* `ctx` 是为这条绑定单独分配的,就在这儿一起还掉(§3:绑定随 widget 自清)。 */
    if (NULL != b->target.ctx_free) {
        b->target.ctx_free(b->target.ctx);
        b->target.ctx = NULL;
    }
    void *scratch = b->scratch;
    void *self = b;
    (void)shrewd_basic_platform_free(&scratch);
    (void)shrewd_basic_platform_free(&self);
}

static void binding_apply(void *ctx) {
    shrewd_lv_view_binding_t *b = (shrewd_lv_view_binding_t *)ctx;
    /* 上一轮 effect 已经返回,这里是安全点:先把攒下的释放掉。 */
    binding_drain_pending();
    const void *value = shrewd_basic_reflect_ref_get(b->ref);
    b->applying = 1;
    b->target.write(b->obj, value, b->ref->size, b->target.ctx);
    /*
     * **回调返回后 b 可能已经没了** —— write 里发的事件若把页面弹掉,widget
     * 连同本绑定都被删了。DELETE 钩子那时只把它挂进待释放队列,**这里只把
     * 标志归位,不再碰 b 以外的东西**;真释放留给下一个安全点。
     */
    if (0 != b->disposed) {
        return;
    }
    b->applying = 0;
}

/** widget → ref。applying 期间退——那是本绑定在写 widget,不是用户改动。 */
static void binding_changed(lv_event_t *e) {
    shrewd_lv_view_binding_t *b = (shrewd_lv_view_binding_t *)lv_event_get_user_data(e);
    if ((0 != b->applying) || (NULL == b->target.read)) {
        return;
    }
    if (SHREWD_LV_VIEW_ERR_OK != b->target.read(b->obj, b->scratch, b->ref->size, b->target.ctx)) {
        return;
    }
    (void)shrewd_basic_reflect_ref_set(b->ref, b->scratch, b->ref->size);
}

/** widget 删除 → 解绑 + 释放。绑定随 widget 死(§3)。 */
static void binding_delete(lv_event_t *e) {
    shrewd_lv_view_binding_t *b = (shrewd_lv_view_binding_t *)lv_event_get_user_data(e);
    if (0 < g_live_bindings) {
        g_live_bindings -= 1;
    }
    if (0 != b->applying) {
        /* 正在 write 的回调里 —— 挂进队列,等安全点再放(见文件头)。 */
        b->disposed = 1;
        b->pending_next = (void *)g_pending_free;
        g_pending_free = b;
        return;
    }
    binding_free(b);
}

int shrewd_lv_view_bind(void *obj,
                        const shrewd_lv_view_target_t *target,
                        shrewd_basic_reflect_ref_t *ref) {
    if ((NULL == obj) || (NULL == target) || (NULL == target->write) || (NULL == ref)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    if (0 == ref->size) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    shrewd_lv_view_binding_t *b = NULL;
    void *slot = NULL;
    int status = shrewd_basic_platform_calloc(&slot, 1, sizeof(*b));
    if (SHREWD_BASIC_ERR_OK != status) {
        return status;
    }
    b = (shrewd_lv_view_binding_t *)slot;
    b->ref = ref;
    b->target = *target; /* 按值:调用方可以给栈上的临时 target */
    b->obj = obj;
    b->next = g_bindings;
    g_bindings = b;
    status = shrewd_basic_platform_alloc(&b->scratch, ref->size);
    if (SHREWD_BASIC_ERR_OK != status) {
        (void)shrewd_basic_platform_free(&slot);
        return status;
    }
    /* 先挂清理再建 effect:effect_init 立刻跑一次,若中途失败仍可自清。 */
    if (NULL == lv_obj_add_event_cb((lv_obj_t *)obj, binding_delete, LV_EVENT_DELETE, b)) {
        (void)shrewd_basic_platform_free(&b->scratch);
        (void)shrewd_basic_platform_free(&slot);
        return SHREWD_LV_VIEW_ERR_MEM_NOMEM;
    }
    status = shrewd_basic_reflect_effect_init(&b->effect, binding_apply, b);
    if (SHREWD_BASIC_ERR_OK != status) {
        /*
         * 钩子已经挂在 widget 上了 —— **先摘掉再释放**,否则以后删 widget 会
         * 拿着已释放的 b 去跑 binding_delete(use-after-free)。
         */
        (void)lv_obj_remove_event_cb_with_user_data((lv_obj_t *)obj, binding_delete, b);
        (void)shrewd_basic_platform_free(&b->scratch);
        slot = b;
        (void)shrewd_basic_platform_free(&slot);
        return status;
    }
    /*
     * **`changed_event == 0` 是"没有触发事件"= 单向**。LVGL 把 0 当
     * `LV_EVENT_ALL`,那样读回会在每次绘制/删除时都跑一遍 —— 删除那次还会
     * 摸到刚被释放的绑定(§15)。所以没给事件就当单向,不挂回调。
     */
    if ((NULL != target->read) && (0 != target->changed_event)) {
        if (NULL
            == lv_obj_add_event_cb((lv_obj_t *)obj, binding_changed, target->changed_event, b)) {
            /* 挂不上写回回调就别装成双向 —— 悄悄降级会让人查半天(§15)。 */
            (void)lv_obj_remove_event_cb_with_user_data((lv_obj_t *)obj, binding_delete, b);
            binding_free(b);
            return SHREWD_LV_VIEW_ERR_MEM_NOMEM;
        }
    }
    g_live_bindings += 1;
    /* 这里已经是安全点(effect_init 的 effect 已返回),顺手放一批。 */
    binding_drain_pending();
    return SHREWD_LV_VIEW_ERR_OK;
}

/* --- 便捷绑定:每个 widget/属性一张 target 表(design.md §6)---------- */

static void label_int_write(void *obj, const void *value, size_t size, void *ctx) {
    (void)ctx;
    if (sizeof(int32_t) != size) {
        return;
    }
    char buf[16];
    (void)snprintf(buf, sizeof(buf), "%ld", (long)*(const int32_t *)value);
    lv_label_set_text((lv_obj_t *)obj, buf);
}

static const shrewd_lv_view_target_t g_label_int = {
    .write = label_int_write,
    .read = NULL,
    .changed_event = 0,
};

int shrewd_lv_view_bind_label_int(lv_obj_t *obj, shrewd_basic_reflect_ref_t *ref) {
    if ((NULL == ref) || (sizeof(int32_t) != ref->size)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    return shrewd_lv_view_bind(obj, &g_label_int, ref);
}

static void label_text_write(void *obj, const void *value, size_t size, void *ctx) {
    (void)size;
    (void)ctx;
    lv_label_set_text((lv_obj_t *)obj, (const char *)value);
}

static const shrewd_lv_view_target_t g_label_text = {
    .write = label_text_write,
    .read = NULL,
    .changed_event = 0,
};

int shrewd_lv_view_bind_label_text(lv_obj_t *obj, shrewd_basic_reflect_ref_t *ref) {
    if ((NULL == ref) || (0 == ref->size)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    return shrewd_lv_view_bind(obj, &g_label_text, ref);
}

/*
 * i18n:label 显示表里的第几条文案,换语言自动跟。
 *
 * 绑的是 `dict->current`(当前语言下标),`ctx` 是「哪张表 + 第几条」——
 * **两段上下文**,所以要为这条绑定单独分配、并交给 `ctx_free` 一起还掉。
 */
typedef struct {
    shrewd_lv_view_i18n_t *dict;
    size_t key;
} label_key_ctx_t;

static void label_key_write(void *obj, const void *value, size_t size, void *ctx) {
    label_key_ctx_t *c = (label_key_ctx_t *)ctx;
    if ((NULL == c) || (sizeof(uint32_t) != size)) {
        return;
    }
    uint32_t language = *(const uint32_t *)value;
    lv_label_set_text((lv_obj_t *)obj, shrewd_lv_view_i18n_text(c->dict, c->key, language));
}

static void label_key_ctx_free(void *ctx) {
    void *p = ctx;
    (void)shrewd_basic_platform_free(&p);
}

int shrewd_lv_view_bind_label_key(lv_obj_t *label, shrewd_lv_view_i18n_t *d, size_t key) {
    if ((NULL == label) || (NULL == d) || (d->key_count <= key)
        || (sizeof(uint32_t) != d->current.size)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    label_key_ctx_t *c = NULL;
    if (SHREWD_BASIC_ERR_OK != shrewd_basic_platform_alloc((void **)&c, sizeof(*c))) {
        return SHREWD_LV_VIEW_ERR_MEM_NOMEM;
    }
    c->dict = d;
    c->key = key;
    shrewd_lv_view_target_t target = {
        .write = label_key_write,
        .read = NULL,
        .changed_event = 0,
        .ctx = c,
        .ctx_free = label_key_ctx_free,
    };
    return shrewd_lv_view_bind(label, &target, &d->current);
}

static void slider_value_write(void *obj, const void *value, size_t size, void *ctx) {
    (void)size;
    (void)ctx;
    lv_slider_set_value((lv_obj_t *)obj, *(const int32_t *)value, LV_ANIM_OFF);
}

static int slider_value_read(void *obj, void *out, size_t size, void *ctx) {
    (void)ctx;
    if (sizeof(int32_t) != size) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    *(int32_t *)out = lv_slider_get_value((const lv_obj_t *)obj);
    return SHREWD_LV_VIEW_ERR_OK;
}

static const shrewd_lv_view_target_t g_slider_value = {
    .write = slider_value_write,
    .read = slider_value_read,
    .changed_event = LV_EVENT_VALUE_CHANGED,
};

int shrewd_lv_view_bind_slider_value(lv_obj_t *obj, shrewd_basic_reflect_ref_t *ref) {
    if ((NULL == ref) || (sizeof(int32_t) != ref->size)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID; /* 宽度不对就别进 setter */
    }
    return shrewd_lv_view_bind(obj, &g_slider_value, ref);
}

static void textarea_text_write(void *obj, const void *value, size_t size, void *ctx) {
    (void)size;
    (void)ctx;
    lv_textarea_set_text((lv_obj_t *)obj, (const char *)value);
}

static int textarea_text_read(void *obj, void *out, size_t size, void *ctx) {
    (void)ctx;
    const char *text = lv_textarea_get_text((const lv_obj_t *)obj);
    if (NULL == text) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    /* LVGL 自持指针:必须拷贝进槽位(§5)。 */
    (void)memset(out, 0, size);
    (void)strncpy((char *)out, text, size - 1);
    return SHREWD_LV_VIEW_ERR_OK;
}

static const shrewd_lv_view_target_t g_textarea_text = {
    .write = textarea_text_write,
    .read = textarea_text_read,
    .changed_event = LV_EVENT_VALUE_CHANGED,
};

int shrewd_lv_view_bind_textarea_text(lv_obj_t *obj, shrewd_basic_reflect_ref_t *ref) {
    if ((NULL == ref) || (0 == ref->size)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    return shrewd_lv_view_bind(obj, &g_textarea_text, ref);
}

/* --- tab 栏:高亮当前分支(architecture.md §6.9)---------------------- */

/**
 * bar 的**直接子项按分支顺序排列**;第 i 个子项在 `*value == i` 时进
 * `LV_STATE_CHECKED`,否则摘掉。**样式交给主题** —— 框架只表达"谁是当前",
 * 不决定它长什么样(design.md §7.6)。
 */
static void tab_bar_write(void *obj, const void *value, size_t size, void *ctx) {
    (void)ctx;
    lv_obj_t *bar = (lv_obj_t *)obj;
    if (sizeof(uint32_t) != size) {
        return;
    }
    uint32_t active = *(const uint32_t *)value;
    uint32_t n = lv_obj_get_child_count(bar);
    for (uint32_t i = 0; i < n; ++i) {
        lv_obj_t *child = lv_obj_get_child(bar, (int32_t)i);
        if (NULL == child) {
            continue;
        }
        if (i == active) {
            lv_obj_add_state(child, LV_STATE_CHECKED);
        } else {
            lv_obj_remove_state(child, LV_STATE_CHECKED);
        }
    }
}

static const shrewd_lv_view_target_t g_tab_bar = {
    .write = tab_bar_write,
    .read = NULL,
    .changed_event = 0,
};

int shrewd_lv_view_bind_tab_bar(lv_obj_t *bar, shrewd_basic_reflect_ref_t *ref) {
    if ((NULL == ref) || (sizeof(uint32_t) != ref->size)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID; /* 与其余便捷绑定一致:宽度不对就拒 */
    }
    return shrewd_lv_view_bind(bar, &g_tab_bar, ref);
}

/* --- LVGL property 的通用绑定(§7.4)--------------------------------- */

/**
 * 属性类型 → 槽位宽度。**类型校验就在这一步**:认不出的类型、宽度对不上的
 * ref 都直接拒,绝不带着错的宽度进 setter(那会读越界)。
 */
static int prop_width(uint32_t id, size_t *out) {
    switch (LV_PROPERTY_ID_TYPE(id)) {
    case LV_PROPERTY_TYPE_INT:
    case LV_PROPERTY_TYPE_BOOL:
        *out = sizeof(int32_t);
        return SHREWD_LV_VIEW_ERR_OK;
    case LV_PROPERTY_TYPE_POINTER:
    case LV_PROPERTY_TYPE_TEXT:
    case LV_PROPERTY_TYPE_OBJ:
    case LV_PROPERTY_TYPE_IMGSRC:
    case LV_PROPERTY_TYPE_FONT:
        *out = sizeof(void *);
        return SHREWD_LV_VIEW_ERR_OK;
    case LV_PROPERTY_TYPE_COLOR:
        *out = sizeof(lv_color_t);
        return SHREWD_LV_VIEW_ERR_OK;
    case LV_PROPERTY_TYPE_POINT:
        *out = sizeof(lv_point_t);
        return SHREWD_LV_VIEW_ERR_OK;
    default:
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
}

/* 按**类型**取值,不按宽度 —— lv_color_t 可能和 int32_t 一样宽,按宽度分不清。 */
static void prop_write(void *obj, const void *value, size_t size, void *ctx) {
    uint32_t id = (uint32_t)(uintptr_t)ctx;
    lv_property_t prop;
    memset(&prop, 0, sizeof(prop));
    prop.id = id;
    switch (LV_PROPERTY_ID_TYPE(id)) {
    case LV_PROPERTY_TYPE_INT:
    case LV_PROPERTY_TYPE_BOOL:
        if (sizeof(int32_t) == size) {
            prop.num = *(const int32_t *)value;
        }
        break;
    case LV_PROPERTY_TYPE_POINTER:
    case LV_PROPERTY_TYPE_TEXT:
    case LV_PROPERTY_TYPE_OBJ:
    case LV_PROPERTY_TYPE_IMGSRC:
    case LV_PROPERTY_TYPE_FONT:
        if (sizeof(void *) == size) {
            prop.ptr = *(void *const *)value;
        }
        break;
    case LV_PROPERTY_TYPE_COLOR:
        if (sizeof(lv_color_t) == size) {
            prop.color = *(const lv_color_t *)value;
        }
        break;
    case LV_PROPERTY_TYPE_POINT:
        if (sizeof(lv_point_t) == size) {
            prop.point = *(const lv_point_t *)value;
        }
        break;
    default:
        return;
    }
    (void)lv_obj_set_property((lv_obj_t *)obj, &prop);
}

static int prop_read(void *obj, void *out, size_t size, void *ctx) {
    uint32_t id = (uint32_t)(uintptr_t)ctx;
    lv_property_t prop = lv_obj_get_property((lv_obj_t *)obj, id);
    switch (LV_PROPERTY_ID_TYPE(id)) {
    case LV_PROPERTY_TYPE_INT:
    case LV_PROPERTY_TYPE_BOOL:
        if (sizeof(int32_t) == size) {
            *(int32_t *)out = prop.num;
            return SHREWD_LV_VIEW_ERR_OK;
        }
        break;
    case LV_PROPERTY_TYPE_POINTER:
    case LV_PROPERTY_TYPE_TEXT:
    case LV_PROPERTY_TYPE_OBJ:
    case LV_PROPERTY_TYPE_IMGSRC:
    case LV_PROPERTY_TYPE_FONT:
        if (sizeof(void *) == size) {
            *(const void **)out = prop.ptr;
            return SHREWD_LV_VIEW_ERR_OK;
        }
        break;
    case LV_PROPERTY_TYPE_COLOR:
        if (sizeof(lv_color_t) == size) {
            *(lv_color_t *)out = prop.color;
            return SHREWD_LV_VIEW_ERR_OK;
        }
        break;
    case LV_PROPERTY_TYPE_POINT:
        if (sizeof(lv_point_t) == size) {
            *(lv_point_t *)out = prop.point;
            return SHREWD_LV_VIEW_ERR_OK;
        }
        break;
    default:
        break;
    }
    return SHREWD_LV_VIEW_ERR_ARG_INVALID;
}

int shrewd_lv_view_bind_prop(lv_obj_t *obj,
                             uint32_t id,
                             shrewd_basic_reflect_ref_t *ref,
                             uint32_t changed_event) {
    if ((NULL == obj) || (NULL == ref)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    size_t want = 0;
    if (SHREWD_LV_VIEW_ERR_OK != prop_width(id, &want)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    if (want != ref->size) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID; /* 类型不匹配:拒,不进 setter */
    }
    shrewd_lv_view_target_t target;
    memset(&target, 0, sizeof(target));
    target.write = prop_write;
    target.read = (0 != changed_event) ? prop_read : NULL;
    target.changed_event = changed_event;
    target.ctx = (void *)(uintptr_t)id;
    return shrewd_lv_view_bind(obj, &target, ref);
}

/* --- 组件的事件声明(design.md §7.8 声明式 emits)--------------------- */

uint32_t shrewd_lv_view_event_id(const shrewd_lv_view_emits_t *emits, const char *name) {
    if ((NULL == emits) || (NULL == name) || (NULL == emits->events)) {
        return 0;
    }
    for (size_t i = 0; i < emits->count; ++i) {
        if ((NULL != emits->events[i].name) && (0 == strcmp(emits->events[i].name, name))) {
            return emits->events[i].id;
        }
    }
    return 0; /* 没声明就是 0 —— 不给"看着像"的事件 */
}

int shrewd_lv_view_event_on(lv_obj_t *obj,
                            const shrewd_lv_view_emits_t *emits,
                            const char *name,
                            lv_event_cb_t cb,
                            void *ctx) {
    if ((NULL == obj) || (NULL == cb)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    uint32_t id = shrewd_lv_view_event_id(emits, name);
    if (0 == id) {
        return SHREWD_LV_VIEW_ERR_NOT_FOUND; /* 组件没声明这个事件 */
    }
    (void)lv_obj_add_event_cb(obj, cb, id, ctx);
    return SHREWD_LV_VIEW_ERR_OK;
}

void shrewd_lv_view_emits_dump(const shrewd_lv_view_emits_t *emits,
                               shrewd_lv_view_trace_fn out,
                               void *ctx) {
    char line[128];
    if ((NULL == emits) || (NULL == out)) {
        return;
    }
    (void)snprintf(
        line, sizeof(line), "emits %s:", (NULL != emits->component) ? emits->component : "?");
    out(ctx, line);
    for (size_t i = 0; i < emits->count; ++i) {
        (void)snprintf(line,
                       sizeof(line),
                       "  %-22s id=%u",
                       (NULL != emits->events[i].name) ? emits->events[i].name : "?",
                       (unsigned)emits->events[i].id);
        out(ctx, line);
    }
}

/* --- 重广播(§15:不要 memcpy(x, x, n))----------------------------- */

int shrewd_lv_view_ref_sync(shrewd_basic_reflect_ref_t *ref) {
    if ((NULL == ref) || (NULL == ref->slot) || (0 == ref->size)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    void *tmp = NULL;
    if (SHREWD_BASIC_ERR_OK != shrewd_basic_platform_alloc(&tmp, ref->size)) {
        return SHREWD_LV_VIEW_ERR_MEM_NOMEM;
    }
    (void)memcpy(tmp, ref->slot, ref->size);
    int status = shrewd_basic_reflect_ref_set(ref, tmp, ref->size);
    (void)shrewd_basic_platform_free(&tmp);
    return status;
}

int shrewd_lv_view_bind_retarget(void *obj,
                                 shrewd_basic_reflect_ref_t *old_ref,
                                 shrewd_basic_reflect_ref_t *new_ref) {
    if ((NULL == obj) || (NULL == old_ref) || (NULL == new_ref)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    if (old_ref == new_ref) {
        return SHREWD_LV_VIEW_ERR_OK; /* 幂等 */
    }
    if (old_ref->size != new_ref->size) {
        /* 宽度不一样就不是同一种槽位,改过去会按旧宽度读新槽(§15)。 */
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    size_t moved = 0;
    for (shrewd_lv_view_binding_t *b = g_bindings; NULL != b; b = b->next) {
        if ((b->obj != obj) || (b->ref != old_ref)) {
            continue;
        }
        b->ref = new_ref;
        /*
         * **立刻重跑一次** —— 订阅是「读即登记、每轮重收」,不重跑的话这条绑定
         * 还订在旧 ref 上:旧数据一变它跟着动,新数据一变它不动。
         */
        (void)shrewd_basic_reflect_effect_run(&b->effect);
        moved += 1;
    }
    return (0 != moved) ? SHREWD_LV_VIEW_ERR_OK : SHREWD_LV_VIEW_ERR_NOT_FOUND;
}
