#ifndef SHREWD_LV_VIEW_VIEW_H
#define SHREWD_LV_VIEW_VIEW_H

/**
 * @file view.h
 * @brief The facade of shrewd-lv-view: the ONLY header consumers
 *        include. Vue-style reactive primitives, widget bindings and
 *        the bus-to-UI bridge all surface through this header; the
 *        implementation behind it is a private detail and may move
 *        between repositories without touching consumer code
 *        (docs/initiation.md).
 *
 * Naming law: every public identifier is shrewd_lv_view_* (macros
 * SHREWD_LV_VIEW_*), like shrewd-basic's shrewd_basic_*.
 */

#include <stddef.h>
#include <stdint.h>

#include "lvgl/lvgl.h"
#include "shrewd-basic/reflect/react.h"
#include "shrewd-basic/dbus/dbus.h"
#include "shrewd-basic/reflect/reflect.h"

/** Library version string (SemVer; 0.x = API free to change). */
#define SHREWD_LV_VIEW_VERSION_STRING "0.2.0"

/** Return the library version string. */
const char *shrewd_lv_view_version(void);

/*
 * ==========================================================================
 * 错误码
 * ==========================================================================
 *
 * 家法:返回 int,SHREWD_LV_VIEW_ERR_OK (=0) 成功、负值失败,数据走出参。
 *
 * **跨仓约定**(docs/design.md §12):
 *   - shrewd-basic 的失败**原样返回,不跨层重编码** —— 不丢信息,号段不相交
 *     所以来源一眼可辨;
 *   - 本仓的码只用于**本仓自己的检查**和 **LVGL 的失败**(LVGL 只返回 NULL/void,
 *     没有错误码,只能自己起名);
 *   - `shrewd_lv_view_error_name()` 认本仓的码,其余回落 `shrewd_basic_error_name()`。
 *
 * 号段 -0x6000..-0x6fff 是 lv_view 自己的,仓内再按 `-0x6Mxx` 分模块(M=0 通用、
 * 1 导航)。它不占用 shrewd-basic 的域分配法(那套按十进制 `-N00..-N99` 分模块,
 * 整套只到 -9999),所以**不需要改动 shrewd-basic**。
 */
typedef enum shrewd_lv_view_error {
    SHREWD_LV_VIEW_ERR_OK = 0,
    /* 通用:-0x60xx */
    SHREWD_LV_VIEW_ERR_ARG_INVALID = -0x6001,
    SHREWD_LV_VIEW_ERR_MEM_NOMEM = -0x6002,
    SHREWD_LV_VIEW_ERR_NOT_FOUND = -0x6003,
    SHREWD_LV_VIEW_ERR_FULL = -0x6004,
    SHREWD_LV_VIEW_ERR_NOT_MOUNTED = -0x6005,
    /* 导航:见 docs/architecture.md §6 */
    SHREWD_LV_VIEW_ERR_NAV_STACK_FULL = -0x6100,
    SHREWD_LV_VIEW_ERR_NAV_CANCELLED = -0x6101,
    SHREWD_LV_VIEW_ERR_NAV_EMPTY = -0x6102
} shrewd_lv_view_error_t;

/** Return the name of an error code; unknown codes fall back to shrewd-basic. */
const char *shrewd_lv_view_error_name(int code);

/*
 * ==========================================================================
 * 应用装配
 * ==========================================================================
 *
 * 框架**不提供 main、也不持有主循环**(docs/design.md §9.2)——那正是
 * 「不隐藏线程」的落法。调用方决定在哪跑:独立进程的 main,或业务主进程
 * 里的一个线程。框架只给单步函数。
 */

struct shrewd_lv_view_app; /* 前置声明:否则下面参数表里的 struct 声明是局部的 */
typedef struct shrewd_lv_view_bridge shrewd_lv_view_bridge_t; /* 前置:app 要持有它 */

/** A component library's registration entry (docs/design.md §7.7). */
/* 前置:壳的 `add_tab_key` 要用它,而表在后面才定义。 */
typedef struct shrewd_lv_view_i18n shrewd_lv_view_i18n_t;
/* 前置:app 要持有一个订阅列表,而 watch 在后面才定义。 */
typedef struct shrewd_lv_view_watch shrewd_lv_view_watch_t;

typedef struct shrewd_lv_view_plugin {
    const char *name;
    int (*init)(void *ctx, struct shrewd_lv_view_app *app);
    void *ctx;
} shrewd_lv_view_plugin_t;

typedef struct shrewd_lv_view_page_desc shrewd_lv_view_page_desc_t;

/** A page instance. Caller-held and permanent (docs/design.md §8.3). */
typedef struct shrewd_lv_view_page {
    const shrewd_lv_view_page_desc_t *desc;
    lv_obj_t *root; /**< widget tree; created/destroyed per release policy */
    /**
     * **这一层的焦点组**(`create()` 里把控件 `lv_group_add_obj` 进去)。
     *
     * 组由框架建、随这层销毁 —— 和 `root` 一样记在栈条目上,因为同一个 page
     * 实例可以在栈里同时出现两次(递归 a→b→c→a)。`create()` 之前框架就把它
     * 挂好了,`create()` 里直接用。
     */
    lv_group_t *focus;
} shrewd_lv_view_page_t;

/**
 * Page descriptor. A page is a fragment plus a navigation identity
 * (docs/design.md §8.1): the four-stage hooks are the same set that a
 * plain fragment uses.
 */
/**
 * 释放策略(architecture.md §6.5):管的是 **widget 树**,不是实例
 * (实例调用方持有、永久,design.md §8.3)。
 */
typedef enum shrewd_lv_view_release {
    SHREWD_LV_VIEW_RELEASE_RESIDENT = 0,    /**< 建一次不销毁 */
    SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT, /**< 失活即销毁(默认) */
    SHREWD_LV_VIEW_RELEASE_CACHE            /**< 缓存 cache_count 个 */
} shrewd_lv_view_release_t;

struct shrewd_lv_view_page_desc {
    const char *name; /**< identity; serialized on restore, so a string */
    const shrewd_basic_reflect_type_t *param_type; /**< params 的 reflect 描述 */
    shrewd_lv_view_release_t release;
    size_t cache_count; /**< 仅 RELEASE_CACHE 用 */

    /** Create the widget tree and bind. @p params is the stack entry's copy. */
    int (*create)(shrewd_lv_view_page_t *p, lv_obj_t *container, const void *params);
    /** Enter: subscribe / load. */
    int (*enter)(shrewd_lv_view_page_t *p);
    /** Leave: unsubscribe / save. */
    void (*exit)(shrewd_lv_view_page_t *p);
    /** Destroy the widget tree. Bindings clean themselves (docs/design.md §3). */
    void (*destroy)(shrewd_lv_view_page_t *p);
};

