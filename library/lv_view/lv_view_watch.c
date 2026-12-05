/**
 * @file lv_view_watch.c
 * @brief 订阅 + 线程搬运:GUI 从数据总线收数据。
 *
 * 数据流:
 *
 *     任意模块/进程 ──dbus_set──▶ 总线 ──分发线程──▶ recv_batch(本文件)
 *                                                        │
 *                                          只做一件事:投给桥
 *                                                        │
 *                                UI 线程 drain ──▶ w->fn(ctx, note)
 *
 * **回调跑在总线的分发线程**,所以里面只投递、不碰 widget —— 那正是每个 GUI
 * 都会写错的地方,框架在这儿兜住。
 */
#include <pthread.h>
#include <string.h>

#include "shrewd-basic/dbus/dbus.h"
#include "shrewd-basic/platform/memory.h"
#include "shrewd-lv-view/view.h"

/* 一条待落地的通知:值是快照,所以整份拷下来。 */
typedef struct watch_delivery {
    struct watch_delivery *next;
    char *path;
    void *value;
    size_t size;
    uint32_t version;
} watch_delivery_t;

typedef struct {
    pthread_mutex_t lock;
    watch_delivery_t *head;
    watch_delivery_t *tail;
    shrewd_basic_dbus_t *bus;
    shrewd_basic_dbus_handle_t *sub;
} watch_impl_t;

/* --- 桥那一侧:投递 + 落地 ------------------------------------------- */

/* 线程上下文:投递线程调,UI 线程消费。 */
static void watch_push(shrewd_lv_view_watch_t *w, const shrewd_basic_dbus_note_t *note) {
    watch_impl_t *impl = (watch_impl_t *)w->impl;
    if (NULL == impl) {
        return;
    }
    watch_delivery_t *d = NULL;
    void *slot = NULL;
    if (SHREWD_BASIC_ERR_OK != shrewd_basic_platform_calloc((void **)&d, 1, sizeof(*d))) {
        return;
    }
    slot = d;
    size_t n = (NULL != note->path) ? strlen(note->path) + 1 : 1;
    if (SHREWD_BASIC_ERR_OK != shrewd_basic_platform_alloc((void **)&d->path, n)) {
        (void)shrewd_basic_platform_free(&slot);
        return;
    }
    if (NULL != note->path) {
        (void)memcpy(d->path, note->path, n);
    }
    if ((NULL != note->value) && (0 < note->size)) {
        if (SHREWD_BASIC_ERR_OK != shrewd_basic_platform_alloc(&d->value, note->size)) {
            void *p = d->path;
            (void)shrewd_basic_platform_free(&p);
            (void)shrewd_basic_platform_free(&slot);
            return;
        }
        (void)memcpy(d->value, note->value, note->size);
    }
    d->size = note->size;
    d->version = (uint32_t)note->version;

    (void)pthread_mutex_lock(&impl->lock);
    if (NULL != impl->tail) {
        impl->tail->next = d;
    } else {
        impl->head = d;
    }
    impl->tail = d;
    (void)pthread_mutex_unlock(&impl->lock);
}

/**
 * UI 线程落地:整队摘走,逐条调 `fn`。**只有 `app_step` 会调它** ——
 * 那就是"跑 lv_timer_handler 的那个线程"。
 */
void shrewd_lv_view_watch_drain(shrewd_lv_view_watch_t *w) {
    if ((NULL == w) || (NULL == w->impl) || (NULL == w->fn)) {
        return;
    }
    watch_impl_t *impl = (watch_impl_t *)w->impl;
    (void)pthread_mutex_lock(&impl->lock);
    watch_delivery_t *first = impl->head;
    impl->head = NULL;
    impl->tail = NULL;
    (void)pthread_mutex_unlock(&impl->lock);

    while (NULL != first) {
        watch_delivery_t *next = first->next;
        shrewd_basic_dbus_note_t note;
        (void)memset(&note, 0, sizeof(note));
        note.path = first->path;
        note.value = first->value;
        note.size = first->size;
        note.version = first->version;
        (void)w->fn(w->ctx, &note); /* ← **在 UI 线程** */
        void *v = first->value;
        void *p = first->path;
        void *self = first;
        (void)shrewd_basic_platform_free(&v);
        (void)shrewd_basic_platform_free(&p);
        (void)shrewd_basic_platform_free(&self);
        first = next;
    }
}

/* --- 总线那一侧:分发线程上的回调,只投递 ---------------------------- */

static int watch_recv_batch(void *ctx, const shrewd_basic_dbus_note_t *notes, size_t count) {
    shrewd_lv_view_watch_t *w = (shrewd_lv_view_watch_t *)ctx;
    for (size_t i = 0; i < count; ++i) {
        watch_push(w, &notes[i]);
    }
    return SHREWD_BASIC_ERR_OK;
}

/* --- 公共接口 -------------------------------------------------------- */

int shrewd_lv_view_watch(shrewd_lv_view_app_t *app,
                         shrewd_lv_view_watch_t *w,
                         shrewd_basic_dbus_t *bus,
                         const char *pattern,
                         shrewd_lv_view_watch_fn fn,
                         void *ctx) {
    if ((NULL == app) || (NULL == w) || (NULL == bus) || (NULL == pattern) || (NULL == fn)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    if (SHREWD_LV_VIEW_FOCUS_MAX <= app->watch_count) {
        return SHREWD_LV_VIEW_ERR_FULL;
    }
    watch_impl_t *impl = NULL;
    void *slot = NULL;
    if (SHREWD_BASIC_ERR_OK != shrewd_basic_platform_calloc(&slot, 1, sizeof(*impl))) {
        return SHREWD_LV_VIEW_ERR_MEM_NOMEM;
    }
    impl = (watch_impl_t *)slot;
    (void)pthread_mutex_init(&impl->lock, NULL);
    impl->bus = bus;
    w->fn = fn;
    w->ctx = ctx;
    w->impl = impl;
    app->watches[app->watch_count] = w;
    app->watch_count += 1;

    int status = shrewd_basic_dbus_subscribe_batch(bus, pattern, watch_recv_batch, w, &impl->sub);
    if (SHREWD_BASIC_ERR_OK != status) {
        (void)pthread_mutex_destroy(&impl->lock);
        (void)shrewd_basic_platform_free(&slot);
        w->impl = NULL;
        return status;
    }
    return SHREWD_LV_VIEW_ERR_OK;
}

void shrewd_lv_view_unwatch(shrewd_lv_view_watch_t *w) {
    if ((NULL == w) || (NULL == w->impl)) {
        return;
    }
    watch_impl_t *impl = (watch_impl_t *)w->impl;
    if (NULL != impl->sub) {
        (void)shrewd_basic_dbus_unsubscribe(impl->bus, impl->sub);
        impl->sub = NULL;
    }
    shrewd_lv_view_watch_drain(w); /* 攒下的落地一次,别漏 */
    (void)pthread_mutex_destroy(&impl->lock);
    void *slot = impl;
    (void)shrewd_basic_platform_free(&slot);
    w->impl = NULL;
}
