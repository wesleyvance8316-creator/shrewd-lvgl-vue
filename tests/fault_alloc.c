/**
 * @file fault_alloc.c
 * @brief 分配器故障注入的实现。
 *
 * 靠链接器的 `--wrap` 把 `malloc` / `calloc` / `realloc` 指到这里 ——
 * 这样**依赖里的调用**(shrewd-basic 的 `SHREWD_BASIC_MALLOC` 一系)也被拦到,
 * 不用去改那个被预编译好的库。
 */
#include "fault_alloc.h"

#include <stddef.h>

/*
 * **直接定义 `malloc` / `calloc` / `realloc`** —— 强符号压过 libc 的,静态库里
 * 来的未定义引用也会解析到这里。(试过 `-Wl,--wrap`:对 `libshrewd-basic.a`
 * 里的调用不生效,一个都没接到。)
 *
 * 真分配走 glibc 的 `__libc_*`。**这是 glibc 专用** —— 注入器本来就是测试工具。
 */
extern void *__libc_malloc(size_t size);
extern void *__libc_calloc(size_t n, size_t size);
extern void *__libc_realloc(void *ptr, size_t size);

static long g_fail_after = -1; /* -1 = 不注入 */
static long g_count;

void fault_alloc_after(long n) {
    g_fail_after = n;
    g_count = 0;
}

void fault_alloc_off(void) {
    g_fail_after = -1;
    g_count = 0;
}

long fault_alloc_count(void) {
    return g_count;
}

static int should_fail(void) {
    g_count += 1;
    return (0 <= g_fail_after) && (g_count > g_fail_after);
}

void *malloc(size_t size) {
    return (should_fail()) ? NULL : __libc_malloc(size);
}

void *calloc(size_t n, size_t size) {
    return (should_fail()) ? NULL : __libc_calloc(n, size);
}

void *realloc(void *ptr, size_t size) {
    return (should_fail()) ? NULL : __libc_realloc(ptr, size);
}
