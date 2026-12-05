/**
 * @file views.c
 * @brief 三个页面的实现。
 *
 * 这里同时演示四件事:
 *   - **虚拟化列表**(`item_height`):设备再多也只建可视那几行;
 *   - **v-model**:slider 直接绑 ref,父不写"更新"也不听"事件";
 *   - **第三方控件**:`demo_gauge` 是组件库出的 widget,和原生 widget 同场;
 *   - **脏标记**:守卫(§8.5)靠它决定让不让走。
 */
#include "views.h"

#include <stdio.h>
#include <string.h>

#include "demo/gauge.h"

/*
 * 页面根:**占满容器**。
 *
 * 这一行是这份 demo 里最容易漏、漏了最像"比例失衡"的东西 —— `lv_obj_create`
 * 不给尺寸就拿 LVGL 的默认值(`LV_DPI_DEF`,默认 130×130),内容被裁进左上角
 * 一小块,右边一大片空白。页面是渲染在壳的内容区里的,**尺寸跟着容器走**
 * (`lv_pct(100)`),屏多大页面就多大。
 */
static lv_obj_t *page_root(lv_obj_t *container) {
    lv_obj_t *root = lv_obj_create(container);
    lv_obj_set_size(root, lv_pct(100), lv_pct(100));
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_set_style_border_width(root, 0, 0);
    lv_obj_set_style_radius(root, 0, 0);
    lv_obj_set_scrollable(root, false); /* 排版归页面自己,页面不滚 */
    return root;
}

/** 竖排 + 统一间距:页面自己排版,不靠手算偏移。 */
static void page_stack(lv_obj_t *root) {
    lv_obj_set_style_pad_all(root, demo_tokens.pad_def, 0);
    lv_obj_set_style_pad_row(root, demo_tokens.pad_def, 0);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
}

/* --- 界面文案:表归应用,机制归框架(§i18n)-------------------------- */

static const char *const g_languages[] = {"zh", "en"};

/** 行是语言、列是文案键(行主序)。**列顺序要和 `demo_text_key` 一致。** */
static const char *const g_texts[] = {
    /* zh */ "设备",
    "设置",
    "音量",
    "返回",
    "回到设备",
    "切换语言",
    "改动未保存 —— 再按一次返回",
    /* en */ "Devices",
    "Settings",
    "Volume",
    "Back",
    "To devices",
    "Language",
    "Unsaved changes - press back again",
};

shrewd_lv_view_i18n_t demo_i18n;

int demo_text_init(void) {
    return shrewd_lv_view_i18n_init(&demo_i18n,
                                    g_languages,
                                    sizeof(g_languages) / sizeof(g_languages[0]),
                                    NULL,
                                    DEMO_TEXT_COUNT,
                                    g_texts,
                                    DEMO_LANG_ZH);
}

/* ============================ 设备列表 ============================ */

typedef struct {
    lv_obj_t *root;
    lv_obj_t *name_label;
    lv_obj_t *battery_label;
    demo_device_t *dev;
    demo_home_page_t *page;
} row_t;

static const void *row_at(void *ctx, uint32_t i) {
    (void)ctx;
    return &demo_devices[i];
}

static uint32_t row_key(void *ctx, uint32_t i) {
    (void)ctx;
    return (uint32_t)demo_devices[i].id;
}

static void row_clicked(lv_event_t *e) {
    row_t *row = (row_t *)lv_event_get_user_data(e);
    if ((NULL == row) || (NULL == row->page) || (NULL == row->dev)) {
        return;
    }
    /* 点一行 = 前进(不是返回),所以是 push。 */
    (void)shrewd_lv_view_nav_push(row->page->nav, row->page->detail, &row->dev->id);
}

static lv_obj_t *row_build(void *ctx, lv_obj_t *container, const void *item, void *instance) {
    (void)ctx;
    row_t *row = (row_t *)instance;
    if (NULL == row) {
        return NULL;
    }
    row->dev = (demo_device_t *)item;
    row->page = (demo_home_page_t *)ctx; /* ctx 就是所属的页面 */
    row->root = lv_obj_create(container);
    lv_obj_set_style_pad_all(row->root, 4, 0);
    /* 行可点,也要能被**按键**选中 —— 加进这层的焦点组(§焦点)。 */
    if (NULL != row->page->base.focus) {
        lv_group_add_obj(row->page->base.focus, row->root);
    }

    row->name_label = lv_label_create(row->root);
    lv_obj_align(row->name_label, LV_ALIGN_LEFT_MID, 4, 0);
    row->battery_label = lv_label_create(row->root);
    lv_obj_align(row->battery_label, LV_ALIGN_RIGHT_MID, -4, 0);

    /* 内容变化走反应式:绑 item 里的 ref,不用回 build。 */
    (void)shrewd_lv_view_bind_label_text(row->name_label, &row->dev->name);
    /* 电量是 int32 —— 绑数字,不是文本(§15:绑文本会被当 C 字符串读)。 */
    (void)shrewd_lv_view_bind_label_int(row->battery_label, &row->dev->battery);

    lv_obj_add_event_cb(row->root, row_clicked, LV_EVENT_CLICKED, row);
    return row->root;
}

