# 使用教程

从零到一个能跑的应用。API 速查见 [api.md](api.md),设计取舍见 [design.md](design.md)。

> 读者假定会 C、会一点 LVGL。**不需要懂 Vue,也不需要懂浏览器内核** ——
> 下面每一步都直接给写法。

---

## 0. 先花 30 秒看懂它在干什么

写 LVGL 的日常是:改了数据 → 手动 `lv_label_set_text` → 忘了一处 → 界面和数据
对不上。这个框架把"手动同步"这件事干掉了:

```c
shrewd_basic_reflect_ref_t title;
shrewd_basic_reflect_ref_own(&title, 32);          /* 数据归 ref 自己持有 */
shrewd_basic_reflect_ref_set(&title, "hello", 6);

shrewd_lv_view_bind_label_text(my_label, &title);   /* 绑一次 */

shrewd_basic_reflect_ref_set(&title, "world", 6);
/* my_label 现在自己就是 "world" —— 你没写 set_text */
```

三件事:

1. **`ref` 是数据格** —— 一块槽位 + 一份"谁在看我"的记录。
2. **`bind_*` 是一条声明** —— "这个 widget 显示这个 ref"。之后不用管。
3. **写 ref 就是改数据** —— 自动传播到所有绑了它的地方。

还有一条规矩,别的都好说:**约束的主体是 GUI 的订阅回调,不是所有数据写入者**
—— 订阅回调跑在总线的分发线程,里面只做搬运;`ref_set` 只能在跑 `lv_timer_handler()`
的那个线程**。别的线程要送数据进来,走桥(§6)。

---

## 1. 起步

```sh
# 1. 依赖:lvgl 9.6.0 + shrewd-basic,按 deps/versions.lock 钉住
tools/fetch-deps.sh && tools/build-deps.sh

# 2. 框架自己
cmake -S . -B build -DCMAKE_PREFIX_PATH=build/prefix
cmake --build build && ctest --test-dir build
cmake --install build --prefix build/prefix     # ← 把框架装进同一前缀
```

**最后一步不能漏** —— 消费者靠 `find_package(shrewd-lv-view CONFIG)` 找它。

要新建应用,用脚手架:

```sh
tools/new-app.sh my-app
```

它给的是一个开箱能跑的骨架(默认 main + 可切的线程形态)。下面从手写讲起,
这样每个 API 是干什么的都看得见。

---

## 2. 第一个页面

页面 = **状态 struct + 四阶段钩子**,状态调用方持有、永久。

```c
#include "shrewd-lv-view/view.h"

typedef struct {
    shrewd_lv_view_page_t base;      /* 必须是第一个成员 */
    lv_obj_t *label;
} home_page_t;

static int home_create(shrewd_lv_view_page_t *p, lv_obj_t *container, const void *params) {
    (void)params;
    home_page_t *h = (home_page_t *)p;
    p->root = lv_obj_create(container);
    h->label = lv_label_create(p->root);
    lv_label_set_text(h->label, "hello");
    return SHREWD_LV_VIEW_ERR_OK;
}

static const shrewd_lv_view_page_desc_t home_desc = {
    .name = "home",                          /* 恢复时按它找回实例 */
    .release = SHREWD_LV_VIEW_RELEASE_DESTROY_ON_EXIT,
    .create = home_create,
    /* enter / exit / destroy 都可选 */
};
```

**四阶段**:创建(建树)→ 激活(进来了)→ 失活(被盖住/退出)→ 销毁(拆树)。
顺序确定、一次不多一次不少。**销毁只删 widget 树**,状态不丢 —— 这就是
"状态与视图分离",所以敢释放。

`release` 决定 widget 树什么时候拆:`RESIDENT`(常驻)/ `DESTROY_ON_EXIT`(失活
即拆,默认)/ `CACHE`(留 N 个)。**它管的是 widget,不是实例**。

---

## 3. 让数据驱动 UI

**先分清这份数据是谁的** —— 这一步错了,后面全是白搭:

> 这份数据在**页面销毁之后**还应不应该存在?
>
> - **不应该**(错误提示、表单草稿、展开/收起、页面标题)→ **UI 本地状态**,
>   ref 放页面 struct 里,用 `own`;
> - **应该**(设备名、电量、在线、告警)→ **Model 数据**,ref 放**数据中心**,
>   页面里只存 `shrewd_ref_t *`,**绝不存副本**。

### 3.1 UI 本地状态:ref 放页面,`own`

`own` 之后**数据归 ref 自己** —— 不用再给每份数据配一个伴生缓冲,也不用替它
操心生命周期:

