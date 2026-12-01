/**
 * @file sdl_port.c
 * @brief SDL2 显示 + 指针输入的接入实现。
 *
 * 全部走 LVGL 的公开接口(`lv_display_*` / `lv_indev_*`),所以换到板子上只是
 * 把这里的 SDL 换成 fbdev/evdev,外面的应用代码一行不用改。
 */
#include "platform/sdl_port.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/** 显示用 FULL 模式:一帧一整块缓冲,flush 就是整张贴图 —— 最好懂的一种。 */
static void sdl_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    sdl_port_t *p = (sdl_port_t *)lv_display_get_user_data(disp);
    (void)area;
    if ((NULL == p) || (NULL == p->texture)) {
        lv_display_flush_ready(disp);
        return;
    }
    int32_t w = lv_display_get_horizontal_resolution(disp);
    SDL_UpdateTexture((SDL_Texture *)p->texture, NULL, px_map, (int)(w * 4));
    SDL_RenderClear((SDL_Renderer *)p->renderer);
    SDL_RenderCopy((SDL_Renderer *)p->renderer, (SDL_Texture *)p->texture, NULL, NULL);
    SDL_RenderPresent((SDL_Renderer *)p->renderer);
    lv_display_flush_ready(disp);
}

static int g_reads;

/** 排队:一按一放地播出去。 */
static void sdl_key_push(sdl_port_t *p, uint32_t key) {
    if ((0 == key) || (sizeof(p->keys) / sizeof(p->keys[0]) <= p->key_count)) {
        return;
    }
    p->keys[p->key_count] = key;
    p->key_count += 1;
}

/*
 * 按键读取:队列里**一按一放**播出去。
 *
 * 每读到一次「按下」,下一次读就报「松开」—— 少了这一放,LVGL 会把连着的按下
 * 当成一次长按,焦点一步都不走(真人按没这问题,因为一次按键天然横跨好几帧)。
 */
static void sdl_keypad_read(lv_indev_t *indev, lv_indev_data_t *data) {
    sdl_port_t *p = (sdl_port_t *)lv_indev_get_user_data(indev);
    if (NULL == p) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }
    if (0 != p->key_phase) { /* 这一读是「松开」 */
        data->key = p->key;
        data->state = LV_INDEV_STATE_RELEASED;
        p->key_phase = 0;
        return;
    }
    if (0 == p->key_count) {
        data->key = p->key;
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }
    p->key = p->keys[0];
    data->key = p->key;
    data->state = LV_INDEV_STATE_PRESSED;
    for (size_t i = 1; i < p->key_count; ++i) {
        p->keys[i - 1] = p->keys[i];
    }
    p->key_count -= 1;
    p->key_phase = 1;
}

/*
 * SDL 键 → LVGL 键。认不出的返回 0(不当按键)。
 *
 * **键义是应用的决定**。LVGL 自己的约定是:方向键**发给控件**(滑块拿左右
 * 调值),移动焦点用 `LV_KEY_NEXT/PREV`(Tab / Shift+Tab)。板子上常见的只有
 * 四向键 + 确认,所以这里把上下映射成「上一个 / 下一个控件」、左右留给控件
 * 调值 —— 换一种键就换这一张表,别处不用动。
 */
static uint32_t sdl_map_key(SDL_Keycode sym) {
    switch (sym) {
    case SDLK_UP:
        return LV_KEY_PREV;
    case SDLK_DOWN:
        return LV_KEY_NEXT;
    case SDLK_TAB:
        return LV_KEY_NEXT;
    case SDLK_LEFT:
        return LV_KEY_LEFT;
    case SDLK_RIGHT:
        return LV_KEY_RIGHT;
    case SDLK_RETURN:
    case SDLK_SPACE:
        return LV_KEY_ENTER;
    default:
        return 0;
    }
}

