/**
 * @file test_nav.c
 * @brief 导航栈的单测(architecture.md §6.6–6.7 / design.md §8)。
 *
 * 验六件事:四阶段顺序、释放策略、pop_until 的谓词语义、栈深上限、守卫四种结果、
 * remove_until 的「压栈并清掉中间若干层」。
 */
#include <stdio.h>
#include <string.h>

#include "lvgl_fixture.h"
#include "shrewd-lv-view/view.h"

static int g_fail;

static void check(int ok, const char *what) {
    if (!ok) {
        printf("  FAIL %s\n", what);
        g_fail += 1;
    }
}

/* --- 记录四阶段调用的测试页 ------------------------------------------ */

typedef struct {
    shrewd_lv_view_page_t base;
    int create_calls;
    int enter_calls;
    int exit_calls;
    int destroy_calls;
    int32_t param;
} test_page_t;

static int test_create(shrewd_lv_view_page_t *p, lv_obj_t *container, const void *params) {
    test_page_t *t = (test_page_t *)p;
    t->create_calls += 1;
    p->root = lv_obj_create(container);
    if (NULL != params) {
        t->param = *(const int32_t *)params;
    }
    return SHREWD_LV_VIEW_ERR_OK;
}

static int test_enter(shrewd_lv_view_page_t *p) {
    ((test_page_t *)p)->enter_calls += 1;
    return SHREWD_LV_VIEW_ERR_OK;
}

static void test_exit(shrewd_lv_view_page_t *p) {
    ((test_page_t *)p)->exit_calls += 1;
}

static void test_destroy(shrewd_lv_view_page_t *p) {
    ((test_page_t *)p)->destroy_calls += 1;
}

static const shrewd_basic_reflect_type_t g_i32 = {
    .sb_refl_kind = SHREWD_BASIC_REFLECT_KIND_INT32,
    .sb_refl_name = "int32",
    .sb_refl_size = sizeof(int32_t),
};

static const shrewd_lv_view_page_desc_t g_desc = {
    .name = "test",
    .param_type = &g_i32,
    .release = SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT,
    .cache_count = 0,
    .create = test_create,
    .enter = test_enter,
    .exit = test_exit,
    .destroy = test_destroy,
};

static const shrewd_lv_view_page_desc_t g_desc_resident = {
    .name = "test_resident",
    .param_type = &g_i32,
    .release = SHREWD_LV_VIEW_RELEASE_RESIDENT,
    .cache_count = 0,
    .create = test_create,
    .enter = test_enter,
    .exit = test_exit,
    .destroy = test_destroy,
};

static void page_init(test_page_t *p, const shrewd_lv_view_page_desc_t *desc) {
    memset(p, 0, sizeof(*p));
    p->base.desc = desc;
}

/* --- 1. 四阶段顺序 ---------------------------------------------------- */

static void test_four_stages(void) {
    printf("test_four_stages\n");
    shrewd_lv_view_nav_t nav;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_nav_init(&nav, lv_screen_active(), lv_layer_top(), 0),
          "nav_init");

    test_page_t a;
    test_page_t b;
    page_init(&a, &g_desc);
    page_init(&b, &g_desc);

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &a.base, NULL), "push a");
    check((1 == a.create_calls) && (1 == a.enter_calls) && (0 == a.exit_calls)
              && (0 == a.destroy_calls),
          "a: create then enter");

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &b.base, NULL), "push b");
    /* DESTROY_ON_EXIT:被覆盖即失活即销毁(architecture.md §6.5)。 */
    check((1 == a.exit_calls) && (1 == a.destroy_calls), "a: exit then destroy on push(b)");
    check((1 == b.create_calls) && (1 == b.enter_calls), "b: create then enter");
    check(2 == shrewd_lv_view_nav_depth(&nav), "depth 2");

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_pop(&nav), "pop");
    check((1 == b.exit_calls) && (1 == b.destroy_calls), "b: exit then destroy (policy)");
    check(2 == a.enter_calls, "a: re-enter on pop");
    check(2 == a.create_calls, "a: rebuilt after destroy");
    check(1 == shrewd_lv_view_nav_depth(&nav), "depth 1");
    shrewd_lv_view_nav_dispose(&nav);
}

/* --- 2. 释放策略:常驻不销毁 ------------------------------------------ */

