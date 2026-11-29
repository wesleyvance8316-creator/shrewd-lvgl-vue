/**
 * @file persist.h
 * @brief 导航快照的持久化样例(design.md §8.6)。
 *
 * 框架**只产出有效快照**(`nav_save` / `nav_restore`),存到哪归使用者。
 * 这里给一份能照抄的实现:文件。**板子上把这两个函数里的读写换成 flash 一个
 * 扇区,别的地方一行不用改** —— 快照本身就是一段有魔数的字节。
 *
 * 快照里只有 `name` + 参数,所以**要恢复的页面必须先登记**
 * (`shrewd_lv_view_nav_register`),否则 restore 找不到实例。
 */
#ifndef DEMO_PERSIST_H
#define DEMO_PERSIST_H

#include "shrewd-lv-view/view.h"

/** 存:整个导航栈(分支 + 模态)写进 @p path。 */
int demo_persist_save(const shrewd_lv_view_nav_t *nav, const char *path);

/**
 * 读:把 @p path 里的快照恢复进 @p nav。
 * 文件不存在 → `SHREWD_LV_VIEW_ERR_NOT_FOUND`(第一次跑,不是错误);
 * 快照坏了   → `SHREWD_LV_VIEW_ERR_ARG_INVALID`,**不会拿半截数据去恢复**。
 */
int demo_persist_restore(shrewd_lv_view_nav_t *nav, const char *path);

/** 删掉状态文件(下次从头开始)。 */
void demo_persist_clear(const char *path);

#endif /* DEMO_PERSIST_H */