```c
typedef struct {
    shrewd_lv_view_page_t base;
    shrewd_basic_reflect_ref_t title;  /* own:UI 本地,数据 ref 自己持有 */
    shrewd_basic_reflect_ref_t level;
    lv_obj_t *label, *slider;
} home_page_t;

/* create 里 */
shrewd_basic_reflect_ref_own(&h->title, 32);
shrewd_basic_reflect_ref_own(&h->level, sizeof(int32_t));
shrewd_lv_view_bind_label_text(h->label, &h->title);
shrewd_lv_view_bind_slider_value(h->slider, &h->level);

/* destroy 里:数据一起还掉 */
shrewd_basic_reflect_ref_dispose(&h->title);
shrewd_basic_reflect_ref_dispose(&h->level);
```

### 3.2 Model 数据:ref 在数据中心,页面只拿指针

数据从 dbus 总线过、住在数据中心里 —— 那 UI 就**不该再抄一份**:

```c
typedef struct {
    shrewd_lv_view_page_t base;
    shrewd_basic_reflect_ref_t *battery; /* ← 指向数据中心,不是副本 */
} home_page_t;

/* create 里 */
p->battery = store_ref(DEV_BATTERY, id);          /* 数据中心给的 */
shrewd_lv_view_bind_label_int(label, p->battery);
```

于是采集线程只要写一次,所有绑着它的界面一起变 —— **零副本、零同步**:

```c
shrewd_basic_reflect_ref_set_i32(store_ref(DEV_BATTERY, id), next);
```

### 3.3 ❌ 反模式:页面持有 Model 数据的副本

```c
/* 页面拿着数据中心那份的拷贝,还要再 ref_set 一次 —— 两份数据、两次写,
   而且采集线程还在改原件,副本什么时候追上是笔糊涂账。 */
typedef struct {
    shrewd_lv_view_page_t base;
    shrewd_basic_reflect_ref_t battery;
    int32_t battery_val;        /* ← 这是副本,不该有 */
} home_page_t;
```

**判据一句话**:数据只有一份。UI 本地状态归页面,Model 数据归数据中心,
中间不许有第三份。

之后**只改数据**(读写只有一个入口,别去摸裸指针):

```c
shrewd_basic_reflect_ref_set_i32(&h->level, 42);
/* slider 自己变 42 */
```

## 4. 双向:v-model

给组件传 `ref`,它内部绑上,就自动双向:

```c
typedef struct {
    const char *title;
    int32_t level;
    shrewd_basic_reflect_ref_t *level_ref;   /* ← 传 ref 进来 */
} card_params_t;
```

父**既不写"更新"也不听"事件"**。比 Vue 的 `:modelValue` + `@update:modelValue`
省一层。

**为什么不成环**:程序化的 `lv_*_set_value()` 不发 `VALUE_CHANGED`,写回只由
**用户交互**驱动的事件触发。所以"ref → widget"和"widget → ref"天然分得开。

---

## 5. 列表

**内容变化走反应式,结构变化走对账** —— 两个机制,别混。

```c
static const void *at(void *ctx, uint32_t i) { return &devices[i]; }
static uint32_t  key(void *ctx, uint32_t i)  { return devices[i].id; }

static lv_obj_t *build(void *ctx, lv_obj_t *container, const void *item, void *instance) {
    device_row_t *row = (device_row_t *)instance;
    row->root = lv_obj_create(container);
    row->name = lv_label_create(row->root);
    /* 绑 item 里的 ref —— 内容变了自动跟 */
    shrewd_lv_view_bind_label_text(row->name, &((const device_t *)item)->name_ref);
    return row->root;
}

static const shrewd_lv_view_list_desc_t desc = {
    .at = at,
    .key = key,
    .item_size = sizeof(device_t),
    .instance_size = sizeof(device_row_t),   /* 0 = 不要实例 */
    .build = build,
    .teardown = NULL,
};

shrewd_lv_view_list_t slot = { .items = devices, .count = n };
shrewd_basic_reflect_ref_bind(&slot_ref, &slot, sizeof(slot));
shrewd_lv_view_bind_list(container, &slot_ref, &desc, NULL);

/* 增删改结构:改 slot 再 ref_set,对账自动做增删复用 */
```

三条要点:

- **`build` 只跑一次** —— 再跑会挂第二套绑定(泄漏)。内容要变就用 item 里的 ref。
- **`key` 必须稳定** —— 对账靠它。顺序变化只挪不重建。
- **子项实例由框架分配**(声明 `instance_size`),你不用碰 `calloc`/`free`。

key 集合只有 0 或 1 个时,它自动退化成**条件渲染**。

### 列表很长?开虚拟化

```c
static const shrewd_lv_view_list_desc_t desc = {
    /* …同上… */
    .item_height = 48,      /* > 0 即虚拟化,行高必须等高 */
};
```

