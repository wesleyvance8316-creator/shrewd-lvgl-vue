/**
 * @file summary.c
 * @brief 概览面板的实现 —— 跨包组合。
 *
 * 这个库**只 include 别的库的公开头**(`demo/card.h` / `demo/gauge.h`),
 * 不碰它们的内部 —— 分包的意义就在这里。
 */
#include "panel/summary.h"

#include <string.h>

#include "demo/gauge.h"

int panel_summary_create(panel_summary_t *p,
                         lv_obj_t *parent,
                         const char *title,
                         shrewd_basic_reflect_ref_t *level,
                         shrewd_lv_view_slot_fn footer,
                         void *footer_ctx) {
    if ((NULL == p) || (NULL == parent)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    memset(p, 0, sizeof(*p));

    /* 自己的骨架 */
    p->root = lv_obj_create(parent);
    lv_obj_set_style_pad_all(p->root, demo_tokens.pad_def, 0);
    lv_obj_set_style_radius(p->root, demo_tokens.radius, 0);

    /* 别的库的**控件**:和自己的一样用,绑定胶水也是它出的。 */
    p->gauge = demo_gauge_create(p->root);
    lv_obj_set_size(p->gauge, 300, demo_tokens.gauge_height);
    lv_obj_align(p->gauge, LV_ALIGN_TOP_LEFT, 0, 0);
    if (NULL != level) {
        (void)demo_bind_gauge_value(p->gauge, level);
    }

    /* 别的库的**片段**:嵌在自己里面 —— ref 一路传下去做 v-model,
       槽一路转发下去,组合不因为分包而断。 */
    demo_card_params_t cp;
    memset(&cp, 0, sizeof(cp));
    cp.title = title;
    cp.level = 0;
    cp.level_ref = level;

    demo_card_slots_t cs;
    memset(&cs, 0, sizeof(cs));
    cs.footer = footer;
    cs.footer_ctx = footer_ctx;

    int status = demo_card_create(&p->card, p->root, &cp, &cs);
    if (SHREWD_LV_VIEW_ERR_OK != status) {
        /* card.root 已经在这棵树里了 —— 先摘掉,否则 dispose 会二次删它。 */
        p->card.root = NULL;
        lv_obj_delete(p->root);
        p->root = NULL;
        return status;
    }
    lv_obj_align(
        p->card.root, LV_ALIGN_TOP_LEFT, 0, demo_tokens.gauge_height + demo_tokens.pad_small);
    return SHREWD_LV_VIEW_ERR_OK;
}

void panel_summary_dispose(panel_summary_t *p) {
    if (NULL == p) {
        return;
    }
    /* 先拆别人的片段,再删自己的骨架 —— 顺序反过来会删到已经没了的 widget。 */
    demo_card_dispose(&p->card);
    if (NULL != p->root) {
        lv_obj_delete(p->root);
        p->root = NULL;
    }
    p->gauge = NULL;
}
