/**
 * @file fault_alloc.h
 * @brief 分配器故障注入 —— **把 error path 真的跑一遍**。
 *
 * 四轮代码审查里至少五条 bug 躲在 error path(失败的 push 把栈弄坏、bind 失败
 * 路径 UAF、激活半途失败漏 widget、恢复半截生效……),**而测试一次都没走过它们**,
 * 因为没法让分配失败。缺的是注入器,不是测试框架。
 *
 * 用法(只在 `test_fault` 这类目标里链,要带 `-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc`):
 *
 *     fault_alloc_after(3);        // 第 4 次分配起返回 NULL
 *     int status = shrewd_lv_view_nav_push(...);
 *     check_eq_i32(status, SHREWD_LV_VIEW_ERR_MEM_NOMEM, "reports OOM");
 *     fault_alloc_off();           // 收尾别忘了关
 */
#ifndef SHREWD_LV_VIEW_TESTS_FAULT_ALLOC_H
#define SHREWD_LV_VIEW_TESTS_FAULT_ALLOC_H

/** 从第 n 次分配起让所有分配返回 NULL。n < 0 = 不注入。 */
void fault_alloc_after(long n);

/** 关掉注入,计数清零。 */
void fault_alloc_off(void);

/** 目前为止分了多少次(用来确认注入点选对了)。 */
long fault_alloc_count(void);

#endif /* SHREWD_LV_VIEW_TESTS_FAULT_ALLOC_H */
