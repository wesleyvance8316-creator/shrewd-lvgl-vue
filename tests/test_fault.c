/**
 * @file test_fault.c
 * @brief 分配失败路径的单测(§15)。
 *
 * 四轮审查里好几条 bug 都藏在"分配失败"这条路上 —— **测试一次都没走过**,
 * 因为以前没法让分配失败。有了 `fault_alloc` 就能把它们跑起来:
 *
 *   1. 失败的 push **不许**把栈弄坏(死条目 / 漏 widget);
 *   2. 失败的 bind **不许**留下指向已释放绑定的钩子;
 *   3. 坏快照 **不许**半截生效。
 */
#include "check.h"
#include "fault_alloc.h"
#include "lvgl_fixture.h"
#include "shrewd-lv-view/view.h"

static int32_t g_param;

/* --- 一个会建树的页面:create 成功、可被注入失败 ------------------- */

typedef struct {
    shrewd_lv_view_page_t base;
    int create_calls;
    int enter_calls;
    int destroy_calls;
    int fail_enter;
} fault_page_t;

static int fault_create(shrewd_lv_view_page_t *p, lv_obj_t *container, const void *params) {
    (void)params;
    fault_page_t *f = (fault_page_t *)p;
    f->create_calls += 1;
    p->root = lv_obj_create(container);
    return SHREWD_LV_VIEW_ERR_OK;
}

static int fault_enter(shrewd_lv_view_page_t *p) {
    fault_page_t *f = (fault_page_t *)p;
    f->enter_calls += 1;
    return (0 != f->fail_enter) ? SHREWD_LV_VIEW_ERR_MEM_NOMEM : SHREWD_LV_VIEW_ERR_OK;
}

static void fault_destroy(shrewd_lv_view_page_t *p) {
    ((fault_page_t *)p)->destroy_calls += 1;
}

/** 页面参数:有它 `params_copy` 才会真的分配 —— 否则注入点根本碰不到。 */
static const shrewd_basic_reflect_type_t g_i32 = {
    .sb_refl_kind = SHREWD_BASIC_REFLECT_KIND_INT32,
    .sb_refl_name = "int32",
    .sb_refl_size = sizeof(int32_t),
};

static const shrewd_lv_view_page_desc_t g_desc = {
    .name = "fault",
    .param_type = &g_i32,
    .release = SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT,
    .create = fault_create,
    .enter = fault_enter,
    .destroy = fault_destroy,
};

static void page_init(fault_page_t *f) {
    memset(f, 0, sizeof(*f));
    f->base.desc = &g_desc;
}

/* --- 1. 失败的 push 不许把栈弄坏 ----------------------------------- */

static void test_push_oom_keeps_stack(void) {
    printf("test_push_oom_keeps_stack\n");
    shrewd_lv_view_nav_t nav;
    check_eq_i32(shrewd_lv_view_nav_init(&nav, lv_screen_active(), lv_layer_top(), 0),
                 SHREWD_LV_VIEW_ERR_OK,
                 "nav_init");

    fault_page_t home;
    page_init(&home);
    check_eq_i32(
        shrewd_lv_view_nav_push(&nav, &home.base, &g_param), SHREWD_LV_VIEW_ERR_OK, "push home");

    /* 第 1 次分配就失败:params_copy 拿不到内存。 */
    fault_page_t bad;
    page_init(&bad);
    fault_alloc_after(0);
    /* shrewd-basic 的失败**原样透传**(§12)—— 这里拿到的就是它的 NOMEM。 */
    check_eq_i32(shrewd_lv_view_nav_push(&nav, &bad.base, &g_param),
                 SHREWD_BASIC_ERR_MEM_NOMEM,
                 "push reports OOM");
    fault_alloc_off();

    check_eq_u32(shrewd_lv_view_nav_depth(&nav), 1, "stack unchanged");
    check_eq_ptr(shrewd_lv_view_nav_top(&nav), &home.base, "still on home");
    check_eq_i32(home.create_calls, 1, "home's create did not re-run");

    /* create 建完树、enter 再失败:那棵树也必须还掉。 */
    fault_page_t mid;
    page_init(&mid);
    mid.fail_enter = 1;
    check_eq_i32(shrewd_lv_view_nav_push(&nav, &mid.base, &g_param),
                 SHREWD_LV_VIEW_ERR_MEM_NOMEM,
                 "enter failure is reported"); /* 这条是本仓自己的错误码 */
    check_eq_u32(shrewd_lv_view_nav_depth(&nav), 1, "…and nothing was committed");
    check_eq_i32(mid.destroy_calls, 1, "…and its tree was torn down");
    check_eq_i32(home.enter_calls, 1, "home was left untouched by the failed push");

    shrewd_lv_view_nav_dispose(&nav);
}

