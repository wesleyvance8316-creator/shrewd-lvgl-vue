/**
 * @file test_transition.c
 * @brief 过渡动画的单测。
 *
 * 过渡动画的规矩是:**导航状态立刻变,动画只管画面** —— 守卫、释放策略、焦点、
 * 恢复都不认识动画。唯一被动画改变的是**拆树的时机**:退场时 widget 树要活到
 * 动画结束才拆。这里就验这一条,外加"收尾时没走完的要兜底":
 *
 *   1. **不开动画(默认)**:退栈立刻拆,`desc->destroy` 当场就跑;
 *   2. **开了动画**:退栈**当场就拆栈**(nav_depth 立刻减),但 `desc->destroy`
 *      要等动画走完才跑 —— 树期间还在,看得见;
 *   3. 动画走完:树拆掉,`desc->destroy` 跑了;
 *   4. **动画没走完就 dispose**:兜底拆掉,不许留树。
 */
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "lvgl_fixture.h"
#include "shrewd-lv-view/view.h"

static int g_destroy_calls;

static int test_create(shrewd_lv_view_page_t *p, lv_obj_t *container, const void *params) {
    (void)params;
    p->root = lv_obj_create(container);
    return SHREWD_LV_VIEW_ERR_OK;
}

static void test_destroy(shrewd_lv_view_page_t *p) {
    (void)p;
    g_destroy_calls += 1;
}

static const shrewd_lv_view_page_desc_t g_desc = {
    .name = "page",
    .param_type = NULL,
    .release = SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT,
    .cache_count = 0,
    .create = test_create,
    .destroy = test_destroy,
};

static void page_init(shrewd_lv_view_page_t *p) {
    memset(p, 0, sizeof(*p));
    p->desc = &g_desc;
}

/** 把动画推到走完:LVGL 的动画跑在定时器上,靠步进 + 假时钟。 */
static void run_anim_to_end(void) {
    for (int i = 0; i < 40; ++i) {
        lvgl_fixture_advance(20);
        lvgl_fixture_step();
    }
}

/* --- 1. 不开动画:退栈立刻拆 ------------------------------------------ */

static void test_no_animation_destroys_immediately(void) {
    shrewd_lv_view_page_t a;
    shrewd_lv_view_page_t b;
    page_init(&a);
    page_init(&b);
    g_destroy_calls = 0;

    shrewd_lv_view_nav_t nav;
    lv_obj_t *host = lv_obj_create(lv_screen_active());
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_init(&nav, host, NULL, 0), "nav_init");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &a, NULL), "push a");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &b, NULL), "push b");

    check_eq_i32(g_destroy_calls, 1, "a 被盖住就拆了(没动画)");

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_pop(&nav), "pop");
    check_eq_i32(g_destroy_calls, 2, "b 出栈也当场拆");
    check_eq_i32((int32_t)shrewd_lv_view_nav_depth(&nav), 1, "栈深当场就减");

    shrewd_lv_view_nav_dispose(&nav);
    lv_obj_delete(host);
    printf("  1. 不开动画:退栈立刻拆 ok\n");
}

/* --- 2/3. 开了动画:栈立刻变,树活到动画结束 -------------------------- */

static void test_animation_defers_destroy(void) {
    shrewd_lv_view_page_t a;
    shrewd_lv_view_page_t b;
    page_init(&a);
    page_init(&b);
    g_destroy_calls = 0;

    shrewd_lv_view_nav_t nav;
    lv_obj_t *host = lv_obj_create(lv_screen_active());
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_init(&nav, host, NULL, 0), "nav_init");
    shrewd_lv_view_nav_set_transition(&nav, SHREWD_LV_VIEW_TRANSITION_FADE, 120);

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &a, NULL), "push a");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &b, NULL), "push b");
    /* 开了动画,被盖住那层**也**走退场 —— 两棵都还活着。 */
    check_eq_i32(g_destroy_calls, 0, "a 的树还活着(退场动画没走完)");

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_pop(&nav), "pop");
    /* **导航状态立刻变** —— 动画不许拖慢状态。 */
    check_eq_i32((int32_t)shrewd_lv_view_nav_depth(&nav), 1, "栈深当场就减");
    /* 但树还没拆:它要走完退场动画才走。 */
    check_eq_i32(g_destroy_calls, 0, "b 的树也还活着");

    run_anim_to_end();
    check_eq_i32(g_destroy_calls, 2, "动画走完,a 与 b 才一起拆");

    shrewd_lv_view_nav_dispose(&nav);
    lv_obj_delete(host);
    printf("  2. 栈立刻变、树活到动画结束 ok\n");
}

/* --- 4. 动画没走完就 dispose:兜底 ------------------------------------ */

static void test_dispose_drains_pending(void) {
    shrewd_lv_view_page_t a;
    shrewd_lv_view_page_t b;
    page_init(&a);
    page_init(&b);
    g_destroy_calls = 0;

    shrewd_lv_view_nav_t nav;
    lv_obj_t *host = lv_obj_create(lv_screen_active());
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_init(&nav, host, NULL, 0), "nav_init");
    shrewd_lv_view_nav_set_transition(&nav, SHREWD_LV_VIEW_TRANSITION_SLIDE, 500);

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &a, NULL), "push a");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &b, NULL), "push b");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_pop(&nav), "pop");
    check_eq_i32(g_destroy_calls, 0, "动画没走完,两棵都还没拆");

    /* 不等动画,直接收尾 —— 不许把树留在 host 上。 */
    shrewd_lv_view_nav_dispose(&nav);
    check_eq_i32(g_destroy_calls, 3, "dispose 兜底拆干净(a_old + b + a_new)");
    lv_obj_delete(host);
    printf("  3. dispose 兜底没走完的 ok\n");
}

/* --- 5. 关掉动画就回到即时销毁 ---------------------------------------- */

static void test_turning_off_restores_immediate(void) {
    shrewd_lv_view_page_t a;
    page_init(&a);
    g_destroy_calls = 0;

    shrewd_lv_view_nav_t nav;
    lv_obj_t *host = lv_obj_create(lv_screen_active());
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_init(&nav, host, NULL, 0), "nav_init");
    shrewd_lv_view_nav_set_transition(&nav, SHREWD_LV_VIEW_TRANSITION_FADE, 120);
    shrewd_lv_view_nav_set_transition(&nav, SHREWD_LV_VIEW_TRANSITION_FADE, 0); /* 0 = 关 */
    check_eq_i32((int32_t)nav.transition_ms, 0, "时长归零即关");
    check_eq_i32((int32_t)nav.transition, SHREWD_LV_VIEW_TRANSITION_NONE, "种类也归 NONE");

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &a, NULL), "push a");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_pop(&nav), "pop");
    check_eq_i32(g_destroy_calls, 1, "回到即时销毁");

    shrewd_lv_view_nav_dispose(&nav);
    lv_obj_delete(host);
    printf("  4. 关掉动画回到即时销毁 ok\n");
}

int main(void) {
    lvgl_fixture_init();
    test_no_animation_destroys_immediately();
    test_animation_defers_destroy();
    test_dispose_drains_pending();
    test_turning_off_restores_immediate();
    return test_done("test_transition");
}
