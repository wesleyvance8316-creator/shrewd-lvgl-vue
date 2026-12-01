/**
 * @file test_smoke.c
 * @brief Skeleton smoke: the facade compiles and reports a version.
 */

#include "check.h"

#include "check.h"
#include <string.h>

#include "shrewd-lv-view/view.h"

int main(void) {
    check_eq_str(shrewd_lv_view_version(),
                 SHREWD_LV_VIEW_VERSION_STRING,
                 "version matches the header macro");
    /* 与 CMake 的 PROJECT_VERSION 对拍:漂了就是忘了改另一处。 */
    check_eq_str(shrewd_lv_view_version(),
                 SHREWD_LV_VIEW_CMAKE_VERSION,
                 "version matches CMake PROJECT_VERSION");
    return test_done("test_smoke");
}