/* --- 2. 失败的 bind 不许留下悬垂钩子 ------------------------------- */

static void test_bind_oom_leaves_no_hook(void) {
    printf("test_bind_oom_leaves_no_hook\n");
    lv_obj_t *box = lv_obj_create(lv_screen_active());
    char buf[32];
    memset(buf, 0, sizeof(buf));
    shrewd_basic_reflect_ref_t ref;
    check_eq_i32(
        shrewd_basic_reflect_ref_bind_raw(&ref, buf, sizeof(buf)), SHREWD_BASIC_ERR_OK, "ref_init");

    size_t base = shrewd_lv_view_bind_count();
    lv_obj_t *label = lv_label_create(box);

    /* 让 effect_init 里的分配失败:钩子已经挂上,必须被摘掉再释放。 */
    /*
     * 注入点:第 2 次起失败。bind 的顺序是 calloc(绑定)→ alloc(scratch)
     * → effect_init 里给依赖边 calloc —— 最后那个失败时,钩子已经挂上了,
     * 必须摘掉再释放。
     */
    fault_alloc_after(1);
    int status = shrewd_lv_view_bind_label_text(label, &ref);
    fault_alloc_off();
    check_eq_i32(status, SHREWD_BASIC_ERR_MEM_NOMEM, "bind reports OOM");
    check_eq_u32(shrewd_lv_view_bind_count(), base, "no live binding was recorded");

    /* 删掉 widget 时不该摸到已释放的绑定。 */
    lv_obj_delete(box);
    check_eq_u32(shrewd_lv_view_bind_count(), base, "count still at baseline");
    shrewd_lv_view_bind_gc();
}

/* --- 3. 坏快照不许半截生效 ---------------------------------------- */

static void test_restore_is_atomic(void) {
    printf("test_restore_is_atomic\n");
    shrewd_lv_view_nav_t nav;
    check_eq_i32(shrewd_lv_view_nav_init(&nav, lv_screen_active(), lv_layer_top(), 0),
                 SHREWD_LV_VIEW_ERR_OK,
                 "nav_init");
    fault_page_t a;
    fault_page_t b;
    page_init(&a);
    page_init(&b);
    check_eq_i32(shrewd_lv_view_nav_push(&nav, &a.base, &g_param), SHREWD_LV_VIEW_ERR_OK, "push a");
    check_eq_i32(shrewd_lv_view_nav_push(&nav, &b.base, &g_param), SHREWD_LV_VIEW_ERR_OK, "push b");

    size_t need = 0;
    check_eq_i32(shrewd_lv_view_nav_save_size(&nav, &need), SHREWD_LV_VIEW_ERR_OK, "save_size");
    static unsigned char buf[512];
    check_eq_i32(shrewd_lv_view_nav_save(&nav, buf, need), SHREWD_LV_VIEW_ERR_OK, "save");
    check_eq_u32(shrewd_lv_view_nav_depth(&nav), 2, "depth 2 before");

    /* 截断到半截:恢复必须整体不生效。 */
    check_eq_i32(shrewd_lv_view_nav_restore(&nav, buf, need / 2),
                 SHREWD_LV_VIEW_ERR_ARG_INVALID,
                 "truncated snapshot is refused");
    check_eq_u32(shrewd_lv_view_nav_depth(&nav), 0, "…and the stack is empty, not half-applied");

    shrewd_lv_view_nav_dispose(&nav);
}

int main(void) {
    lvgl_fixture_init();
    test_push_oom_keeps_stack();
    test_bind_oom_leaves_no_hook();
    test_restore_is_atomic();
    return test_done("test_fault");
}
