/**
 * @file demo_card.c
 * @brief 组件模型样板的实现。
 */
#include "demo/card.h"

#include <stdio.h>
#include <string.h>

int demo_card_create(demo_card_t *c,
                     lv_obj_t *parent,
                     const demo_card_params_t *params,
                     const demo_card_slots_t *slots) {
    if ((NULL == c) || (NULL == parent)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    memset(c, 0, sizeof(*c));

    /* 1. 状态:`own` —— 片段是 UI 本地状态,数据归 ref 持有。 */
    if (SHREWD_BASIC_ERR_OK != shrewd_basic_reflect_ref_own(&c->title, 32)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    if (SHREWD_BASIC_ERR_OK != shrewd_basic_reflect_ref_own(&c->level, sizeof(int32_t))) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    if (NULL != params) {
        /* title 可以不给(v-model 用法只传 level_ref),NULL 不许当成字符串读。 */
        if (NULL != params->title) {
            /* `ref_set` 要求宽度**完全一致** —— 短串得自己补到 ref 的宽度。
               这是个 API 毛刺:字符串该有个零填充的写法,见摩擦清单。 */
            char buf[32];
            (void)memset(buf, 0, sizeof(buf));
            (void)strncpy(buf, params->title, sizeof(buf) - 1);
            (void)shrewd_basic_reflect_ref_set(&c->title, buf, sizeof(buf));
        }
        (void)shrewd_basic_reflect_ref_set_i32(&c->level, params->level);
    }

    /* 2. widget 树 —— 尺寸来自设计 token(§7.6),不写死。
     *    **宽度跟着父走**(`lv_pct(100)`),不取 `LV_HOR_RES`:组件嵌进面板、
     *    面板嵌进页面,每一层的宽度都不一样,按屏宽算就一定会失衡。 */
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_set_width(root, lv_pct(100));
    lv_obj_set_height(root, demo_tokens.card_height);
    lv_obj_set_style_pad_all(root, demo_tokens.pad_small, 0);
    lv_obj_set_style_pad_row(root, demo_tokens.pad_small, 0);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    c->root = root;

    lv_obj_t *label = lv_label_create(root);

    lv_obj_t *slider = lv_slider_create(root);
    lv_obj_set_size(slider, lv_pct(100), 12);
    lv_slider_set_range(slider, 0, 100);

    /* 底部那格留给槽;没槽就留白,这样有槽没槽布局一致。 */
    lv_obj_t *gap = lv_obj_create(root);
    lv_obj_remove_style_all(gap);
    lv_obj_set_size(gap, 1, 1);
    lv_obj_set_flex_grow(gap, 1);

    /* 3. 绑定:状态 → widget,双向。绑定随 widget 自清(§3)。 */
    int status = shrewd_lv_view_bind_label_text(label, &c->title);
    if (SHREWD_LV_VIEW_ERR_OK != status) {
        return status;
    }
    /* 组件级 v-model(§7.4):给了外部 ref 就绑它,父不用写"更新"、也不用听"事件"。 */
    shrewd_basic_reflect_ref_t *level
        = (NULL != params && NULL != params->level_ref) ? params->level_ref : &c->level;
    status = shrewd_lv_view_bind_slider_value(slider, level);
    if (SHREWD_LV_VIEW_ERR_OK != status) {
        return status;
    }

    /* 4. 槽(§7.5):**一次创建**,子决定何时何处调用。槽内容挂在组件建的
     *    widget 下,所以它的绑定同样随 widget 自清(§3)。 */
    if ((NULL != slots) && (NULL != slots->footer)) {
        lv_obj_t *slot = lv_obj_create(root);
        lv_obj_set_size(slot, lv_pct(100), 24);
        slots->footer(slot, slots->footer_ctx);
    }
    return SHREWD_LV_VIEW_ERR_OK;
}

void demo_card_dispose(demo_card_t *c) {
    if ((NULL == c) || (NULL == c->root)) {
        return;
    }
    lv_obj_delete(c->root);
    c->root = NULL;
    /* 绑定已随 widget 级联自清(§3),这里不要手动解绑;但**数据归 ref 持有**,
       得在这里还掉。 */
    shrewd_basic_reflect_ref_dispose(&c->title);
    shrewd_basic_reflect_ref_dispose(&c->level);
}
