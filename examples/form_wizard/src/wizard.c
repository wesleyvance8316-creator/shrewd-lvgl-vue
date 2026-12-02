/**
 * @file wizard.c
 * @brief 三步向导:网络 → 传感器 → 确认,带校验与模态确认。
 *
 * 刻意**不给框架添表单原语** —— 校验是业务规则,该归应用。跑它是为了看两件事:
 * 用现有原语拼表单顺不顺手,以及哪几处是真摩擦(文件末尾记了)。
 */
#include "wizard.h"

#include <stdio.h>
#include <string.h>

/* --- 校验:业务规则,不进框架 ---------------------------------------- */

static int check_range(int32_t v, int32_t lo, int32_t hi, const char *what, char *err, size_t n) {
    if ((lo <= v) && (v <= hi)) {
        return 1;
    }
    (void)snprintf(err, n, "%s 要在 %ld..%ld", what, (long)lo, (long)hi);
    return 0;
}

int form_wizard_draft_init(form_wizard_draft_t *d) {
    if (NULL == d) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    memset(d, 0, sizeof(*d));
    (void)snprintf(d->ssid, sizeof(d->ssid), "%s", "sensor-net");
    d->channel = 6;
    d->interval = 10;
    d->threshold = 80;
    /* ref 指到同 struct 里的槽位(§5)。 */
    (void)shrewd_basic_reflect_ref_init(&d->ssid_ref, d->ssid, sizeof(d->ssid));
    (void)shrewd_basic_reflect_ref_init(&d->channel_ref, &d->channel, sizeof(d->channel));
    (void)shrewd_basic_reflect_ref_init(&d->secure_ref, &d->secure, sizeof(d->secure));
    (void)shrewd_basic_reflect_ref_init(&d->interval_ref, &d->interval, sizeof(d->interval));
    (void)shrewd_basic_reflect_ref_init(&d->threshold_ref, &d->threshold, sizeof(d->threshold));
    return SHREWD_LV_VIEW_ERR_OK;
}

int form_wizard_validate_step1(const form_wizard_draft_t *d, char *err, size_t err_size) {
    if ((NULL == d) || (NULL == err)) {
        return 0;
    }
    if (0 == d->ssid[0]) {
        (void)snprintf(err, err_size, "SSID 不能为空");
        return 0;
    }
    return check_range(d->channel, 1, 13, "通道", err, err_size);
}

int form_wizard_validate_step2(const form_wizard_draft_t *d, char *err, size_t err_size) {
    if ((NULL == d) || (NULL == err)) {
        return 0;
    }
    return check_range(d->interval, 1, 60, "采样周期", err, err_size)
           && check_range(d->threshold, 0, 100, "阈值", err, err_size);
}

/* --- 三个步骤的页面实例(装配处持有,§8.3)--------------------------- */

static form_wizard_step_t g_step1;
static form_wizard_step_t g_step2;
static form_wizard_step_t g_step3;

void form_wizard_step_init(form_wizard_step_t *p,
                           const shrewd_lv_view_page_desc_t *desc,
                           form_wizard_draft_t *draft) {
    memset(p, 0, sizeof(*p));
    p->base.desc = desc;
    p->draft = draft;
    (void)shrewd_basic_reflect_ref_init(&p->err, p->err_buf, sizeof(p->err_buf));
}

/* --- 版面:全部随容器推导,不写死像素 --------------------------------- */

static lv_obj_t *page_root(lv_obj_t *container) {
    lv_obj_t *root = lv_obj_create(container);
    lv_obj_set_size(root, lv_pct(100), lv_pct(100));
    lv_obj_set_style_pad_all(root, 12, 0);
    lv_obj_set_style_pad_row(root, 12, 0);
    lv_obj_set_style_border_width(root, 0, 0);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(root, false);
    return root;
}

