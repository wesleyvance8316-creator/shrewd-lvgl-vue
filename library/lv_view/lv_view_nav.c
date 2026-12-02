/**
 * @file lv_view_nav.c
 * @brief 导航:分层的栈(architecture.md §6.6–6.9 / design.md §8)。
 *
 * 栈条目是**描述**,不持 widget;**栈深 ≠ 实例数** —— widget 树由释放策略
 * 独立决定何时建/销(§6.3)。四阶段钩子(创建/激活/失活/销毁)由这里驱动,
 * 顺序确定、一定被调用(§6.2)。
 *
 * 结构是**分层的栈**(§6.9):分支各持独立栈(tab 切换不产生历史),
 * 模态是独立一层、叠在 LVGL top layer 上。操作集只有一套,作用在**当前栈**:
 * 模态栈非空时是它,否则是当前分支 —— 模态因此天然叠在最上、还能嵌套。
 */

#include <stdio.h>
#include <string.h>

#include "shrewd-basic/platform/memory.h"
#include "shrewd-lv-view/view.h"

#define NAV_MIN_CAPACITY 8

/* --- widget 树的建 / 销 --------------------------------------------- */

/** 销毁 widget 树。绑定随 widget 级联自清(design.md §3)。 */
/**
 * 还掉这一层的焦点组。**状态记在条目上**,理由和 `root` 一样(§8.3):
 * 同一个 page 实例可以同时有两层在栈里,`page->focus` 只指向活动的那一个。
 */
static void entry_drop_focus(shrewd_lv_view_page_t *page, lv_group_t *focus) {
    if (NULL == focus) {
        return;
    }
    if (page->focus == focus) {
        page->focus = NULL;
    }
    lv_group_delete(focus); /* 组员(widget)不跟着删,只摘关系 */
}

/**
 * 拆掉一棵 widget 树的**内核**:销毁钩子 + 树 + 焦点组。
 *
 * 单独抽出来,是因为**过渡动画要把退场延后到动画结束才拆** —— 那时栈条目本身
 * 已经被弹掉了(内存会被下一次 push 复用),只能靠一份拷下来的三样东西去拆。
 */
static void entry_destroy_core(lv_obj_t *root, shrewd_lv_view_page_t *page, lv_group_t *focus) {
    if ((NULL == page) || (NULL == page->desc)) {
        return;
    }
    if (NULL != page->desc->destroy) {
        page->desc->destroy(page);
    }
    /* 拆**自己那棵**。同一 page 实例可能同时有两层在栈里,`page->root`
       只指向活动的那棵 —— 所以树记在条目上,不能拿 page->root 去删。 */
    if (NULL != root) {
        if (page->root == root) {
            page->root = NULL;
        }
        lv_obj_delete(root);
    }
    entry_drop_focus(page, focus);
}

static void entry_destroy(shrewd_lv_view_nav_entry_t *e) {
    if (0 == e->built) {
        entry_drop_focus(e->page, e->focus); /* create 里就失败了,组已经建出来了 */
        e->focus = NULL;
        return;
    }
    entry_destroy_core(e->root, e->page, e->focus);
    e->root = NULL;
    e->focus = NULL;
    e->built = 0;
}

/* --- 过渡动画(默认关)-------------------------------------------------
 *
 * **导航状态立刻变,动画只管画面** —— 守卫、释放策略、焦点、恢复都不认识动画。
 * 退场那一下树不能马上拆(要看得见),所以挂在 nav 的待拆链上,动画结束再拆;
 * `nav_dispose` 时兜底还掉剩下的。进出各一个动画,方向由调用方给:
 * `dir > 0` 从右进 / 向左出(前进),`dir < 0` 反过来(后退),`0` 只做淡入淡出。
 */

/** 退场中、还没拆的树。挂在 nav 的 `transition_outs` 链上,dispose 时兜底。 */
typedef struct shrewd_lv_view_anim_out {
    struct shrewd_lv_view_anim_out *next;
    shrewd_lv_view_nav_t *nav;
    lv_obj_t *root;
    shrewd_lv_view_page_t *page;
    lv_group_t *focus;
} anim_out_t;

static void anim_set_opa(void *var, int32_t value) {
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)value, 0);
}

/** 从 nav 的待拆链上摘下 @p item(没找到也没关系)。 */
static void anim_out_unlink(anim_out_t *item) {
    if ((NULL == item) || (NULL == item->nav)) {
        return;
    }
    anim_out_t **link = (anim_out_t **)&item->nav->transition_outs;
    while (NULL != *link) {
        if (*link == item) {
            *link = item->next;
            return;
        }
        link = &(*link)->next;
    }
}

static void anim_out_completed(lv_anim_t *a) {
    anim_out_t *item = (anim_out_t *)a->user_data;
    if (NULL == item) {
        return;
    }
    anim_out_unlink(item); /* 先摘链,再拆 —— 拆的过程中不会再碰这条链 */
    entry_destroy_core(item->root, item->page, item->focus);
    void *p = item;
    (void)shrewd_basic_platform_free(&p);
}

/** 进场:@p dir >0 从右进、<0 从左进、0 只淡入。 */
static void anim_in(shrewd_lv_view_nav_t *nav, lv_obj_t *root, int dir) {
    if ((NULL == nav) || (NULL == root)) {
        return;
    }
    if ((0 == nav->transition_ms) || (SHREWD_LV_VIEW_TRANSITION_NONE == nav->transition)) {
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, root);
    lv_anim_set_duration(&a, nav->transition_ms);
    if ((SHREWD_LV_VIEW_TRANSITION_SLIDE == nav->transition) && (0 != dir)) {
        lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_x);
        lv_anim_set_values(&a, (int32_t)dir * (int32_t)lv_obj_get_width(root), 0);
    } else {
        lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)anim_set_opa);
        lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
    }
    /* 起手值立刻生效:不然第一帧还是原位,看着像闪一下。 */
    lv_anim_set_early_apply(&a, true);
    (void)lv_anim_start(&a);
}

/**
 * 退场:动画走完再拆。树在这期间**留着但不能点** —— 它已经不是活动页了。
 * 退回即时销毁的情况(没开动画 / 拿不到内存)由调用方兜住。
 */
static void anim_out(shrewd_lv_view_nav_t *nav,
                     lv_obj_t *root,
                     shrewd_lv_view_page_t *page,
                     lv_group_t *focus,
                     int dir) {
    anim_out_t *item = NULL;
    if (SHREWD_BASIC_ERR_OK != shrewd_basic_platform_alloc((void **)&item, sizeof(*item))) {
        entry_destroy_core(root, page, focus);
        return;
    }
    item->nav = nav;
    item->root = root;
    item->page = page;
    item->focus = focus;
    item->next = (anim_out_t *)nav->transition_outs;
    nav->transition_outs = item;

    lv_obj_add_state(root, LV_STATE_DISABLED); /* 已失活,别再吃点击 */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, root);
    lv_anim_set_duration(&a, nav->transition_ms);
    lv_anim_set_user_data(&a, item);
    lv_anim_set_completed_cb(&a, anim_out_completed);
    if ((SHREWD_LV_VIEW_TRANSITION_SLIDE == nav->transition) && (0 != dir)) {
        lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_x);
        lv_anim_set_values(&a, 0, -(int32_t)dir * (int32_t)lv_obj_get_width(root));
    } else {
        lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)anim_set_opa);
        lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
    }
    (void)lv_anim_start(&a);
}