1000 项也只物化**可视窗口**那几个 widget,内存 O(可视) 而不是 O(总数)。
滚动时窗口边缘上 teardown + build。框架把控件摆到 `(容器宽, item_height)`,
并在容器里放一根撑高度的 spacer —— **容器的 layout 会被设成 NONE**,别在它上面
再套 flex。

> 一个小坑:`lv_obj_scroll_by(obj, 0, +dy)` 是**把内容往下推**(往回滚),
> 想往下翻内容要传负值,而且要用 `lv_obj_scroll_by_bounded` 才会被滚动范围夹住。

---

## 6. 数据从别的线程来

规矩:GUI 的订阅回调里只做搬运,`ref_set` 落在 UI 线程。数据侧只管写总线:

```c
shrewd_lv_view_bridge_t bridge;
shrewd_lv_view_bridge_init(&bridge);

/* 数据线程 / sb_dbus 的分发线程: */
int32_t v = read_sensor();
shrewd_lv_view_bridge_post(&bridge, &battery_ref, &v, sizeof(v));   /* 只入队 */

/* UI 线程主循环里: */
shrewd_lv_view_app_step(&app);   /* 内部先 drain 再 lv_timer_handler */
```

`post` 只入队、`drain` 一次性吃掉整队 —— **50 个字段变化不会唤醒 UI 线程 50 次**。

用 sb_dbus 的话一行接上:

```c
shrewd_lv_view_dbus_bind_t bind;
shrewd_basic_dbus_handle_t *h;
shrewd_lv_view_bridge_bind_dbus(&bridge, bus, "/device/battery", &battery_ref, &bind, &h);
```

---

## 7. 页面跳转

### 7.1 栈

```c
shrewd_lv_view_nav_push(&nav, &detail.base, &device_id);   /* 前进 */
shrewd_lv_view_nav_pop(&nav);                              /* 返回一层 */
```

**栈条目是"描述"不是"对象"**,所以**栈深 ≠ 实例数**。递归天然支持:

```
a.仓库页 → b.货架页 → c.货品(详情里有仓库链接)→ a.仓库页
```

第二次到 `a` 是**前进**,不是返回。框架**不自动去重** —— "前进"还是"返回"由操作
本身表达:点链接是 `push`,按返回键是 `pop`,点面包屑是 `pop_until`。

### 7.2 跨级返回

```c
static int is_home(void *ctx, const shrewd_lv_view_page_t *p) {
    return p == (const shrewd_lv_view_page_t *)ctx;
}
shrewd_lv_view_nav_pop_until(&nav, is_home, &home.base);      /* 回到 home,留下它 */
shrewd_lv_view_nav_remove_until(&nav, &done.base, NULL, is_home, &home.base);
/*   [home, w1, w2, w3]  →  [home, done]   压栈并清掉中间若干层 */
```

**按谓词不按索引** —— 递归场景下"回到哪个 `a`"的歧义自然消解为"取最近的那个"。
`remove_until` 的 `pred` 传 `NULL` = 锚点以下全清(登录/向导结束直达 home 就靠它)。

### 7.3 tab 与模态

```c
shrewd_lv_view_nav_switch_branch(&nav, 1);     /* 换分支,不产生历史 */
shrewd_lv_view_nav_modal_push(&nav, &dialog.base, NULL);   /* 模态,独立一层 */
```

分支各持独立栈;模态叠在 LVGL top layer 上,关完最后一层即回到分支。
**模态压着时不能 `switch_branch`**。

### 7.4 守卫

```c
static shrewd_lv_view_guard_result_t my_guard(void *ctx, shrewd_lv_view_nav_request_t *req) {
    if (dirty && (0 == strcmp("home", req->to->name))) {
        return SHREWD_LV_VIEW_GUARD_CANCEL;      /* 还没保存,不让走 */
    }
    return SHREWD_LV_VIEW_GUARD_ALLOW;
}
shrewd_lv_view_nav_set_guard(&nav, my_guard, NULL);
```

四种结果:`ALLOW` / `CANCEL` / `REDIRECT`(改道)/ `CONSUME`(吃掉请求,不真走 ——
"再按一次退出"就是它)。

### 7.5 断电恢复

GUI 是常驻进程,**没有"重开"这个逃生口**,所以栈要能存能取:

```c
shrewd_lv_view_nav_register(&nav, &home.base);   /* 要恢复的页面先登记 */
size_t n;
shrewd_lv_view_nav_save_size(&nav, &n);
shrewd_lv_view_nav_save(&nav, buf, n);           /* 存到哪归你:flash/文件/shm */
/* …断电… */
shrewd_lv_view_nav_restore(&nav, buf, n);
```

快照里只有 `name` + 参数,所以**必须先登记**才能找回实例。