/* --- 导航(architecture.md §6.6–6.7 / design.md §8.4–8.5)-------------- */

/** 守卫结果。 */
typedef enum shrewd_lv_view_guard_result {
    SHREWD_LV_VIEW_GUARD_ALLOW = 0,
    SHREWD_LV_VIEW_GUARD_CANCEL,
    SHREWD_LV_VIEW_GUARD_REDIRECT,
    SHREWD_LV_VIEW_GUARD_CONSUME /**< 请求被吃掉,不真走("再按一次退出") */
} shrewd_lv_view_guard_result_t;

/** 一次导航请求:守卫看 to/from,填 redirect 即改道。 */
typedef struct shrewd_lv_view_nav_request {
    const shrewd_lv_view_page_desc_t *to;
    const shrewd_lv_view_page_desc_t *from;
    shrewd_lv_view_page_t *redirect; /**< 守卫填它即改道 */
} shrewd_lv_view_nav_request_t;

/**
 * 守卫:导航请求被发出时先问它。
 * @param ctx   注册时给的上下文。
 * @param req   这次请求;填 `req->redirect` 即改道。
 * @return ALLOW 放行 / CANCEL 取消 / REDIRECT 改道 / CONSUME 吃掉这一次。
 */
typedef shrewd_lv_view_guard_result_t (*shrewd_lv_view_guard_fn)(void *ctx,
                                                                 shrewd_lv_view_nav_request_t *req);

/** 谓词:从栈顶往下找第一个满足的(architecture.md §6.6)。 */
typedef int (*shrewd_lv_view_nav_pred_fn)(void *ctx, const shrewd_lv_view_page_t *page);

/** 栈条目:描述,不持 widget(architecture.md §6.6)。 */
typedef struct shrewd_lv_view_nav_entry {
    shrewd_lv_view_page_t *page;
    void *params; /**< 副本,可序列化(§6.11 Q2) */
    size_t params_size;
    uint32_t seq; /**< 区分同页面多次出现(§6.11 Q4) */
    uint64_t entered_at;
    int built; /**< widget 树是否已建 */
    /**
     * **这一层自己的 widget 树**。同一个 page 实例可以同时出现在栈里两次
     * (递归 a→b→c→a),而 `page->root` 只有一个 —— 所以树记在条目上,
     * 免得后来的 create() 覆盖掉先来的,销毁时也只拆自己那棵。
     */
    lv_obj_t *root;
    /** 这一层的焦点组,与 `root` 同生共死(见 `shrewd_lv_view_page_t::focus`)。 */
    lv_group_t *focus;
} shrewd_lv_view_nav_entry_t;

/** 一个栈:分支或模态各一份。 */
typedef struct shrewd_lv_view_nav_stack {
    shrewd_lv_view_nav_entry_t *entries;
    size_t count;
    size_t capacity;
} shrewd_lv_view_nav_stack_t;

/** 默认栈深上限:安全底线,不是语义(architecture.md §6.6)。 */
#define SHREWD_LV_VIEW_NAV_DEFAULT_LIMIT 32

/** 分支数上限(tab 数)。 */
#define SHREWD_LV_VIEW_NAV_BRANCHES 8

/**
 * 焦点:可登记的**输入设备**与**常驻控件**的个数上限。
 *
 * 常驻控件是壳的 tab、标题栏按钮这类不归任何页面的东西 —— 它们要一直能被
 * 按键选中,所以导航换页时得跟着挪到新的活动组上(`lv_group_add_obj` 会自动
 * 从旧组摘掉,挪是幂等的)。
 */
#define SHREWD_LV_VIEW_FOCUS_MAX 16

/**
 * 过渡动画的种类。
 *
 * **默认 `NONE`** —— 嵌入式上动画要花 CPU 和内存,由应用自己开
 * (`shrewd_lv_view_nav_set_transition`)。开多长时间也是应用的事。
 */
typedef enum shrewd_lv_view_transition {
    SHREWD_LV_VIEW_TRANSITION_NONE = 0, /**< 不动画(默认) */
    SHREWD_LV_VIEW_TRANSITION_FADE,     /**< 淡入 / 淡出 */
    SHREWD_LV_VIEW_TRANSITION_SLIDE     /**< 横向滑入 / 滑出(前进从右、后退从左) */
} shrewd_lv_view_transition_t;

/**
 * 导航:**分层的栈**(architecture.md §6.9)。
 *
 *   - **分支**:tab 各持独立栈,`switch_branch` 换分支、不产生历史;
 *   - **模态**:独立的一层,叠在 LVGL top layer 上。
 *
 * 操作集只有一套,作用在**当前栈**上:模态栈非空时是它,否则是当前分支。
 * 这样模态天然叠在最上、还能嵌套。
 */
typedef struct shrewd_lv_view_nav {
    lv_obj_t *host;       /**< 分支页的容器(壳的内容区) */
    lv_obj_t *modal_host; /**< 模态页的容器(LVGL top layer) */
    size_t limit;
    uint32_t next_seq;
    shrewd_lv_view_guard_fn guard;
    void *guard_ctx;
    /* 页面登记表:name -> 实例。**只服务于恢复**(§8.6 按 name 找回实例),
       所以要恢复的页面必须先登记;push 会顺带登记。 */
    shrewd_lv_view_page_t **registry;
    size_t registry_count;
    size_t registry_capacity;
    shrewd_lv_view_nav_stack_t branches[SHREWD_LV_VIEW_NAV_BRANCHES];
    size_t branch_count;
    size_t current;
    shrewd_lv_view_nav_stack_t modal;

    /**
     * **可绑定的导航状态**(architecture.md §6.4):壳的 UI 是这些 ref 的绑定 ——
     * 标题栏显当前页名、底栏高亮当前 tab,不用手动同步。框架在导航时更新它们。
     */
    shrewd_basic_reflect_ref_t current_name;
    char current_name_buf[64];
    shrewd_basic_reflect_ref_t current_branch;
    uint32_t current_branch_val;

    /**
     * **焦点是导航状态的绑定** —— 换页时框架把活动层的组挂到这些 indev 上、
     * 把常驻控件挪进那个组,不用手动同步(和标题栏同一个道理)。
     */
    lv_indev_t *focus_indevs[SHREWD_LV_VIEW_FOCUS_MAX];
    size_t focus_indev_count;
    lv_obj_t *focus_shared[SHREWD_LV_VIEW_FOCUS_MAX];
    size_t focus_shared_count;

    /**
     * 过渡动画(**默认关**)。导航状态**立刻**变,动画只管画面 —— 守卫、
     * 释放策略、焦点、恢复都不认识动画。退场那一下树要活到动画结束才拆,
     * 中途挂在 `transition_outs` 链上,`nav_dispose` 兜底还掉。
     */
    shrewd_lv_view_transition_t transition;
    uint16_t transition_ms;
    void *transition_outs; /**< 退场中、还没拆的树(内部链) */
} shrewd_lv_view_nav_t;

