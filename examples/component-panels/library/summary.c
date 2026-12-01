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

    /* 自己的骨架:**宽度跟着父走、高度跟着内容走** —— 嵌进谁家都合身,
       不按屏幕算、也不写死像素(那样嵌进面板就一定会失衡)。 */
    p->root = lv_obj_create(parent);
    lv_obj_set_width(p->root, lv_pct(100));
    lv_obj_set_height(p->root, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(p->root, demo_tokens.pad_def, 0);
    lv_obj_set_style_pad_row(p->root, demo_tokens.pad_small, 0);
    lv_obj_set_style_radius(p->root, demo_tokens.radius, 0);
    lv_obj_set_flex_flow(p->root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(p->root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    /* 别的库的**控件**:和自己的一样用,绑定胶水也是它出的。
       宽度跟父走;高度**吃掉剩余空间** —— 水位是这块面板的主视觉,
       不该缩在顶上留一片空白给下面。 */
    p->gauge = demo_gauge_create(p->root);
    lv_obj_set_size(p->gauge, lv_pct(100), demo_tokens.gauge_height);
    lv_obj_set_flex_grow(p->gauge, 1);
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
    /* 排版交给 flex —— 不再手动 align 一个写死的偏移。 */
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
