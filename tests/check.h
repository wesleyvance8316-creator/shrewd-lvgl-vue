/**
 * @file check.h
 * @brief 测试用的断言。**不要引测试框架**(docs/design.md §13)。
 *
 * 这里只给两样东西:
 *   1. `check` —— 布尔断言;
 *   2. `check_eq_*` —— **带期望值 / 实际值**。以前只有 `FAIL <描述>`,
 *      看不到实际差多少,排查时得自己临时加 printf。
 *
 * 为什么不用 GTest:那是 C++,而这是**纯 C** 项目,"纯 C"本身就是产品属性。
 * 为什么不用 CMock:依赖是 LVGL 与 shrewd-basic,**都得真跑才可信**;mock 掉
 * LVGL 等于不测了。缺的从来不是组织方式,是**故障注入**(`fault_alloc.h`)。
 *
 * 用法:每个测试文件 include 本头,别再自己写 `g_fail` / `check`;
 * `main` 末尾 `return test_done("test_xxx");`。
 */
#ifndef SHREWD_LV_VIEW_TESTS_CHECK_H
#define SHREWD_LV_VIEW_TESTS_CHECK_H

#include <stdio.h>
#include <string.h>

static int g_fail; /* 每个测试编译单元各一份 */

static inline void check(int ok, const char *what) {
    if (!ok) {
        printf("  FAIL %s\n", what);
        g_fail += 1;
    }
}

static inline void check_eq_i32(long got, long want, const char *what) {
    if (got != want) {
        printf("  FAIL %s: expected %ld, got %ld\n", what, want, got);
        g_fail += 1;
    }
}

static inline void check_eq_u32(unsigned long got, unsigned long want, const char *what) {
    if (got != want) {
        printf("  FAIL %s: expected %lu, got %lu\n", what, want, got);
        g_fail += 1;
    }
}

static inline void check_eq_ptr(const void *got, const void *want, const char *what) {
    if (got != want) {
        printf("  FAIL %s: expected %p, got %p\n", what, want, got);
        g_fail += 1;
    }
}

static inline void check_eq_str(const char *got, const char *want, const char *what) {
    if ((NULL == got) || (NULL == want) || (0 != strcmp(got, want))) {
        printf("  FAIL %s: expected \"%s\", got \"%s\"\n",
               what,
               (NULL != want) ? want : "(null)",
               (NULL != got) ? got : "(null)");
        g_fail += 1;
    }
}

/** 收尾:打印结果并返回 main 的退出码。 */
static inline int test_done(const char *name) {
    if (0 == g_fail) {
        printf("%s: ok\n", name);
        return 0;
    }
    printf("%s: FAILED (%d)\n", name, g_fail);
    return 1;
}

#endif /* SHREWD_LV_VIEW_TESTS_CHECK_H */
