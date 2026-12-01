/**
 * @file sdl_port.h
 * @brief SDL 显示 + 指针输入的接入,外加**截帧**。
 *
 * 框架只认 `lv_display_t` / `lv_indev_t` —— 窗口、像素、事件都归应用。
 * 换到板子上就是把 SDL 换成 fbdev + evdev,外面一行不动(design.md §7.7)。
 */
#ifndef DEMO_SDL_PORT_H
#define DEMO_SDL_PORT_H

#include <stdint.h>

#include "lvgl/lvgl.h"

typedef struct {
    void *window; /* SDL_Window * */
    void *renderer;
    void *texture;
    void *pixels; /* ARGB8888 全屏缓冲 —— 截帧就从这儿读 */
    lv_display_t *display;
    lv_indev_t *pointer;
    lv_point_t point;
    lv_indev_state_t state;
    int32_t hor_res;
    int32_t ver_res;
    int quit;
} sdl_port_t;

int sdl_port_init(sdl_port_t *p, int32_t hor_res, int32_t ver_res, const char *title);
void sdl_port_poll(sdl_port_t *p);
int sdl_port_wants_quit(const sdl_port_t *p);
void sdl_port_delay(unsigned int ms);

/** 把当前帧写成 P6 PPM。先跑一帧 `lv_timer_handler()` 才有东西可截。 */
int sdl_port_shot(const sdl_port_t *p, const char *path);

void sdl_port_dispose(sdl_port_t *p);

#endif /* DEMO_SDL_PORT_H */