/** 让条目成为活动页:创建(若未建)+ 激活。 */
static int entry_activate(shrewd_lv_view_nav_t *nav,
                          lv_obj_t *host,
                          shrewd_lv_view_nav_entry_t *e,
                          int dir) {
    if (0 == e->built) {
        if (NULL == e->page->desc->create) {
            return SHREWD_LV_VIEW_ERR_ARG_INVALID;
        }
        /* 焦点组建在 create **之前** —— create() 里就要往 `p->focus` 加控件。 */
        if (NULL == e->focus) {
            e->focus = lv_group_create();
            if (NULL == e->focus) {
                return SHREWD_LV_VIEW_ERR_MEM_NOMEM;
            }
        }
        e->page->focus = e->focus;
        int status = e->page->desc->create(e->page, host, e->params);
        if (SHREWD_LV_VIEW_ERR_OK != status) {
            return status;
        }
        e->built = 1;
        e->root = e->page->root;   /* 树归这一层,不再共用 page->root */
        e->focus = e->page->focus; /* 焦点组同理(create 里可能换过) */
    }
    /* **复用缓存层时也要指回来** —— 上一次失活后 `page->focus` 可能已经被
       同一个 page 实例的另一层占走了(递归),指针得跟着活动层走。 */
    e->page->focus = e->focus;
    /* 进场动画:整棵树已经就位、还没跑 enter —— 让 enter 期间也看得见。 */
    anim_in(nav, e->root, dir);
    if (NULL != e->root) {
        lv_obj_set_hidden(e->root, false); /* 从缓存里回来要露出来 */
    }
    if (NULL != e->page->desc->enter) {
        return e->page->desc->enter(e->page);
    }
    return SHREWD_LV_VIEW_ERR_OK;
}

/**
 * 让条目失活,并按释放策略决定要不要销毁 widget 树。
 *
 * 策略管的是**被盖住**那一下(§6.5);条目**出栈**时一律销毁,见 nav_pop。
 * 留下来的树要**藏起来** —— 否则被盖住的 RESIDENT/CACHE 页还看得见、还点得到。
 */
/**
 * 拆这一层的树 —— **现在拆,或者走退场动画、动画结束再拆**。
 * 条目本身马上可能被弹掉(内存会被下一次 push 复用),所以动画要带走的三样东西
 * (root / page / focus)得先从条目上摘下来。
 */
static void entry_teardown(shrewd_lv_view_nav_t *nav,
                           shrewd_lv_view_nav_entry_t *e,
                           int dir,
                           int animate) {
    int can_animate = (NULL != nav) && (0 != nav->transition_ms)
                      && (SHREWD_LV_VIEW_TRANSITION_NONE != nav->transition) && (NULL != e->root);
    if ((animate) && (can_animate)) {
        lv_obj_t *root = e->root;
        shrewd_lv_view_page_t *page = e->page;
        lv_group_t *focus = e->focus;
        e->root = NULL;
        e->focus = NULL;
        e->built = 0;
        anim_out(nav, root, page, focus, dir);
        return;
    }
    entry_destroy(e);
}

/**
 * 让条目失活,并按释放策略决定要不要销毁 widget 树。
 *
 * 策略管的是**被盖住**那一下(§6.5);条目**出栈**时一律销毁,见 entry_dismiss。
 * 留下来的树要**藏起来** —— 否则被盖住的 RESIDENT/CACHE 页还看得见、还点得到。
 *
 * @p nav 为 NULL 即**不播动画**(清栈 / 恢复那些收尾场合)。
 */
static void entry_deactivate(shrewd_lv_view_nav_t *nav, shrewd_lv_view_nav_entry_t *e, int dir) {
    if (NULL != e->page->desc->exit) {
        e->page->desc->exit(e->page);
    }
    if (SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT != e->page->desc->release) {
        if (NULL != e->root) {
            lv_obj_set_hidden(e->root, true);
        }
        return;
    }
    entry_teardown(nav, e, dir, (NULL != nav) ? 1 : 0);
}

/**
 * 出栈:跑 exit,然后**一定销毁**(释放策略管的是"被盖住",条目真走了树不能留)。
 * 开了过渡就让树走完退场动画再拆。
 */
static void entry_dismiss(shrewd_lv_view_nav_t *nav, shrewd_lv_view_nav_entry_t *e, int dir) {
    if (NULL != e->page->desc->exit) {
        e->page->desc->exit(e->page);
    }
    entry_teardown(nav, e, dir, 1);
}

/**
 * 激活半途失败的收尾:create 可能已经把树建出来了,enter 也可能建完才失败 ——
 * 两种都得把树还掉,否则它永远挂在 host 上,`desc->destroy` 也不会跑(§15)。
 */
static void entry_abort(shrewd_lv_view_nav_entry_t *e) {
    entry_destroy(e); /* 建完了、enter 失败 */
    if (NULL != e->page->root) {
        lv_obj_delete(e->page->root); /* create 建到一半就返回了错误 */
        e->page->root = NULL;
    }
}

static void entry_free_params(shrewd_lv_view_nav_entry_t *e) {
    if (NULL != e->params) {
        void *p = e->params;
        (void)shrewd_basic_platform_free(&p);
        e->params = NULL;
        e->params_size = 0;
    }
}

/**
 * 清掉一个**已失活**的条目:销毁 widget 树 + 释放参数副本。
 *
 * 不再走 exit —— 它在被盖住的那一刻已经 exit 过(§6.2 顺序确定,一次不多
 * 一次不少)。用在 `remove_until` 的下层清理:那些层早已不是活动页,直接
 * 出栈就得连壳带参数一起还掉。
 */
static void entry_discard(shrewd_lv_view_nav_entry_t *e) {
    entry_destroy(e);
    entry_free_params(e);
}

static shrewd_lv_view_nav_entry_t *stack_top(shrewd_lv_view_nav_stack_t *stack);
static shrewd_lv_view_nav_stack_t *nav_active(shrewd_lv_view_nav_t *nav);

/**
 * 缓存预算:RELEASE_CACHE 最多留 `cache_count` 个已建的,超出按最久未激活淘汰。
 *
 * 两处按 §15 修正:
 *   - 预算是**按 desc 算**的 —— 一个 desc 有 cache_count=1 就只留一个已建的,
 *     不管别的条目;RESIDENT/DESTROY_ON_EXIT 的条目不参与算术,也不会被拆;
 *   - **不动当前栈顶** —— 否则会把用户正在看的那页的 widget 树拆掉。
 */