static void test_release_policy(void) {
    printf("test_release_policy\n");
    shrewd_lv_view_nav_t nav;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_nav_init(&nav, lv_screen_active(), lv_layer_top(), 0),
          "nav_init");

    /* a 常驻,b 离即销毁 —— 两者被覆盖时的行为应当不同。 */
    test_page_t a;
    test_page_t b;
    page_init(&a, &g_desc_resident);
    page_init(&b, &g_desc);

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &a.base, NULL), "push a");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &b.base, NULL), "push b");
    check((1 == a.exit_calls) && (0 == a.destroy_calls), "resident keeps widget when covered");
    check((1 == b.create_calls) && (1 == b.enter_calls), "b built");

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_pop(&nav), "pop");
    check((1 == b.exit_calls) && (1 == b.destroy_calls), "destroy-on-exit frees widget");
    /* 常驻:widget 还在,回退只需重新 enter,不重建。 */
    check((1 == a.create_calls) && (2 == a.enter_calls), "resident re-enters without rebuild");
    shrewd_lv_view_nav_dispose(&nav);
}

/* --- 3. pop_until:谓词从栈顶往下找第一个 ------------------------------ */

static int pred_is_b(void *ctx, const shrewd_lv_view_page_t *page) {
    (void)ctx;
    return (0 == strcmp("test", page->desc->name)) && (page == (const shrewd_lv_view_page_t *)ctx);
}

/* --- 6. remove_until:压栈并清掉中间若干层(architecture.md §6.6)------ */

static int pred_is_home(void *ctx, const shrewd_lv_view_page_t *page) {
    return (page == (const shrewd_lv_view_page_t *)ctx);
}

static int pred_never(void *ctx, const shrewd_lv_view_page_t *page) {
    (void)ctx;
    (void)page;
    return 0;
}

static void test_remove_until(void) {
    printf("test_remove_until\n");
    shrewd_lv_view_nav_t nav;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_nav_init(&nav, lv_screen_active(), lv_layer_top(), 0),
          "nav_init");

    /* 流程页全用 RESIDENT:被盖住时不销毁,只有真出栈才该销毁 ——
       这样"清掉"是真的还掉了 widget 树,而不是碰巧早已销毁。 */
    test_page_t home;
    test_page_t w1;
    test_page_t w2;
    test_page_t done;
    page_init(&home, &g_desc_resident);
    page_init(&w1, &g_desc_resident);
    page_init(&w2, &g_desc_resident);
    page_init(&done, &g_desc_resident);

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &home.base, NULL), "push home");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &w1.base, NULL), "push w1");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &w2.base, NULL), "push w2");
    check(3 == shrewd_lv_view_nav_depth(&nav), "depth 3 before");

    /* [home, w1, w2] --remove_until(done, pred=is_home)--> [home, done] */
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_nav_remove_until(&nav, &done.base, NULL, pred_is_home, &home.base),
          "remove_until(home)");
    check(2 == shrewd_lv_view_nav_depth(&nav), "depth 2 after");
    check(&done.base == shrewd_lv_view_nav_top(&nav), "top is done");
    /* home 命中谓词 → 留下,常驻树不该被销毁 */
    check(0 == home.destroy_calls, "home kept (not destroyed)");
    check(&home.base == nav.branches[nav.current].entries[0].page, "home is still the bottom");
    /* w1/w2 被清掉:各 exit 一次(被盖住时)、destroy 一次(出栈时) */
    check((1 == w1.exit_calls) && (1 == w1.destroy_calls), "w1 exit once, destroyed once");
    check((1 == w2.exit_calls) && (1 == w2.destroy_calls), "w2 exit once, destroyed once");

    /* pred == NULL:恒不命中 → 锚点以下全清,栈里只剩新页 */
    test_page_t root;
    test_page_t solo;
    page_init(&root, &g_desc_resident);
    page_init(&solo, &g_desc_resident);
    shrewd_lv_view_nav_t nav2;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_nav_init(&nav2, lv_screen_active(), lv_layer_top(), 0),
          "nav_init 2");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav2, &root.base, NULL), "push root");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav2, &w1.base, NULL), "push w1 (2)");
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_nav_remove_until(&nav2, &solo.base, NULL, NULL, NULL),
          "remove_until with NULL pred");
    check(1 == shrewd_lv_view_nav_depth(&nav2), "only the new page left");
    check(&solo.base == shrewd_lv_view_nav_top(&nav2), "top is solo");
    check(1 == root.destroy_calls, "root cleared too (pred NULL)");

    /* pred 恒不命中:同上,清到只剩锚点 */
    test_page_t solo2;
    page_init(&solo2, &g_desc_resident);
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_nav_remove_until(&nav2, &solo2.base, NULL, pred_never, NULL),
          "remove_until with never-matching pred");
    check(1 == shrewd_lv_view_nav_depth(&nav2), "still one page");
    check(&solo2.base == shrewd_lv_view_nav_top(&nav2), "top is solo2");
    shrewd_lv_view_nav_dispose(&nav);
    shrewd_lv_view_nav_dispose(&nav2);
}

