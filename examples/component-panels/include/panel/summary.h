/**
 * @file summary.h
 * @brief 概览面板:一个**跨包组合**的片段(design.md §7.7)。
 *
 * 它是**另一个组件库**(`demo-panels`)的产出物,而它里面用了 `demo-components`
 * 的两样东西:
 *
 *   - **片段** `demo_card` —— 片段嵌片段,跨包;
 *   - **控件** `demo_gauge` —— 别的库的 widget,和自己的一样用。
 *
 * 而且**越过了包边界还带得动契约**:ref 一路传给 card 做 v-model,槽一路转发给
 * card 的 footer —— 组合不因为分包而断。
 *
 * 样式取 `demo_tokens`(demo-components 的设计 token):**token 是跨包共享的**,
 * 所以两个库的间距/圆角是一套。
 */
#ifndef PANEL_SUMMARY_H
#define PANEL_SUMMARY_H

#include "demo/card.h"
#include "demo/theme.h"
#include "shrewd-lv-view/view.h"

/** 组件实例:调用方内嵌。 */
typedef struct {
    lv_obj_t *root;
    lv_obj_t *gauge;  /**< demo-components 的控件 */
    demo_card_t card; /**< demo-components 的片段 */
} panel_summary_t;

/**
 * 建一块概览:上面是 `demo_gauge`,下面是 `demo_card`。
 *
 * @param level       v-model:一路传给 gauge 和 card,父不写"更新"也不听"事件"。
 * @param footer      转发给 card 的 footer 槽(§7.5),不需要则 NULL。
 */
int panel_summary_create(panel_summary_t *p,
                         lv_obj_t *parent,
                         const char *title,
                         shrewd_basic_reflect_ref_t *level,
                         shrewd_lv_view_slot_fn footer,
                         void *footer_ctx);

void panel_summary_dispose(panel_summary_t *p);

#endif /* PANEL_SUMMARY_H */
