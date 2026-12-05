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

### 3.3 UI 写回:v-model 是「请求」,不是「事实」

```
LVGL indev → VALUE_CHANGED
   ├─ binding read → ref_set(本地)     ← 乐观:手感要跟手
   └─ ViewModel 显式 dbus_set(请求)  ← 不是自动的,见 §4.3
         └→ 钩子(校验 / 钳位 / 拒绝)
              └→ 真正的值 → 通知 → GUI 订阅 → ref_set   ← **以这里为准**
```

**在嵌入式设备上,UI 的写是「请求」**:钩子九宫格里有校验、钳位、限速、
权限 —— 拖到 100 设备可能只肯到 30,有的写会被直接拒绝。

> **UI 显示的真值以「通知」回来的为准。**
> 自动写回 + 本地立即生效 = 显示一个没被确认的值(看到 100、设备停在 30)。

乐观更新是**可选模式**(有的界面不跟手,只等通知),不是默认。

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

- `ref_set(ref, value)` —— **宽度从 type 来,不传 size**;写前**校验**
  (`reflect_check` 走遍类型图的 `ops->check`,非法值不进数据);
  **深拷贝暂时做不了** —— 见下面「待 reflect 补的口子」;
- `ref_set_str(ref, text)` —— **写文本**的入口:拷到 NUL 为止、**零填充**到 ref
  宽度、超长截断。**对任何够宽的 ref 都成立,不看 type** —— reflect 的内置串
  (`string`/`string16`/`string32`)是**指针型**(size=8),定长字符数组要调用方
  自己声明,所以不该让 `ref_set` 去猜 kind;
- `ref_get(ref)` —— 读 + 登记依赖。

**逃生舱**:`ref_bind_raw(ref, slot, size)`(无 type,退回现在的行为)——
给「就是一坨字节」的场合。**例外,不是默认。**

**深拷贝进槽位:还差一个口子。** 已经补上的是 `ops->release(pointee)`
(**放掉它持有的一切、不动对象本身** —— `destroy` 去掉最后那一下),它让
"就地清空一个槽位"成为可能。

但**克隆写进已有内存**还缺 `ops->copy_into(dst, src)`:`copy` 只能克隆出
**新分配**的对象,而 ref 的槽位是定长缓冲,搬不进去(实测
`destroy 旧 + copy 新 + 搬根` → `free(): invalid pointer`)。

**在那之前立了一条安全规矩**:声明了 `ops->copy` 的类型(持有指针)
**不许浅拷贝** —— 共享指针之后两边各 release 一次就是双释放。`ref_set` 现在
**宁可拒**(`REFLECT_NOT_SUPPORTED`)。没 `ops->copy` 的类型 memcpy 就是完整
拷贝,安全。

### 4.1 变更粒度:**整块通知**

`ref_set` 通知**整块**的订阅者。细粒度靠**拆 ref**(每个字段一个 ref,
各绑各的存储)达成,**不靠箱子懂字段**。

**规矩:一个存储位置只属于一个 ref** —— 不许既绑整 struct、又绑它字段,
否则从字段写进去整块的订阅者听不到 = 静默不同步。

配套:`ref_batch_begin/commit`(攒一批写、一次通知)解「一次总线消息改多字段」。

### 4.3 「path → ref」映射归应用,框架只给 `watch`

映射**不是一对一**:一个 path 落到多个 ref、多个 path 聚合成一个 ref、
通配订阅一条通知落一堆、还有派生(`computed`)。**表一旦进框架,就得处理
一对多 / 通配 / 聚合 —— 那是长成一个小规则引擎。**

Vue 的答案是:**映射写在组件里**(`watch(store.x, v => this.y = v)`),
不是全局表。对应过来:

```c
/* 框架给的原语:订阅 + **保证 fn 跑在 UI 线程** */
int shrewd_lv_view_watch(bus, const char *pattern,
                         shrewd_lv_view_watch_fn fn, void *ctx);

/* 应用在 fn 里自由映射 —— 已经在 UI 线程 */
static int on_battery(void *ctx, const note_t *n) {
    ref_set(&g_vm.battery, n->value);
    return 0;
}
```

**原语归框架(`watch` + 线程搬运),映射归应用。** `{path, ref}` 表是应用
可以自己写的一层糖,不进 API —— 真实映射常常要过滤、聚合、钳位,那是代码的活。

**唯一必须框架兜住的**:`watch` 的回调**保证跑在 UI 线程**。每个 GUI 都会
写错这一点,而写错了是静默崩溃。

### 4.4 UI 不自动写回 dbus

| | 自动写回 | 显式 `dbus_set` |
|---|---|---|
| UI 是数据生产者? | **是**(错) | 否,是**请求方** |
| 守卫 / 钳位生效? | 绕不过去 | 自然生效 |
| UI 本地状态(草稿 / 滚动位置) | **被迫上总线** | 自己留着 |
| 回环防护 | **必须**(ref→dbus→notify→ref→…) | 天然没有 |

**回环那条尤其脏** —— 得靠标志位去重,而**总线已经有 `version`**:
显式写回时用它判重,比在 GUI 里加标志干净。

一句话:**UI 不是数据生产者,是请求方。** 写回由 ViewModel 显式发
`dbus_set`;真值以通知为准;乐观更新是可选模式,不是默认。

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
| `shrewd_lv_view_watch` | 订阅 + **保证回调在 UI 线程**;映射归应用写 |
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

## 9. 已定的决策

| # | 决定 |
|---|---|
| 1 | `ref_bind` **带 type**(`bind(ref, type, slot)`);`ref_bind_raw` 留给「一坨字节」 |
| 2 | 「path → ref」映射**归应用**,框架只给 `shrewd_lv_view_watch`(保证回调在 UI 线程)。**表不进 API** |
| 3 | UI **不自动写回** dbus;写回由 ViewModel 显式发 `dbus_set`;真值以通知为准,乐观更新可选 |
| 4 | 发版节奏待代码动起来再说 |

**两条的共同点**:都选**给原语、不给糖** —— 表装不下一对多/通配/聚合;
自动写回把「请求」当成了「事实」。
