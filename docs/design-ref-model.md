# 设计修订:状态与数据归属(ref 模型)

> **状态:提案,待评审。** 评审通过后并入 `docs/design.md`,并按 §6 迁移。
> 这份修订是针对四条批评的回应,不写代码、只定设计。

---

## 0. 回到目标

要解决的问题一直是两件:

1. **通用 GUI 框架** —— 让写界面的人不用管资源、数据、生命周期;
2. **IoT 资源采集监视器** —— 数据从 dbus 总线过,有一个数据中心,UI 实时看着它变。

第 2 条我一直在犯一个错:**把「页面持有状态」当成了通用范式写进文档**。
数据来自总线时,那条范式就是让页面持有数据中心的副本 —— 两份拷贝、两次写,
**等于把数据中心架空了**。

根因是我在照搬 Vue 的形态(`ref` 是个壳子、`ref.value = x`),没先问一句:
**C 里没有代理、数据来自总线,这套还成不成立。** 那是设计阶段该问的。

---

## 1. 不变式(这次要一次定死)

- **I1 · 数据只有一份。** Model 数据住数据中心,UI **不持有副本**。
- **I2 · 谁拥有、谁释放。** ref 的两种持有方式各有明确的释放责任,框架不藏分配。
- **I3 · ref 的位置由「生命周期」决定,不由机制决定。** 机制上 ref 在哪都行;
  唯一规矩是 **ref 必须活得比指向它的绑定久**。
- **I4 · 读写只有一个入口**(`get` / `set`)。裸槽位指针不再是推荐用法。
- **I5 · 不在没有真实约束的地方做决定。** 框架不猜业务的数据组织方式。

---

## 2. 数据归属:三层 + 一条判据

| 层 | 持有什么 | ref 谁持有 | 用哪种 ref |
|---|---|---|---|
| **Model**(数据中心 / dbus 后面那份) | 数据本体 | 数据中心 | `own` |
| **页面** | **只有 UI 本地状态** | 页面 struct 里 | `own` |
| **View** | 只有 widget 树 | — | — |

**判据(写进 guide 的明文规矩):**

> 这份数据在**页面销毁之后**还应不应该存在?
> - 不应该(错误提示、表单草稿、展开/收起)→ **UI 本地状态**,ref 放 page;
> - 应该(设备名、电量、在线、告警)→ **Model 数据**,ref 放数据中心,
>   page 里只存 `shrewd_ref_t *`,**不存副本**。

**反模式**(要明确写成反模式):

```c
/* ❌ 页面持有 Model 数据的副本 */
typedef struct {
    shrewd_lv_view_page_t base;
    shrewd_ref_t battery;      /* 绑定用 */
    int32_t battery_val;       /* ← 这是数据中心那份的拷贝 */
} home_page_t;

/* ✅ 页面只持有指针 */
typedef struct {
    shrewd_lv_view_page_t base;
    shrewd_ref_t *battery;     /* 指向数据中心 */
} home_page_t;
```

**UI 本地状态则相反,而且比现在更好:**

```c
/* 现在:两行 + init,还要用户管 buf 的生命周期 */
shrewd_ref_t title;
char title_buf[32];
shrewd_basic_reflect_ref_bind(&p->title, p->title_buf, sizeof(p->title_buf));

/* 以后:一行,数据 ref 自己持有 */
shrewd_ref_t title;
shrewd_basic_reflect_ref_own(&p->title, 32);
```

`title_buf` 这种**伴生缓冲消失了** —— 这就是 `own` 那一半的价值。

---

## 3. ref 的 API(头文件草稿)

> **注意:这块 API 在 `shrewd-basic` 仓里,不在 lvgl-vue。** 这次是跨仓变更,
> 要按跨仓约定(命名前缀、错误码段、doxygen)一起走。