**能照抄的实现**:`examples/demo/src/persist.{c,h}` —— 文件后端,几十行。
板子上把 `fopen/fread/fwrite` 换成你的扇区读写,**别的地方一行不用改**
(快照本身就是一段有魔数的字节,`restore` 自己会验,坏文件不会半截生效)。

demo 里就是这么用的:

```sh
./demo --state /tmp/navstate --visit 2    # 进详情并存
./demo --state /tmp/navstate              # 起来直接回到详情页
```

`--visit ID` 是**深链**:直接落到某台设备的详情页 —— 也用来制造"值得存下来"的栈。

---

## 8. 壳:标题栏与 tab

```c
shrewd_lv_view_shell_t shell;
shrewd_lv_view_shell_create(&shell, display, &nav, 32, 24);   /* 24 = 底栏高,0 = 不要 */
shrewd_lv_view_shell_add_tab(&shell, "设备");
shrewd_lv_view_shell_add_tab(&shell, "设置");
```

标题栏自动显当前页名、底栏自动高亮当前 tab —— **都是导航状态的绑定,不是手动
同步**。页面渲染在中间的内容区(`nav->host` 已指过去)。

---

## 9. 写组件

### 9.1 片段:可复用的 UI 部分

```c
typedef struct {
    lv_obj_t *root;
    shrewd_basic_reflect_ref_t level;
    int32_t level_val;
} my_card_t;

int  my_card_create(my_card_t *c, lv_obj_t *parent, const my_card_params_t *p);
void my_card_dispose(my_card_t *c);      /* 就一行 lv_obj_delete(c->root) */
```

**销毁函数不要手动 dispose 绑定** —— 那是机制的活。可以再加:

- **槽**:`shrewd_lv_view_slot_fn`,父给内容、子决定何时何处调用一次;
- **设计 token**:一张可覆盖的 style 常量表,创建时套用(不自造主题引擎)。

### 9.2 控件:新的 `lv_obj` 类型

```c
typedef struct { lv_obj_t obj; int32_t value; /* … */ } my_gauge_t;
extern const lv_obj_class_t my_gauge_class;
```

要引 **lvgl 的私有头**(facade 第三档)。四个坑记在 `docs/design.md` §7.3,其中
最容易踩的是:**`lv_obj_class_create_obj()` 只分配,构造在 `lv_obj_class_init_obj()`**
—— 两步都要。

**自己画**(不是拿子 widget 当替身)是控件作者要的那条路:

```c
static void my_event_cb(const lv_obj_class_t *cls, lv_event_t *e) {
    if (LV_EVENT_DRAW_MAIN != lv_event_get_code(e)) return;
    lv_obj_t *obj = lv_event_get_current_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    lv_obj_init_draw_rect_dsc(obj, LV_PART_MAIN, &dsc);   /* 圆角/描边从主题来 */
    lv_draw_rect(layer, &dsc, &coords);
}
```

改状态后 `lv_obj_invalidate(obj)`,重画交给 LVGL。`examples/component-lib` 的
`demo/gauge` 就是这么画的。

### 9.3 打成包

组件库就是**普通 C 库**:`find_package` 导入,**前缀用自己的,不占用 `shrewd_`**。
完整样板见 `examples/component-lib/`(`demo-components`)—— 含控件、片段、
以及**绑定胶水**(`demo_bind_gauge_value`,§6 的扩展规则从框架外面用得通)。

---

## 10. 常见坑

