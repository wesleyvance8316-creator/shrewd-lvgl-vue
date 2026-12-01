/**
 * @file test_deps.c
 * @brief Dependency wiring: the packages shrewd-lv-view imports through
 *        find_package really are there - the headers compile against the
 *        installed layout and the symbols link. One smoke assertion per
 *        dependency.
 *
 * This is a build-system test, not a behavioural one, so it reaches past
 * the view.h facade on purpose: what it checks is that the imported
 * targets carry usable include paths and archives at all. Milestone 2
 * exercises the bindings themselves.
 */

#include <stdint.h>
#include <stdio.h>

#include "check.h"

/* "lvgl/lvgl.h", not "lvgl.h": only this spelling resolves both against
 * the installed package (include/lvgl/lvgl.h) and against an in-tree lvgl.
 * The bare "lvgl.h" is a source-tree shim that never gets installed. */
#include "lvgl/lvgl.h"
#include "shrewd-basic/reflect/react.h"

int main(void) {
    check_eq_i32(lv_version_major(), 9, "lvgl major version");

    int32_t storage = 0;
    shrewd_basic_reflect_ref_t ref;
    check_eq_i32(shrewd_basic_reflect_ref_init(&ref, &storage, sizeof(storage)),
                 SHREWD_BASIC_ERR_OK,
                 "ref_init");

    int32_t next = 42;
    check_eq_i32(
        shrewd_basic_reflect_ref_set(&ref, &next, sizeof(next)), SHREWD_BASIC_ERR_OK, "ref_set");
    check_eq_i32(*(const int32_t *)shrewd_basic_reflect_ref_get(&ref), 42, "ref round-trip");

    return test_done("test_deps");
}
