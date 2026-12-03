# 架构设计:用 shrewd-basic 的底座,做成 C 里的 Vue

> **状态:提案,待评审。** 评审通过后动手,按 §8 的顺序一次做完。
> 这份取代 `design-ref-model.md` 里关于「数据中心」的部分 —— 那份把
> 数据中心当成应用的事,是错的(见 §0)。

---

## 0. 为什么要重来

前面几轮修修补补,把**同一个错误**修了三遍才看清:我让 `ref` 坐到了
**数据写入路径**上。后果是一连串重复:

| 我造的 | basic 里早就有 | 后果 |
|---|---|---|
| `ref` 的订阅链 + 通知 | **dbus 的订阅/通知** | 同一份数据两套通知机制 |
| `bridge` 的队列 + drain 批量 | **dbus 的异步分发 + 批量合并** | 批量语义造了两遍 |
| `device_store.h` | **dbus 就是数据中心** | 第三份数据中心 |
| `ref` 只有宽度、没有 type | **reflect** | 8 个格式 / 校验 / 打印全接不上 |

**根因是依赖方向反了**:总线是地基,GUI 是住户;我却要求地基先认识住户
(「要改数据请先拿一个 `ref *`」)。生产者凭什么要懂 GUI 的响应式机制?

这份设计把方向摆正,并把 `ref` 重新定位。

---

## 1. 底座盘点:shrewd-basic 给了什么

| 层 | 模块 | 能力 |
|---|---|---|
| 地基 | `platform` | 错误码段、分配器包装 |
| 容器 | `ds` | slist/dlist/queue/stack/btree/rbtree/trie/radix |
| 可观测 | `log` | 分级日志、按模块掩码 |
| **类型** | **`reflect`** | 编译期类型元数据:字段、kind、宽度、**校验、打印、比较、深拷贝** |
| 格式 | `json` `bin` `ini` `env` `csv` `toml` `msgpack` `cbor` | 8 种,**全部挂在 reflect 上**(struct ↔ 格式) |
| **数据** | **`dbus`** | 类型化数据总线:**钩子九宫格(动作×阶段)**、订阅/批量通知、**快照/落盘**、inproc + **shm 多进程** |

**形状**:reflect 是**类型底座**,8 个格式是它的**投影**,dbus 是**数据与通知**的底座。
合起来回答:数据住哪儿、长什么样、怎么变、怎么走。

**dbus 的执行模型**(实现事实,`docs/dbus-design.md` + `library/dbus/dbus.c`):

- `set`/`pre_set` **钩子**:**同步,跑在调用者线程**,顺序确定,锁外跑;
- **通知**:**异步**,队列 + **单一分发线程**,保序;
- 投递是**批量**:`recv` 每条一次、`recv_batch` **每批一次**,
  注释明写「high-frequency writers coalesce into a single callback」;
- 有公开 `shrewd_basic_dbus_drain(bus)`,可以自己泵;
- `options.sync_notify` 是**测试用**的内联派发。

---

## 2. 分层与职责

```
┌──────────────────── View ────────────────────┐
│  LVGL widget + bind_*(绑定胶水)               │  插值 / 事件 / v-model
├─────────────────── ViewModel ────────────────┤
│  ref(type) / effect / computed / watch       │  响应式 —— **只在 UI 线程**
│  片段·控件 = widget 树 + 状态 + 四阶段钩子     │  组件
│  nav / 页面 / 壳 / i18n                       │  应用骨架
├──────────────────── Model ───────────────────┤
│  dbus = 状态 + 通知 + 快照 + 持久化 + 多进程    │  **唯一数据中心与写入口**
│  reflect = 类型底座                            │
│  json/bin/... = 投影(配置、日志、导出)         │
└──────────────────────────────────────────────┘
```

**一句话**:**dbus 是 Model 的通信与存储;ref 是 ViewModel 的响应式;
bind 是 View 的胶水。** 三者各管一段,不重叠。

---

## 3. 数据流(三条,各走各的)

### 3.1 写入:任意模块 / 任意进程 → 总线

```c
shrewd_basic_dbus_set(bus, path, in, size, stamp);   /* 唯一写入口 */
```

