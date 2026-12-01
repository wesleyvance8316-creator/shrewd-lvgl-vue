/**
 * @file test_focus.c
 * @brief 焦点组的单测(按键 / 编码器导航)。
 *
 * 没有触摸的板子靠按键或编码器操作,那就要 LVGL 的焦点组。框架负责**让焦点
 * 跟着导航走**,这里验六件事:
 *
 *   1. `create()` 里 `p->focus` 已经挂好,把控件加进去就行;
 *   2. 组随**栈条目**走 —— 同一页面在栈里出现两次,两层各是各的组;
 *   3. 换页时登记过的 indev 跟着换组;
 *   4. 指针设备不给登记(点哪算哪,不需要组);
 *   5. 常驻控件(壳的 tab 之类)换页后跟着挪进新组;
 *   6. 组随这一层销毁,`page->focus` 一起清掉。
 */
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "lvgl_fixture.h"
#include "shrewd-lv-view/view.h"

typedef struct {
    shrewd_lv_view_page_t base;
    lv_obj_t *btn;
    int create_calls;
} test_page_t;

static int test_create(shrewd_lv_view_page_t *p, lv_obj_t *container, const void *params) {
    (void)params;
    test_page_t *t = (test_page_t *)p;
    t->create_calls += 1;
    /* 焦点组框架已经建好了 —— 页面只管把控件加进去。 */
    p->root = lv_obj_create(container);
    t->btn = lv_button_create(p->root);
    if (NULL == p->focus) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID; /* 建完还没给组,就是 bug */
    }
    lv_group_add_obj(p->focus, t->btn);
    return SHREWD_LV_VIEW_ERR_OK;
}

static const shrewd_lv_view_page_desc_t g_desc = {
    .name = "page",
    .param_type = NULL,
    .release = SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT,
    .cache_count = 0,
    .create = test_create,
};

/** RESIDENT:失活只藏不拆,组要留着 —— 回来时焦点还在原处。 */
static const shrewd_lv_view_page_desc_t g_desc_resident = {
    .name = "resident",
    .param_type = NULL,
    .release = SHREWD_LV_VIEW_RELEASE_RESIDENT,
    .cache_count = 0,
    .create = test_create,
};

static void page_init(test_page_t *p, const shrewd_lv_view_page_desc_t *desc) {
    memset(p, 0, sizeof(*p));
    p->base.desc = desc;
}

/* --- 1. create() 里组已经就位 ---------------------------------------- */

static void test_group_ready_in_create(void) {
    test_page_t a;
    page_init(&a, &g_desc);

    shrewd_lv_view_nav_t nav;
    lv_obj_t *host = lv_obj_create(lv_screen_active());
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_init(&nav, host, NULL, 0), "nav_init");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &a.base, NULL), "push");

    check(NULL != a.base.focus, "create() 里 p->focus 已挂好");
    check_eq_i32((int32_t)lv_group_get_obj_count(a.base.focus), 1, "控件进了组");
    check(a.base.focus == shrewd_lv_view_nav_focus(&nav), "nav_focus 就是这一层的组");

    shrewd_lv_view_nav_dispose(&nav);
    lv_obj_delete(host);
    printf("  1. create() 里组已就位 ok\n");
}

/* --- 2. 组随栈条目走 -------------------------------------------------- */

static void test_group_per_layer(void) {
    /* 同一个 page 实例 push 两次(递归 a→a),两层各有各的组。
       用 RESIDENT —— DESTROY_ON_EXIT 的被盖住就拆了,没法比两层的组。 */
    static test_page_t a;
    page_init(&a, &g_desc_resident);

    shrewd_lv_view_nav_t nav;
    lv_obj_t *host = lv_obj_create(lv_screen_active());
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_init(&nav, host, NULL, 0), "nav_init");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &a.base, NULL), "push 1");
    lv_group_t *first = a.base.focus;
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &a.base, NULL), "push 2(递归)");

    check(2 == a.create_calls, "递归:同一个实例建了两次");
    check(NULL != a.base.focus, "活动层有组");
    check(a.base.focus != first, "两层的组不是同一个");

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_pop(&nav), "pop");
    check(a.base.focus == first, "弹回来又指回第一层的组");

    shrewd_lv_view_nav_dispose(&nav);
    lv_obj_delete(host);
    printf("  2. 组随栈条目走 ok\n");
}

/* --- 3/4/5. indev 跟随、指针拒、常驻控件挪 ---------------------------- */