/**
 * 初始化导航。@p host 是分支页的容器,@p modal_host 是模态页的容器
 * (通常 `lv_display_get_layer_top()`)。@p limit 0 表示用默认上限。
 */
int shrewd_lv_view_nav_init(shrewd_lv_view_nav_t *nav,
                            lv_obj_t *host,
                            lv_obj_t *modal_host,
                            size_t limit);

/** 释放导航(含未销毁的 widget 树与参数副本)。 */
/**
 * 销毁导航:清栈、拆 widget、放掉登记表。
 *
 * **注意**:它会把 nav 内嵌的 ref(`current_name` / `current_branch`)一并清零。
 * 如果壳的标题栏 / tab 高亮还绑着它们,**先拆掉那些绑定**(比如把壳的 widget
 * 删掉)再 dispose,否则重跑 `shrewd_lv_view_nav_init` 会把订阅链丢掉,
 * 标题从此不再跟随(§15)。
 */
void shrewd_lv_view_nav_dispose(shrewd_lv_view_nav_t *nav);

/**
 * 开过渡动画。@p duration_ms 给 0 即关(回到默认)。
 *
 * **导航状态立刻变**,动画只管画面:守卫、释放策略、焦点、恢复都不认识动画。
 * 退场时 widget 树会**活到动画结束**才拆,所以动画期间它还在占内存 ——
 * 屏小、内存紧的地方给短一点(120~180ms 足够)。
 */
void shrewd_lv_view_nav_set_transition(shrewd_lv_view_nav_t *nav,
                                       shrewd_lv_view_transition_t kind,
                                       uint16_t duration_ms);

/**
 * 装守卫:@p guard 为 NULL 即卸掉。每次导航请求都会先问它一次。
 */
void shrewd_lv_view_nav_set_guard(shrewd_lv_view_nav_t *nav,
                                  shrewd_lv_view_guard_fn guard,
                                  void *ctx);

/**
 * 切换当前分支(不产生历史,architecture.md §6.9)。
 * @p branch 从 0 起;分支会按需登记。
 */
int shrewd_lv_view_nav_switch_branch(shrewd_lv_view_nav_t *nav, size_t branch);

/** 前进。@p params 拷进栈条目。作用在当前栈。 */
int shrewd_lv_view_nav_push(shrewd_lv_view_nav_t *nav,
                            shrewd_lv_view_page_t *page,
                            const void *params);

/**
 * 打开模态:压进**模态栈**。模态栈初始为空,push 进不去它,所以"打开模态"
 * 是一个独立操作(architecture.md §6.9)。此后 push/pop 都作用在模态栈上
 * (可嵌套);关完最后一层即回到分支。
 */
int shrewd_lv_view_nav_modal_push(shrewd_lv_view_nav_t *nav,
                                  shrewd_lv_view_page_t *page,
                                  const void *params);

/** 返回一层。作用在当前栈。 */
int shrewd_lv_view_nav_pop(shrewd_lv_view_nav_t *nav);

/** 按谓词连续 pop,中间逐个 exit + 按策略销毁。 */
int shrewd_lv_view_nav_pop_until(shrewd_lv_view_nav_t *nav,
                                 shrewd_lv_view_nav_pred_fn pred,
                                 void *ctx);

/**
 * 压栈并清掉中间若干层(architecture.md §6.6,对齐 Flutter `pushAndRemoveUntil`)。
 *
 * 把 @p page 压成新栈顶(**产生历史**),再从它下面一层往下,谓词**不命中**的
 * 逐个清掉,第一个**命中**的留下(连同它以下全部)。
 *
 * @code
 *   [home, w1, w2, w3] -- remove_until(&done, NULL, is_home, ...) --> [home, done]
 * @endcode
 *
 * 典型:登录 / 向导结束直达 home,流程页一层不留 —— home 不在栈里时
 * `pop_until` 做不到,这个能。
 *
 * @param nav      导航。
 * @param page     要压上去的新页(实例调用方持有,§8.3)。
 * @param params   传给 create 的参数,拷进栈条目;不需要则 NULL。
 * @param pred     NULL 表示恒不命中:锚点以下全清,栈里只剩 @p page。
 * @param ctx      传给 @p pred 的上下文。
 */
int shrewd_lv_view_nav_remove_until(shrewd_lv_view_nav_t *nav,
                                    shrewd_lv_view_page_t *page,
                                    const void *params,
                                    shrewd_lv_view_nav_pred_fn pred,
                                    void *ctx);

/** 同级跳转:不产生历史。作用在当前栈。 */
int shrewd_lv_view_nav_replace(shrewd_lv_view_nav_t *nav,
                               shrewd_lv_view_page_t *page,
                               const void *params);

/** 当前栈的栈顶;空栈返回 NULL。 */
shrewd_lv_view_page_t *shrewd_lv_view_nav_top(shrewd_lv_view_nav_t *nav);

/** 当前栈的深度。 */
size_t shrewd_lv_view_nav_depth(const shrewd_lv_view_nav_t *nav);

/** 当前栈是否是模态栈。 */
int shrewd_lv_view_nav_in_modal(const shrewd_lv_view_nav_t *nav);

/**
 * 登记页面,让 `name -> 实例` 可查。**恢复要用** —— 快照里只有 name,
 * 必须能找回实例。push 会顺带登记;启动时把所有可恢复的页面登记一次即可。
 */
int shrewd_lv_view_nav_register(shrewd_lv_view_nav_t *nav, shrewd_lv_view_page_t *page);

/**
 * 栈快照(§8.6):把所有条目的 `name + params` 交给调用方。
 * **「存到哪」归使用者**(flash / 文件 / shm),框架只产出有效快照。
 *
 * 用法:先 `nav_save_size` 拿长度,再 `nav_save` 写进自己准备的缓冲。
 */
int shrewd_lv_view_nav_save_size(const shrewd_lv_view_nav_t *nav, size_t *out_size);