| 现象 | 原因 |
|---|---|
| 窗口开得出来、画面也画得出,**但点不动** | **没有 tick 源**。LVGL 的定时器靠 tick 前进,indev 的 `read_timer` 也是 —— 没 tick 就永远不读输入。框架的 `app_init` 会装默认 tick;不走 app 层就要自己 `lv_tick_set_cb()` |
| 一建 display 就崩在 `lv_display_create` | **`lv_init()` 还没调**。框架的 `app_init` 不替你调(和原型一样,起 LVGL 是应用的事),顺序是 `lv_init()` → 建 display → `app_init` |
| 界面完全不动、卡在第一个 tick | **没有 tick 源**。`app_init` 会装默认的,自己给要在它之前 `lv_tick_set_cb()` |
| `lv_timer_handler()` 一直不返回 | display **没有 flush 回调**。即使无头测试也要给个空实现 |
| 列表 `build` 跑了两次 | 它**只该跑一次**。内容变化要用 item 里的 ref,不要改 `build` |
| 改了数据界面没变 | 忘了 `ref_set` —— 直接写槽位不会通知 |
| 别的线程改数据崩了 | 违反铁律。走桥 `post`,UI 线程 `drain` |
| 销毁页面后崩 | 多半是手动解绑了 —— 绑定随 widget 自清,别碰 |
| `push` 报 `NAV_STACK_FULL` | 栈深超上限(默认 32)。这是**安全底线**,GUI 是常驻进程没有逃生口 |
| 不知道"现在在哪"/怀疑泄漏 | `shrewd_lv_view_nav_dump()` 打出每个分支的栈;`shrewd_lv_view_bind_count()` 销毁一批页面后该回到原值 |
| 中文渲染成**方块** | LVGL 自带的 Montserrat 只有拉丁字形。要自己的字体子集,见下节 |
| 中文**一个像素都不画**(位置留着,字没了) | 字体是压缩位图(`bitmap_format = 1`)而 LVGL 没开 `LV_USE_FONT_COMPRESSED`。`lv_font_conv` 要加 `--no-compress`,见下节 |
| 页面内容挤在左上角一小块,右边全空 | **页面根没给尺寸** —— `lv_obj_create` 不设尺寸就拿 LVGL 默认值 `LV_DPI_DEF`(130×130)。页面根要 `lv_obj_set_size(root, lv_pct(100), lv_pct(100))` 占满容器 |
| 底栏/最后一个控件跑到屏幕外 | flex 竖排的 `pad_row` 没归零 —— **主题会给 obj 样式塞行间距**,几段高度相加就溢出。壳已经归零;自己写的 flex 容器也要显式 `lv_obj_set_style_pad_row(root, 0, 0)` |
| tab/按钮全挤在一侧 | flex 容器里的子项没拉伸。给它 `lv_obj_set_flex_grow(child, 1)` |
| 按键**选不到**列表行/按钮 | 控件没进焦点组。`create()` 里 `lv_group_add_obj(p->focus, obj)` —— 不进组就遍历不到 |
| 按键焦点**看不见** | 默认主题的焦点描边只挂在 `LV_STATE_FOCUS_KEY`(gridnav 专用),焦点组给的是 `LV_STATE_FOCUSED`。自己补一条描边样式 |
| 合成按键**一步都不走** | 连着只报「按下」被当成一次长按。一按一放,中间隔一帧 |
| 交叉编译后 `find_package(lvgl)` 报 **(64bit) not compatible** | 工具链只钉了 C、没钉 CXX。lvgl 是 `LANGUAGES C CXX`,CMake 捞到**宿主的 x86 g++**,`CMAKE_SIZEOF_VOID_P` 变成 8 并烧进包版本文件。**C 和 C++ 都要钉** |
| 崩在 `binding_free`、调用一个**栈地址** | `shrewd_lv_view_target_t` 变了(加了字段)但消费者没重编:`bind` 按新尺寸拷贝旧结构,越界读到垃圾函数指针。**改公共结构体 = 所有消费者重编** |
| 换语言**标签没跟** | 文案没走 `bind_label_key`,是 `lv_label_set_text` 写死的。写死的文本不进绑定,状态变了也不动 |
| 开了过渡**一点不动**,而且不报错 | 测试里多半是 **`lv_tick_set_cb()` 放在 `lv_init()` 之前**,被冲掉了 —— `lv_tick_get()` 永远是 0,动画和定时器全停在原地。要在 `lv_init()` **之后**设 |
| 开过渡后**内存涨了一截** | 退场的树活到动画结束才拆。这是故意的(不然一闪就没了)—— 时长给短一点 |
| 回收后**新数据一变,行不动** | `bind_retarget` 之后没重跑订阅,或者根本没调它 —— 行还订在旧数据的 ref 上。改指向必须走 `shrewd_lv_view_bind_retarget`,它会顺手重跑 |
| `bind_retarget` 报 **ARG_INVALID** | 两个 ref 宽度不一样 —— 那就不是同一种槽位,改过去会按旧宽度读新槽 |

能绑的字段是**槽位 + ref** 成对出现,漏一个就绑不上。标量用宏一行一对:

```c
typedef struct {
    char ssid[32];                                  /* 数组写不进宏,自己两行 */
    shrewd_basic_reflect_ref_t ssid_ref;

    SHREWD_LV_VIEW_REF_FIELD(int32_t, channel);     /* 槽位 + ref */
    SHREWD_LV_VIEW_REF_FIELD(int32_t, threshold);
} draft_t;

SHREWD_LV_VIEW_REF_INIT(d, channel);                /* ref 指到自己的槽位 */
```

---

### 虚拟化列表:回收(不拆不建,只改指向)

`item_height > 0` 的列表只物化可视窗口,滚动时窗口边缘原来要 teardown + build。
给 `list_desc_t` 一个 **`recycle`** 钩子,那一格就**改指**到新数据上 —— widget 树
原地不动:

```c
static void row_recycle(void *ctx, void *instance, const void *item) {
    row_t *row = instance;
    demo_device_t *old_dev = row->dev, *new_dev = (demo_device_t *)item;
    /* 树不动,只把绑定挪到新数据的 ref 上 —— 订阅跟着走 */
    shrewd_lv_view_bind_retarget(row->name_label, &old_dev->name, &new_dev->name);
    shrewd_lv_view_bind_retarget(row->battery_label, &old_dev->battery, &new_dev->battery);
    row->dev = new_dev;
}
```

