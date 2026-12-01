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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * **不 include 装出来的 demo 头** —— `lvgl/demos/widgets/lv_demo_widgets.h`
 * 里写着 `#include "../../include/lvgl/draw/lv_draw.h"`,装到 prefix 之后这个
 * 相对路径就断了。入口只有一两个函数,直接声明更省事。
 */
void lv_demo_widgets(void);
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
    lv_init();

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
