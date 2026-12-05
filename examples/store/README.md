# 这里曾经有一份「数据中心参考实现」—— 是错的,已撤

`device_store.h` 造了一个按 id 索引的 ref 数组,说它是"数据中心"。
**那是重复劳动**:数据中心就是 **dbus**(`shrewd-basic` 里早就有),
它持有现值、能快照、能落盘、多进程共享、带钩子九宫格与订阅/通知。

造第二份的后果:同一份数据两套通知机制、两次写、还得靠人去同步。
这正是设计评审里被指出来的那句 ——「那我要 dbus 还有何意义」。

## 正确的形状

    任意模块/进程 ──dbus_set──▶ 总线(唯一数据中心与写入口)
                                    │ 通知
                              GUI 的订阅回调(分发线程)
                                    │ 只做搬运
                              UI 线程:ref_set → effect → widget

- **数据住 dbus**,写入者只认 `dbus_set`/`touch`/`publish` —— 不认识 ref;
- **GUI 是订阅者**,用 `shrewd_lv_view_watch`(`fn` 保证跑在 UI 线程);
- **ref 是 UI 侧的 ViewModel**,数据生产者看不见它。

见 `docs/design-architecture.md` §2–§3。