省的是每行一次 `lv_obj_create` + `lv_obj_delete` + 一串绑定;主要收益在
**长时间滚动不碎片化内存**。没有这个钩子就走老的 teardown + build。

配套的 `shrewd_lv_view_bind_retarget(obj, old_ref, new_ref)` 把
**`obj` 上指向 `old_ref` 的绑定**改指向 `new_ref` —— 换完**立刻重跑一次**
(订阅是「读即登记、每轮重收」,不重跑就还订在旧 ref 上,新数据一变它不动)。
两个 ref 的**宽度必须一样**,不是同一种槽位就报错。

它不只给列表用:任何**复用 widget 树、只换数据来源**的地方都用得上。

### 页面过渡动画

**默认关** —— 嵌入式上动画要花 CPU 和内存,由应用自己开:

```c
shrewd_lv_view_nav_set_transition(&nav, SHREWD_LV_VIEW_TRANSITION_SLIDE, 200);
/* 改主意就给 0:回到默认的「不动画」 */
```

两种:`FADE`(淡入淡出)、`SLIDE`(横向滑入滑出,前进从右、后退从左)。

**一条要紧的规矩:导航状态立刻变,动画只管画面。** 守卫、释放策略、焦点、恢复
都不认识动画 —— `nav_depth()` 在 `nav_pop()` 返回那一刻就已经减了,不是动画
播完才减。动画唯一改变的是**拆树的时机**:

- 退场时 widget 树要**活到动画结束**才拆(不然一闪就没了),所以动画期间多占
  一份内存。屏小、内存紧就给短一点(120~180ms 够了);
- `nav_dispose()` 会兜底把还没走完的那几棵拆掉,不留树;
- 被盖住的那层(比如 push 时的下层)也走退场,不是立刻消失。

demo 默认开 `slide 200ms`,`--transition fade|slide|none` 可换。

### 界面文案:i18n

多语言的本质是:**语言也是状态,文案是它的派生**。所以换语言就该跟换页一样 ——
一次状态变更,所有标签自动跟着变,不手动同步。

**表归应用、机制归框架**:表是 `语言 × 文案键` 的二维数组(行主序,编译期常量最
省心),框架给查表、给「当前语言」这个**可绑定 ref**、给绑定胶水。

```c
static const char *const g_texts[] = {
    "设备", "设置", "返回",          // zh
    "Devices", "Settings", "Back",   // en
};
shrewd_lv_view_i18n_init(&dict, g_langs, 2, NULL, KEY_COUNT, g_texts, 0);

shrewd_lv_view_bind_label_key(label, &dict, KEY_TITLE);  /* 换语言自动跟 */
shrewd_lv_view_i18n_set_language(&dict, 1);              /* 全部标签一起换 */
```

几个约定:

- **缺某条文案给 `""`,别给 NULL** —— `i18n_text()` 会兜住,但表本身干净些好;
- 越界(语言 / 键号)一律返回 `""`,**调用方不该看到空指针**;
- 配置里存**语言名**比存下标稳(插一条语言不会让所有下标错位):
  `shrewd_lv_view_i18n_set_language_by_name()`;
- **常驻控件**(壳的 tab)也能走:`shrewd_lv_view_shell_add_tab_key()`。
- 换语言后**绑定的键序**:焦点组里页面控件在前、常驻控件在后 —— 因为换页时
  常驻控件会被重新挂进活动组的尾部。

**踩到一个 ABI 陷阱**:绑定的 `shrewd_lv_view_target_t` 加了 `ctx_free` 字段
(两段上下文要为每条绑定单独分配,就得有人还),**结构体变大 = ABI 变更**。
用旧头编出来的组件库照旧填它的 target,`bind` 按新尺寸拷贝就**越界读到垃圾函数
指针**,崩溃在 `binding_free` 里 —— 不报错、不警告,就是调用一个栈上的地址。
**改公共结构体,所有消费者都要重编**(本项目预 1.0,API 自由演进;但 CI 是从零
建的,不受影响)。

### 按键 / 编码器导航(焦点组)

没有触摸的板子靠按键或编码器 —— 那就要 **LVGL 的焦点组**(`lv_group_t`)加一个
`LV_INDEV_TYPE_KEYPAD` / `LV_INDEV_TYPE_ENCODER` 的 indev。框架负责**让焦点跟着
导航走**,和标题栏是同一个道理:导航状态的绑定,不用手动同步。

**框架做的**:

- 每一层(栈条目)一个组,建在 `create()` **之前**、随这一层销毁 —— 和 widget
  树同生共死,所以退回上一页时焦点自然回到上一页原来的位置;
