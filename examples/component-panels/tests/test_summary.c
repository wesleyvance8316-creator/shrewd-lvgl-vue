/**
 * @file test_summary.c
 * @brief 跨包组合的单测(design.md §7.7)。
 *
 * 验三件事:两个库的产物**嵌在一起还能用**、**ref 越过包边界照样 v-model**、
 * **槽越过包边界照样调用**。
 */
#include <stdio.h>
#include <string.h>

#include "demo/gauge.h"
#include "panel/summary.h"

static int g_fail;

static void check(int ok, const char *what) {
    if (!ok) {
        printf("  FAIL %s\n", what);
        g_fail += 1;
    }
}

/* --- 最小 LVGL 起法(本包自带,不外借夹具)-------------------------- */

static void flush_noop(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    (void)area;
    (void)px_map;
    lv_display_flush_ready(disp);
}

static uint32_t tick_next(void) {
    static uint32_t n;
    n += 1;
    return n;
}

static void ui_init(void) {
    lv_init();
    lv_tick_set_cb(tick_next);
    lv_display_t *disp = lv_display_create(480, 320);
    static lv_color_t buf[480 * 8];
    lv_display_set_buffers(disp, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_noop);
}

/* --- 用例 ------------------------------------------------------------ */

static int g_slot_calls;

static void build_footer(lv_obj_t *slot, void *ctx) {
    (void)ctx;
    g_slot_calls += 1;
    lv_obj_t *label = lv_label_create(slot);
    lv_label_set_text(label, "footer");
}

static void test_composition(void) {
    printf("test_composition\n");
    int32_t level = 10;
    shrewd_basic_reflect_ref_t ref;
    check(SHREWD_BASIC_ERR_OK == shrewd_basic_reflect_ref_init(&ref, &level, sizeof(level)),
          "ref_init");

    panel_summary_t panel;
    g_slot_calls = 0;
    check(SHREWD_LV_VIEW_ERR_OK
              == panel_summary_create(
                  &panel, lv_screen_active(), "summary", &ref, build_footer, NULL),
          "create across packages");
    check(NULL != panel.root, "root");
    check(NULL != panel.card.root, "the other library's fragment is embedded");

    /* ref 越过包边界:两个库的产物都跟着变。
       卡片给的是 `level_ref` 时绑的就是这个外部 ref(§7.4 v-model),
       所以看它的 slider,不是它自己的 level_val。 */
    lv_obj_t *card_slider = lv_obj_get_child(panel.card.root, 1);
    check(10 == demo_gauge_get_value(panel.gauge), "the other library's widget reads the ref");
    check(10 == lv_slider_get_value(card_slider), "the other library's fragment reads the ref");

    level = 77;
    check(SHREWD_BASIC_ERR_OK == shrewd_basic_reflect_ref_set(&ref, &level, sizeof(level)),
          "ref_set");
    check(77 == demo_gauge_get_value(panel.gauge), "widget follows across packages");
    check(77 == lv_slider_get_value(card_slider), "fragment follows across packages");

    /* 槽越过包边界:面板转发给 card 的 footer。 */
    check(1 == g_slot_calls, "the forwarded slot was called once");

    panel_summary_dispose(&panel);
    check(NULL == panel.root, "dispose cleared the root");
}

int main(void) {
    ui_init();
    test_composition();
    if (0 == g_fail) {
        printf("test_summary: ok\n");
        return 0;
    }
    printf("test_summary: FAILED (%d)\n", g_fail);
    return 1;
}