static void test_pop_until(void) {
    printf("test_pop_until\n");
    shrewd_lv_view_nav_t nav;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_nav_init(&nav, lv_screen_active(), lv_layer_top(), 0),
          "nav_init");

    test_page_t home;
    test_page_t mid;
    test_page_t leaf;
    page_init(&home, &g_desc);
    page_init(&mid, &g_desc);
    page_init(&leaf, &g_desc);

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &home.base, NULL), "push home");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &mid.base, NULL), "push mid");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &leaf.base, NULL), "push leaf");
    check(3 == shrewd_lv_view_nav_depth(&nav), "depth 3");

    /* 跳回 mid:leaf 被弹掉,mid 重新激活 */
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_pop_until(&nav, pred_is_b, &mid.base),
          "pop_until(mid)");
    check(2 == shrewd_lv_view_nav_depth(&nav), "depth 2 after pop_until");
    check(&mid.base == shrewd_lv_view_nav_top(&nav), "top is mid");
    check(2 == mid.enter_calls, "mid re-entered");
    shrewd_lv_view_nav_dispose(&nav);
}

/* --- 4. 栈深上限:安全底线 -------------------------------------------- */

static void test_stack_limit(void) {
    printf("test_stack_limit\n");
    shrewd_lv_view_nav_t nav;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_nav_init(&nav, lv_screen_active(), lv_layer_top(), 2),
          "nav_init limit=2");

    test_page_t a;
    test_page_t b;
    test_page_t c;
    page_init(&a, &g_desc);
    page_init(&b, &g_desc);
    page_init(&c, &g_desc);

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &a.base, NULL), "push 1");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &b.base, NULL), "push 2");
    check(SHREWD_LV_VIEW_ERR_NAV_STACK_FULL == shrewd_lv_view_nav_push(&nav, &c.base, NULL),
          "push 3 refused: over limit");
    shrewd_lv_view_nav_dispose(&nav);
}

/* --- 5. 守卫:四种结果 ------------------------------------------------ */

static shrewd_lv_view_guard_result_t g_guard_result;
static int g_guard_calls;
static shrewd_lv_view_page_t *g_guard_redirect;

static shrewd_lv_view_guard_result_t test_guard(void *ctx, shrewd_lv_view_nav_request_t *req) {
    (void)ctx;
    (void)req;
    g_guard_calls += 1;
    if (SHREWD_LV_VIEW_GUARD_REDIRECT == g_guard_result) {
        req->redirect = g_guard_redirect;
    }
    return g_guard_result;
}

static void test_guard_results(void) {
    printf("test_guard_results\n");
    shrewd_lv_view_nav_t nav;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_nav_init(&nav, lv_screen_active(), lv_layer_top(), 0),
          "nav_init");
    shrewd_lv_view_nav_set_guard(&nav, test_guard, NULL);

    test_page_t a;
    test_page_t b;
    test_page_t c;
    page_init(&a, &g_desc);
    page_init(&b, &g_desc);
    page_init(&c, &g_desc);

    /* ALLOW */
    g_guard_result = SHREWD_LV_VIEW_GUARD_ALLOW;
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &a.base, NULL), "push allowed");

    /* CANCEL:留在原页 */
    g_guard_result = SHREWD_LV_VIEW_GUARD_CANCEL;
    check(SHREWD_LV_VIEW_ERR_NAV_CANCELLED == shrewd_lv_view_nav_push(&nav, &b.base, NULL),
          "push cancelled");
    check(1 == shrewd_lv_view_nav_depth(&nav), "depth unchanged after cancel");
    check(&a.base == shrewd_lv_view_nav_top(&nav), "still on a");

    /* CONSUME:请求被吃掉,不真走 */
    g_guard_result = SHREWD_LV_VIEW_GUARD_CONSUME;
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &b.base, NULL), "push consumed");
    check(1 == shrewd_lv_view_nav_depth(&nav), "depth unchanged after consume");
    check(&a.base == shrewd_lv_view_nav_top(&nav), "still on a after consume");

    /* REDIRECT:改道到 c */
    g_guard_result = SHREWD_LV_VIEW_GUARD_REDIRECT;
    g_guard_redirect = &c.base;
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &b.base, NULL), "push redirected");
    check(&c.base == shrewd_lv_view_nav_top(&nav), "redirected to c");
    shrewd_lv_view_nav_dispose(&nav);
}