- 换页时把活动层的组挂到**登记过的 indev** 上;
- **常驻控件**(壳的 tab、标题栏按钮这类不归任何页面的东西)登记一次,换页时
  自动挪进新的活动组(`lv_group_add_obj` 会从旧组摘掉,挪是幂等的)。

**应用做的只有两件**:

```c
/* 1. create() 里把控件加进这层的焦点组 */
lv_group_add_obj(p->focus, btn);

/* 2. 把 indev 交出去(只认 KEYPAD / ENCODER,指针设备不需要) */
shrewd_lv_view_focus_register(&nav, my_keypad);
```

**三个坑**:

1. **默认主题不给焦点画框** —— 它的描边挂在 `LV_STATE_FOCUS_KEY` 上,而那只有
   `lv_gridnav` 会设;焦点组走出来的 `LV_STATE_FOCUSED` **一个框都没有**,按键
   导航会看不见自己在哪。自己补一条描边样式挂在 `LV_STATE_FOCUSED` 上
   (`examples/component-lib/library/theme.c` 里有)。
2. **键义映射是应用的事** —— LVGL 的约定是方向键**发给控件**(滑块拿左右调值),
   移动焦点用 `LV_KEY_NEXT` / `LV_KEY_PREV`(Tab / Shift+Tab)。板子上常见的只有
   四向键 + 确认,demo 把上下映射成「上一个 / 下一个控件」、左右留给控件调值
   (`examples/demo/src/platform/sdl_port.c` 的 `sdl_map_key`)。
3. **合成按键要一按一放** —— 连着只报「按下」会被当成一次长按,焦点一步都不走。
   一次按键天然横跨好几帧;脚本回放要按住一帧、松开一帧。

### 中文:字体子集

LVGL 自带的 Montserrat 只有拉丁字形,**中文一律是方块**。而中日韩有几万个字,
整套塞进嵌入式里不现实 —— 做**子集**:只把真正会显示的字生成进一个小字体。

demo 就是这么干的,照抄即可:

```sh
# 三个工具(缺哪个都得先装)
! sudo apt install -y python3-fonttools   # 从 .ttc 里抽出 SC 那一面
! sudo apt install -y fonts-noto-cjk     # 字体本体
! npm install -g lv_font_conv            # 生成 LVGL 字体

# 生成 examples/demo/src/font/demo_cjk_font.gen.{c,h}
tools/build-font.sh
```

字符集是**扫描源码字符串字面量**得到的,所以:

- **改了界面文案就重跑一次** `tools/build-font.sh`,否则新字还是方块;
- 注释里的字不会进字体(注释本来就不渲染);
- 转义写法(`"\344\270\255"`)认不出来 —— 源码里直接写 UTF-8。

**两个坑**,踩了都是"静默失败":

1. **`lv_font_conv` 必须加 `--no-compress`** —— 它默认把字形位图压成
   `COMPRESSED` 格式(`bitmap_format = 1`),那要 LVGL 打开
   `LV_USE_FONT_COMPRESSED`。本工程的 `lv_conf.h` 没开,于是**文字排得出位置、
   却一个像素都不画**;`LV_USE_FONT_PLACEHOLDER` 也是 0,连方块都不给。
   `tools/build-font.sh` 生成完会自己查一遍。
2. **`.ttc` 认不了** —— Noto CJK 只发 TrueType Collection,签名是 `ttcf`,
   `lv_font_conv` 直接拒。要用 fontTools 先把简体那一面导成 `.ttf`
   (脚本里做了)。

生成出来的文件带 **`.gen.` 后缀**(`demo_cjk_font.gen.c/.h`)—— 机器产出不进
style gate(`.githooks/pre-commit` 与 `tools/check-style.sh` 都跳过
`*.gen.[ch]`),和 `tools/reflect_gen_golden*` 一个待遇。脚本扫字符集时也会
跳过它们:**生成物里有 `"一"` 这种引号包字的注释,喂回扫描会让字符集自增**,
重跑就不幂等了。

字体是**应用**的决定,不进组件库 —— 换个应用可能要别的字、别的字号。接线就是
按字体重建一遍默认主题,再让自己的主题叠上去:

```c
(void)lv_theme_default_init(display,
                            lv_palette_main(LV_PALETTE_BLUE),        /* color_primary */
                            lv_palette_darken(LV_PALETTE_BLUE, 2),   /* color_secondary */
                            false,
                            &demo_cjk_font);
```

配色别随手填:LVGL 默认主题里**按钮默认态用 `color_primary`、选中态用
`color_secondary`**(写死的关系)。两者同色系拉开深浅,选中的 tab 才看得出来;
拿灰色当 `color_secondary` 会让"当前 tab"看着像没选中。

---