**写入者不需要认识 ref、不需要认识 GUI。** 要校验/联动走钩子九宫格
(`pre_set`/`set`/`post_set` × 各阶段),那是**业务**的插口。

### 3.2 通知:总线 → GUI → UI 线程

```
任意进程写入
  └→ [pre_set…commit…post_set]
      └→ 入队 → 分发线程 → recv_batch(每批一次)
             └→ GUI 的订阅回调(分发线程上)
                    └─ **只做搬运**:丢给 UI 线程
                          └→ UI 线程:ref_set → effect → widget
```

**关键约束(不是全局铁律,是 GUI 订阅回调的规矩):**

> 订阅回调跑在**总线分发线程**,里面**只做搬运**;
> `lv_*` 与 effect **只在 UI 线程**跑。

### 3.3 UI 写回:v-model

```
LVGL indev → VALUE_CHANGED → binding read → ref_set(UI 线程内,同步)
```

同一条窄口。要广播给别的模块,由 ViewModel 决定是否再写回 dbus
(**默认不写回** —— UI 不是数据生产者)。

---

## 4. ref 的最终形态

**定位**:

> **ref = UI 侧的 ViewModel 单元** —— 装「widget 现在显示什么」,并记录
> 「谁在看」。**数据生产者看不见它。**

```c
struct shrewd_basic_reflect_ref {
    const shrewd_basic_reflect_type_t *type;  /* ← 就缺这个 */
    void *slot;
    void *subs;        /* UI 线程内的依赖边 */
    int  owned;        /* own:自己分配 / bind:借用 */
};
```

**两种持有方式**(语义不变,只是带上 type):

- `ref_bind(ref, type, slot)` —— 借用。**GUI 绑 dbus 节点就是用它**;
- `ref_own(ref, type)` —— 自己分配、`ref_dispose` 释放。UI 本地状态用它。

**读写只有一个入口**:

- `ref_set(ref, value)` —— **宽度从 type 来,不传 size**;写前**校验**;
  结构体按 type **深拷贝**;`char[]` 自动零填充;
- `ref_get(ref)` —— 读 + 登记依赖。

**逃生舱**:`ref_bind_raw(ref, slot, size)`(无 type,退回现在的行为)——
给「就是一坨字节」的场合。**例外,不是默认。**

### 4.1 变更粒度:**整块通知**

`ref_set` 通知**整块**的订阅者。细粒度靠**拆 ref**(每个字段一个 ref,
各绑各的存储)达成,**不靠箱子懂字段**。

**规矩:一个存储位置只属于一个 ref** —— 不许既绑整 struct、又绑它字段,
否则从字段写进去整块的订阅者听不到 = 静默不同步。

配套:`ref_batch_begin/commit`(攒一批写、一次通知)解「一次总线消息改多字段」。

### 4.2 为什么整块而不是按字段追踪

C 没有 Proxy:`ref_get` 交出裸指针,读者摸哪个字段**箱子看不见**。
字段级追踪必须改掉所有读写方式(`ref_get_field`)、把路径解析塞进热路径、
还要解决订阅/通知粒度对齐 —— 换来的收益,「拆 ref + batch」就能拿到。

**判据**:将来真出现「一个 struct 上绑上百个字段、改一个字段重跑上百个绑定」
的实测热点,再上字段订阅(在 `ref` 里挂字段掩码),**不改访问方式**。

---

## 5. Vue 词汇 ↔ 这套的对应

| Vue | 这里 |
|---|---|
| `pinia / store` | **dbus**(全局状态,谁都能读写) |
| `ref` / `reactive` | **ref(带 type)** |
| `computed` / `watch` | `computed` / `watch` |
| 模板里的 `{{ }}` | **`bind_*` 一条声明** |
| `v-model` | 双向绑定(widget ↔ ref) |
| **组件** | **片段 / 控件**:widget 树 + 状态 struct + 四阶段钩子 |
| `props` | 片段参数(带 reflect 描述) |
| `emits` | 声明式 emits |
| `setup()` | `create()` |
| 生命周期 | 四阶段(创建/激活/失活/销毁) |
| **跨组件通信** | **订 dbus**(不是 props 一层层传) |

**Vue 的味道来自四件事**:声明式、响应式、组件化、**单向数据流**。
前三件已有,第四件**正是我之前破坏的**,要立起来:

> **store(dbus) → ViewModel(ref) → View(widget)**;写回只走 v-model 那条窄口。

---

## 6. 要拆 / 要建 / 要改

### 拆

| | 为什么 |
|---|---|
| `examples/store/device_store.h` | 它又造了一份数据中心。真数据中心是 dbus |
| `bridge` 的批量语义 | 总线的 `recv_batch` 已经合并,桥只留搬运 |

### 改

| | 从 | 到 |
|---|---|---|
| `ref` | slot + size | **slot + type + subs + owned** |
| `ref_set` | `(ref, value, size)` | `(ref, value)`,**写前校验** |
| `bridge_post` | `(ref, value, size)` | **`(path, value, size)`** —— 调用方不需知道 ref |
| 铁律 | 「所有 `ref_set` 在 UI 线程」 | **「GUI 订阅回调只搬运;`lv_*` 与 effect 只在 UI 线程」** |
| `bridge_dbus_recv` | 单条 `recv` | **`recv_batch`** |

### 建

| | 干嘛 |
|---|---|
| `ref_set_str` / `ref_set_field`(可选) | 字符串零填充;字段便捷写 |
| `ref_batch_begin/commit` | 攒一批写、一次通知 |
| `ref_dump` / `ref_validate` | 用 reflect 的能力(白拿) |
| `path → ref` 映射 | GUI 侧的订阅登记(哪个 path 落到哪个 ref) |
| doxygen 门禁**跨仓** | `check-doxygen.py` 把 `../shrewd-basic/include` 纳入 |
| 文档-接口一致性检查 | 文档里的 `shrewd_*` 必须在头文件存在且签名一致 |

---

## 7. 明确**不做**

- **字段级订阅追踪**(§4.2 的判据没到);
- **codegen / X-macro**(`own` 已经把伴生缓冲干掉,剩下的够用);
- **校验原语进框架**(业务规则归钩子九宫格);
- **框架碰驱动**(只认 `lv_display_t` / `lv_indev_t`);
- **框架造第二套存储**(数据中心只有一个 = dbus)。

---

## 8. 迁移顺序(一次做完,再发版)

| # | 做什么 | 仓 |
|---|---|---|
| 1 | `ref` 带 `type`,`set` 去掉 size、加校验、深拷贝、零填充 | shrewd-basic |
| 2 | `ref_bind_raw` 逃生舱 + `ref_batch` | shrewd-basic |
| 3 | react/reflect 的 doxygen + 文档-接口一致性检查 | shrewd-basic |
| 4 | `bridge` 改 `post(path, value, size)`,批量交还 `recv_batch` | lvgl-vue |
| 5 | GUI 订阅:「path → ref」登记 + 搬运 | lvgl-vue |
| 6 | 拆 `device_store`;demo 的 `demo_devices[]` 改成绑 dbus | lvgl-vue |
| 7 | 「铁律」措辞改对(guide / design / 代码注释) | lvgl-vue |
| 8 | 迁移组件库 / form_wizard / 模板到新 ref | lvgl-vue |
| 9 | CHANGELOG「变更(影响消费者)」+ 发 0.3.0 | 两仓 |

**第 1 步是收敛性的**(ref 结构变了),之后不会再这么涨。

---

## 9. 要你拍板的四处

1. **`ref_bind` 要不要也带 type?** 我倾向**要**(`bind(ref, type, slot)`)——
   否则借用这条路享受不到校验/打印;`ref_bind_raw` 留给「一坨字节」。
2. **GUI 侧的「path → ref」映射放哪?** 我倾向**框架给一个薄的登记表**
   (`shrewd_lv_view_watch_path(path, ref)`),因为每个 GUI 都要写一遍;
   但表的内容(哪个 path 对哪个 ref)归应用。
3. **UI 写回要不要自动回写 dbus?** 我倾向**默认不写回** —— UI 不是数据生产者,
   要写回由 ViewModel 显式调 `dbus_set`(显式胜过隐式)。
4. **发版节奏**:第 1 步做完就发 0.3.0,还是等 1–8 全完再发?
   我倾向**等全完** —— 这次是收敛性重构,半截发出去会让人反复重编。