static void enforce_cache(shrewd_lv_view_nav_t *nav) {
    shrewd_lv_view_nav_stack_t *stacks[SHREWD_LV_VIEW_NAV_BRANCHES + 1];
    size_t nstacks = 0;
    for (size_t i = 0; i < nav->branch_count; ++i) {
        stacks[nstacks++] = &nav->branches[i];
    }
    stacks[nstacks++] = &nav->modal;

    shrewd_lv_view_nav_entry_t *active = stack_top(nav_active(nav));
    /* 模态压着时,分支顶层虽然被盖住但**还活动着**(没 exit)—— 也不能拆。 */
    shrewd_lv_view_nav_entry_t *branch_top = stack_top(&nav->branches[nav->current]);

    for (;;) {
        shrewd_lv_view_nav_entry_t *victim = NULL;
        for (size_t s = 0; s < nstacks; ++s) {
            for (size_t i = 0; i < stacks[s]->count; ++i) {
                shrewd_lv_view_nav_entry_t *e = &stacks[s]->entries[i];
                if ((0 == e->built) || (e == active) || (e == branch_top)) {
                    continue;
                }
                if (SHREWD_LV_VIEW_RELEASE_CACHE != e->page->desc->release) {
                    continue;
                }
                /* 这个 desc 现在有几个已建的? */
                size_t live = 0;
                for (size_t t = 0; t < nstacks; ++t) {
                    for (size_t j = 0; j < stacks[t]->count; ++j) {
                        shrewd_lv_view_nav_entry_t *o = &stacks[t]->entries[j];
                        if ((0 != o->built) && (o->page->desc == e->page->desc)) {
                            live += 1;
                        }
                    }
                }
                if (live <= e->page->desc->cache_count) {
                    continue;
                }
                if ((NULL == victim) || (e->entered_at < victim->entered_at)) {
                    victim = e;
                }
            }
        }
        if (NULL == victim) {
            break;
        }
        entry_destroy(victim);
    }
}

/* --- 栈容器 ---------------------------------------------------------- */

static int stack_reserve(shrewd_lv_view_nav_stack_t *stack, size_t want) {
    if (want <= stack->capacity) {
        return SHREWD_LV_VIEW_ERR_OK;
    }
    size_t cap = (0 == stack->capacity) ? NAV_MIN_CAPACITY : stack->capacity;
    while (cap < want) {
        /* 倍增溢出:快照里的坏 count 会让这里绕回 0 死循环(32 位尤其)。 */
        if (cap > (SIZE_MAX / 2u)) {
            return SHREWD_LV_VIEW_ERR_FULL;
        }
        cap *= 2;
    }
    if (cap > (SIZE_MAX / sizeof(*stack->entries))) {
        return SHREWD_LV_VIEW_ERR_FULL;
    }
    void *slot = NULL;
    int status
        = shrewd_basic_platform_realloc(&slot, stack->entries, cap * sizeof(*stack->entries));
    if (SHREWD_BASIC_ERR_OK != status) {
        return status;
    }
    stack->entries = (shrewd_lv_view_nav_entry_t *)slot;
    stack->capacity = cap;
    return SHREWD_LV_VIEW_ERR_OK;
}

static shrewd_lv_view_nav_entry_t *stack_top(shrewd_lv_view_nav_stack_t *stack) {
    return (0 < stack->count) ? &stack->entries[stack->count - 1] : NULL;
}

/** 当前栈:模态非空时是它,否则当前分支(§6.9)。 */
static shrewd_lv_view_nav_stack_t *nav_active(shrewd_lv_view_nav_t *nav) {
    return (0 < nav->modal.count) ? &nav->modal : &nav->branches[nav->current];
}

static lv_obj_t *nav_active_host(shrewd_lv_view_nav_t *nav) {
    return (0 < nav->modal.count) ? nav->modal_host : nav->host;
}

/**
 * 清空一个栈。
 *
 * **只有当前顶层走 exit** —— 其余的早在被盖住那会儿就 exit 过了,再跑一遍就
 * 是"一次多了一次"(§6.2 的不变式)。它们直接 `entry_discard`。
 */
static void stack_clear(shrewd_lv_view_nav_stack_t *stack, int exit_top) {
    int top_is_active = exit_top;
    while (0 < stack->count) {
        shrewd_lv_view_nav_entry_t *top = stack_top(stack);
        stack->count -= 1;
        if (0 != top_is_active) {
            top_is_active = 0;
            entry_deactivate(NULL, top, 0);
        }
        entry_discard(top);
    }
}

/* --- 公共小工具 ------------------------------------------------------ */

static shrewd_lv_view_guard_result_t nav_check(shrewd_lv_view_nav_t *nav,
                                               shrewd_lv_view_page_t *to,
                                               shrewd_lv_view_page_t **redirect) {
    *redirect = NULL;
    if (NULL == nav->guard) {
        return SHREWD_LV_VIEW_GUARD_ALLOW;
    }
    shrewd_lv_view_nav_request_t req;
    memset(&req, 0, sizeof(req));
    req.to = (NULL != to) ? to->desc : NULL;
    shrewd_lv_view_nav_entry_t *top = stack_top(nav_active(nav));
    req.from = (NULL != top) ? top->page->desc : NULL;
    shrewd_lv_view_guard_result_t verdict = nav->guard(nav->guard_ctx, &req);
    *redirect = req.redirect;
    return verdict;
}

static int params_copy(const shrewd_lv_view_page_desc_t *desc,
                       const void *params,
                       void **out,
                       size_t *out_size) {
    *out = NULL;
    *out_size = 0;
    if ((NULL == params) || (NULL == desc->param_type)) {
        return SHREWD_LV_VIEW_ERR_OK;
    }
    size_t size = desc->param_type->sb_refl_size;
    if (0 == size) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    void *slot = NULL;
    int status = shrewd_basic_platform_alloc(&slot, size);
    if (SHREWD_BASIC_ERR_OK != status) {
        return status;
    }
    memcpy(slot, params, size);
    *out = slot;
    *out_size = size;
    return SHREWD_LV_VIEW_ERR_OK;
}

/** 导航后刷新可绑定的导航状态(定义在 nav_init 之后)。 */
static void nav_publish(shrewd_lv_view_nav_t *nav);
static void nav_focus_sync(shrewd_lv_view_nav_t *nav);

/**
 * 往栈里压一条并激活它。
 *
 * **先激活新页,成了才让旧栈顶失活** —— 反过来的话,create() 一失败旧页已经
 * 退场了,回都回不去。代价是两棵树短暂同时挂着。
 */
static int stack_push(shrewd_lv_view_nav_t *nav,
                      shrewd_lv_view_nav_stack_t *stack,
                      lv_obj_t *host,
                      shrewd_lv_view_page_t *page,
                      const void *params) {
    if (stack->count >= nav->limit) {
        return SHREWD_LV_VIEW_ERR_NAV_STACK_FULL;
    }
    int reserve = stack_reserve(stack, stack->count + 1);
    if (SHREWD_LV_VIEW_ERR_OK != reserve) {
        return reserve;
    }
    shrewd_lv_view_nav_entry_t *e = &stack->entries[stack->count];
    memset(e, 0, sizeof(*e));
    e->page = page;
    e->entered_at = (uint64_t)lv_tick_get();
    int status = params_copy(page->desc, params, &e->params, &e->params_size);
    if (SHREWD_LV_VIEW_ERR_OK != status) {
        memset(e, 0, sizeof(*e)); /* 没提交就别留半截 */
        return status;
    }
    /*
     * **先激活、成功了才提交**。反过来的话,create() 一失败栈里就留下一个
     * 死条目,后面 save/pop/dispose 都会去读它。
     */
    status = entry_activate(nav, host, e, 1);
    if (SHREWD_LV_VIEW_ERR_OK != status) {
        entry_abort(e);
        entry_free_params(e);
        memset(e, 0, sizeof(*e));
        return status;
    }
    shrewd_lv_view_nav_entry_t *prev = stack_top(stack);
    if (NULL != prev) {
        entry_deactivate(nav, prev, 1);
    }
    e->seq = nav->next_seq;
    nav->next_seq += 1;
    stack->count += 1;
    nav_publish(nav);
    return SHREWD_LV_VIEW_ERR_OK;
}