### 可交互的样本:`examples/demo/`

上面每一条在一个 SDL 窗口里都能点到底:底栏切 tab、列表点一行进详情、
滑块改了再按"返回"会被**守卫拦一次**、电量由后台线程持续推上来。

```sh
cmake -S examples/demo -B examples/demo/build -DCMAKE_PREFIX_PATH=<prefix>
cmake --build examples/demo/build && ./examples/demo/build/demo
SDL_VIDEODRIVER=dummy ./examples/demo/build/demo --ticks 120   # 无头跑一截

# 截帧看版面:三页各一张(P6 PPM),不用手点
./examples/demo/build/demo --ticks 20 --shot home.ppm
./examples/demo/build/demo --ticks 20 --visit 3   --shot detail.ppm   # 深链进详情
./examples/demo/build/demo --ticks 20 --branch 1  --shot settings.ppm # 落到设置分支

# 过渡动画:slide(默认)/ fade / none
./examples/demo/build/demo --transition none

# 数据序列的种子:同一个 seed 就是同一串(截帧/CI 要复现就靠它)
./examples/demo/build/demo --seed 7
```

**框架不碰 SDL** —— 窗口、像素搬运、事件读取都在 `src/platform/sdl_port.c`。
那正是接自己的屏和触摸时要写的那层,所以它留在 demo 里当样本,不进框架;
换到板子上就是把 SDL 换成 fbdev + evdev,外面的应用代码一行不动。

## 11. 构建与包

```cmake
find_package(shrewd-lv-view CONFIG REQUIRED)
target_link_libraries(app PRIVATE shrewd-lv-view::shrewd-lv-view)
```

一个 `CMAKE_PREFIX_PATH` 解掉整套(lvgl / shrewd-basic / 框架 / 组件库都装在
同一个前缀)。**外部库一律 `find_package`,不 `add_subdirectory`。**

自检:`tools/check-style.sh`(clang-format / clang-tidy / 条件括号),
`ctest --test-dir build`。

### 交叉编译(arm64 / arm32)与 qemu 验证

目标是嵌入式 Linux,那就得证明它在 ARM 上**编译得过、跑得对** —— 只在 x86 桌面
上绿是不够的。做法是交叉编译 + `qemu-user` 跑测试:

```sh
# 两个架构各一轮:交叉编译依赖 → 交叉编译框架与测试 → qemu 下跑 ctest
tools/cross-smoke.sh              # 或 tools/cross-smoke.sh armhf --clean
```

`CMake` 原生支持 `CMAKE_CROSSCOMPILING_EMULATOR` —— 工具链文件里设成 qemu,
**`ctest` 一行不用改**,每个测试二进制自动被 qemu 包一层。测试本来就是无头夹具,
不需要显示、不需要 SDL。

需要的包(交叉 g++ **必须一起装**,原因见下):

```
sudo apt install -y gcc-aarch64-linux-gnu g++-aarch64-linux-gnu \
                    gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf qemu-user
```

**重点是 arm32** —— 那里 `long` 只有 4 字节、`sizeof(long) != sizeof(void*)`,
把 `long` 当 `size_t` / 指针用的地方会现形。arm64 碰巧和 x86-64 同宽,**单跑它
这类问题一律测不出来**。

**踩到一个静默陷阱,记在这里**:工具链**只钉 `CMAKE_C_COMPILER` 是不够的**。
lvgl 是 `project(lvgl LANGUAGES C CXX)`,必然启用 C++;只钉 C 的话 CMake 会捞到
**宿主的 x86 g++**,于是编译用 ARM(库是对的)、`CMAKE_SIZEOF_VOID_P` 却按启用的
语言算拿到 8,`lvglConfigVersion.cmake` 烧进 `"8"`,**32 位的消费者做
`find_package(lvgl)` 时被判定「version: 9.6.0 (64bit) not compatible」而找不到**。
arm64 碰巧也是 8 字节,一路绿灯 —— 只有 arm32 能把它逼出来。
`cmake/toolchain-*.cmake` 两个都钉了 C 与 C++,`tools/cross-smoke.sh` 还加了预检,
缺工具直接把安装命令打出来。

**验不到的**:内核 / 驱动 / fbdev / evdev / 触摸屏(那是板子 BSP 的事,框架只认
`lv_display_t` / `lv_indev_t`,design.md §7.7)、大端(ARM 是小端,和 x86 一样)。
要验到内核那一层得 `qemu-system` + ARM 发行版镜像,那验的是 BSP 不是框架。

**SDL 的 demo 只在 x86 上跑** —— SDL2 交叉编译要装 ARM 的 `libsdl2-dev` 或自己编
一份,麻烦且不增加验证价值(它只是「怎么接显示/输入」的样本)。交叉验证的对象是
框架 + 测试 + 组件库。