static void row_teardown(void *ctx, void *instance) {
    (void)ctx;
    row_t *row = (row_t *)instance;
    if (NULL != row) {
        row->dev = NULL;
    }
}

/**
 * **回收**:树不动,只把两条绑定挪到新数据的 ref 上。
 *
 * 行绑的是**数据里的 ref**(`&dev->name`),所以换数据就得改指向 ——
 * `shrewd_lv_view_bind_retarget()` 挪完订阅跟着走,新数据一变照样自动更新,
 * 不用复制一份到行里。虚拟化滚动时窗口边缘就靠它,不拆也不建。
 */
static void row_recycle(void *ctx, void *instance, const void *item) {
    (void)ctx;
    row_t *row = (row_t *)instance;
    demo_device_t *old_dev = (NULL != row) ? row->dev : NULL;
    demo_device_t *new_dev = (demo_device_t *)item; /* 列表交出来的是活数据的指针 */
    if ((NULL == row) || (NULL == old_dev) || (NULL == new_dev) || (old_dev == new_dev)) {
        return;
    }
    (void)shrewd_lv_view_bind_retarget(row->name_label, &old_dev->name, &new_dev->name);
    (void)shrewd_lv_view_bind_retarget(row->battery_label, &old_dev->battery, &new_dev->battery);
    row->dev = new_dev;
}

static const shrewd_lv_view_list_desc_t g_rows = {
    .at = row_at,
    .key = row_key,
    .item_size = sizeof(demo_device_t),
    .instance_size = sizeof(row_t),
    .item_height = 56, /* > 0 = 虚拟化 */
    .build = row_build,
    .teardown = row_teardown,
    .recycle = row_recycle,
};

static int home_create(shrewd_lv_view_page_t *base, lv_obj_t *container, const void *params) {
    (void)params;
    demo_home_page_t *p = (demo_home_page_t *)base;
    p->base.root = page_root(container);

    /* 列表吃满内容区:宽高都跟着屏幕走,屏多大就多少行 —— 不写死像素。 */
    p->list = lv_obj_create(p->base.root);
    lv_obj_set_size(p->list, lv_pct(100), lv_pct(100));
    lv_obj_set_style_pad_all(p->list, 0, 0);

    (void)shrewd_basic_reflect_ref_bind_raw(&p->source_ref, &p->source, sizeof(p->source));
    return shrewd_lv_view_bind_list(p->list, &p->source_ref, &g_rows, p);
}

static int home_enter(shrewd_lv_view_page_t *base) {
    demo_home_page_t *p = (demo_home_page_t *)base;
    /* 结构变化走对账:把数据给上,列表自己增删复用。 */
    p->source.items = demo_devices;
    p->source.count = DEMO_DEVICE_COUNT;
    return shrewd_lv_view_ref_sync(&p->source_ref);
}

static const shrewd_lv_view_page_desc_t g_home_desc = {
    .name = "devices",
    .param_type = NULL,
    .release = SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT,
    .create = home_create,
    .enter = home_enter,
};

/* ============================ 设备详情 ============================ */

static void detail_back(lv_event_t *e) {
    demo_detail_page_t *p = (demo_detail_page_t *)lv_event_get_user_data(e);
    if ((NULL != p) && (NULL != p->nav)) {
        (void)shrewd_lv_view_nav_pop(p->nav); /* 守卫会在这儿被问一次 */
    }
}

/** detail 的参数:设备 id(§8.2 —— 参数要有 reflect 描述,否则导航层会把它丢掉)。 */
static const shrewd_basic_reflect_type_t g_i32 = {
    .sb_refl_kind = SHREWD_BASIC_REFLECT_KIND_INT32,
    .sb_refl_name = "int32",
    .sb_refl_size = sizeof(int32_t),
};