```c
/**
 * @file react.h
 * @brief 可绑定状态:一个 ref = 「数据在哪 + 多宽 + 谁在订它」。
 *
 * ref 是响应式的**唯一句柄**:写它即通知,读它即登记(§设计不变式 I4)。
 *
 * **两种持有方式**,读写同一套入口:
 *   - `bind`  借用外部内存 —— 数据归调用方,ref 只是视图;
 *   - `own`   自己持有数据 —— ref 分配、ref 释放,调用方不额外持有一份。
 *
 * 位置不重要,**生命周期重要**:ref 必须活得比指向它的绑定久。
 */

typedef struct shrewd_basic_reflect_ref shrewd_basic_reflect_ref_t;

/* --- 持有方式 ------------------------------------------------------- */

/**
 * 借用外部内存:@p slot 归**调用方**所有,生命周期也归调用方。
 * 适合 Model 数据(数据中心的存储)和调用方已有缓冲的场合。
 */
int shrewd_basic_reflect_ref_bind(shrewd_basic_reflect_ref_t *ref, void *slot, size_t size);

/**
 * 自己持有 @p size 字节:**ref 分配、ref 释放**。
 * 调用方只通过 get/set 触碰数据,不再拿裸指针 —— 生命周期负担消失。
 */
int shrewd_basic_reflect_ref_own(shrewd_basic_reflect_ref_t *ref, size_t size);

/**
 * 改指向(widget 树不换、只换数据来源)。**它会立刻重跑订阅** ——
 * 订阅是「读即登记、每轮重收」,不重跑就还订在旧 ref 上(静默失效)。
 *
 * 只对 `bind` 有效;`own` 的存储归 ref 自己,没有"改指向"这回事。
 */
int shrewd_basic_reflect_ref_rebind(shrewd_basic_reflect_ref_t *ref, void *slot, size_t size);

/**
 * 释放内部持有的数据。**对 `bind` 是 no-op** —— 借来的内存不归 ref 管。
 * 可以重复调用(幂等)。
 */
void shrewd_basic_reflect_ref_dispose(shrewd_basic_reflect_ref_t *ref);

/* --- 读写:唯一入口 ------------------------------------------------- */

/** 写并通知。@p size 必须与 ref 的宽度一致,否则 `REFLECT_MISMATCH`。 */
int shrewd_basic_reflect_ref_set(shrewd_basic_reflect_ref_t *ref, const void *value, size_t size);

/** 读现值。返回的是 ref 内部的槽位 —— **只读,别写它**(写了不通知)。 */
const void *shrewd_basic_reflect_ref_get(const shrewd_basic_reflect_ref_t *ref);

/** 宽度。 */
size_t shrewd_basic_reflect_ref_size(const shrewd_basic_reflect_ref_t *ref);

/**
 * 把现值**重新广播**一次(等价 `ref_set(ref, ref_get(ref), size)`,但那种写法是
 * `memcpy(x, x, n)` —— 重叠拷贝是 UB,所以单独给一个)。
 */
int shrewd_lv_view_ref_sync(shrewd_basic_reflect_ref_t *ref);

/* --- 标量便捷:省掉 sizeof 和强转 ---------------------------------- */

int shrewd_basic_reflect_ref_set_i32(shrewd_basic_reflect_ref_t *ref, int32_t v);
int32_t shrewd_basic_reflect_ref_get_i32(const shrewd_basic_reflect_ref_t *ref);
/* u32 / i64 / u64 / bool 同形;字符串仍走 set/get(宽度是缓冲长度)。 */
```

### 3.1 要定死的语义

| 问题 | 决定 |
|---|---|
| `bind` 的 slot 能不能换 | 能,走 `rebind`;但**同一时刻只有一份** |
| `own` 的宽度能不能变 | 不能(和 `bind` 一致:宽度是 ref 的身份的一部分) |
| `own` 之后能不能 `bind` | 不建议;`dispose` 之后可以重新 `own`/`bind` |
| `ref` 能不能整体拷贝 | **不能** —— 它有订阅链,拷贝会断链。要传就传 `ref *` |
| `set` 的值和槽位重叠 | 禁止;`sync` 就是为此单独给的 |
| 没初始化的 `set` | 报错(`REFLECT_STATE` 之类),不静默 |

### 3.2 兼容与迁移

- `shrewd_basic_reflect_ref_bind` → **改名 `ref_bind`**,语义不变(借用)。
  留一个 `ref_init` 宏转接一个版本周期,并在 CHANGELOG 标为废弃。
- `ref_t` 结构可能长字段(持有标记、内部指针)—— **ABI 变更,消费者重编**。
- 这次**一次性做完再发版**,不再零敲碎打加字段。

