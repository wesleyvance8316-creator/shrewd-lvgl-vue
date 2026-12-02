/**
 * @file wizard.h
 * @brief 多步表单向导:三步 + 校验 + 模态确认。
 *
 * 这是**故意和 demo 不同形状**的应用 —— demo 是「列表 → 详情」,表单一次没碰过,
 * 而表单是 GUI 里最常见的形状。跑它的目的是看**用框架写真实界面顺不顺手**。
 *
 * 形状:
 *   step1 网络(SSID / 通道 / 安全方式)
 *     → step2 传感器(采样周期 / 阈值 / 报警)
 *       → step3 确认(汇总 + 「写入」→ 模态确认)
 *
 * **草稿是三个页面共享的一份状态**,存在调用方手里(§design.md 8.3:页面实例
 * 调用方持有)。每步一个页面、走导航栈 —— 上一步/下一步就是 pop/push。
 */
#ifndef FORM_WIZARD_WIZARD_H
#define FORM_WIZARD_WIZARD_H

#include "shrewd-lv-view/view.h"

/*
 * 三个步骤共用的草稿。校验看它,确认页汇总它。
 *
 * **每个能绑的字段都要配一个 ref + 槽位**(§design.md 5)—— 两个成对出现,
 * 漏一个就绑不上。这是最明显的样板代码,记在摩擦清单里。
 */
typedef struct {
    char ssid[32];
    shrewd_basic_reflect_ref_t ssid_ref;
    int32_t channel; /**< 1..13 */
    shrewd_basic_reflect_ref_t channel_ref;
    int32_t secure; /**< 0 = 关 / 1 = 开 */
    shrewd_basic_reflect_ref_t secure_ref;
    int32_t interval; /**< 采样周期,秒 1..60 */
    shrewd_basic_reflect_ref_t interval_ref;
    int32_t threshold; /**< 上限阈值 0..100 */
    shrewd_basic_reflect_ref_t threshold_ref;
} form_wizard_draft_t;

/** 装上草稿:给初值、把每个 ref 指到自己的槽位。 */
int form_wizard_draft_init(form_wizard_draft_t *d);

/** 一步的校验结果:1 = 能过,0 = 不过(错误文案写进 @p err)。 */
int form_wizard_validate_step1(const form_wizard_draft_t *d, char *err, size_t err_size);
int form_wizard_validate_step2(const form_wizard_draft_t *d, char *err, size_t err_size);

/** 页面实例:调用方持有、永久。 */
typedef struct {
    shrewd_lv_view_page_t base;
    form_wizard_draft_t *draft; /**< 三个页面共享 */
    shrewd_lv_view_nav_t *nav;  /**< 上一步/下一步就是 pop/push */
    shrewd_basic_reflect_ref_t err;
    char err_buf[64];
} form_wizard_step_t;

void form_wizard_step_init(form_wizard_step_t *p,
                           const shrewd_lv_view_page_desc_t *desc,
                           form_wizard_draft_t *draft);

/** 把三步向导压进 @p nav。草稿归调用方持有(§8.3)。 */
int form_wizard_start(shrewd_lv_view_nav_t *nav, form_wizard_draft_t *draft);

extern const shrewd_lv_view_page_desc_t form_wizard_step1_desc;
extern const shrewd_lv_view_page_desc_t form_wizard_step2_desc;
extern const shrewd_lv_view_page_desc_t form_wizard_step3_desc;

#endif /* FORM_WIZARD_WIZARD_H */
