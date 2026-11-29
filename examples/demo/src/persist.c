/**
 * @file persist.c
 * @brief 文件后端的导航快照持久化。
 *
 * 只有 `fopen/fread/fwrite` 那几行是"存储",其余都是框架的快照 API。
 * 换成 flash:把读写换成你的扇区读写,长度按 `nav_save_size` 来。
 */
#include "persist.h"

#include <stdio.h>
#include <stdlib.h>

#include "shrewd-basic/platform/memory.h"

int demo_persist_save(const shrewd_lv_view_nav_t *nav, const char *path) {
    if ((NULL == nav) || (NULL == path)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    size_t need = 0;
    int status = shrewd_lv_view_nav_save_size(nav, &need);
    if (SHREWD_LV_VIEW_ERR_OK != status) {
        return status;
    }
    void *buf = NULL;
    if (SHREWD_BASIC_ERR_OK != shrewd_basic_platform_alloc(&buf, need)) {
        return SHREWD_LV_VIEW_ERR_MEM_NOMEM;
    }
    status = shrewd_lv_view_nav_save(nav, buf, need);
    if (SHREWD_LV_VIEW_ERR_OK == status) {
        FILE *f = fopen(path, "wb");
        if (NULL == f) {
            status = SHREWD_LV_VIEW_ERR_FULL;
        } else {
            size_t wrote = fwrite(buf, 1, need, f);
            (void)fclose(f);
            if (wrote != need) {
                status = SHREWD_LV_VIEW_ERR_FULL;
            }
        }
    }
    (void)shrewd_basic_platform_free(&buf);
    return status;
}

int demo_persist_restore(shrewd_lv_view_nav_t *nav, const char *path) {
    if ((NULL == nav) || (NULL == path)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    FILE *f = fopen(path, "rb");
    if (NULL == f) {
        return SHREWD_LV_VIEW_ERR_NOT_FOUND; /* 第一次跑,不是错误 */
    }
    (void)fseek(f, 0, SEEK_END);
    long len = ftell(f);
    (void)fseek(f, 0, SEEK_SET);
    if (0 >= len) {
        (void)fclose(f);
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    void *buf = NULL;
    if (SHREWD_BASIC_ERR_OK != shrewd_basic_platform_alloc(&buf, (size_t)len)) {
        (void)fclose(f);
        return SHREWD_LV_VIEW_ERR_MEM_NOMEM;
    }
    size_t got = fread(buf, 1, (size_t)len, f);
    (void)fclose(f);
    if (got != (size_t)len) {
        (void)shrewd_basic_platform_free(&buf);
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    /* 快照自带魔数与长度,restore 自己会验 —— 坏文件不会半截生效。 */
    int status = shrewd_lv_view_nav_restore(nav, buf, (size_t)len);
    (void)shrewd_basic_platform_free(&buf);
    return status;
}

void demo_persist_clear(const char *path) {
    if (NULL != path) {
        (void)remove(path);
    }
}