static void sdl_pointer_read(lv_indev_t *indev, lv_indev_data_t *data) {
    sdl_port_t *p = (sdl_port_t *)lv_indev_get_user_data(indev);
    if (NULL == p) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }
    data->point = p->point;
    data->state = p->state;
    if (g_reads < 3) {
        g_reads += 1;
        printf("[indev] read #%d state=%d %ld,%ld\n",
               g_reads,
               (int)data->state,
               (long)data->point.x,
               (long)data->point.y);
    }
}

int sdl_port_init(sdl_port_t *p, int32_t hor_res, int32_t ver_res, const char *title) {
    if (NULL == p) {
        return -1;
    }
    memset(p, 0, sizeof(*p));
    p->hor_res = hor_res;
    p->ver_res = ver_res;
    if (0 != SDL_Init(SDL_INIT_VIDEO)) {
        return -1;
    }
    SDL_Window *window = SDL_CreateWindow((NULL != title) ? title : "shrewd-lv-view",
                                          SDL_WINDOWPOS_CENTERED,
                                          SDL_WINDOWPOS_CENTERED,
                                          (int)hor_res,
                                          (int)ver_res,
                                          SDL_WINDOW_SHOWN);
    if (NULL == window) {
        SDL_Quit();
        return -1;
    }
    SDL_Renderer *renderer = SDL_CreateRenderer(window, -1, 0);
    SDL_Texture *texture = (NULL != renderer) ? SDL_CreateTexture(renderer,
                                                                  SDL_PIXELFORMAT_ARGB8888,
                                                                  SDL_TEXTUREACCESS_STREAMING,
                                                                  (int)hor_res,
                                                                  (int)ver_res)
                                              : NULL;
    if ((NULL == renderer) || (NULL == texture)) {
        if (NULL != texture) {
            SDL_DestroyTexture(texture);
        }
        if (NULL != renderer) {
            SDL_DestroyRenderer(renderer);
        }
        SDL_DestroyWindow(window);
        SDL_Quit();
        return -1;
    }
    p->window = window;
    p->renderer = renderer;
    p->texture = texture;

    /* 显示:一块全屏缓冲 + FULL 渲染模式。 */
    size_t bytes = (size_t)hor_res * (size_t)ver_res * 4u;
    p->pixels = calloc(1, bytes);
    if (NULL == p->pixels) {
        sdl_port_dispose(p);
        return -1;
    }
    lv_display_t *disp = lv_display_create(hor_res, ver_res);
    lv_display_set_user_data(disp, p);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_ARGB8888);
    lv_display_set_flush_cb(disp, sdl_flush);
    lv_display_set_buffers(disp, p->pixels, NULL, (uint32_t)bytes, LV_DISPLAY_RENDER_MODE_FULL);
    p->display = disp;

    /* 指针:鼠标当触摸。 */
    lv_indev_t *pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer, sdl_pointer_read);
    lv_indev_set_user_data(pointer, p);
    lv_indev_set_display(pointer, disp);
    p->pointer = pointer;
    p->state = LV_INDEV_STATE_RELEASED;

    /* 按键:方向 + Enter。焦点由框架按导航状态挂组(§焦点)。 */
    lv_indev_t *keypad = lv_indev_create();
    lv_indev_set_type(keypad, LV_INDEV_TYPE_KEYPAD);
    lv_indev_set_read_cb(keypad, sdl_keypad_read);
    lv_indev_set_user_data(keypad, p);
    lv_indev_set_display(keypad, disp);
    p->keypad = keypad;
    return 0;
}