static lv_obj_t *row(lv_obj_t *root, const char *label) {
    lv_obj_t *r = lv_obj_create(root);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(r, 0, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_radius(r, 0, 0);
    lv_obj_set_style_pad_column(r, 8, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_scrollable(r, false);
    lv_obj_t *k = lv_label_create(r);
    lv_label_set_text(k, label);
    lv_obj_set_width(k, 80);
    return r;
}

static void err_line(lv_obj_t *root, form_wizard_step_t *p) {
    lv_obj_t *label = lv_label_create(root);
    lv_label_set_text(label, "");
    lv_obj_set_width(label, lv_pct(100));
    lv_obj_set_style_text_color(label, lv_palette_main(LV_PALETTE_RED), 0);
    (void)shrewd_lv_view_bind_label_text(label, &p->err);
}

static lv_obj_t *action_button(lv_obj_t *root, const char *text, lv_event_cb_t cb, void *user) {
    lv_obj_t *btn = lv_button_create(root);
    lv_obj_set_width(btn, lv_pct(100));
    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user);
    return btn;
}

/** 把校验结果写进状态 —— 界面自动跟(§5),不用手动去改 label。 */
static int validate_or_show(form_wizard_step_t *p,
                            int (*check)(const form_wizard_draft_t *, char *, size_t)) {
    char err[64];
    err[0] = '\0';
    if (check(p->draft, err, sizeof(err))) {
        p->err_buf[0] = '\0';
    } else {
        (void)snprintf(p->err_buf, sizeof(p->err_buf), "%s", err);
    }
    (void)shrewd_lv_view_ref_sync(&p->err);
    return (0 == err[0]);
}

/* --- step1:网络 ------------------------------------------------------ */

static void step1_next(lv_event_t *e) {
    form_wizard_step_t *p = (form_wizard_step_t *)lv_event_get_user_data(e);
    if ((NULL == p) || (NULL == p->nav) || (0 == validate_or_show(p, form_wizard_validate_step1))) {
        return;
    }
    /* 下一步 = 压栈;上一步就是 pop,来回走是导航栈天生就有的。 */
    (void)shrewd_lv_view_nav_push(p->nav, &g_step2.base, NULL);
}

static int step1_create(shrewd_lv_view_page_t *base, lv_obj_t *container, const void *params) {
    (void)params;
    form_wizard_step_t *p = (form_wizard_step_t *)base;
    p->base.root = page_root(container);

    lv_obj_t *title = lv_label_create(p->base.root);
    lv_label_set_text(title, "第 1 步 / 3 —— 网络");

    lv_obj_t *r = row(p->base.root, "SSID");
    lv_obj_t *ta = lv_textarea_create(r);
    lv_obj_set_width(ta, lv_pct(100));
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_max_length(ta, (int)sizeof(p->draft->ssid) - 1);
    (void)shrewd_lv_view_bind_textarea_text(ta, &p->draft->ssid_ref);

    r = row(p->base.root, "通道");
    lv_obj_t *ch = lv_slider_create(r);
    lv_obj_set_size(ch, lv_pct(100), 12);
    lv_slider_set_range(ch, 1, 13);
    (void)shrewd_lv_view_bind_slider_value(ch, &p->draft->channel_ref);

    r = row(p->base.root, "安全");
    lv_obj_t *sec = lv_label_create(r);
    lv_obj_set_width(sec, lv_pct(100));
    (void)shrewd_lv_view_bind_label_int(sec, &p->draft->secure_ref);

    err_line(p->base.root, p);
    lv_obj_t *btn = action_button(p->base.root, "下一步", step1_next, p);
    lv_group_add_obj(p->base.focus, btn);
    return SHREWD_LV_VIEW_ERR_OK;
}

/* --- step2:传感器 ---------------------------------------------------- */

static void step2_back(lv_event_t *e) {
    form_wizard_step_t *p = (form_wizard_step_t *)lv_event_get_user_data(e);
    if (NULL != p) {
        (void)shrewd_lv_view_nav_pop(p->nav);
    }
}

static void step2_next(lv_event_t *e) {
    form_wizard_step_t *p = (form_wizard_step_t *)lv_event_get_user_data(e);
    if ((NULL == p) || (NULL == p->nav) || (0 == validate_or_show(p, form_wizard_validate_step2))) {
        return;
    }
    (void)shrewd_lv_view_nav_push(p->nav, &g_step3.base, NULL);
}

static int step2_create(shrewd_lv_view_page_t *base, lv_obj_t *container, const void *params) {
    (void)params;
    form_wizard_step_t *p = (form_wizard_step_t *)base;
    p->base.root = page_root(container);

    lv_obj_t *title = lv_label_create(p->base.root);
    lv_label_set_text(title, "第 2 步 / 3 —— 传感器");

    lv_obj_t *r = row(p->base.root, "采样周期");
    lv_obj_t *it = lv_slider_create(r);
    lv_obj_set_size(it, lv_pct(100), 12);
    lv_slider_set_range(it, 1, 60);
    (void)shrewd_lv_view_bind_slider_value(it, &p->draft->interval_ref);

    r = row(p->base.root, "阈值");
    lv_obj_t *th = lv_slider_create(r);
    lv_obj_set_size(th, lv_pct(100), 12);
    lv_slider_set_range(th, 0, 100);
    (void)shrewd_lv_view_bind_slider_value(th, &p->draft->threshold_ref);

    err_line(p->base.root, p);
    lv_obj_t *btn = action_button(p->base.root, "下一步", step2_next, p);
    lv_group_add_obj(p->base.focus, btn);
    btn = action_button(p->base.root, "上一步", step2_back, p);
    lv_group_add_obj(p->base.focus, btn);
    return SHREWD_LV_VIEW_ERR_OK;
}

/* --- step3:确认 + 模态确认 ------------------------------------------- */

static void step3_cancel(lv_event_t *e) {
    form_wizard_step_t *p = (form_wizard_step_t *)lv_event_get_user_data(e);
    if (NULL != p) {
        (void)shrewd_lv_view_nav_pop(p->nav); /* 关掉模态 */
    }
}

static void step3_commit(lv_event_t *e) {
    form_wizard_step_t *p = (form_wizard_step_t *)lv_event_get_user_data(e);
    if (NULL != p) {
        (void)shrewd_lv_view_nav_pop(p->nav); /* 关掉模态 */
        printf("[wizard] commit ssid=%s channel=%ld interval=%ld threshold=%ld\\n",
               p->draft->ssid,
               (long)p->draft->channel,
               (long)p->draft->interval,
               (long)p->draft->threshold);
    }
}

static int step3_create(shrewd_lv_view_page_t *base, lv_obj_t *container, const void *params) {
    (void)params;
    form_wizard_step_t *p = (form_wizard_step_t *)base;
    p->base.root = page_root(container);

    lv_obj_t *title = lv_label_create(p->base.root);
    lv_label_set_text(title, "第 3 步 / 3 —— 确认");

    /* 汇总:直接绑草稿里的 ref,改了自动跟。 */
    lv_obj_t *r = row(p->base.root, "SSID");
    lv_obj_t *v = lv_label_create(r);
    lv_obj_set_width(v, lv_pct(100));
    (void)shrewd_lv_view_bind_label_text(v, &p->draft->ssid_ref);

    r = row(p->base.root, "通道");
    v = lv_label_create(r);
    lv_obj_set_width(v, lv_pct(100));
    (void)shrewd_lv_view_bind_label_int(v, &p->draft->channel_ref);

    lv_obj_t *btn = action_button(p->base.root, "写入", step3_commit, p);
    lv_group_add_obj(p->base.focus, btn);
    btn = action_button(p->base.root, "上一步", step2_back, p);
    lv_group_add_obj(p->base.focus, btn);
    return SHREWD_LV_VIEW_ERR_OK;
}

/* --- 描述符 ---------------------------------------------------------- */

const shrewd_lv_view_page_desc_t form_wizard_step1_desc = {
    .name = "wizard/1",
    .param_type = NULL,
    .release = SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT,
    .create = step1_create,
};

const shrewd_lv_view_page_desc_t form_wizard_step2_desc = {
    .name = "wizard/2",
    .param_type = NULL,
    .release = SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT,
    .create = step2_create,
};

const shrewd_lv_view_page_desc_t form_wizard_step3_desc = {
    .name = "wizard/3",
    .param_type = NULL,
    .release = SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT,
    .create = step3_create,
};

int form_wizard_start(shrewd_lv_view_nav_t *nav, form_wizard_draft_t *draft) {
    if ((NULL == nav) || (NULL == draft)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    form_wizard_step_init(&g_step1, &form_wizard_step1_desc, draft);
    form_wizard_step_init(&g_step2, &form_wizard_step2_desc, draft);
    form_wizard_step_init(&g_step3, &form_wizard_step3_desc, draft);
    g_step1.nav = nav;
    g_step2.nav = nav;
    g_step3.nav = nav;
    return shrewd_lv_view_nav_push(nav, &g_step1.base, NULL);
}

/*
 * ---------------------------------------------------------------------------
 * 跑下来记到的摩擦(这才是这个例子的产出)
 * ---------------------------------------------------------------------------
 *
 * 1. **页面根必须自己 `lv_pct(100)`** —— 不给尺寸就拿 `LV_DPI_DEF`(130×130),
 *    内容全被裁进左上角。框架不替你定,但它是个必踩的坑(guide 里记了)。
 * 2. **校验没有原语,也不该有** —— 业务规则归应用;但"把校验结果写进状态、界面
 *    自动跟"这条路走得很顺:一个 ref + `ref_sync` 就完了。
 * 3. **来回走是导航栈白送的** —— 上一步 = pop、下一步 = push,不需要额外的
 *    "向导"抽象。共享草稿放调用方手里即可,不用塞进 params。
 * 4. **表单字段是原生 widget + 绑定**,没有表单层。字段一多,`row()` 这种小工具
 *    就得自己写 —— 这块有空间做成组件库的片段。
 * 5. **模态确认没用上 modal 栈** —— 这里直接 pop 掉了。真正的"确认框"应该走
 *    `nav_modal_push`,例子为了收敛没做全。
 */