static int detail_create(shrewd_lv_view_page_t *base, lv_obj_t *container, const void *params) {
    demo_detail_page_t *p = (demo_detail_page_t *)base;
    p->dev = NULL; /* 越界/没参数时退回"detail"占位,不许沿用上一台设备(§15) */
    if (NULL != params) {
        int32_t id = *(const int32_t *)params;
        /* **要校验范围** —— id 来自 --visit 和快照,不可信。 */
        if ((1 <= id) && (id <= DEMO_DEVICE_COUNT)) {
            p->dev = &demo_devices[id - 1];
        }
    }
    /* v-model:本地 ref 交给 slider 与 gauge,父不写"更新"。 */
    p->level_val = (NULL != p->dev) ? p->dev->battery_val : 0;
    p->level_at_open = p->level_val;
    p->dirty = 0;
    (void)shrewd_basic_reflect_ref_bind_raw(&p->level, &p->level_val, sizeof(p->level_val));

    p->base.root = page_root(container);
    page_stack(p->base.root);

    lv_obj_t *title = lv_label_create(p->base.root);
    lv_label_set_text(title, (NULL != p->dev) ? p->dev->name_buf : "detail");
    lv_obj_set_width(title, lv_pct(100));

    /* 第三方控件:组件库出的 widget,跟原生的一样用 —— 宽度一样跟着容器走。
       高度让它**吃掉剩余空间**:详情页的主视觉就是这根水位,屏越高它越高,
       不会留一片空白在中间。 */
    lv_obj_t *gauge = demo_gauge_create(p->base.root);
    lv_obj_set_size(gauge, lv_pct(100), demo_tokens.gauge_height);
    lv_obj_set_flex_grow(gauge, 1);
    (void)demo_bind_gauge_value(gauge, &p->level);

    lv_obj_t *slider = lv_slider_create(p->base.root);
    lv_obj_set_size(slider, lv_pct(100), 12);
    lv_slider_set_range(slider, 0, 100);
    (void)shrewd_lv_view_bind_slider_value(slider, &p->level);
    lv_group_add_obj(p->base.focus, slider); /* 按键可调(左右键) */

    /* 提示走 i18n,平时**藏着** —— 出现与否是状态,文案跟语言走。 */
    p->hint = lv_label_create(p->base.root);
    (void)shrewd_lv_view_bind_label_key(p->hint, &demo_i18n, DEMO_TEXT_HINT_UNSAVED);
    lv_obj_set_hidden(p->hint, true);
    lv_obj_set_width(p->hint, lv_pct(100));

    /* 水位计吃掉剩余高度,所以后面的 slider / 提示 / 按钮自然落到下半页 ——
       屏多高都协调,中间不会空一片。 */
    lv_obj_t *back = lv_button_create(p->base.root);
    lv_obj_set_width(back, lv_pct(100));
    lv_group_add_obj(p->base.focus, back); /* 按 Enter 触发 */
    lv_obj_t *back_label = lv_label_create(back);
    (void)shrewd_lv_view_bind_label_key(back_label, &demo_i18n, DEMO_TEXT_BACK);
    lv_obj_center(back_label);
    lv_obj_add_event_cb(back, detail_back, LV_EVENT_CLICKED, p);
    return SHREWD_LV_VIEW_ERR_OK;
}

static int detail_enter(shrewd_lv_view_page_t *base) {
    demo_detail_page_t *p = (demo_detail_page_t *)base;
    p->level_at_open = p->level_val;
    p->dirty = 0;
    if (NULL != p->hint) {
        lv_obj_set_hidden(p->hint, true); /* 进来时提示收回去 */
    }
    return SHREWD_LV_VIEW_ERR_OK;
}

static void detail_exit(shrewd_lv_view_page_t *base) {
    demo_detail_page_t *p = (demo_detail_page_t *)base;
    p->dirty = (p->level_val != p->level_at_open);
}

int demo_detail_is_dirty(const demo_detail_page_t *p) {
    /* 实时比,不靠 exit 记的标志 —— 守卫是在**离开之前**被问的。 */
    return (NULL != p) && (p->level_val != p->level_at_open);
}

static const shrewd_lv_view_page_desc_t g_detail_desc = {
    .name = "detail",
    .param_type = &g_i32,
    .release = SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT,
    .create = detail_create,
    .enter = detail_enter,
    .exit = detail_exit,
};

/* ============================ 设置 ============================ */

/** 换语言:只改 `demo_i18n` 的当前语言下标,标签自己跟。 */
static void settings_toggle_language(lv_event_t *e) {
    (void)e;
    uint32_t next
        = (DEMO_LANG_ZH == shrewd_lv_view_i18n_language(&demo_i18n)) ? DEMO_LANG_EN : DEMO_LANG_ZH;
    (void)shrewd_lv_view_i18n_set_language(&demo_i18n, next);
    printf("[i18n] language -> %s\n", (DEMO_LANG_EN == next) ? "en" : "zh");
}