/** 把快照写进 @p buf(@p size 由 nav_save_size 给出)。 */
int shrewd_lv_view_nav_save(const shrewd_lv_view_nav_t *nav, void *buf, size_t size);

/**
 * 从快照重建栈:靠 `name` 在登记表里找回实例,按序重建条目,**只激活栈顶**
 * (其余条目是描述,等回退到它们时才建 widget —— 与释放策略一致)。
 * 当前栈会被先清空(逐个 exit + 按策略销毁)。
 */
int shrewd_lv_view_nav_restore(shrewd_lv_view_nav_t *nav, const void *buf, size_t size);

#define SHREWD_LV_VIEW_MAX_PLUGINS 8

/** Application: page host + configuration + plugins. */
typedef struct shrewd_lv_view_app {
    lv_display_t *display;
    lv_obj_t *host;                  /**< page container (M2: shell content area) */
    shrewd_lv_view_nav_t nav;        /**< 导航栈 */
    shrewd_lv_view_bridge_t *bridge; /**< 可选:每 tick drain 它 */
    const shrewd_lv_view_plugin_t *plugins[SHREWD_LV_VIEW_MAX_PLUGINS];
    size_t plugin_count;
    /** 订阅:`app_step` 每步把它们攒下的通知在 UI 线程落地。 */
    shrewd_lv_view_watch_t *watches[SHREWD_LV_VIEW_FOCUS_MAX];
    size_t watch_count;
} shrewd_lv_view_app_t;

/**
 * 把应用接到显示上。它会在活动屏上建一个全屏 **页面容器** 并挂到 `nav->host`。
 *
 * **随后若用壳**,`shrewd_lv_view_shell_create` 会把 `nav->host` 改指到壳的内容区,
 * 这里建的那个就成了多余的一层(§15)。要么只用其一,要么自己删掉它。
 */
int shrewd_lv_view_app_init(shrewd_lv_view_app_t *app, lv_display_t *display);

/** Register a component library; its init runs immediately. */
int shrewd_lv_view_app_use(shrewd_lv_view_app_t *app, const shrewd_lv_view_plugin_t *plugin);

/**
 * Mount a page: run its create() then enter(). The container is the app's
 * host (M2: the shell's content area).
 */
int shrewd_lv_view_app_mount(shrewd_lv_view_app_t *app,
                             shrewd_lv_view_page_t *page,
                             const void *params);

/**
 * One step of the UI thread's loop: drain cross-thread deliveries, then
 * drive lv_timer_handler(). Call it from wherever the loop lives.
 */
int shrewd_lv_view_app_step(shrewd_lv_view_app_t *app);

/** 给 app_step 一个桥:此后每 tick 都会 drain 它。 */
void shrewd_lv_view_app_set_bridge(shrewd_lv_view_app_t *app, shrewd_lv_view_bridge_t *bridge);

/*
 * ==========================================================================
 * 壳(architecture.md §6.9)
 * ==========================================================================
 *
 * 标题栏 + 底栏是**持久层**:不进页面栈、一直活着。页面渲染在中间的内容区。
 * 壳的 UI 是**导航状态的绑定** —— 标题栏显当前页名、底栏高亮当前 tab,全是绑定。
 */

typedef struct shrewd_lv_view_shell {
    lv_obj_t *root;
    lv_obj_t *header;
    lv_obj_t *title;   /**< 标题栏的文本,绑 nav->current_name */
    lv_obj_t *content; /**< 页面容器 = nav->host */
    lv_obj_t *footer;
    shrewd_lv_view_nav_t *nav; /**< 壳的 UI 是它的绑定(§6.9) */
    uint32_t tab_count;        /**< 已加的 tab 数,即下一个 tab 的分支号 */
} shrewd_lv_view_shell_t;

/**
 * 建壳并接上导航:@p nav 的 host 指到壳的内容区,标题绑上当前页名。
 * @p footer_height 0 表示不要底栏。
 */
int shrewd_lv_view_shell_create(shrewd_lv_view_shell_t *shell,
                                lv_display_t *display,
                                shrewd_lv_view_nav_t *nav,
                                int32_t header_height,
                                int32_t footer_height);

/**
 * 往底栏加一个 tab:建按钮、点它切分支、高亮跟 `nav->current_branch`。
 *
 * 第 n 次调用对应**分支 n**。高亮是一个绑定(`bind_tab_bar`),不是手动同步。
 * 需要建壳时给了底栏(`footer_height > 0`),且 @p shell 活得比它的 widget 久。
 */
int shrewd_lv_view_shell_add_tab(shrewd_lv_view_shell_t *shell, const char *label);

/**
 * 同上,但 tab 的文案走 i18n(§界面文案)—— **换语言自动跟**,不用手动改。
 * tab 不归任何页面,所以这里跟 `focus_share` 一样是「常驻」那一档。
 */
int shrewd_lv_view_shell_add_tab_key(shrewd_lv_view_shell_t *shell,
                                     shrewd_lv_view_i18n_t *i18n,
                                     size_t key);

/*
 * ==========================================================================
 * 绑定:把 ref 接到 widget 上
 * ==========================================================================
 *
 * 一条绑定就是一个 effect(docs/design.md §2):ref 变了自动写 widget,
 * 反之(双向)widget 变了自动写回 ref。绑定随 widget 删除自清(design.md §3),
 * 使用者不记不解绑。
 */

/**
 * 属性适配器:描述"怎么写进 widget"与"怎么从 widget 读回"。
 * `read` 为 NULL 即单向;非 NULL 即双向,并在 `changed_event` 上写回。
 *
 * **`ctx` 是每条绑定自己的配置**(比如 LVGL 的属性号)。静态表填 NULL;
 * `shrewd_lv_view_bind` 会**按值拷贝**这个结构,所以调用方也可以在栈上拼一个
 * 填好 `ctx` 的临时 target,不必让它比绑定活得久。
 */
typedef struct shrewd_lv_view_target {
    /** ref → widget。@p value 指向 ref 的槽位,@p size 是其宽度。 */
    void (*write)(void *obj, const void *value, size_t size, void *ctx);
    /** widget → ref;返回 shrewd_lv_view_* 错误码。NULL = 单向。 */
    int (*read)(void *obj, void *out, size_t size, void *ctx);
    /** 写回触发的 LVGL 事件码(read 为 NULL 时忽略)。 */
    uint32_t changed_event;
    void *ctx;
    /**
     * 释放 @p ctx(可选)。
     *
     * 只有当 **`ctx` 是为这条绑定单独分配** 的时候才填:绑定随 widget 自清(§3),
     * `ctx` 就在那时一起还掉,调用方不用手动管。静态表 / 值传递填 NULL。
     */
    void (*ctx_free)(void *ctx);
} shrewd_lv_view_target_t;