---

## 4. `retarget` 的地位

列表回收那种「widget 树不换、只换数据来源」在数据中心场景里是常态
(同一行显示不同设备),所以 `rebind` 是 **ref 的一等能力**,不是为列表临时加的补丁。

- **`ref_rebind` 和 `bind_retarget` 不是一回事,不统一**(落地时纠正了原文):
  - `ref_rebind(ref, slot, size)` = **同一个 ref 换存储** —— 数据搬了家,订阅不变;
  - `bind_retarget(obj, old, new)` = **同一个 widget 换 ref** —— widget 树不换,
    数据来源换了(列表回收那一种)。
  两者都要触发重跑,但动的东西不同。硬把后者做成前者的包装是错的,两个都留。

---

## 5. react 的 doxygen(第 3 条批评)

事实如此:`library/reflect` 的公开接口没有 doxygen。修订要求:

1. **公开接口一律带 doxygen**(参数、返回、错误码、所有权语义);
2. **`tools/check-style.sh` 加一条检查**:公开头文件里的 `shrewd_*` 声明
   前必须有 `/** ... */` —— 缺就红,不再靠自觉。

---

## 6. 数据中心:**不进框架**(第 1 条选 A)

框架只给 `ref` 原语。数据中心是应用的:

- **不出现** `shrewd_store` 这类名字在公共 API 里;
- 在 `examples/` 给一个**参考实现** `device_store_t`(按 id 索引的 ref 数组),
  示范 `dbus 线程 → store → UI` 的**零拷贝**路径;**它不是 API,不承诺兼容**。

理由见 I5:数据怎么组织(索引是 id 还是 key、要不要类型、要不要批量、要不要
持久化)和业务强相关,框架一旦定下就是替业务做决定。上次照搬 Vue 的形态,
就是这么错的。

---

## 7. 明确**不**做什么

- **不做 codegen / X-macro** —— `own` 之后伴生缓冲消失,样板已减半;
  剩下的声明一行一对(`SHREWD_LV_VIEW_REF_FIELD`)够用。真疼了再上。
- **不改绑定模型(base + offset)** —— 它只把 retarget 从 N 变 1,
  而 `ref_rebind` 已经让这件事是一次调用;为一个用例增加绑定层概念不划算。
- **不做校验原语** —— 校验是业务规则。
- **框架不碰 SDL / 显示驱动 / 输入驱动** —— 只认 `lv_display_t` / `lv_indev_t`。

---

## 8. 迁移清单(评审通过后一次做完)

| # | 改什么 | 在哪 |
|---|---|---|
| 1 | `ref_bind` / `ref_own` / `ref_dispose` / `ref_rebind` + 标量便捷 | `shrewd-basic` |
| 2 | `ref_t` 结构扩展(持有标记 + 内部指针) | `shrewd-basic` |
| 3 | react 公开接口补 doxygen | `shrewd-basic` |
| 4 | style gate 加「公开接口必带 doxygen」 | lvgl-vue `tools/` |
| 5 | `bind_retarget` 改走 `ref_rebind` | lvgl-vue |
| 6 | guide 重写「状态」那节 + 判据 + 反模式 | lvgl-vue `docs/` |
| 7 | `examples/` 参考 `device_store_t` | lvgl-vue |
| 8 | demo / form_wizard / 组件库按新范式迁移 | lvgl-vue |
| 9 | CHANGELOG「变更(影响消费者)」+ 发 0.2.0 | lvgl-vue |

**顺序**:1→3 在 shrewd-basic 先行并发版,lvgl-vue 再跟进(跨仓约定:版本
钉在 `deps/versions.lock`)。

---

## 9. 要你拍板的三处

1. **`ref_init` 改名 `ref_bind`** —— 同意吗?(我倾向改名,名字要对齐语义)
2. **`ref` 的 `own` 用堆分配** —— 嵌入式上每字段一次 malloc。可以接受,
   还是再给一个 `ref_own_in(buf, size)`(外部缓冲、但由 ref 负责"语义上的持有")?
   我倾向**只要 `own`**,要省分配的人自己用 `bind`。
3. **doxygen 门禁的强度** —— 只警告,还是缺注释直接红?我倾向**直接红**。
