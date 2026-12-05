/**
 * @file main.c
 * @brief 可交互 demo:壳 + 三个 tab + 虚拟化列表 + 守卫 + 跨线程数据。
 *
 * 跑起来是**一个 SDL 窗口**,鼠标当触摸:
 *   - 底栏点 tab 切分支(高亮自动跟 `nav->current_branch`);
 *   - 设备列表点一行 → 详情(gauge 是第三方控件、slider 是 v-model);
 *   - 改了滑块再按"返回" → **守卫吃掉第一次请求**,再按一次才走;
 *   - 电量由后台线程持续推上来,列表里的数字自己跳。
 *
 * 用法:
 *     demo [--ticks N] [--state FILE] [--visit ID] [--branch N] [--shot FILE]
 *
 *   --ticks N     跑 N 帧后自己退(无头/CI 用;省略则跑到关窗)
 *   --state FILE  退出时存导航栈、启动时恢复 —— 断电后接着走(§8.6)
 *   --visit ID    深链:直接落到某台设备的详情页
 *   --branch N    落到某个分支(0=设备 / 1=设置),截帧/诊断用
 *   --shot FILE   退出前截一帧(P6 PPM),看版面用
 *   --keys N      无头合成 N 次「下一个控件」,截帧上看得见焦点框走到了哪
 *   --lang NAME   起手就换语言(zh / en)—— 截两种语言的帧用
 *   --enter N     走完 --keys 之后再合成 N 次「确认」—— 验焦点上的那个能按动
 *   --transition K 过渡动画:slide(默认)/ fade / none
 *   --seed N      数据序列的种子:同一个 N 就是同一串(截帧/CI 要复现就靠它)
 *
 * 框架不持有主循环(design.md §9.2)—— 也不持有窗口,显示/输入接入在
 * `platform/sdl_port.c`,那正是接自己板子时要写的那层。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "demo/gauge.h"
#include "demo/theme.h"
#include "devices.h"
#include "font/demo_cjk_font.gen.h"
#include "persist.h"
#include "platform/sdl_port.h"
#include "views.h"

#define DEMO_W 480
#define DEMO_H 320

static demo_home_page_t g_home;
static demo_detail_page_t g_detail;
static demo_settings_page_t g_settings;

static void demo_trace(void *ctx, const char *line) {
    (void)ctx;
    printf("%s\n", line);
}

/**
 * 守卫(§8.5):离开"改过但没保存"的详情页时,**吃掉第一次请求**。
 * 这就是 `GUARD_CONSUME` 的用法 —— 请求被处理了,但没真的走。
 */
static shrewd_lv_view_guard_result_t demo_guard(void *ctx, shrewd_lv_view_nav_request_t *req) {
    demo_detail_page_t *d = (demo_detail_page_t *)ctx;
    if ((0 == demo_detail_is_dirty(d)) || (req->from != d->base.desc)) {
        return SHREWD_LV_VIEW_GUARD_ALLOW;
    }
    /* 消费掉这一次,并把"已看过提示"记成新的基准 —— 下次就放行。 */
    d->level_at_open = d->level_val;
    /* 提示的文案绑着 i18n,这里只负责**露出来** —— 文案跟语言走。 */
    if (NULL != d->hint) {
        lv_obj_set_hidden(d->hint, false);
    }
    printf("[guard] 吃掉请求:改动未保存,再按一次返回\n");
    return SHREWD_LV_VIEW_GUARD_CONSUME;
}