/* --- 7. 诊断:nav_dump 打得出东西来(design.md §15)----------------- */

static int g_lines;
static int g_saw_name;

static void trace_count(void *ctx, const char *line) {
    (void)ctx;
    g_lines += 1;
    if (NULL != strstr(line, "test")) {
        g_saw_name += 1;
    }
}

static void test_nav_dump(void) {
    printf("test_nav_dump\n");
    shrewd_lv_view_nav_t nav;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_nav_init(&nav, lv_screen_active(), lv_layer_top(), 0),
          "nav_init");
    test_page_t home;
    test_page_t leaf;
    page_init(&home, &g_desc);
    page_init(&leaf, &g_desc);
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &home.base, NULL), "push home");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &leaf.base, NULL), "push leaf");

    g_lines = 0;
    g_saw_name = 0;
    shrewd_lv_view_nav_dump(&nav, trace_count, NULL);
    check(0 < g_lines, "dump emits lines");
    check(0 < g_saw_name, "dump names the pages");
    shrewd_lv_view_nav_dump(&nav, NULL, NULL); /* NULL 回调不是崩 */
    shrewd_lv_view_nav_dispose(&nav);
}

/* --- 7. 失败的 push 不许把栈弄坏(§15 修正)------------------------- */

static int test_create_fail(shrewd_lv_view_page_t *p, lv_obj_t *container, const void *params) {
    (void)p;
    (void)container;
    (void)params;
    return SHREWD_LV_VIEW_ERR_MEM_NOMEM;
}

static const shrewd_lv_view_page_desc_t g_desc_fail = {
    .name = "fail",
    .param_type = NULL,
    .release = SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT,
    .create = test_create_fail,
};

static void test_failed_push_keeps_stack(void) {
    printf("test_failed_push_keeps_stack\n");
    shrewd_lv_view_nav_t nav;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_nav_init(&nav, lv_screen_active(), lv_layer_top(), 0),
          "nav_init");
    test_page_t home;
    page_init(&home, &g_desc);
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &home.base, NULL), "push home");
    size_t before = shrewd_lv_view_nav_depth(&nav);

    test_page_t bad;
    memset(&bad, 0, sizeof(bad));
    bad.base.desc = &g_desc_fail;
    check(SHREWD_LV_VIEW_ERR_OK != shrewd_lv_view_nav_push(&nav, &bad.base, NULL),
          "a failing create is reported");
    check(before == shrewd_lv_view_nav_depth(&nav), "the stack is unchanged");
    check(&home.base == shrewd_lv_view_nav_top(&nav), "still on the page we were on");
    check(1 == home.enter_calls, "the previous page was not exited again");
    shrewd_lv_view_nav_dispose(&nav);
}

/* --- 8. 出栈即销毁:RESIDENT 的树也不能留(§15 修正)---------------- */

static void test_pop_destroys_resident(void) {
    printf("test_pop_destroys_resident\n");
    shrewd_lv_view_nav_t nav;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_nav_init(&nav, lv_screen_active(), lv_layer_top(), 0),
          "nav_init");
    test_page_t root;
    test_page_t resident;
    page_init(&root, &g_desc);
    page_init(&resident, &g_desc_resident);
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &root.base, NULL), "push root");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &resident.base, NULL),
          "push resident");
    check(0 == resident.destroy_calls, "still mounted");

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_pop(&nav), "pop");
    /* 策略只管"被盖住";条目真走了,树就得还掉,否则永远挂在 host 上。 */
    check(1 == resident.destroy_calls, "the tree is destroyed when the entry leaves");
    shrewd_lv_view_nav_dispose(&nav);
}

int main(void) {
    lvgl_fixture_init();
    test_four_stages();
    test_release_policy();
    test_pop_until();
    test_remove_until();
    test_stack_limit();
    test_guard_results();
    test_nav_dump();
    test_failed_push_keeps_stack();
    test_pop_destroys_resident();
    if (0 == g_fail) {
        printf("test_nav: ok\n");
        return 0;
    }
    printf("test_nav: FAILED (%d)\n", g_fail);
    return 1;
}
