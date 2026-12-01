/**
 * @file main.c
 * @brief 把 **LVGL 官方 demo** 跑在本框架之上,用 SDL 开窗看画面。
 *
 * 这是"能看见画面"的那一条:`lv_demo_widgets()` 是 LVGL 自带的控件总览,
 * 挂在我们的 SDL 显示/输入接入上跑起来。
 *
 * 用法:
 *     lvgl-demos                     开窗,跑到关窗(鼠标当触摸)
 *     lvgl-demos --ticks N           跑 N 帧后退
 *     lvgl-demos --shot out.ppm      渲染完导出一帧(P6 位图)
 *
 * **框架不碰 SDL** —— 窗口/像素搬运/事件在 `sdl_port.c`,那正是接自己的屏和
 * 触摸时要写的那层(design.md §7.7)。
 */
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

/*
 * **不 include 装出来的 demo 头** —— `lvgl/demos/widgets/lv_demo_widgets.h`
 * 里写着 `#include "../../include/lvgl/draw/lv_draw.h"`,装到 prefix 之后这个
 * 相对路径就断了。入口只有一两个函数,直接声明更省事。
 */
void lv_demo_widgets(void);

/*
 * **必须有 tick 源** —— LVGL 的定时器靠 tick 前进,indev 的 read_timer 也是。
 * 没有它,窗口开得出来、画面也画得出来(刷新不靠定时器),**但输入永远不会被读**。
 * 框架的 `app_init` 会装一个默认 tick;这个示例不走 app 层,自己给。
 */
static uint32_t demo_tick(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((ts.tv_sec * 1000u) + (uint32_t)(ts.tv_nsec / 1000000));
}
#include "platform/sdl_port.h"

#define DEMO_W 800
#define DEMO_H 480

int main(int argc, char **argv) {
    long ticks = -1;
    const char *shot = NULL;
    for (int i = 1; i < argc; ++i) {
        if ((0 == strcmp(argv[i], "--ticks")) && (i + 1 < argc)) {
            ticks = strtol(argv[++i], NULL, 10);
        } else if ((0 == strcmp(argv[i], "--shot")) && (i + 1 < argc)) {
            shot = argv[++i];
        }
    }

    /* LVGL 先起来,再建 display —— 反过来会在 lv_display_create 里崩(§guide.md)。 */
    /* 无缓冲:诊断输出要在崩溃/退出前看得见。 */
    (void)setvbuf(stdout, NULL, _IONBF, 0);

    lv_init();
    lv_tick_set_cb(demo_tick); /* 没有 tick,indev 的 read_timer 永不触发 */

    sdl_port_t port;
    if (0 != sdl_port_init(&port, DEMO_W, DEMO_H, "LVGL official demo on shrewd-lv-view")) {
        fprintf(stderr, "SDL 起不来(无显示环境可设 SDL_VIDEODRIVER=dummy)\n");
        return 1;
    }

    /* 官方 demo:控件总览。 */
    lv_demo_widgets();

    long n = 0;
    while (0 == sdl_port_wants_quit(&port)) {
        sdl_port_poll(&port);
        (void)lv_timer_handler();
        sdl_port_delay(16); /* 约 60fps */
        n += 1;
        if ((0 <= ticks) && (ticks <= n)) {
            break;
        }
    }

    if (NULL != shot) {
        if (0 != sdl_port_shot(&port, shot)) {
            fprintf(stderr, "shot 写不出来: %s\n", shot);
            sdl_port_dispose(&port);
            return 1;
        }
        printf("shot: %s (%dx%d)\n", shot, DEMO_W, DEMO_H);
    }

    sdl_port_dispose(&port);
    printf("lvgl-demos: ok (%ld 帧)\n", n);
    return 0;
}