/* --- 生命周期 -------------------------------------------------------- */

int shrewd_lv_view_nav_init(shrewd_lv_view_nav_t *nav,
                            lv_obj_t *host,
                            lv_obj_t *modal_host,
                            size_t limit) {
    if ((NULL == nav) || (NULL == host)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    memset(nav, 0, sizeof(*nav));
    nav->host = host;
    nav->modal_host = modal_host;
    nav->limit = (0 == limit) ? SHREWD_LV_VIEW_NAV_DEFAULT_LIMIT : limit;
    nav->next_seq = 1;
    nav->branch_count = 1;
    nav->current = 0;
    /* 可绑定的导航状态(§6.4):壳的 UI 是它们的绑定。 */
    (void)shrewd_basic_reflect_ref_init(
        &nav->current_name, nav->current_name_buf, sizeof(nav->current_name_buf));
    (void)shrewd_basic_reflect_ref_init(
        &nav->current_branch, &nav->current_branch_val, sizeof(nav->current_branch_val));
    return SHREWD_LV_VIEW_ERR_OK;
}

/** 导航后刷新可绑定的导航状态(标题栏、底栏靠它自动跟)。 */
static void nav_publish(shrewd_lv_view_nav_t *nav) {
    shrewd_lv_view_page_t *top = shrewd_lv_view_nav_top(nav);
    const char *name = ((NULL != top) && (NULL != top->desc) && (NULL != top->desc->name))
                           ? top->desc->name
                           : "";
    /* 先落一个局部缓冲,再交给 ref_set —— 拿槽位当源会变成 memcpy(x, x, n),
       重叠拷贝是 UB(§15)。 */
    char name_buf[sizeof(nav->current_name_buf)];
    (void)memset(name_buf, 0, sizeof(name_buf));
    (void)strncpy(name_buf, name, sizeof(name_buf) - 1);
    (void)shrewd_basic_reflect_ref_set(&nav->current_name, name_buf, sizeof(name_buf));
    (void)memcpy(nav->current_name_buf, name_buf, sizeof(name_buf));
    uint32_t branch_val = (uint32_t)nav->current;
    (void)shrewd_basic_reflect_ref_set(&nav->current_branch, &branch_val, sizeof(branch_val));
    nav->current_branch_val = branch_val;
    nav_focus_sync(nav); /* 焦点也是导航状态的绑定 */
}

/*
 * 焦点(keypad / 编码器)。
 *
 * **焦点是导航状态的绑定** —— 和标题栏同一个道理:换页时把活动层的组挂到
 * 登记过的 indev 上、常驻控件挪进那个组,不用手动同步。挪组用
 * `lv_group_add_obj`,它会自动把对象从旧组摘掉,所以重复挪是幂等的。
 */
static void nav_focus_sync(shrewd_lv_view_nav_t *nav) {
    lv_group_t *group = shrewd_lv_view_nav_focus(nav);
    for (size_t i = 0; i < nav->focus_indev_count; ++i) {
        if (NULL != nav->focus_indevs[i]) {
            lv_indev_set_group(nav->focus_indevs[i], group);
        }
    }
    for (size_t i = 0; i < nav->focus_shared_count; ++i) {
        lv_obj_t *obj = nav->focus_shared[i];
        if (NULL == obj) {
            continue;
        }
        if (NULL != group) {
            (void)lv_group_add_obj(group, obj);
        } else {
            lv_group_remove_obj(obj);
        }
    }
}

lv_group_t *shrewd_lv_view_nav_focus(shrewd_lv_view_nav_t *nav) {
    if (NULL == nav) {
        return NULL;
    }
    shrewd_lv_view_nav_entry_t *top = stack_top(nav_active(nav));
    return (NULL != top) ? top->focus : NULL;
}

int shrewd_lv_view_focus_register(shrewd_lv_view_nav_t *nav, lv_indev_t *indev) {
    if ((NULL == nav) || (NULL == indev)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    /* 指针设备不需要组(点哪算哪),只认按键/编码器。 */
    lv_indev_type_t type = lv_indev_get_type(indev);
    if ((LV_INDEV_TYPE_KEYPAD != type) && (LV_INDEV_TYPE_ENCODER != type)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    for (size_t i = 0; i < nav->focus_indev_count; ++i) {
        if (nav->focus_indevs[i] == indev) {
            return SHREWD_LV_VIEW_ERR_OK; /* 已登记:幂等 */
        }
    }
    if (SHREWD_LV_VIEW_FOCUS_MAX <= nav->focus_indev_count) {
        return SHREWD_LV_VIEW_ERR_FULL;
    }
    nav->focus_indevs[nav->focus_indev_count] = indev;
    nav->focus_indev_count += 1;
    /* 已经有活动页就立刻挂上,不必等下一次导航。 */
    lv_indev_set_group(indev, shrewd_lv_view_nav_focus(nav));
    return SHREWD_LV_VIEW_ERR_OK;
}

int shrewd_lv_view_focus_share(shrewd_lv_view_nav_t *nav, lv_obj_t *obj) {
    if ((NULL == nav) || (NULL == obj)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    for (size_t i = 0; i < nav->focus_shared_count; ++i) {
        if (nav->focus_shared[i] == obj) {
            return SHREWD_LV_VIEW_ERR_OK; /* 已登记:幂等 */
        }
    }
    if (SHREWD_LV_VIEW_FOCUS_MAX <= nav->focus_shared_count) {
        return SHREWD_LV_VIEW_ERR_FULL;
    }
    nav->focus_shared[nav->focus_shared_count] = obj;
    nav->focus_shared_count += 1;
    lv_group_t *group = shrewd_lv_view_nav_focus(nav);
    if (NULL != group) {
        (void)lv_group_add_obj(group, obj);
    }
    return SHREWD_LV_VIEW_ERR_OK;
}

void shrewd_lv_view_nav_set_transition(shrewd_lv_view_nav_t *nav,
                                       shrewd_lv_view_transition_t kind,
                                       uint16_t duration_ms) {
    if (NULL == nav) {
        return;
    }
    nav->transition = (0 == duration_ms) ? SHREWD_LV_VIEW_TRANSITION_NONE : kind;
    nav->transition_ms = (SHREWD_LV_VIEW_TRANSITION_NONE == nav->transition) ? 0 : duration_ms;
}

void shrewd_lv_view_nav_dispose(shrewd_lv_view_nav_t *nav) {
    if (NULL == nav) {
        return;
    }
    /*
     * 退场动画还没走完的树在这儿兜底拆掉 —— 它们已经不在栈里了,
     * 不收就永远挂在 host 上(动画的 ready 回调不会再来了)。
     */
    {
        anim_out_t *item = (anim_out_t *)nav->transition_outs;
        nav->transition_outs = NULL;
        while (NULL != item) {
            anim_out_t *next = item->next;
            entry_destroy_core(item->root, item->page, item->focus);
            void *p = item;
            (void)shrewd_basic_platform_free(&p);
            item = next;
        }
    }
    /* 只有**真活动**的那层栈顶还活动着;别的分支的顶层早在 switch_branch 时
       就 exit 过了,再跑一遍就违反"一次不多一次不少"(§15)。 */
    shrewd_lv_view_nav_stack_t *active = nav_active(nav);
    for (size_t i = 0; i < nav->branch_count; ++i) {
        stack_clear(&nav->branches[i], (&nav->branches[i] == active));
        if (NULL != nav->branches[i].entries) {
            void *p = nav->branches[i].entries;
            (void)shrewd_basic_platform_free(&p);
        }
    }
    stack_clear(&nav->modal, (&nav->modal == active));
    if (NULL != nav->modal.entries) {
        void *p = nav->modal.entries;
        (void)shrewd_basic_platform_free(&p);
    }
    if (NULL != nav->registry) {
        void *p = nav->registry;
        (void)shrewd_basic_platform_free(&p);
    }
    memset(nav, 0, sizeof(*nav));
}

void shrewd_lv_view_nav_set_guard(shrewd_lv_view_nav_t *nav,
                                  shrewd_lv_view_guard_fn guard,
                                  void *ctx) {
    if (NULL == nav) {
        return;
    }
    nav->guard = guard;
    nav->guard_ctx = ctx;
}

/* --- 登记表:name -> 实例(只服务恢复,§8.6)------------------------- */

int shrewd_lv_view_nav_register(shrewd_lv_view_nav_t *nav, shrewd_lv_view_page_t *page) {
    if ((NULL == nav) || (NULL == page) || (NULL == page->desc) || (NULL == page->desc->name)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    for (size_t i = 0; i < nav->registry_count; ++i) {
        if (nav->registry[i] == page) {
            return SHREWD_LV_VIEW_ERR_OK; /* 幂等 */
        }
    }
    if (nav->registry_count >= nav->registry_capacity) {
        size_t cap = (0 == nav->registry_capacity) ? NAV_MIN_CAPACITY : nav->registry_capacity * 2;
        void *slot = NULL;
        int status
            = shrewd_basic_platform_realloc(&slot, nav->registry, cap * sizeof(*nav->registry));
        if (SHREWD_BASIC_ERR_OK != status) {
            return status;
        }
        nav->registry = (shrewd_lv_view_page_t **)slot;
        nav->registry_capacity = cap;
    }
    nav->registry[nav->registry_count] = page;
    nav->registry_count += 1;
    return SHREWD_LV_VIEW_ERR_OK;
}

static shrewd_lv_view_page_t *nav_find_by_name(shrewd_lv_view_nav_t *nav, const char *name) {
    for (size_t i = 0; i < nav->registry_count; ++i) {
        if ((NULL != nav->registry[i]->desc) && (NULL != nav->registry[i]->desc->name)
            && (0 == strcmp(nav->registry[i]->desc->name, name))) {
            return nav->registry[i];
        }
    }
    return NULL;
}

/* --- 操作集:作用在当前栈 ------------------------------------------- */

size_t shrewd_lv_view_nav_depth(const shrewd_lv_view_nav_t *nav) {
    if (NULL == nav) {
        return 0;
    }
    return (0 < nav->modal.count) ? nav->modal.count : nav->branches[nav->current].count;
}

int shrewd_lv_view_nav_in_modal(const shrewd_lv_view_nav_t *nav) {
    return (NULL != nav) && (0 < nav->modal.count);
}

shrewd_lv_view_page_t *shrewd_lv_view_nav_top(shrewd_lv_view_nav_t *nav) {
    if (NULL == nav) {
        return NULL;
    }
    shrewd_lv_view_nav_entry_t *e = stack_top(nav_active(nav));
    return (NULL != e) ? e->page : NULL;
}

int shrewd_lv_view_nav_switch_branch(shrewd_lv_view_nav_t *nav, size_t branch) {
    if ((NULL == nav) || (SHREWD_LV_VIEW_NAV_BRANCHES <= branch)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    if (0 < nav->modal.count) {
        return SHREWD_LV_VIEW_ERR_FULL; /* 模态压着时不能换分支 */
    }
    if (branch == nav->current) {
        return SHREWD_LV_VIEW_ERR_OK;
    }
    /*
     * 换分支也是"离开当前页"(§6.7)—— 不问守卫的话,tab 一点就把没保存的
     * 改动丢掉,push/pop 那边守住了也白守(§15)。
     */
    {
        shrewd_lv_view_nav_stack_t *target_stack = &nav->branches[branch];
        shrewd_lv_view_nav_entry_t *target_top = stack_top(target_stack);
        shrewd_lv_view_page_t *redirect = NULL;
        shrewd_lv_view_guard_result_t verdict
            = nav_check(nav, (NULL != target_top) ? target_top->page : NULL, &redirect);
        if ((SHREWD_LV_VIEW_GUARD_CANCEL == verdict) || (SHREWD_LV_VIEW_GUARD_CONSUME == verdict)
            || (SHREWD_LV_VIEW_GUARD_REDIRECT == verdict)) {
            /* 分支切换上不支持改道:守卫要改道就当它不想让走。 */
            return SHREWD_LV_VIEW_ERR_NAV_CANCELLED;
        }
    }
    /* 换分支 = 旧分支失活,新分支激活。**不产生历史**(§6.9)。 */
    shrewd_lv_view_nav_entry_t *old = stack_top(&nav->branches[nav->current]);
    if (branch >= nav->branch_count) {
        nav->branch_count = branch + 1;
    }
    nav->current = branch;
    if (NULL != old) {
        entry_deactivate(nav, old, 0);
    }
    shrewd_lv_view_nav_entry_t *now = stack_top(&nav->branches[nav->current]);
    int status = (NULL != now) ? entry_activate(nav, nav->host, now, 0) : SHREWD_LV_VIEW_ERR_OK;
    nav_publish(nav);
    return status;
}

int shrewd_lv_view_nav_push(shrewd_lv_view_nav_t *nav,
                            shrewd_lv_view_page_t *page,
                            const void *params) {
    if ((NULL == nav) || (NULL == page) || (NULL == page->desc)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    shrewd_lv_view_page_t *redirect = NULL;
    shrewd_lv_view_guard_result_t verdict = nav_check(nav, page, &redirect);
    if (SHREWD_LV_VIEW_GUARD_CANCEL == verdict) {
        return SHREWD_LV_VIEW_ERR_NAV_CANCELLED;
    }
    if (SHREWD_LV_VIEW_GUARD_CONSUME == verdict) {
        return SHREWD_LV_VIEW_ERR_OK;
    }
    if (SHREWD_LV_VIEW_GUARD_REDIRECT == verdict) {
        page = (NULL != redirect) ? redirect : page;
    }
    /* push 顺带登记:让 name -> 实例 可查,恢复就不用额外记账。 */
    (void)shrewd_lv_view_nav_register(nav, page);
    int status = stack_push(nav, nav_active(nav), nav_active_host(nav), page, params);
    if (SHREWD_LV_VIEW_ERR_OK != status) {
        return status;
    }
    enforce_cache(nav);
    return SHREWD_LV_VIEW_ERR_OK;
}

int shrewd_lv_view_nav_modal_push(shrewd_lv_view_nav_t *nav,
                                  shrewd_lv_view_page_t *page,
                                  const void *params) {
    if ((NULL == nav) || (NULL == page) || (NULL == page->desc)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    shrewd_lv_view_page_t *redirect = NULL;
    shrewd_lv_view_guard_result_t verdict = nav_check(nav, page, &redirect);
    if (SHREWD_LV_VIEW_GUARD_CANCEL == verdict) {
        return SHREWD_LV_VIEW_ERR_NAV_CANCELLED;
    }
    if (SHREWD_LV_VIEW_GUARD_CONSUME == verdict) {
        return SHREWD_LV_VIEW_ERR_OK;
    }
    if (SHREWD_LV_VIEW_GUARD_REDIRECT == verdict) {
        page = (NULL != redirect) ? redirect : page;
    }
    (void)shrewd_lv_view_nav_register(nav, page);
    /* 显式压进模态栈 —— 不管当前栈是什么。 */
    int status = stack_push(nav, &nav->modal, nav->modal_host, page, params);
    if (SHREWD_LV_VIEW_ERR_OK != status) {
        return status;
    }
    enforce_cache(nav);
    return SHREWD_LV_VIEW_ERR_OK;
}

int shrewd_lv_view_nav_pop(shrewd_lv_view_nav_t *nav) {
    if (NULL == nav) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    shrewd_lv_view_nav_stack_t *stack = nav_active(nav);
    shrewd_lv_view_nav_entry_t *top = stack_top(stack);
    if (NULL == top) {
        return SHREWD_LV_VIEW_ERR_NAV_EMPTY;
    }
    shrewd_lv_view_page_t *redirect = NULL;
    shrewd_lv_view_guard_result_t verdict = nav_check(nav, NULL, &redirect);
    if (SHREWD_LV_VIEW_GUARD_CANCEL == verdict) {
        return SHREWD_LV_VIEW_ERR_NAV_CANCELLED;
    }
    if (SHREWD_LV_VIEW_GUARD_CONSUME == verdict) {
        return SHREWD_LV_VIEW_ERR_OK;
    }
    if (SHREWD_LV_VIEW_GUARD_REDIRECT == verdict) {
        /* 改道:守卫说了要去别的页面,那就别退栈了(§15)。 */
        return (NULL != redirect) ? shrewd_lv_view_nav_replace(nav, redirect, NULL)
                                  : SHREWD_LV_VIEW_ERR_NAV_CANCELLED;
    }
    /*
     * **出栈即销毁**。释放策略管的是"被盖住"那一下(§6.5);条目真走了,
     * 树就不能留 —— 否则 RESIDENT/CACHE 的树永远挂在 host 上、再也够不着。
     * 开了过渡就让树走完退场动画再拆。
     */
    entry_dismiss(nav, top, -1);
    entry_free_params(top);
    stack->count -= 1;
    shrewd_lv_view_nav_entry_t *now = stack_top(stack);
    int status = (NULL != now) ? entry_activate(nav, nav_active_host(nav), now, -1)
                               : SHREWD_LV_VIEW_ERR_OK;
    nav_publish(nav);
    return status;
}

int shrewd_lv_view_nav_pop_until(shrewd_lv_view_nav_t *nav,
                                 shrewd_lv_view_nav_pred_fn pred,
                                 void *ctx) {
    if ((NULL == nav) || (NULL == pred)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    while (0 < shrewd_lv_view_nav_depth(nav)) {
        shrewd_lv_view_nav_entry_t *top = stack_top(nav_active(nav));
        if (0 != pred(ctx, top->page)) {
            /* 命中即停。新栈顶的激活由 nav_pop 做过,这里不能再来一次。 */
            return SHREWD_LV_VIEW_ERR_OK;
        }
        size_t before = shrewd_lv_view_nav_depth(nav);
        int status = shrewd_lv_view_nav_pop(nav);
        if (SHREWD_LV_VIEW_ERR_OK != status) {
            return status;
        }
        /*
         * **守卫 CONSUME 时 nav_pop 返回 OK 但深度没变** —— 不认出来就一直
         * 弹同一个,死循环(§15)。深度没变就说明这次被吃掉了,收手。
         */
        if (before == shrewd_lv_view_nav_depth(nav)) {
            return SHREWD_LV_VIEW_ERR_NAV_CANCELLED;
        }
    }
    return SHREWD_LV_VIEW_ERR_NAV_EMPTY;
}

int shrewd_lv_view_nav_remove_until(shrewd_lv_view_nav_t *nav,
                                    shrewd_lv_view_page_t *page,
                                    const void *params,
                                    shrewd_lv_view_nav_pred_fn pred,
                                    void *ctx) {
    if ((NULL == nav) || (NULL == page) || (NULL == page->desc)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    /* 这是"离开当前页 + 去新页",守卫同 push。 */
    shrewd_lv_view_page_t *redirect = NULL;
    shrewd_lv_view_guard_result_t verdict = nav_check(nav, page, &redirect);
    if (SHREWD_LV_VIEW_GUARD_CANCEL == verdict) {
        return SHREWD_LV_VIEW_ERR_NAV_CANCELLED;
    }
    if (SHREWD_LV_VIEW_GUARD_CONSUME == verdict) {
        return SHREWD_LV_VIEW_ERR_OK;
    }
    if (SHREWD_LV_VIEW_GUARD_REDIRECT == verdict) {
        page = (NULL != redirect) ? redirect : page;
    }
    (void)shrewd_lv_view_nav_register(nav, page);
    shrewd_lv_view_nav_stack_t *stack = nav_active(nav);
    int status = stack_push(nav, stack, nav_active_host(nav), page, params);
    if (SHREWD_LV_VIEW_ERR_OK != status) {
        return status;
    }
    /* 清下层:新栈顶以下,**谓词不命中的逐个清掉**,第一个命中的留下
       (连同它以下全部)。pred == NULL 恒不命中 —— 锚点以下全清。
       每次只清"倒数第二",所以它上面只有新栈顶,挪下来补位即可。 */
    while (1 < stack->count) {
        shrewd_lv_view_nav_entry_t *e = &stack->entries[stack->count - 2];
        if ((NULL != pred) && (0 != pred(ctx, e->page))) {
            break;
        }
        entry_discard(e);
        stack->entries[stack->count - 2] = stack->entries[stack->count - 1];
        stack->count -= 1;
    }
    enforce_cache(nav);
    return SHREWD_LV_VIEW_ERR_OK;
}

int shrewd_lv_view_nav_replace(shrewd_lv_view_nav_t *nav,
                               shrewd_lv_view_page_t *page,
                               const void *params) {
    if ((NULL == nav) || (NULL == page) || (NULL == page->desc)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    shrewd_lv_view_page_t *redirect = NULL;
    shrewd_lv_view_guard_result_t verdict = nav_check(nav, page, &redirect);
    if (SHREWD_LV_VIEW_GUARD_CANCEL == verdict) {
        return SHREWD_LV_VIEW_ERR_NAV_CANCELLED;
    }
    if (SHREWD_LV_VIEW_GUARD_CONSUME == verdict) {
        return SHREWD_LV_VIEW_ERR_OK;
    }
    if (SHREWD_LV_VIEW_GUARD_REDIRECT == verdict) {
        page = (NULL != redirect) ? redirect : page;
    }
    (void)shrewd_lv_view_nav_register(nav, page);
    shrewd_lv_view_nav_stack_t *stack = nav_active(nav);
    shrewd_lv_view_nav_entry_t *top = stack_top(stack);
    if (NULL == top) {
        return stack_push(nav, stack, nav_active_host(nav), page, params);
    }
    /*
     * 同名页也**整层重建** —— 只换 params 的话,界面还显示旧内容,而快照已经
     * 存了新参数,两边对不上(§15)。
     *
     * 顺序:先把旧的整层收掉(同名页尤其必须先拆,否则新 create() 会把
     * `page->root` 抢走),再建新的;**建不好就把这层弹掉**,栈保持一致 ——
     * 不留半截条目。
     */
    entry_dismiss(nav, top, 0);
    entry_free_params(top);
    memset(top, 0, sizeof(*top));

    top->page = page;
    top->entered_at = (uint64_t)lv_tick_get();
    int status = params_copy(page->desc, params, &top->params, &top->params_size);
    if (SHREWD_LV_VIEW_ERR_OK != status) {
        stack->count -= 1;
        nav_publish(nav);
        return status;
    }
    status = entry_activate(nav, nav_active_host(nav), top, 0);
    if (SHREWD_LV_VIEW_ERR_OK != status) {
        entry_abort(top);
        entry_free_params(top);
        memset(top, 0, sizeof(*top));
        stack->count -= 1;
        /* 退了一层,得把新的栈顶**重新激活**,否则它还藏着/已经拆了(§15)。 */
        shrewd_lv_view_nav_entry_t *now = stack_top(stack);
        if (NULL != now) {
            (void)entry_activate(nav, nav_active_host(nav), now, 0);
        }
        nav_publish(nav);
        return status;
    }
    top->seq = nav->next_seq;
    nav->next_seq += 1;
    nav_publish(nav);
    enforce_cache(nav);
    return SHREWD_LV_VIEW_ERR_OK;
}

/* --- 栈快照(§8.6)-------------------------------------------------
 *
 * 小端显式,不依赖宿主字节序:
 *   u32 magic 'SLVN' | u32 version | u32 branch_count | u32 current
 *   每个分支: u32 count + 条目 × count
 *   模态:     u32 count + 条目 × count
 *   条目:     u32 seq | u32 name_len | u32 params_size | name | params
 */

#define NAV_SNAPSHOT_MAGIC 0x4E564C53u
#define NAV_SNAPSHOT_VERSION 1u

static void put_u32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
    p[2] = (unsigned char)((v >> 16) & 0xffu);
    p[3] = (unsigned char)((v >> 24) & 0xffu);
}

static uint32_t get_u32(const unsigned char *p) {
    return ((uint32_t)p[0]) | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
           | ((uint32_t)p[3] << 24);
}

static size_t stack_snapshot_size(const shrewd_lv_view_nav_stack_t *stack) {
    size_t total = 4; /* count */
    for (size_t i = 0; i < stack->count; ++i) {
        const shrewd_lv_view_page_desc_t *desc = stack->entries[i].page->desc;
        size_t name_len = (NULL != desc->name) ? strlen(desc->name) : 0;
        total += 12 + name_len + stack->entries[i].params_size;
    }
    return total;
}

static void stack_snapshot_put(unsigned char **out, const shrewd_lv_view_nav_stack_t *stack) {
    put_u32(*out, (uint32_t)stack->count);
    *out += 4;
    for (size_t i = 0; i < stack->count; ++i) {
        const shrewd_lv_view_nav_entry_t *e = &stack->entries[i];
        const char *name = e->page->desc->name;
        uint32_t name_len = (uint32_t)((NULL != name) ? strlen(name) : 0);
        put_u32(*out, e->seq);
        put_u32(*out + 4, name_len);
        put_u32(*out + 8, (uint32_t)e->params_size);
        *out += 12;
        if (0 != name_len) {
            memcpy(*out, name, name_len);
            *out += name_len;
        }
        if (0 != e->params_size) {
            memcpy(*out, e->params, e->params_size);
            *out += e->params_size;
        }
    }
}

int shrewd_lv_view_nav_save_size(const shrewd_lv_view_nav_t *nav, size_t *out_size) {
    if ((NULL == nav) || (NULL == out_size)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    size_t total = 16; /* magic + version + branch_count + current */
    for (size_t i = 0; i < nav->branch_count; ++i) {
        total += stack_snapshot_size(&nav->branches[i]);
    }
    total += stack_snapshot_size(&nav->modal);
    *out_size = total;
    return SHREWD_LV_VIEW_ERR_OK;
}

int shrewd_lv_view_nav_save(const shrewd_lv_view_nav_t *nav, void *buf, size_t size) {
    if ((NULL == nav) || (NULL == buf)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    size_t need = 0;
    if (SHREWD_LV_VIEW_ERR_OK != shrewd_lv_view_nav_save_size(nav, &need)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    if (size < need) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    unsigned char *out = (unsigned char *)buf;
    put_u32(out, NAV_SNAPSHOT_MAGIC);
    put_u32(out + 4, NAV_SNAPSHOT_VERSION);
    put_u32(out + 8, (uint32_t)nav->branch_count);
    put_u32(out + 12, (uint32_t)nav->current);
    out += 16;
    for (size_t i = 0; i < nav->branch_count; ++i) {
        stack_snapshot_put(&out, &nav->branches[i]);
    }
    stack_snapshot_put(&out, &nav->modal);
    return SHREWD_LV_VIEW_ERR_OK;
}

/** 从快照读回一个栈。 */
static int stack_snapshot_get(shrewd_lv_view_nav_t *nav,
                              shrewd_lv_view_nav_stack_t *stack,
                              lv_obj_t *host,
                              const unsigned char **in,
                              size_t *left) {
    (void)host; /* 解析阶段只还原描述,建树在激活时;签名与 set 侧对称。 */
    if (4 > *left) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    uint32_t count = get_u32(*in);
    *in += 4;
    *left -= 4;
    /*
     * **快照不可信**:位翻转/半截写进来的 count 要么撑爆内存,要么在 32 位上
     * 让 stack_reserve 的倍增绕回 0 死循环。按栈深上限先拒掉,再谈别的。
     */
    if (((uint64_t)stack->count + (uint64_t)count) > (uint64_t)nav->limit) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    int reserve = stack_reserve(stack, stack->count + (size_t)count);
    if (SHREWD_LV_VIEW_ERR_OK != reserve) {
        return reserve;
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (12 > *left) {
            return SHREWD_LV_VIEW_ERR_ARG_INVALID;
        }
        uint32_t seq = get_u32(*in);
        uint32_t name_len = get_u32(*in + 4);
        uint32_t params_size = get_u32(*in + 8);
        *in += 12;
        *left -= 12;
        if (((size_t)name_len + (size_t)params_size) > *left) {
            return SHREWD_LV_VIEW_ERR_ARG_INVALID;
        }
        char name[128];
        if (name_len >= sizeof(name)) {
            return SHREWD_LV_VIEW_ERR_ARG_INVALID;
        }
        memcpy(name, *in, name_len);
        name[name_len] = '\0';
        *in += name_len;
        *left -= name_len;

        shrewd_lv_view_page_t *page = nav_find_by_name(nav, name);
        if (NULL == page) {
            return SHREWD_LV_VIEW_ERR_NOT_FOUND;
        }
        /*
         * **参数宽度要对得上**。push 那边总是按 `param_type->sb_refl_size` 拷,
         * 这里不能让快照自己说了算 —— 否则 create() 会拿一个比结构还小的缓冲
         * 去读,越界。
         */
        size_t expect = (NULL != page->desc->param_type) ? page->desc->param_type->sb_refl_size : 0;
        /* params_size == 0 是"没参数",合法;非 0 就必须与声明的宽度一致。 */
        if ((0 != params_size) && ((size_t)params_size != expect)) {
            return SHREWD_LV_VIEW_ERR_ARG_INVALID;
        }
        shrewd_lv_view_nav_entry_t *e = &stack->entries[stack->count];
        memset(e, 0, sizeof(*e));
        e->page = page;
        e->seq = seq;
        e->entered_at = (uint64_t)lv_tick_get();
        if (0 != params_size) {
            void *slot = NULL;
            int status = shrewd_basic_platform_alloc(&slot, params_size);
            if (SHREWD_BASIC_ERR_OK != status) {
                return status;
            }
            memcpy(slot, *in, params_size);
            e->params = slot;
            e->params_size = params_size;
        }
        *in += params_size;
        *left -= params_size;
        stack->count += 1;
        if (nav->next_seq <= seq) {
            nav->next_seq = seq + 1;
        }
    }
    return SHREWD_LV_VIEW_ERR_OK;
}

int shrewd_lv_view_nav_restore(shrewd_lv_view_nav_t *nav, const void *buf, size_t size) {
    if ((NULL == nav) || (NULL == buf) || (16 > size)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    const unsigned char *in = (const unsigned char *)buf;
    if (NAV_SNAPSHOT_MAGIC != get_u32(in)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    if (NAV_SNAPSHOT_VERSION != get_u32(in + 4)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    uint32_t branch_count = get_u32(in + 8);
    uint32_t current = get_u32(in + 12);
    in += 16;
    size_t left = size - 16;
    if ((SHREWD_LV_VIEW_NAV_BRANCHES < branch_count) || (branch_count <= current)) {
        return SHREWD_LV_VIEW_ERR_ARG_INVALID;
    }
    shrewd_lv_view_nav_stack_t *active = nav_active(nav);
    for (size_t i = 0; i < nav->branch_count; ++i) {
        stack_clear(&nav->branches[i], (&nav->branches[i] == active));
    }
    stack_clear(&nav->modal, (&nav->modal == active));

    /* 快照里的分支可能比现在少 —— 多出来的那些栈要先还掉,否则
       nav_dispose 只走 branch_count 就够不着它们了(§15)。 */
    for (size_t i = (size_t)branch_count; i < nav->branch_count; ++i) {
        if (NULL != nav->branches[i].entries) {
            void *p = nav->branches[i].entries;
            (void)shrewd_basic_platform_free(&p);
            nav->branches[i].entries = NULL;
            nav->branches[i].capacity = 0;
        }
    }
    nav->branch_count = (size_t)branch_count;
    nav->current = (size_t)current;

    /*
     * **整体生效或整体不生效**。解析一半就返回错误的话,前面那几层已经挂上去
     * 了 —— 断电恢复拿到的正是半截文件,那样就成了"幽灵首页"。
     */
    int status = SHREWD_LV_VIEW_ERR_OK;
    for (uint32_t i = 0; i < branch_count; ++i) {
        status = stack_snapshot_get(nav, &nav->branches[i], nav->host, &in, &left);
        if (SHREWD_LV_VIEW_ERR_OK != status) {
            break;
        }
    }
    if (SHREWD_LV_VIEW_ERR_OK == status) {
        status = stack_snapshot_get(nav, &nav->modal, nav->modal_host, &in, &left);
    }
    if (SHREWD_LV_VIEW_ERR_OK != status) {
        /* 回滚成空栈:宁可"从头开始",也不要一个半截的幽灵栈。 */
        for (size_t i = 0; i < nav->branch_count; ++i) {
            stack_clear(&nav->branches[i], 0);
        }
        stack_clear(&nav->modal, 0);
        nav_publish(nav);
        return status;
    }
    /* 只激活当前栈的栈顶:其余是描述,回退到它们时才建 widget(§6.5)。 */
    shrewd_lv_view_nav_entry_t *top = stack_top(nav_active(nav));
    int top_status
        = (NULL != top) ? entry_activate(nav, nav_active_host(nav), top, 0) : SHREWD_LV_VIEW_ERR_OK;
    /*
     * 恢复完要**发布一次** —— 别的操作都发,漏了它,壳的标题与 tab 高亮就停在
     * 恢复前的值(§15)。
     *
     * **而且必须在 entry_activate 之后**:发布里带 `nav_focus_sync`,而活动层的
     * 焦点组是 `entry_activate` 建的 —— 发早了就把 indev 挂到一个空组上,之后
     * 按键导航一步都走不动(实测:demo 的自检咬出来的)。
     */
    nav_publish(nav);
    return top_status;
}

/* --- 诊断:把导航状态打出来(design.md §15)------------------------- */

void shrewd_lv_view_nav_dump(const shrewd_lv_view_nav_t *nav,
                             shrewd_lv_view_trace_fn out,
                             void *ctx) {
    char line[160];
    if ((NULL == nav) || (NULL == out)) {
        return;
    }
    (void)snprintf(line,
                   sizeof(line),
                   "nav: current=%zu/%zu branches, limit=%zu, modal=%zu",
                   nav->current,
                   nav->branch_count,
                   nav->limit,
                   nav->modal.count);
    out(ctx, line);
    for (size_t b = 0; b < nav->branch_count; ++b) {
        const shrewd_lv_view_nav_stack_t *st = &nav->branches[b];
        (void)snprintf(line,
                       sizeof(line),
                       "  branch %zu%s depth=%zu",
                       b,
                       (b == nav->current) ? " <=" : "   ",
                       st->count);
        out(ctx, line);
        for (size_t i = 0; i < st->count; ++i) {
            const shrewd_lv_view_nav_entry_t *e = &st->entries[i];
            (void)snprintf(
                line,
                sizeof(line),
                "    [%zu] %-18s seq=%u built=%d%s",
                i,
                ((NULL != e->page) && (NULL != e->page->desc) && (NULL != e->page->desc->name))
                    ? e->page->desc->name
                    : "?",
                (unsigned)e->seq,
                e->built,
                (i + 1 == st->count) ? "  <- top" : "");
            out(ctx, line);
        }
    }
    (void)snprintf(line, sizeof(line), "  modal      depth=%zu", nav->modal.count);
    out(ctx, line);
    for (size_t i = 0; i < nav->modal.count; ++i) {
        const shrewd_lv_view_nav_entry_t *e = &nav->modal.entries[i];
        (void)snprintf(
            line,
            sizeof(line),
            "    [%zu] %-18s seq=%u built=%d%s",
            i,
            ((NULL != e->page) && (NULL != e->page->desc) && (NULL != e->page->desc->name))
                ? e->page->desc->name
                : "?",
            (unsigned)e->seq,
            e->built,
            (i + 1 == nav->modal.count) ? "  <- top" : "");
        out(ctx, line);
    }
}
