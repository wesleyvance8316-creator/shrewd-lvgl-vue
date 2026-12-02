/**
 * @file lv_view_i18n.c
 * @brief 界面文案的多语言机制。
 *
 * **语言也是状态,文案是它的派生** —— 所以换语言只做一件事:把当前语言下标
 * `ref_set` 一次,绑过的标签自己去表里取新文案(§3:绑定随 widget 自清,
 * 换语言不需要遍历 widget)。
 *
 * 表归应用、机制归框架。这里只管查表与发通知,一个字节的文案都不存。
 */

#include <string.h>

#include "shrewd-lv-view/view.h"

/** 表里的第 (language, key) 条;越界一律给空串,**调用方不该看到空指针**。 */
const char *shrewd_lv_view_i18n_text(const shrewd_lv_view_i18n_t *d,
                                     size_t key,
                                     uint32_t language) {
    if (NULL == d) {
        return "";
    }
    uint32_t lang = (UINT32_MAX == language) ? d->current_val : language;
    if ((d->language_count <= (size_t)lang) || (d->key_count <= key) || (NULL == d->table)) {
        return "";
    }
    const char *text = d->table[((size_t)lang * d->key_count) + key];
    /* 表里给 NULL 是作者的疏漏 —— 这里兜住,别把空指针递给 lv_label_set_text。 */
    return (NULL != text) ? text : "";
}

uint32_t shrewd_lv_view_i18n_language(const shrewd_lv_view_i18n_t *d) {
    return (NULL != d) ? d->current_val : 0u;
}

int shrewd_lv_view_i18n_init(shrewd_lv_view_i18n_t *d,
                             const char *const *languages,
                             size_t language_count,
                             const char *const *keys,
                             size_t key_count,
                             const char *const *table,
                             uint32_t language) {
    if ((NULL == d) || (NULL == table) || (0 == language_count) || (0 == key_count)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    if (language_count <= (size_t)language) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    memset(d, 0, sizeof(*d));
    d->languages = languages;
    d->language_count = language_count;
    d->keys = keys;
    d->key_count = key_count;
    d->table = table;
    d->current_val = language;
    return shrewd_basic_reflect_ref_init(&d->current, &d->current_val, sizeof(d->current_val));
}

int shrewd_lv_view_i18n_set_language(shrewd_lv_view_i18n_t *d, uint32_t language) {
    if (NULL == d) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    if (d->language_count <= (size_t)language) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    /* 一次 ref_set,所有绑过的标签一起换 —— 别去遍历 widget(§3)。 */
    return shrewd_basic_reflect_ref_set(&d->current, &language, sizeof(language));
}

int shrewd_lv_view_i18n_set_language_by_name(shrewd_lv_view_i18n_t *d, const char *name) {
    if ((NULL == d) || (NULL == name) || (NULL == d->languages)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    for (size_t i = 0; i < d->language_count; ++i) {
        if ((NULL != d->languages[i]) && (0 == strcmp(d->languages[i], name))) {
            return shrewd_lv_view_i18n_set_language(d, (uint32_t)i);
        }
    }
    return SHREWD_LV_VIEW_ERR_NOT_FOUND;
}