/*
 * --- 可绑定字段的样板 -----------------------------------------------
 *
 * 能绑的字段是**槽位 + 它的 ref** 成对出现,漏一个就绑不上。逐字段手写三行
 * (槽位、ref、init)是最明显的样板,这两个宏把它压到两行。
 */

/** 声明一对:槽位 + ref。**只适用于标量** —— 数组写不进宏,自己写两行。 */
#define SHREWD_LV_VIEW_REF_FIELD(type, name)                                                       \
    type name;                                                                                     \
    shrewd_basic_reflect_ref_t name##_ref

/** 把 @p obj 的 `name_ref` 指到它自己的 `name` 槽位。 */
#define SHREWD_LV_VIEW_REF_INIT(obj, name)                                                         \
    shrewd_basic_reflect_ref_bind_raw(&(obj)->name##_ref, &(obj)->name, sizeof((obj)->name))

/**
 * 建一条绑定。底层机制单点:applying 抑制、LV_EVENT_DELETE 清理都在这里。
 * 上层的便捷函数只是薄壳。
 */
int shrewd_lv_view_bind(void *obj,
                        const shrewd_lv_view_target_t *target,
                        shrewd_basic_reflect_ref_t *ref);

/**
 * 把 @p obj 上**指向 @p old_ref 的绑定**改指向 @p new_ref。
 *
 * 回收 widget 树时用(§列表虚拟化):树不动,只换数据来源。换完**立刻重跑一次**
 * 订阅是「读即登记、每轮重收」,不重跑就还订在旧 ref 上。
 *
 * @p old_ref 与 @p new_ref 的宽度必须一样 —— 不一样就不是同一种槽位,改过去
 * 会按旧宽度读新槽。没找到任何绑定返回 `SHREWD_LV_VIEW_ERR_NOT_FOUND`。
 */
int shrewd_lv_view_bind_retarget(void *obj,
                                 shrewd_basic_reflect_ref_t *old_ref,
                                 shrewd_basic_reflect_ref_t *new_ref);

/* --- 便捷绑定(design.md §6)------------------------------------------ */

/** label 的文本:单向。ref 槽位是 `char[N]`(design.md §5)。 */
int shrewd_lv_view_bind_label_text(lv_obj_t *obj, shrewd_basic_reflect_ref_t *ref);

/**
 * label 显示**数字**:单向。ref 槽位是 `int32_t`,由框架格式化成十进制。
 * 没有它的话,把 `int32_t` 直接交给 `bind_label_text` 会被当成 C 字符串读。
 */
int shrewd_lv_view_bind_label_int(lv_obj_t *obj, shrewd_basic_reflect_ref_t *ref);

/** slider 的值:双向。ref 槽位是 `int32_t`。 */
int shrewd_lv_view_bind_slider_value(lv_obj_t *obj, shrewd_basic_reflect_ref_t *ref);

/** textarea 的文本:双向(v-model)。ref 槽位是 `char[N]`。 */
int shrewd_lv_view_bind_textarea_text(lv_obj_t *obj, shrewd_basic_reflect_ref_t *ref);

/**
 * tab 栏的高亮(architecture.md §6.9)。ref 槽位是 `uint32_t`
 * (`nav->current_branch` 正是它)。
 *
 * 约定:bar 的**直接子项按分支顺序排列**,第 i 个子项在当前分支是 i 时进
 * `LV_STATE_CHECKED`。**样式交给主题** —— 框架只表达"谁是当前"。
 */
int shrewd_lv_view_bind_tab_bar(lv_obj_t *bar, shrewd_basic_reflect_ref_t *ref);

/**
 * 把**任意 LVGL property** 接上响应式绑定 —— 不用为每个属性写一张 target 表。
 * 自定义控件的属性(`LV_PROPERTY_ID(...)` 划出来的)也一样能绑。
 *
 * **类型校验就在这里**:@p ref 的宽度必须与属性声明的类型一致,不一致直接
 * `SHREWD_LV_VIEW_ERR_ARG_INVALID`,不会带着错的宽度进 setter。
 *
 * @param obj            要绑的 widget。
 * @param id             LVGL 属性号(`LV_PROPERTY_ID(...)` 划出来的那个)。
 * @param ref            数据格;宽度必须与属性类型一致。
 * @param changed_event  非 0 则双向:在这个事件上把属性读回 ref。0 = 单向。
 */
int shrewd_lv_view_bind_prop(lv_obj_t *obj,
                             uint32_t id,
                             shrewd_basic_reflect_ref_t *ref,
                             uint32_t changed_event);

/** 一行文本交给调用方(诊断/声明表共用)。 */
typedef void (*shrewd_lv_view_trace_fn)(void *ctx, const char *line);

/*
 * ==========================================================================
 * 组件的事件声明(design.md §7.8「声明式 emits」)
 * ==========================================================================
 *
 * 控件的事件是 LVGL event + 运行时注册的 event id(§7.4)。但**光有 id 不够**:
 * 用组件的人得翻源码才知道它会发什么。这里给组件一个**声明表**,于是
 *
 *   1. 事件在一处可枚举(文档与诊断都能读它);
 *   2. **订阅时按名字,名字不在表里直接拒** —— 签错事件名不会再静默失效。
 */

/** 一条事件声明。@p id 是运行时 `lv_event_register_id()` 拿到的,故 init 时填。 */
typedef struct shrewd_lv_view_event {
    const char *name;
    uint32_t id;
} shrewd_lv_view_event_t;

/** 一个组件发出的事件集。@p events 可写:id 要 init 时填。 */
typedef struct shrewd_lv_view_emits {
    const char *component;
    shrewd_lv_view_event_t *events;
    size_t count;
} shrewd_lv_view_emits_t;

/**
 * 按名字取事件码。**没声明就返回 0**,不会给你一个"看着像"的事件。
 */
uint32_t shrewd_lv_view_event_id(const shrewd_lv_view_emits_t *emits, const char *name);

/**
 * 按名字订阅组件的事件。名字不在声明表里 → `SHREWD_LV_VIEW_ERR_NOT_FOUND`。
 * @return 0 成功;非 0 失败。
 */
int shrewd_lv_view_event_on(lv_obj_t *obj,
                            const shrewd_lv_view_emits_t *emits,
                            const char *name,
                            lv_event_cb_t cb,
                            void *ctx);

/** 把组件的事件声明打出来(诊断用,格式与 nav_dump 一致:一行一条)。 */
void shrewd_lv_view_emits_dump(const shrewd_lv_view_emits_t *emits,
                               shrewd_lv_view_trace_fn out,
                               void *ctx);

/**
 * 把槽位里的现值**重新广播**一次。
 *
 * 等价于 `ref_set(ref, ref->slot, ref->size)`,但那种写法是 `memcpy(x, x, n)` ——
 * **重叠拷贝是 UB**(§15)。这里走一个临时副本,哪儿都安全。
 */
int shrewd_lv_view_ref_sync(shrewd_basic_reflect_ref_t *ref);

/*
 * ==========================================================================
 * 订阅:GUI 从数据总线收数据
 * ==========================================================================
 *
 * **GUI 是订阅者,不是数据生产者。** 数据住在 dbus(唯一数据中心),写入者
 * 只认 `dbus_set`/`touch`/`publish` —— 不需要认识 ref、不需要认识 GUI。
 *
 * 框架提供的是**订阅 + 线程搬运**这一段:回调里把值落到 UI 侧的 ref 上,
 * 之后就是响应式的事了。
 *
 * **为什么必须框架兜住**:订阅回调跑在**总线的分发线程**上(dbus 的通知是
 * 异步分发的),而 `lv_*` 与 effect 只能在 UI 线程跑 —— 在回调里直接碰 widget
 * 是**静默崩溃**,每个 GUI 都会写错。所以搬运这件事不留给应用。
 *
 * ```c
 * static int on_battery(void *ctx, const shrewd_basic_dbus_note_t *note) {
 *     // 已经在 UI 线程了
 *     shrewd_basic_reflect_ref_set((shrewd_basic_reflect_ref_t *)ctx, note->value);
 *     return 0;   // 已经在 UI 线程,直接落值
 * }
 * shrewd_lv_view_watch(&app, &w, bus, "dev/+/battery", on_battery, &ref);
 * ```
 *
 * **映射(path → ref)归应用**:一对多、多对一聚合、通配、派生都要在 fn 里写,
 * 框架不猜。
 */

/**
 * 订阅回调:**保证跑在 UI 线程**。
 * @param note 本条通知(`value` 是快照,回调期间有效)。
 */
typedef int (*shrewd_lv_view_watch_fn)(void *ctx, const shrewd_basic_dbus_note_t *note);

/** 订阅句柄:调用方持有、永久(和页面实例一个待遇)。 */
struct shrewd_lv_view_watch {
    shrewd_lv_view_watch_fn fn; /**< UI 线程上被调 */
    void *ctx;
    void *impl; /**< 内部:订阅句柄 + 待落地队列 */
};

/**
 * 订阅一个 path 模式,把通知送到 UI 线程。
 *
 * @param w       调用方持有的句柄。
 * @param bus     数据总线。
 * @param bridge  跨线程搬运的桥(回调里投给它,drain 在 UI 线程落地)。
 * @param pattern path 模式(`+` 一段通配、`#` 多段通配,见 dbus 文档)。
 * @return `SHREWD_LV_VIEW_ERR_OK`;参数不对 `ARG_INVALID`;总线拒了原样透传。
 */
int shrewd_lv_view_watch(shrewd_lv_view_app_t *app,
                         shrewd_lv_view_watch_t *w,
                         shrewd_basic_dbus_t *bus,
                         const char *pattern,
                         shrewd_lv_view_watch_fn fn,
                         void *ctx);

/** 退订。幂等。 */
void shrewd_lv_view_unwatch(shrewd_lv_view_watch_t *w);

/**
 * 把攒下的通知**落地**:逐条调 `fn`。**只在 UI 线程调** ——
 * `app_step` 会替你调,一般不用自己调。
 */
void shrewd_lv_view_watch_drain(shrewd_lv_view_watch_t *w);

/*
 * ==========================================================================
 * 界面文案:i18n
 * ==========================================================================
 *
 * 多语言的本质是:**语言也是状态,文案是它的派生**。所以换语言就该跟换页一样,
 * 所有标签自动跟着变 —— 不手动同步。
 *
 * 框架只给**机制**,表归应用:表是 `语言 × 文案键` 的二维数组(编译期常量最
 * 省心),`shrewd_lv_view_i18n_t` 持有当前语言的一个**可绑定 ref**,
 * `shrewd_lv_view_bind_label_key()` 把标签绑到那个 ref 上。
 *
 * ```c
 * static const char *const g_texts[] = {
 *     "设备", "设置", "返回",          // zh
 *     "Devices", "Settings", "Back",   // en
 * };
 * shrewd_lv_view_i18n_init(&dict, g_langs, 2, g_keys, 3, g_texts, 0);
 * shrewd_lv_view_bind_label_key(label, &dict, 0);   // 换语言自动跟
 * shrewd_lv_view_i18n_set_language(&dict, 1);       // 全部标签一起换
 * ```
 */

/** 一张文案表:行是语言、列是文案键,行主序 `table[language * key_count + key]`。 */
struct shrewd_lv_view_i18n {
    const char *const *languages; /**< 语言名(诊断用),可为 NULL */
    size_t language_count;
    const char *const *keys; /**< 文案键名(诊断用),可为 NULL */
    size_t key_count;
    /** 文案本体。缺某条就给 `""`,**不要给 NULL** —— 标签会直接拿到空指针。 */
    const char *const *table;

    /**
     * **当前语言下标** —— 可绑定状态,和 `nav->current_name` 同一档:
     * 框架在换语言时更新它,绑过的标签自动跟。
     */
    shrewd_basic_reflect_ref_t current;
    uint32_t current_val;
};

/** 装一张文案表。@p language 必须 < @p language_count。 */
int shrewd_lv_view_i18n_init(shrewd_lv_view_i18n_t *d,
                             const char *const *languages,
                             size_t language_count,
                             const char *const *keys,
                             size_t key_count,
                             const char *const *table,
                             uint32_t language);

/** 换语言:改 ref,所有绑过的标签自动刷新。 */
int shrewd_lv_view_i18n_set_language(shrewd_lv_view_i18n_t *d, uint32_t language);

/**
 * 按**语言名**换(配置里存名字比存下标稳,插一条语言不会让所有下标错位)。
 * 找不到返回 `SHREWD_LV_VIEW_ERR_NOT_FOUND`。
 */
int shrewd_lv_view_i18n_set_language_by_name(shrewd_lv_view_i18n_t *d, const char *name);

/**
 * 取一条文案。@p language 给 `UINT32_MAX` 表示"当前语言"。
 * 越界一律返回 `""` —— **调用方不该看到空指针**。
 */
const char *shrewd_lv_view_i18n_text(const shrewd_lv_view_i18n_t *d, size_t key, uint32_t language);

/** 当前语言下标。 */
uint32_t shrewd_lv_view_i18n_language(const shrewd_lv_view_i18n_t *d);

/**
 * label 显示第 @p key 条文案,**换语言自动跟**。单向。
 *
 * 文案是 `const char *`,生命周期归表(表放静态区最省心,别放栈上)。
 */
int shrewd_lv_view_bind_label_key(lv_obj_t *label, shrewd_lv_view_i18n_t *d, size_t key);

/*
 * ==========================================================================
 * 焦点:按键 / 编码器导航
 * ==========================================================================
 *
 * 没有触摸的板子靠按键或编码器操作 —— 那就要 **LVGL 的焦点组**(`lv_group_t`)
 * + 一个 `LV_INDEV_TYPE_KEYPAD` / `LV_INDEV_TYPE_ENCODER` 的 indev。框架负责
 * **让焦点跟着导航走**:
 *
 *   - 每一层(栈条目)一个组,框架建、随这层销毁 —— 和 widget 树同生共死,
 *     所以退回上一页时焦点自然回到上一页原来的位置;
 *   - 换页时把活动层的组挂到**登记过的 indev** 上,常驻控件(壳的 tab 之类)
 *     挪进那个组 —— 和标题栏是同一个道理:**导航状态的绑定**,不用手动同步。
 *
 * 页面要做的只有两件事:`create()` 里把控件 `lv_group_add_obj(p->focus, obj)`,
 * 以及把 indev 登记一次。
 */

/**
 * 登记一个**要被导航驱动**的输入设备。
 *
 * 只认 `LV_INDEV_TYPE_KEYPAD` 与 `LV_INDEV_TYPE_ENCODER` —— 指针设备不需要组
 * (鼠标/触摸点哪算哪)。换页时框架调 `lv_indev_set_group()`,焦点跟着页面走。
 *
 * @return `SHREWD_LV_VIEW_ERR_FULL` 登记满了(上限 `SHREWD_LV_VIEW_FOCUS_MAX`)。
 */
int shrewd_lv_view_focus_register(shrewd_lv_view_nav_t *nav, lv_indev_t *indev);

/**
 * 登记一个**常驻控件**:不归任何页面、但一直要能被按键选中(壳的 tab、标题栏
 * 按钮这类)。换页时框架把它挪进新的活动组 —— `lv_group_add_obj` 会自动从旧组
 * 摘掉,所以重复挪是幂等的。
 */
int shrewd_lv_view_focus_share(shrewd_lv_view_nav_t *nav, lv_obj_t *obj);

/**
 * **当前活动层**的焦点组;还没有活动层时为 NULL。
 * 页面自己一般不用调 —— `shrewd_lv_view_page_t::focus` 就是它。
 */
lv_group_t *shrewd_lv_view_nav_focus(shrewd_lv_view_nav_t *nav);

/*
 * ==========================================================================
 * 诊断(design.md §15)
 * ==========================================================================
 *
 * 嵌入式上不方便挂调试器,"现在在哪、还剩几个绑定"是最需要一眼看到的两件事。
 * 框架**不绑 stdio** —— 一行文本交给调用方,自己决定打到串口 / 日志 / 文件。
 */

/**
 * 把导航状态打出来:每个分支一段、模态一段,标出当前分支与栈顶。
 * 格式稳定、一行一条,方便直接进日志。
 */
void shrewd_lv_view_nav_dump(const shrewd_lv_view_nav_t *nav,
                             shrewd_lv_view_trace_fn out,
                             void *ctx);

/**
 * 当前活着的绑定条数。**泄漏排查**用:销毁一批页面后它该回到原值。
 * 随 widget 删除自清(design.md §3),所以删完不掉就是有东西没删。
 */
size_t shrewd_lv_view_bind_count(void);

/**
 * 把攒下的待释放绑定放掉。
 *
 * `write` 的回调里删 widget 时,绑定**不能当场释放**(它嵌着正在跑的 effect)。
 * 框架会在下一轮绑定开始时自动收;`app_step` 也会收。**长跑进程 / 测试**可以
 * 自己调一次,免得攒着。
 */
void shrewd_lv_view_bind_gc(void);

/*
 * ==========================================================================
 * 组件生态:slots(design.md §7.5)
 * ==========================================================================
 *
 * 框架在组件生态里**只提供这一个约定类型 + 生命周期保证**,其余是组件库自己的事:
 * 槽名用类型化结构定(§7.5),控件走 LVGL 的 `lv_obj_class_t`(§7.3)。
 *
 * 槽:父提供内容的**构建方式**,子决定**何时、何处**调用一次。
 */
typedef void (*shrewd_lv_view_slot_fn)(lv_obj_t *slot, void *ctx);

/*
 * ==========================================================================
 * 列表与条件渲染:对账原语(design.md §10)
 * ==========================================================================
 *
 * **两种变化走两个机制**:
 *   - 内容变化(某个子项的字段变了)→ 反应式:item 里的 ref;
 *   - 结构变化(增删 / 重排)     → 对账:source ref。
 *
 * 所以 `build` **只跑一次** —— 若让它重跑会再挂一套绑定(泄漏)。内容要变,
 * 就得是 item 里的 ref。
 */

/** ref 槽位类型:列表本身(design.md §10.2)。 */
typedef struct shrewd_lv_view_list {
    const void *items; /**< 连续数组;抽象源为 NULL */
    uint32_t count;
} shrewd_lv_view_list_t;

/** 数据源 + 子项描述(design.md §10.3)。 */
typedef struct shrewd_lv_view_list_desc {
    /** 取第 i 项数据。为 NULL 时用 `items + i * item_size`。 */
    const void *(*at)(void *ctx, uint32_t i);
    /** 稳定标识,必需(对账靠它)。 */
    uint32_t (*key)(void *ctx, uint32_t i);
    size_t item_size;

    /**
     * 子项实例的宽度。**0 = 无实例**。
     *
     * 组件本该"调用方内嵌"(design.md §7.2),但列表子项是动态的、调用方无法
     * 预先持有 —— 所以框架按这个宽度分配、传给 build、销毁时释放(照
     * lv_fragment 的 instance_size 形态)。这让 §14.1 摩擦点 1 的记账消失。
     */
    size_t instance_size;

    /**
     * 行高。**> 0 即开启虚拟化**(必须等高):只有可视窗口里的子项被物化,
     * 内存 O(可视) 而不是 O(总数);滚动时在窗口边缘上 teardown + build。
     *
     * 0 = 不虚拟化(默认),全量建 —— 小列表用这个。
     * 开启后框架把控件摆到 (容器宽, item_height),并在容器里放一根**撑高度的
     * spacer**;容器的 layout 会被设成 NONE。
     */
    int32_t item_height;

    /**
     * 建子项,返回它的 root widget。**只跑一次**。
     * @p instance 是框架分配的实例(instance_size 为 0 时是 NULL)。
     */
    lv_obj_t *(*build)(void *ctx, lv_obj_t *container, const void *item, void *instance);
    /**
     * 拆子项前的收尾,可选。框架随后删 widget、释放 instance。
     * 绑定随 widget 自清(design.md §3),这里不用手动解绑。
     */
    void (*teardown)(void *ctx, void *instance);

    /**
     * **回收**:把一棵已经建好的子项树改指到另一条数据上,可选。
     *
     * 有了它,虚拟化滚动时**在窗口边缘不拆也不建** —— 窗口里没用上的槽改指到
     * 新滚进来的项上,widget 树原地不动。省的是每行一次 `lv_obj_create` +
     * `lv_obj_delete` + 一串绑定,主要收益在**长时间滚动不碎片化内存**。
     *
     * 没有它就走 teardown + build(老行为)。
     *
     * 实现要点:行**绑定的是数据里的 ref**,所以改指向要用
     * `shrewd_lv_view_bind_retarget()` 把每条绑定挪到新数据的 ref 上 ——
     * 树不动、订阅跟着走,数据一变照样自动更新。
     */
    void (*recycle)(void *ctx, void *instance, const void *item);
} shrewd_lv_view_list_desc_t;

/**
 * 把 @p source(槽位是 shrewd_lv_view_list_t)接到 @p container 上。
 *
 * 契约(design.md §10.5):
 *   - `at(i)` 返回的指针在子项存活期间必须**稳定**;
 *   - 子项的数据结构里要含 ref,否则内容变化反映不出来。
 *
 * 容器**只放列表子项**(顺序按 index 对齐)。
 *
 * **子项实例由框架管理**:声明 `instance_size`,框架分配、传给 `build`、
 * 子项销毁时释放 —— 使用者不碰 `calloc`/`free`。
 */
int shrewd_lv_view_bind_list(lv_obj_t *container,
                             shrewd_basic_reflect_ref_t *source,
                             const shrewd_lv_view_list_desc_t *desc,
                             void *ctx);

/*
 * ==========================================================================
 * 跨线程桥(design.md §11)
 * ==========================================================================
 *
 * **规矩的主体是 GUI 的订阅回调,不是所有数据写入者。**
 * 订阅回调跑在**总线的分发线程**(dbus 的通知是异步派发的),里面**只做搬运**;
 * `lv_*` 与 effect **只在 UI 线程**跑 —— 在回调里直接碰 widget 是**静默崩溃**。
 * 数据生产者只管 `dbus_set`,这条规矩管不着它们。
 * 因为 `ref_set` 会同步重跑 effect,而 effect 里是 `lv_*` 调用 —— 在别的线程写
 * ref = 在别的线程碰 UI 树 = 未定义行为。
 *
 * 桥的全部职责就是**把数据从别的线程送到这个线程**,不藏线程:
 *
 *     数据侧(任意线程):  post()  快照入队
 *     UI 线程(app_step): drain()  一次性出队全部 → 逐个 ref_set
 *
 * 批量是关键:50 个字段变化不该唤醒 UI 线程 50 次。一次 drain 吃掉整队,
 * 由 effect 去重、LVGL 合并重绘。
 */

/**
 * 桥。`state` 是私有的(队列 + 锁),由 init 分配 —— 不把 pthread 漏进公共头,
 * 与 shrewd-basic 的做法一致。
 */
struct shrewd_lv_view_bridge {
    void *state;
};

/** 建桥:数据线程只 `post`,UI 线程在 `app_step` 里 drain。 */
int shrewd_lv_view_bridge_init(shrewd_lv_view_bridge_t *b);

/** 拆桥。所有在途的投递一起还掉。 */
void shrewd_lv_view_bridge_dispose(shrewd_lv_view_bridge_t *b);

/**
 * 入队一份快照。**任意线程可调**;@p value 被拷贝,调用方随后可释放。
 * @p size 必须与 @p ref 的宽度一致。
 */
int shrewd_lv_view_bridge_post(shrewd_lv_view_bridge_t *b,
                               shrewd_basic_reflect_ref_t *ref,
                               const void *value,
                               size_t size);

/**
 * 出队并逐个 `ref_set`。**只能在 UI 线程调** —— 由 `shrewd_lv_view_app_step()`
 * 在每个 tick 里戳它。
 */
int shrewd_lv_view_bridge_drain(shrewd_lv_view_bridge_t *b);

/** sb_dbus 绑定的上下文:**调用方内嵌,须活过订阅**(家法:不隐藏分配)。 */
typedef struct shrewd_lv_view_dbus_bind {
    shrewd_lv_view_bridge_t *bridge;
    shrewd_basic_reflect_ref_t *ref;
} shrewd_lv_view_dbus_bind_t;

/**
 * 合流:把一个 sb_dbus 节点接到 ref 上。节点变化时(回调跑在 sb_dbus 的
 * **分发线程**,即"数据侧")→ 快照入队 → UI 线程 drain → `ref_set`。
 *
 * @p bind 由调用方持有(填好 bridge/ref 两个字段);@p handle 收回订阅句柄,
 * 交给 `shrewd_basic_dbus_unsubscribe` 退订。
 */
int shrewd_lv_view_bridge_bind_dbus(shrewd_lv_view_bridge_t *b,
                                    shrewd_basic_dbus_t *bus,
                                    const char *pattern,
                                    shrewd_basic_reflect_ref_t *ref,
                                    shrewd_lv_view_dbus_bind_t *bind,
                                    shrewd_basic_dbus_handle_t **handle);

/*
 * The binding layer lands here (docs/initiation.md milestone 2): text /
 * range / v-model bindings and the component lifecycle. The reactive
 * core is not duplicated in this facade - it lives in shrewd-basic
 * (shrewd_basic_reflect_ref_t / _effect / _computed / _watch) and its
 * public header travels with this package.
 */

#endif /* SHREWD_LV_VIEW_VIEW_H */