void sdl_port_poll(sdl_port_t *p) {
    if (NULL == p) {
        return;
    }
    SDL_Event e;
    while (0 != SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_QUIT:
            p->quit = 1;
            break;
        case SDL_KEYDOWN:
            if (SDLK_ESCAPE == e.key.keysym.sym) {
                p->quit = 1;
                break;
            }
            {
                uint32_t key = sdl_map_key(e.key.keysym.sym);
                if (0 != key) {
                    sdl_key_push(p, key); /* 排队,一按一放地播出去 */
                    printf("[key] press %u\n", (unsigned)key);
                }
            }
            break;
        case SDL_MOUSEMOTION:
            p->point.x = (int32_t)e.motion.x;
            p->point.y = (int32_t)e.motion.y;
            break;
        case SDL_MOUSEBUTTONDOWN:
            p->point.x = (int32_t)e.button.x;
            p->point.y = (int32_t)e.button.y;
            p->state = LV_INDEV_STATE_PRESSED;
            printf("[indev] press  %ld,%ld\n", (long)p->point.x, (long)p->point.y);
            break;
        case SDL_MOUSEBUTTONUP:
            p->point.x = (int32_t)e.button.x;
            p->point.y = (int32_t)e.button.y;
            p->state = LV_INDEV_STATE_RELEASED;
            break;
        default:
            break;
        }
    }
}

int sdl_port_wants_quit(const sdl_port_t *p) {
    return (NULL != p) ? p->quit : 1;
}

void sdl_port_delay(unsigned int ms) {
    SDL_Delay(ms);
}

/** LVGL 键 → SDL 键(sdl_map_key 的逆)。 */
static SDL_Keycode sdl_unmap_key(uint32_t key) {
    switch (key) {
    case LV_KEY_PREV:
        return SDLK_UP;
    case LV_KEY_NEXT:
        return SDLK_DOWN;
    case LV_KEY_LEFT:
        return SDLK_LEFT;
    case LV_KEY_RIGHT:
        return SDLK_RIGHT;
    case LV_KEY_ENTER:
        return SDLK_RETURN;
    default:
        return SDLK_UNKNOWN;
    }
}

void sdl_port_tap(sdl_port_t *p, uint32_t key) {
    if (NULL == p) {
        return;
    }
    SDL_Keycode sym = sdl_unmap_key(key);
    if (SDLK_UNKNOWN == sym) {
        return;
    }
    /*
     * **只投按下,不投松开** —— 两个事件会挤进同一轮 `sdl_port_poll`,队列被
     * 一次抽干,indev 只看得见「松开」,焦点一步都不走。松开由
     * `sdl_keypad_read` 报完一遍按下后自己翻掉,正好一帧宽。
     */
    SDL_Event down;
    (void)memset(&down, 0, sizeof(down));
    down.type = SDL_KEYDOWN;
    down.key.keysym.sym = sym;
    (void)SDL_PushEvent(&down);
}

int sdl_port_shot(const sdl_port_t *p, const char *path) {
    if ((NULL == p) || (NULL == p->pixels) || (NULL == path)) {
        return -1;
    }
    FILE *f = fopen(path, "wb");
    if (NULL == f) {
        return -1;
    }
    (void)fprintf(f, "P6\n%ld %ld\n255\n", (long)p->hor_res, (long)p->ver_res);
    const unsigned char *px = (const unsigned char *)p->pixels;
    for (int32_t y = 0; y < p->ver_res; ++y) {
        for (int32_t x = 0; x < p->hor_res; ++x) {
            const unsigned char *q = px + (((size_t)y * (size_t)p->hor_res + (size_t)x) * 4u);
            /* ARGB8888 小端:字节序是 B,G,R,A */
            unsigned char rgb[3];
            rgb[0] = q[2];
            rgb[1] = q[1];
            rgb[2] = q[0];
            (void)fwrite(rgb, 1, 3, f);
        }
    }
    (void)fclose(f);
    return 0;
}

void sdl_port_dispose(sdl_port_t *p) {
    if (NULL == p) {
        return;
    }
    if (NULL != p->texture) {
        SDL_DestroyTexture((SDL_Texture *)p->texture);
    }
    if (NULL != p->renderer) {
        SDL_DestroyRenderer((SDL_Renderer *)p->renderer);
    }
    if (NULL != p->window) {
        SDL_DestroyWindow((SDL_Window *)p->window);
    }
    p->texture = NULL;
    p->renderer = NULL;
    p->window = NULL;
    free(p->pixels);
    p->pixels = NULL;
    SDL_Quit();
}
