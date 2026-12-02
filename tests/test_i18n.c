/**
 * @file test_i18n.c
 * @brief 界面文案多语言的单测。
 *
 * 多语言的本质是**语言也是状态、文案是它的派生**。这里验五件事:
 *
 *   1. 查表:每种语言取到自己那条;
 *   2. 绑定:label 显示当前语言的文案;
 *   3. **换语言一次,所有标签一起换** —— 不遍历 widget;
 *   4. 按语言名换;找不到名字报 NOT_FOUND;
 *   5. 越界一律给 `""` —— **调用方不该看到空指针**;
 *   6. 绑定随 widget 自清,`ctx` 一起还掉。
 */
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "lvgl_fixture.h"
#include "shrewd-lv-view/view.h"

enum { KEY_TITLE = 0, KEY_BACK = 1, KEY_COUNT = 2 };

static const char *const g_languages[] = {"zh", "en"};
static const char *const g_keys[] = {"title", "back"};
static const char *const g_table[] = {
    /* zh */ "设备",
    "返回",
    /* en */ "Devices",
    "Back",
};

/* --- 1. 查表 ---------------------------------------------------------- */

static void test_lookup(void) {
    shrewd_lv_view_i18n_t dict;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_i18n_init(&dict, g_languages, 2, g_keys, KEY_COUNT, g_table, 0),
          "init");
    check_eq_str(shrewd_lv_view_i18n_text(&dict, KEY_TITLE, 0), "设备", "zh/title");
    check_eq_str(shrewd_lv_view_i18n_text(&dict, KEY_TITLE, 1), "Devices", "en/title");
    check_eq_str(shrewd_lv_view_i18n_text(&dict, KEY_BACK, UINT32_MAX), "返回", "当前语言");

    check_eq_u32(shrewd_lv_view_i18n_language(&dict), 0, "初始语言 0");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_i18n_set_language(&dict, 1), "set_language");
    check_eq_u32(shrewd_lv_view_i18n_language(&dict), 1, "语言跟上");
    check_eq_str(shrewd_lv_view_i18n_text(&dict, KEY_BACK, UINT32_MAX), "Back", "取当前语言");

    /* 越界给空串,不是空指针。 */
    check_eq_str(shrewd_lv_view_i18n_text(&dict, KEY_COUNT, 0), "", "键越界");
    check_eq_str(shrewd_lv_view_i18n_text(&dict, KEY_TITLE, 9), "", "语言越界");
    check_eq_str(shrewd_lv_view_i18n_text(&dict, KEY_TITLE, 2), "", "语言越界(等于上界)");

    check(SHREWD_LV_VIEW_ERR_ARG_INVALID == shrewd_lv_view_i18n_set_language(&dict, 2),
          "set_language 越界拒");
    /* languages / keys 是诊断用的,可以不给。 */
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_i18n_init(&dict, NULL, 2, NULL, KEY_COUNT, g_table, 0),
          "languages/keys 可为 NULL");
    check(SHREWD_LV_VIEW_ERR_ARG_INVALID
              == shrewd_lv_view_i18n_init(&dict, NULL, 2, NULL, KEY_COUNT, g_table, 2),
          "初始语言越界拒");

    printf("  1. 查表 ok\n");
}

/* --- 2/3. 绑定 + 换语言一次全换 --------------------------------------- */

static void test_bindings_follow_language(void) {
    shrewd_lv_view_i18n_t dict;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_i18n_init(&dict, g_languages, 2, g_keys, KEY_COUNT, g_table, 0),
          "init");

    lv_obj_t *a = lv_label_create(lv_screen_active());
    lv_obj_t *b = lv_label_create(lv_screen_active());
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_bind_label_key(a, &dict, KEY_TITLE), "bind a");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_bind_label_key(b, &dict, KEY_BACK), "bind b");

    check_eq_str(lv_label_get_text(a), "设备", "a 显示 zh");
    check_eq_str(lv_label_get_text(b), "返回", "b 显示 zh");

    /* 一次 ref_set,两个标签一起换 —— 不遍历 widget。 */
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_i18n_set_language(&dict, 1), "换 en");
    check_eq_str(lv_label_get_text(a), "Devices", "a 跟到 en");
    check_eq_str(lv_label_get_text(b), "Back", "b 跟到 en");

    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_i18n_set_language(&dict, 0), "换回 zh");
    check_eq_str(lv_label_get_text(a), "设备", "a 跟回 zh");
    check_eq_str(lv_label_get_text(b), "返回", "b 跟回 zh");

    /* 越界的 key / NULL label / NULL dict 都拒。 */
    check(SHREWD_LV_VIEW_ERR_ARG_INVALID == shrewd_lv_view_bind_label_key(a, &dict, KEY_COUNT),
          "key 越界拒");
    check(SHREWD_LV_VIEW_ERR_ARG_INVALID == shrewd_lv_view_bind_label_key(NULL, &dict, 0),
          "NULL label 拒");
    check(SHREWD_LV_VIEW_ERR_ARG_INVALID == shrewd_lv_view_bind_label_key(a, NULL, 0),
          "NULL dict 拒");

    printf("  2. 绑定 + 换语言一次全换 ok\n");
}

/* --- 4. 按语言名换 ---------------------------------------------------- */

static void test_set_by_name(void) {
    shrewd_lv_view_i18n_t dict;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_i18n_init(&dict, g_languages, 2, g_keys, KEY_COUNT, g_table, 0),
          "init");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_i18n_set_language_by_name(&dict, "en"), "按名换");
    check_eq_u32(shrewd_lv_view_i18n_language(&dict), 1, "换到 en");
    check(SHREWD_LV_VIEW_ERR_NOT_FOUND == shrewd_lv_view_i18n_set_language_by_name(&dict, "fr"),
          "没有的语言报 NOT_FOUND");
    check(SHREWD_LV_VIEW_ERR_ARG_INVALID == shrewd_lv_view_i18n_set_language_by_name(&dict, NULL),
          "NULL 名拒");
    printf("  3. 按语言名换 ok\n");
}

/* --- 5. 绑定随 widget 自清 -------------------------------------------- */

static void test_bindings_clean_up(void) {
    shrewd_lv_view_i18n_t dict;
    check(SHREWD_LV_VIEW_ERR_OK
              == shrewd_lv_view_i18n_init(&dict, g_languages, 2, g_keys, KEY_COUNT, g_table, 0),
          "init");

    size_t before = shrewd_lv_view_bind_count();
    lv_obj_t *label = lv_label_create(lv_screen_active());
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_bind_label_key(label, &dict, KEY_TITLE), "bind");
    check_eq_u32((uint32_t)(shrewd_lv_view_bind_count() - before), 1, "多了一条绑定");

    /* 删 widget,绑定和它的 ctx 一起还掉(§3:别手动解绑)。 */
    lv_obj_delete(label);
    check_eq_u32((uint32_t)(shrewd_lv_view_bind_count() - before), 0, "绑定随 widget 走了");

    /* 删了之后再换语言不该踩到已经释放的 ctx。 */
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_i18n_set_language(&dict, 1), "换语言不踩野指针");
    check(SHREWD_LV_VIEW_ERR_OK == shrewd_lv_view_i18n_set_language(&dict, 0), "再换回来");
    printf("  4. 绑定随 widget 自清 ok\n");
}

int main(void) {
    lvgl_fixture_init();
    test_lookup();
    test_bindings_follow_language();
    test_set_by_name();
    test_bindings_clean_up();
    return test_done("test_i18n");
}
