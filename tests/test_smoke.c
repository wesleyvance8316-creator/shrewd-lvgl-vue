/**
 * @file test_smoke.c
 * @brief Skeleton smoke: the facade compiles and reports a version.
 */

#include <stdio.h>
#include <string.h>

#include "shrewd-lv-view/view.h"

int main(void) {
    if (0 != strcmp(shrewd_lv_view_version(), SHREWD_LV_VIEW_VERSION_STRING)) {
        printf("test_smoke: FAILED version\n");
        return 1;
    }
    /* 与 CMake 的 PROJECT_VERSION 对拍:漂了就是忘了改另一处。 */
    if (0 != strcmp(shrewd_lv_view_version(), SHREWD_LV_VIEW_CMAKE_VERSION)) {
        printf("test_smoke: FAILED version drift: header=%s cmake=%s\n",
               shrewd_lv_view_version(),
               SHREWD_LV_VIEW_CMAKE_VERSION);
        return 1;
    }
    printf("test_smoke: ok (%s)\n", shrewd_lv_view_version());
    return 0;
}