static void test_indev_follows_and_shared_moves(void) {
    test_page_t a;
    test_page_t b;
    /* a 用 RESIDENT:被 b 盖住时组要留着,才能验常驻控件**从旧组挪走**。 */
    page_init(&a, &g_desc_resident);
    page_init(&b, &g_desc);

    lv_indev_t *keypad = lv_indev_create();
    lv_indev_set_type(keypad, LV_INDEV_TYPE_KEYPAD);
    lv_indev_t *pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);

    shrewd_lv_view_nav_t nav;
    lv_obj_t *host = lv_obj_create(lv_screen_active());
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_init(&nav, host, NULL, 0), "nav_init");

    check(SHREWD_LV_VIEW_ERR_ARG_INVALID == shrewd_lv_view_focus_register(&nav, pointer),
          "指针设备不给登记");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_focus_register(&nav, keypad), "登记按键设备");

    lv_obj_t *tab = lv_button_create(host); /* 常驻控件:壳的 tab 就是这类 */
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_focus_share(&nav, tab), "登记常驻控件");

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &a.base, NULL), "push a");
    lv_group_t *group_a = a.base.focus;
    check(lv_indev_get_group(keypad) == group_a, "indev 挂在 a 的组上");
    check_eq_i32((int32_t)lv_group_get_obj_count(group_a), 2, "组里有 a 的按钮 + 常驻控件");

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &b.base, NULL), "push b");
    lv_group_t *group_b = b.base.focus;
    check(lv_indev_get_group(keypad) == group_b, "换页 indev 跟着换组");
    check_eq_i32((int32_t)lv_group_get_obj_count(group_b), 2, "常驻控件跟着挪进 b 的组");
    check_eq_i32((int32_t)lv_group_get_obj_count(group_a), 1, "a 那层只剩自己的按钮");

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_pop(&nav), "pop");
    check(lv_indev_get_group(keypad) == group_a, "弹回来 indev 也回来");

    shrewd_lv_view_nav_dispose(&nav);
    lv_obj_delete(host);
    printf("  3. indev 跟随 / 指针拒 / 常驻控件挪 ok\n");
}

/* --- 6. 组随这一层销毁 ------------------------------------------------ */

static void test_group_dies_with_layer(void) {
    test_page_t a;
    test_page_t r;
    page_init(&a, &g_desc);
    page_init(&r, &g_desc_resident);

    shrewd_lv_view_nav_t nav;
    lv_obj_t *host = lv_obj_create(lv_screen_active());
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_init(&nav, host, NULL, 0), "nav_init");

    /* DESTROY_ON_EXIT:被盖住就整层拆掉,组一起走。 */
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &a.base, NULL), "push a");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_push(&nav, &r.base, NULL), "push resident");
    check(NULL != r.base.focus, "resident 的组在");
    check(NULL == a.base.focus, "a 被盖住且 DESTROY_ON_EXIT,组已还掉");

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_nav_pop(&nav), "pop resident");
    check(NULL == r.base.focus, "出栈后组已还掉");

    shrewd_lv_view_nav_dispose(&nav);
    lv_obj_delete(host);
    printf("  4. 组随这一层销毁 ok\n");
}

/* --- 5. 加进组的控件都要能被遍历到 --------------------------------- */

static void test_traversal_reaches_every_object(void) {
    lv_group_t *g = lv_group_create();
    lv_obj_t *objs[5];
    for (int i = 0; i < 5; ++i) {
        /* 一半普通 lv_obj、一半按钮:两种都得能走到。 */
        objs[i]
            = (i % 2) ? lv_button_create(lv_screen_active()) : lv_obj_create(lv_screen_active());
        lv_group_add_obj(g, objs[i]);
    }
    check_eq_i32((int32_t)lv_group_get_obj_count(g), 5, "五个都在组里");
    check(NULL != lv_group_get_focused(g), "进组即获得焦点");

    /* 走一圈,每个都得被聚焦到。 */
    int seen = 0;
    for (int step = 0; step < 5; ++step) {
        lv_obj_t *f = lv_group_get_focused(g);
        for (int i = 0; i < 5; ++i) {
            if (objs[i] == f) {
                seen |= (1 << i);
            }
        }
        lv_group_focus_next(g);
    }
    check_eq_i32(seen, 0x1f, "焦点遍历走过全部 5 个");

    lv_group_delete(g);
    for (int i = 0; i < 5; ++i) {
        lv_obj_delete(objs[i]);
    }
    printf("  5. 焦点遍历走得到每个控件 ok\n");
}

int main(void) {
    lvgl_fixture_init();
    test_group_ready_in_create();
    test_group_per_layer();
    test_indev_follows_and_shared_moves();
    test_group_dies_with_layer();
    test_traversal_reaches_every_object();
    return test_done("test_focus");
}