int main(int argc, char **argv) {
    long ticks = -1;
    const char *state_path = NULL;
    long visit_id = 0;
    long branch = -1;
    long keys = 0;
    const char *shot = NULL;
    const char *lang = NULL;
    const char *transition = NULL;
    long seed = 0;
    long enter = 0;
    for (int i = 1; i < argc; ++i) {
        if ((0 == strcmp(argv[i], "--ticks")) && (i + 1 < argc)) {
            ticks = strtol(argv[++i], NULL, 10);
        } else if ((0 == strcmp(argv[i], "--state")) && (i + 1 < argc)) {
            state_path = argv[++i]; /* 退出时存、启动时恢复 */
        } else if ((0 == strcmp(argv[i], "--visit")) && (i + 1 < argc)) {
            visit_id = strtol(argv[++i], NULL, 10); /* 深链:直接落到某台设备 */
        } else if ((0 == strcmp(argv[i], "--branch")) && (i + 1 < argc)) {
            branch = strtol(argv[++i], NULL, 10); /* 落到某个分支(0=设备 / 1=设置) */
        } else if ((0 == strcmp(argv[i], "--shot")) && (i + 1 < argc)) {
            shot = argv[++i]; /* 截一帧出来看(P6 PPM) */
        } else if ((0 == strcmp(argv[i], "--keys")) && (i + 1 < argc)) {
            keys = strtol(argv[++i], NULL, 10); /* 合成 N 次按键 */
        } else if ((0 == strcmp(argv[i], "--lang")) && (i + 1 < argc)) {
            lang = argv[++i]; /* 起手就换语言 */
        } else if ((0 == strcmp(argv[i], "--enter")) && (i + 1 < argc)) {
            enter = strtol(argv[++i], NULL, 10); /* 合成 N 次确认 */
        } else if ((0 == strcmp(argv[i], "--transition")) && (i + 1 < argc)) {
            transition = argv[++i]; /* slide / fade / none */
        } else if ((0 == strcmp(argv[i], "--seed")) && (i + 1 < argc)) {
            seed = strtol(argv[++i], NULL, 10); /* 数据序列的种子 */
        }
    }

    /* LVGL 先起来,再建 display —— 反过来会在 lv_display_create 里空指针崩。 */
    /* 无缓冲:诊断输出要在崩溃/退出前看得见。 */
    (void)setvbuf(stdout, NULL, _IONBF, 0);

    lv_init();

    sdl_port_t port;
    if (0 != sdl_port_init(&port, DEMO_W, DEMO_H, "shrewd-lv-view demo")) {
        fprintf(stderr, "SDL 起不来(无显示环境可设 SDL_VIDEODRIVER=dummy)\n");
        return 1;
    }

    /*
     * **中文字体** —— LVGL 自带的 Montserrat 只有拉丁字形,中文一律渲染成
     * 方块。把默认主题按我们的字体重建一遍,再让组件库的主题叠上去。
     *
     * 字体是**应用**的决定,不进组件库:换个应用可能要别的字、别的字号。
     * 字体本身是子集(`tools/build-font.sh` 生成),别把整套中日韩塞进来。
     *
     * 配色:按钮默认态是 `color_primary`、选中态是 `color_secondary`
     * (lv_theme_default 里写死的关系),所以两者要**同色系拉开深浅** ——
     * 拿灰色当 secondary 会让"当前 tab"看着像没选中。
     */
    (void)lv_theme_default_init(port.display,
                                lv_palette_main(LV_PALETTE_BLUE),
                                lv_palette_darken(LV_PALETTE_BLUE, 2),
                                false,
                                &demo_cjk_font);

    /* 文案表要**先装** —— 后面的 tab / 页面标签都往它上面绑。 */
    if (SHREWD_LV_VIEW_ERR_OK != demo_text_init()) {
        printf("demo: FAILED demo_text_init\n");
        return 1;
    }
    if ((NULL != lang)
        && (SHREWD_LV_VIEW_ERR_OK != shrewd_lv_view_i18n_set_language_by_name(&demo_i18n, lang))) {
        printf("demo: FAILED language %s\n", lang);
        return 1;
    }

    /* 组件库的主题:控件走 LVGL 主题,片段用同一份 token(§7.6)。 */
    if (SHREWD_LV_VIEW_ERR_OK != demo_theme_init(port.display, NULL)) {
        printf("demo: FAILED demo_theme_init\n");
        return 1;
    }

    shrewd_lv_view_app_t app;
    if (SHREWD_LV_VIEW_ERR_OK != shrewd_lv_view_app_init(&app, port.display)) {
        printf("demo: FAILED app_init\n");
        return 1;
    }

    /* 壳:标题栏 + 底栏 + 内容区。标题与 tab 高亮都是导航状态的绑定。 */
    static shrewd_lv_view_shell_t shell;
    if (SHREWD_LV_VIEW_ERR_OK
        != shrewd_lv_view_shell_create(&shell, port.display, &app.nav, 32, 32)) {
        printf("demo: FAILED shell_create\n");
        return 1;
    }
    /* tab 文案走 i18n:换语言自动跟,不用手动改。 */
    if ((SHREWD_LV_VIEW_ERR_OK
         != shrewd_lv_view_shell_add_tab_key(&shell, &demo_i18n, DEMO_TEXT_TAB_DEVICES))
        || (SHREWD_LV_VIEW_ERR_OK
            != shrewd_lv_view_shell_add_tab_key(&shell, &demo_i18n, DEMO_TEXT_TAB_SETTINGS))) {
        printf("demo: FAILED shell_add_tab_key\n");
        return 1;
    }

    /* 按键导航:把 indev 交给导航 —— 焦点跟着页面走,不用手动同步。
       (tab 已经被 shell 自己登记成常驻控件,一直能被选中。) */
    if (SHREWD_LV_VIEW_ERR_OK != shrewd_lv_view_focus_register(&app.nav, port.keypad)) {
        printf("demo: FAILED focus_register\n");
        return 1;
    }

    /*
     * **过场动画** —— 默认开(slide 200ms),因为 demo 就是拿来看的。
     * 真板上内存/CPU 紧就 `--transition none`,或者给短一点。
     * 导航状态**立刻**变,动画只管画面 —— 守卫、释放策略、焦点都不认识动画。
     */
    {
        shrewd_lv_view_transition_t kind = SHREWD_LV_VIEW_TRANSITION_SLIDE;
        if (NULL == transition) {
            /* 默认 */
        } else if (0 == strcmp(transition, "fade")) {
            kind = SHREWD_LV_VIEW_TRANSITION_FADE;
        } else if (0 == strcmp(transition, "none")) {
            kind = SHREWD_LV_VIEW_TRANSITION_NONE;
        } else if (0 != strcmp(transition, "slide")) {
            printf("demo: FAILED transition %s\n", transition);
            return 1;
        }
        shrewd_lv_view_nav_set_transition(&app.nav, kind, 200);
    }

    demo_devices_init();

    /*
     * **数据总线 = 数据中心**。设备数据住这儿,采集线程写它、GUI 订它 ——
     * 采集方不需要认识 ref,GUI 也不持有副本。
     */
    shrewd_basic_dbus_t *g_bus = NULL;
    shrewd_basic_dbus_options_t bus_opts;
    (void)memset(&bus_opts, 0, sizeof(bus_opts));
    bus_opts.sync_notify = 0; /* 通知走分发线程 —— 真实形态 */
    if (SHREWD_BASIC_ERR_OK != shrewd_basic_dbus_create(&bus_opts, &g_bus)) {
        printf("demo: FAILED dbus_create\n");
        return 1;
    }
    if (SHREWD_LV_VIEW_ERR_OK != demo_devices_mount(g_bus)) {
        printf("demo: FAILED devices_mount\n");
        return 1;
    }
    if (SHREWD_LV_VIEW_ERR_OK != demo_devices_watch(&app, g_bus)) {
        printf("demo: FAILED devices_watch\n");
        return 1;
    }
    demo_home_init(&g_home, &app.nav, &g_detail.base);
    demo_detail_init(&g_detail, &app.nav);
    demo_settings_init(&g_settings, &app.nav);
    shrewd_lv_view_nav_set_guard(&app.nav, demo_guard, &g_detail);

    /* 跨线程:采集线程只 post,UI 线程在 app_step 里 drain。 */
    shrewd_lv_view_bridge_t bridge;
    if (SHREWD_LV_VIEW_ERR_OK != shrewd_lv_view_bridge_init(&bridge)) {
        return 1;
    }
    shrewd_lv_view_app_set_bridge(&app, &bridge);
    (void)demo_feed_start(g_bus, (uint32_t)seed);

    /*
     * **恢复要按 name 找回实例**,所以先把所有可恢复的页面登记一遍
     * (push 也会顺带登记,但恢复前还没 push 过)。
     */
    (void)shrewd_lv_view_nav_register(&app.nav, &g_home.base);
    (void)shrewd_lv_view_nav_register(&app.nav, &g_detail.base);
    (void)shrewd_lv_view_nav_register(&app.nav, &g_settings.base);

    int restored = 0;
    if (NULL != state_path) {
        int st = demo_persist_restore(&app.nav, state_path);
        if (SHREWD_LV_VIEW_ERR_OK == st) {
            restored = 1;
            printf("[persist] restored from %s\n", state_path);
        } else if (SHREWD_LV_VIEW_ERR_NOT_FOUND == st) {
            printf("[persist] no state file, starting fresh\n");
        } else {
            printf("[persist] state file unusable (%d), starting fresh\n", st);
            demo_persist_clear(state_path);
        }
    }

    if (0 == restored) {
        /* 两个分支各持独立栈(§6.9)。 */
        if (SHREWD_LV_VIEW_ERR_OK != shrewd_lv_view_nav_switch_branch(&app.nav, 1)) {
            return 1;
        }
        if (SHREWD_LV_VIEW_ERR_OK != shrewd_lv_view_nav_push(&app.nav, &g_settings.base, NULL)) {
            return 1;
        }
        if (SHREWD_LV_VIEW_ERR_OK != shrewd_lv_view_nav_switch_branch(&app.nav, 0)) {
            return 1;
        }
        if (SHREWD_LV_VIEW_ERR_OK != shrewd_lv_view_app_mount(&app, &g_home.base, NULL)) {
            return 1;
        }
    }

    /*
     * **自检 1:列表真的建出来了** —— CI 只看退出码,坏掉的界面照样 `exit 0`。
     * 只在 **home 还是活动页** 时验:home 是 `DESTROY_ON_EXIT`,被盖住树就拆了,
     * 那时数它等于数一个已销毁的容器。虚拟化只物化可视窗口,所以验"有没有行"。
     */
    if (NULL != g_home.base.root) {
        if ((NULL == g_home.list) || (0 == lv_obj_get_child_count(g_home.list))) {
            printf("demo: FAILED device list is empty\n");
            return 1;
        }
    }

    /* 深链:直接落到某台设备 —— 也用来制造"值得存下来"的栈。 */
    if (0 < visit_id) {
        int32_t id = (int32_t)visit_id;
        if (SHREWD_LV_VIEW_ERR_OK != shrewd_lv_view_nav_switch_branch(&app.nav, 0)) {
            return 1;
        }
        if (SHREWD_LV_VIEW_ERR_OK != shrewd_lv_view_nav_push(&app.nav, &g_detail.base, &id)) {
            return 1;
        }
    }

    /* 落到某个分支:诊断/截帧用,省得手点到底栏。 */
    if (0 <= branch) {
        if (SHREWD_LV_VIEW_ERR_OK != shrewd_lv_view_nav_switch_branch(&app.nav, (size_t)branch)) {
            printf("demo: FAILED branch %ld\n", branch);
            return 1;
        }
    }

    /*
     * **自检 3:焦点真接上了** —— 组是空的、或按键设备没挂在活动组上,都说明
     * 少了 `lv_group_add_obj` 或 `focus_register`,而界面看着可能还挺正常。
     */
    {
        lv_group_t *grp = shrewd_lv_view_nav_focus(&app.nav);
        if ((NULL == grp) || (0 == lv_group_get_obj_count(grp))) {
            printf("demo: FAILED focus group is empty\n");
            return 1;
        }
        if (lv_indev_get_group(port.keypad) != grp) {
            printf("demo: FAILED keypad is not on the active group\n");
            return 1;
        }
        printf("[focus] group objects = %u\n", (unsigned)lv_group_get_obj_count(grp));
    }

    long n = 0;
    while (0 == sdl_port_wants_quit(&port)) {
        /* 合成按键:一帧一次,和真按一样走 SDL 事件 → indev → 组。 */
        if (0 < keys) {
            sdl_port_tap(&port, LV_KEY_NEXT); /* 下一个控件 */
            keys -= 1;
        } else if (0 < enter) {
            sdl_port_tap(&port, LV_KEY_ENTER); /* 按一下焦点上的那个 */
            enter -= 1;
        }
        sdl_port_poll(&port);
        (void)shrewd_lv_view_app_step(&app);
        n += 1;
        if ((0 <= ticks) && (ticks <= n)) {
            break;
        }
        sdl_port_delay(16); /* 约 60fps */
    }

    /* 诊断:按键走完了,焦点落在第几个控件上(截帧上不一定看得见)。 */
    {
        lv_group_t *g = shrewd_lv_view_nav_focus(&app.nav);
        lv_obj_t *f = (NULL != g) ? lv_group_get_focused(g) : NULL;
        int idx = -1;
        if (NULL != g) {
            uint32_t n = lv_group_get_obj_count(g);
            for (uint32_t i = 0; i < n; ++i) {
                if (lv_group_get_obj_by_index(g, i) == f) {
                    idx = (int)i;
                }
            }
        }
        printf("[focus] final focused index = %d\n", idx);
    }

    /* 截帧:诊断用 —— 跑了 N 帧之后的画面。 */
    if (NULL != shot) {
        if (0 != sdl_port_shot(&port, shot)) {
            printf("demo: FAILED shot %s\n", shot);
            return 1;
        }
        printf("shot: %s (%ldx%ld)\n", shot, (long)DEMO_W, (long)DEMO_H);
    }

    /* 退出前把栈存下来 —— 断电 / 重启后从这里接着走(§8.6)。 */
    if (NULL != state_path) {
        int st = demo_persist_save(&app.nav, state_path);
        printf("[persist] %s (%d)\n", (SHREWD_LV_VIEW_ERR_OK == st) ? "saved" : "save failed", st);
    }

    /* 诊断:退出前把"现在在哪、还剩几个绑定"打出来。 */
    shrewd_lv_view_nav_dump(&app.nav, demo_trace, NULL);
    printf("[diag] live bindings = %zu\n", shrewd_lv_view_bind_count());

    /* 自检 2:栈没被清空 —— **在收尾之前**验,收尾会把 nav 清掉。 */
    if (0 == shrewd_lv_view_nav_depth(&app.nav)) {
        printf("demo: FAILED nav is empty\n");
        return 1;
    }

    demo_feed_stop();
    shrewd_lv_view_bridge_dispose(&bridge);
    shrewd_lv_view_nav_dispose(&app.nav);
    /* 壳的 widget 最后删:它绑着 nav 的 ref,顺序反过来会在
       重跑 nav_init 时丢订阅链(view.h 的约定)。 */
    lv_obj_delete(shell.root);
    sdl_port_dispose(&port);
    printf("demo: ok (%ld 帧)\n", n);
    return 0;
}