static void settings_home(lv_event_t *e) {
    demo_settings_page_t *p = (demo_settings_page_t *)lv_event_get_user_data(e);
    if ((NULL != p) && (NULL != p->nav)) {
        (void)shrewd_lv_view_nav_switch_branch(p->nav, 0);
    }
}

static int settings_create(shrewd_lv_view_page_t *base, lv_obj_t *container, const void *params) {
    (void)params;
    demo_settings_page_t *p = (demo_settings_page_t *)base;
    p->volume_val = 40;
    (void)shrewd_basic_reflect_ref_bind_raw(&p->volume, &p->volume_val, sizeof(p->volume_val));

    p->base.root = page_root(container);
    page_stack(p->base.root);

    lv_obj_t *label = lv_label_create(p->base.root);
    (void)shrewd_lv_view_bind_label_key(label, &demo_i18n, DEMO_TEXT_VOLUME);
    lv_obj_set_width(label, lv_pct(100));

    lv_obj_t *slider = lv_slider_create(p->base.root);
    lv_obj_set_size(slider, lv_pct(100), 12);
    lv_slider_set_range(slider, 0, 100);
    (void)shrewd_lv_view_bind_slider_value(slider, &p->volume);
    lv_group_add_obj(p->base.focus, slider);

    /* 另一个组件库的产物:里面嵌着 demo-components 的卡片与控件。
       宽度同样跟着容器走 —— 跨包组合不因为分包而写死尺寸。
       高度让它吃掉剩余空间,按钮自然落到下半页。 */
    (void)panel_summary_create(&p->summary, p->base.root, "volume", &p->volume, NULL, NULL);
    lv_obj_set_flex_grow(p->summary.root, 1);

    /* 两个动作**并排**:上下摞会让页面挤到把水位计压没(版面高度是固定的)。 */
    lv_obj_t *actions = lv_obj_create(p->base.root);
    lv_obj_set_size(actions, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(actions, 0, 0);
    lv_obj_set_style_border_width(actions, 0, 0);
    lv_obj_set_style_radius(actions, 0, 0);
    lv_obj_set_style_pad_column(actions, demo_tokens.pad_small, 0);
    lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
    lv_obj_set_scrollable(actions, false);

    lv_obj_t *btn = lv_button_create(actions);
    lv_obj_set_flex_grow(btn, 1);
    lv_group_add_obj(p->base.focus, btn);
    lv_obj_t *btn_label = lv_label_create(btn);
    (void)shrewd_lv_view_bind_label_key(btn_label, &demo_i18n, DEMO_TEXT_GO_DEVICES);
    lv_obj_center(btn_label);
    lv_obj_add_event_cb(btn, settings_home, LV_EVENT_CLICKED, p);

    /* 切语言:一次 ref_set,全应用的标签一起换 —— 这就是 i18n 的用法。 */
    lv_obj_t *lang = lv_button_create(actions);
    lv_obj_set_flex_grow(lang, 1);
    lv_group_add_obj(p->base.focus, lang);
    lv_obj_t *lang_label = lv_label_create(lang);
    (void)shrewd_lv_view_bind_label_key(lang_label, &demo_i18n, DEMO_TEXT_LANGUAGE);
    lv_obj_center(lang_label);
    lv_obj_add_event_cb(lang, settings_toggle_language, LV_EVENT_CLICKED, p);
    return SHREWD_LV_VIEW_ERR_OK;
}

static const shrewd_lv_view_page_desc_t g_settings_desc = {
    .name = "settings",
    .param_type = NULL,
    .release = SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT,
    .create = settings_create,
};

/* ============================ 装配 ============================ */

void demo_home_init(demo_home_page_t *p, shrewd_lv_view_nav_t *nav, shrewd_lv_view_page_t *detail) {
    memset(p, 0, sizeof(*p));
    p->base.desc = &g_home_desc;
    p->nav = nav;
    p->detail = detail;
}

void demo_detail_init(demo_detail_page_t *p, shrewd_lv_view_nav_t *nav) {
    memset(p, 0, sizeof(*p));
    p->base.desc = &g_detail_desc;
    p->nav = nav;
}

void demo_settings_init(demo_settings_page_t *p, shrewd_lv_view_nav_t *nav) {
    memset(p, 0, sizeof(*p));
    p->base.desc = &g_settings_desc;
    p->nav = nav;
}
