# Changelog

本项目所有值得注意的变更都记在这里。格式取自
[Keep a Changelog](https://keepachangelog.com/zh-CN/1.1.0/);版本号规则见文末
[版本策略](#版本策略)。

**「变更(影响消费者)」那一节是给已经在用的人看的** —— 每次破坏性改动都在那里,
不用翻 git。

---

## [Unreleased]

---

## [0.2.0] — 2026-12-03


### 新增:虚拟化列表的**回收** —— 不拆不建,只改指向

`item_height > 0` 的列表只物化可视窗口,滚动时窗口边缘原来要 teardown + build。
`list_desc_t` 加了 **`recycle`** 钩子:窗口里没用上的槽**改指**到新滚进来的项上,
widget 树原地不动。省的是每行一次 `lv_obj_create` + `lv_obj_delete` + 一串绑定,
主要收益在**长时间滚动不碎片化内存**。没给钩子就走老的 teardown + build。

配套新增 **`shrewd_lv_view_bind_retarget(obj, old_ref, new_ref)`**:把 `obj` 上指向
`old_ref` 的绑定改指向 `new_ref`。这是回收的另一半 —— 行绑的是**数据里的 ref**,
换数据就得改指向;改完**立刻重跑一次**(订阅是「读即登记、每轮重收」,不重跑就还
订在旧 ref 上,**新数据一变它不动** —— 这是个静默失效)。

两个 ref 的**宽度必须一样**,不是同一种槽位就报错;没找到绑定报 `NOT_FOUND`。
它不只给列表用:任何复用 widget 树、只换数据来源的地方都用得上。

实现上给绑定加了一条**存活链表**(`bind_retarget` 要按「widget + 原 ref」找到那条
绑定)—— 除此之外没人该遍历它。

`tests/test_list.c` 加两条:回收后 `build` 不再跑、旧槽全部改指、一棵都没拆;
`bind_retarget` 换指向后 b 变跟着变、**a 变不动了**。

### 新增:`SHREWD_LV_VIEW_REF_FIELD` / `SHREWD_LV_VIEW_REF_INIT` —— 压掉 ref 样板

能绑的字段是**槽位 + ref** 成对出现,逐字段手写三行是最明显的样板(真实项目
跑一轮时最挡路的一条)。这两个宏把它压到两行:声明用 `REF_FIELD` 一行一对、
`REF_INIT` 一行指好。**只适用于标量** —— 数组写不进宏,自己写两行。

### 修:脚手架模板把页面根写死成屏宽

`template/app/src/views/home.c` 里是 `lv_obj_set_size(root, LV_HOR_RES, LV_VER_RES)`
—— 页面一旦被壳的内容区包住就对不上;而且**这是最常踩的那个坑**:
不给尺寸 `lv_obj_create` 拿 `LV_DPI_DEF`(130×130),内容被裁进左上角。模板改成
`lv_pct(100) × lv_pct(100)` 并写清了为什么。

### 改:demo 的采集数据改成「乱序 + 偶发批量 + 随机游走」

原来是一路从上往下、一次一台、数值是锯齿波 —— 好复现,但一眼假,而且**没演到**
两条真实路径:突发批量(一次推一批)和乱序到达。现在:

- **乱序**:设备号随机,不是一路从上往下;
- **偶发批量**:多数一次一条,隔三差五一次推 2~8 条 —— 这才把
  **drain 一次落一批 ref** 那条路径演到;**一批里各台不重复**(起随机点走奇数
  步长,设备数是 2 的幂所以两两不同)—— 一轮采集本来就是每台各读一个数;
- **随机游走**:在上一次的基础上 ±5 并夹在 0..100,比纯随机像真的遥测,眼睛也
  追得上。基准取采集线程**自己的镜像**,不读 UI 线程写的槽位(§15)。

`--seed N` 决定这一串:**同一个 seed 就是同一串**(实测两次跑出的序列逐条一致)。
注意它保证的是**值的序列**,不保证「某一帧之前落了几条」—— 采集线程是真线程,
调度会让落点前后漂几帧。

顺带修:初始电量 `20 + 17*i` 会算出 105 / 122 / 139,**超出 slider 的 0..100
量程**,第一帧 gauge 顶满。改成 `20 + 10*i`。

### 新增:页面过渡动画(默认关)

`shrewd_lv_view_nav_set_transition(nav, kind, duration_ms)`,`FADE` / `SLIDE` 两种
(`SLIDE` 前进从右进、后退从左进)。**默认不动画** —— 嵌入式上动画要花 CPU 和
内存,由应用自己开。

**一条要紧的规矩:导航状态立刻变,动画只管画面。** 守卫、释放策略、焦点、恢复
都不认识动画 —— `nav_depth()` 在 `nav_pop()` 返回那一刻就减了,不是播完才减。

动画唯一改变的是**拆树的时机**:退场的 widget 树要**活到动画结束**才拆(不然
一闪就没了),所以动画期间多占一份内存;`nav_dispose()` 兜底把没走完的拆掉,
不留树。被盖住的那层(push 时的下层)也走退场。

实现上把「拆一棵树」抽成了 `entry_destroy_core(root, page, focus)` —— 栈条目
本身马上会被弹掉(内存给下一次 push 复用),所以动画得把这三样东西带走自己拆。
`tests/test_transition.c` 四条:不开动画当场拆 / 开了动画栈立刻变而树活到结束 /
没走完就 dispose 兜底拆干净 / 关掉动画回到即时销毁。

### 修:测试夹具的假时钟从来没生效过

`lvgl_fixture_init()` 把 `lv_tick_set_cb()` 放在了 `lv_init()` **之前**,被
`lv_init()` 冲掉 —— `lv_tick_get()` 永远是 0。**动画、定时器全停在原地,而且
不报错**:之前那些测试不需要时间就都过了,谁也没发现。写过渡动画的单测才把它
逼出来(动画只应用起始值就再也不动)。挪到 `lv_init()` 之后就好了。

### 新增:i18n —— 界面文案的多语言

多语言的本质是**语言也是状态、文案是它的派生**。所以换语言就该跟换页一样:一次
`ref_set`,所有标签自动跟着变 —— 不手动同步、不遍历 widget。

**表归应用、机制归框架**:

- 表是 `语言 × 文案键` 的二维数组(行主序),应用定义、编译期常量;
- `shrewd_lv_view_i18n_t` 持有**当前语言**的一个可绑定 ref;
- `shrewd_lv_view_bind_label_key()` 把标签绑到那个 ref 上;
- `shrewd_lv_view_i18n_set_language()` / `set_language_by_name()` 换语言;
- `shrewd_lv_view_i18n_text()` 取一条文案(越界一律给 `""`,**不给空指针**);
- 壳的 tab 也走它:`shrewd_lv_view_shell_add_tab_key()`。

demo 的设置页加了「切换语言」,一次按键整屏(含 tab 栏)一起翻 —— 截帧可验。
`tests/test_i18n.c` 六条:查表 / 绑定跟随 / 换语言一次全换 / 按语言名换 /
越界给空串 / 绑定随 widget 自清。

### 变更(影响消费者):ref 的持有方式分了两套,`ref_init` 改名

来自设计评审:原来只有「借用」这一种 —— 用户的数据必须在固定内存里,而且
**用户还得管它的生命周期**。补上「持有」那一半:

- `shrewd_basic_reflect_ref_bind()` —— 借用外部内存(原 `ref_init`,
  **改名让语义看得出来**;`ref_init` 保留为废弃转接);
- `shrewd_basic_reflect_ref_own()` —— **ref 分配、`ref_dispose` 释放**,
  调用方只走 get/set,不再拿裸指针 —— 生命周期负担消失;
- `ref_rebind()` / `ref_dispose()` / `ref_size()` + 标量便捷
  `set_i32`/`get_i32`/`set_u32`/`get_u32`。

**三条语义定死**:`bind`/`own` 是初始化(清订阅链);`rebind` 保留订阅(它才是
"换个数据来源");宽度是 ref 身份的一部分。

**这是跨仓变更**(API 在 shrewd-basic),`ref_t` 结构也长了字段 ——
**消费者要重编**,两边都记在「变更(影响消费者)」里。

**同时把范式改对了**:「状态放在页面自己的 struct 里」不该是通用范式 ——
数据来自总线时,那就是让页面持有 Model 的副本,把数据中心架空了。guide §3
重写成「**数据只有一份**」+ 判据 + 反模式,并给了
`examples/store/device_store.h` 这个**零拷贝**的参考实现(不是 API)。

style gate 也加了 **doxygen 门禁**:公开接口缺注释直接红(以前只查格式和括号)。

### 变更(影响消费者):`shrewd_lv_view_target_t` 加了 `ctx_free` 字段

绑定的 `ctx` 之前只能是**静态配置**(值传递);现在允许**为每条绑定单独分配**,
`ctx_free` 在绑定消亡时一起还掉(§3:绑定随 widget 自清)。i18n 的
`bind_label_key` 正是第一个用例 —— 「哪张表 + 第几条」两段上下文。

**这是 ABI 变更:结构体变大了。** 用旧头编出来的消费者照旧填它的 target,
`shrewd_lv_view_bind()` 按新尺寸拷贝就**越界读到垃圾函数指针**,崩溃在
`binding_free` 里(实测过:调用一个栈地址)。**改公共结构体,所有消费者都要重编。**
本项目预 1.0,API 自由演进;CI 是从零构建,不受影响。

### 变更(影响消费者):`shrewd_lv_view_list_desc_t` 加了 `recycle` 字段

虚拟化列表的**回收**用它(§新增:虚拟化列表的回收):窗口里没用上的槽改指到
新滚进来的项上,widget 树不拆不建。**给了钩子才有这待遇** —— 不给就走原来的
teardown + build,现有行为不变。

**同上一条一样是 ABI 变更:结构体变大了。** 用旧头编出来的 desc 少一截,
`shrewd_lv_view_bind_list()` 按新尺寸读它的 `recycle` 就**越界读到垃圾函数指针**
—— 和 `target_t` 那次是同一个形状。**凡是自己填 `shrewd_lv_view_list_desc_t`
的代码都要重编**(那就是所有用 `bind_list` 的人)。

两笔 ABI 变更(`target_t` 的 `ctx_free`、`list_desc_t` 的 `recycle`)都在
0.2.0 之前,**一次重编**处理掉即可。

### 新增:交叉编译验证(arm64 / arm32 + qemu)

目标是嵌入式 Linux,那就得证明它在 ARM 上**编译得过、跑得对** —— 只在 x86 桌面上
绿不算。`tools/cross-smoke.sh` 两个架构各一轮:交叉编译依赖 → 交叉编译框架与测试
→ **qemu 下跑 ctest**。CMake 的 `CMAKE_CROSSCOMPILING_EMULATOR` 一设,ctest 一行
不用改(测试本来就是无头夹具,不需要显示)。

- `cmake/toolchain-arm64.cmake` / `cmake/toolchain-armhf.cmake`;
- `tools/build-deps.sh` 加 `--toolchain` 与 `--build-tree`(**每个架构要自己的
  前缀与构建树**,否则 ARM 的依赖会装到宿主前缀里、构建树互相覆盖);
- `tools/cross-smoke.sh` 加预检:缺工具直接把 `apt install` 命令打出来;
- CI 加一步,arm64 + arm32 各跑一轮。

**两个架构都是 13/13 全过,arm32 零警告**(`-Wconversion` 等全开)。

**重点在 arm32**:那里 `long` 只有 4 字节、`sizeof(long) != sizeof(void*)`,把
`long` 当 `size_t` / 指针用的地方会现形。arm64 碰巧和 x86-64 同宽,单跑它这类
问题一律测不出来。

### 修:交叉工具链只钉 C,漏了 CXX —— 32 位消费者找不到 lvgl

**arm32 逼出来的一个静默陷阱。** lvgl 是 `project(lvgl LANGUAGES C CXX)`,必然
启用 C++;工具链只钉 `CMAKE_C_COMPILER` 的话 CMake 会捞到**宿主的 x86 g++**:

- 编译用 ARM 交叉 gcc → **库是对的**(实测 `ELF 32-bit ... ARM, EABI5`);
- 而 `CMAKE_SIZEOF_VOID_P` 按**启用的语言**算,拿到 8;
- 于是 `write_basic_package_version_file` 把 `"8"` 烧进 `lvglConfigVersion.cmake`;
- 32 位的消费者 `find_package(lvgl 9.6)` 时被判定
  「version: 9.6.0 (64bit) … not compatible」,**直接找不到包**。

**arm64 碰巧对**(它本来就 8 字节),一路绿灯过去 —— 要不是跑 arm32,这个坑会
一直躺着。两个工具链现在都钉 C 与 C++;修完 arm64 / arm32 的包版本文件分别是
`8` / `4`,各自正确。

### 新增:焦点组 —— 按键 / 编码器导航

没有触摸的板子靠按键或编码器操作,那就要 LVGL 的焦点组。框架负责**让焦点跟着
导航走**(和标题栏同一个道理:导航状态的绑定):

- 每一层(栈条目)一个组,建在 `create()` **之前**、随这一层销毁 —— 和 widget
  树同生共死(§8.3:同一页面可在栈里出现两次,状态记在条目上),退回上一页时
  焦点自然回到上一页原来的位置;
- 换页时把活动层的组挂到**登记过的 indev** 上(`shrewd_lv_view_focus_register`,
  只认 KEYPAD / ENCODER —— 指针设备点哪算哪,不需要组);
- **常驻控件**(壳的 tab 这类不归任何页面的)登记一次(`shrewd_lv_view_focus_share`),
  换页时自动挪进新的活动组;`lv_group_add_obj` 会从旧组摘掉,挪是幂等的。

应用只做两件事:`create()` 里 `lv_group_add_obj(p->focus, obj)`,以及把 indev
交出去。新增 `shrewd_lv_view_nav_focus()` 取当前活动层的组。

**顺带修了一处真 bug**:复用缓存层时 `page->focus` 没指回来 —— 同一个 page
实例递归入栈时指针会被另一层占走。(单测先撞上,是测试自己写错释放策略才暴露的。)

**踩到三个坑**,都写进 guide.md 了:

1. 默认主题的焦点描边挂在 `LV_STATE_FOCUS_KEY`(只有 `lv_gridnav` 会设),焦点组
   给的 `LV_STATE_FOCUSED` **一个框都没有** —— 按键导航会看不见自己在哪。
   demo 的主题补了一条描边;
2. **键义映射是应用的事**:LVGL 约定方向键发给控件、`LV_KEY_NEXT/PREV` 移动焦点;
   demo 的四向键映射是「上下换控件、左右调值」;
3. **合成按键要一按一放**,连着只报按下会被当成一次长按。

demo 端口加了**按键 indev**(`sdl_port_tap` 合成按键走真路径),`--keys N` 无头
走 N 个控件,截帧上看得见焦点框。自检会验「组非空 + 按键设备挂在活动组上」。

### 新增:中文字体子集(`tools/build-font.sh`)

LVGL 自带的 Montserrat 只有拉丁字形,**中文一律是方块**。而中日韩有几万个字,
整套塞进嵌入式里不现实 —— 现在做**子集**:扫描源码字符串字面量,把真正会显示的
字生成进一个小字体(`examples/demo/src/font/demo_cjk_font.gen.{c,h}`,64 个汉字 +
ASCII,16px)。

- `tools/build-font.sh` 一条龙:fontTools 从 Noto 的 `.ttc` 抽出简体那面 →
  扫字符集 → `lv_font_conv` 生成。**改了界面文案就重跑一次**。
- **`--no-compress` 必须加** —— 默认的压缩位图(`bitmap_format = 1`)要
  `LV_USE_FONT_COMPRESSED`,本工程没开,于是**文字排得出位置却一个像素都不画**
  (静默失败)。脚本生成完会自己查一遍。
- 字体是**应用**的决定,不进组件库:demo 用 `lv_theme_default_init(..., &font)`
  按字体重建默认主题,再让组件库的主题叠上去。
- 教程补了「中文:字体子集」一节(guide.md §10),连同两个坑一起写清楚。

### 修复:demo 版面失衡 —— 尺寸不再写死,一律随容器推导

四条叠在一起,所以看着整屏都歪:

1. **页面根没给尺寸** —— `lv_obj_create` 不设尺寸就拿 LVGL 默认值
   `LV_DPI_DEF`(130×130),三个页面全被裁进左上角一小块,右边一片空白。
2. **组件库按屏幕算宽度** —— `demo_card` 用 `LV_HOR_RES`、`panel_summary`
   的 gauge 写死 300;组件嵌面板、面板嵌页面,每层宽度都不一样。
3. **壳的 flex 竖排被主题撑开** —— 默认主题给 obj 样式塞了 `pad_row`,
   header/content/footer 之间多出 10px 缝,**底栏被顶出屏外**(tab 点不到)。
4. **tab 不拉伸** —— 底栏是 flex 横排,按钮按内容定宽,全挤在左边。

改法:页面根 `lv_pct(100)×lv_pct(100)` 占满容器、三页改 flex + `lv_pct` 排版、
组件库宽度跟父走、壳的 `pad_row/pad_column` 显式归零、tab `flex_grow` 均分底栏。
顺带修了 tab 高亮配色(LVGL 里按钮默认态用 `color_primary`、选中态用
`color_secondary`,拿灰色当 secondary 会让"当前 tab"看着像没选中)。

**诊断工具**:demo 端口补 `sdl_port_shot`(导出 P6 PPM),`--shot FILE` /
`--branch N` 让三页都能一键截出来对 —— 改版面要看得见,不靠猜。



### 新增

- **组件库样板** `demo_gauge` **自己画**了(`LV_EVENT_DRAW_MAIN` + `lv_draw_rect`,
  不再拿子 widget 当替身)—— 控件作者照它写就行。
- **诊断**(design.md §15):`shrewd_lv_view_nav_dump()` 一行一条打出每个分支与
  模态栈(标出当前分支、栈顶、widget 是否已建);`shrewd_lv_view_bind_count()`
  给泄漏排查用。框架不绑 stdio,一行文本交给调用方。

### 新增:LVGL 官方 demo 跑在本框架上(`examples/lvgl-demos`)

`lv_demo_widgets()` —— LVGL 自带的控件总览 —— 挂在我们的 SDL 显示/输入接入上,
**能看见画面**:tab、资料卡、表单、滑块、图像都真的画出来。

- `config/lv_conf.h` 打开 `LV_USE_DEMO_WIDGETS` 与它要的 Montserrat 字体;
- **`LV_MEM_SIZE` 从 64KB 提到 2MB** —— widgets demo 吃得多,64KB 会崩在
  `lv_obj_add_style`(池耗尽)。纯应用可以小得多,按界面规模调;
- `--shot out.ppm` 导出一帧,CI 用它确认"真的画出来了"。

### 新增(二轮审查带出来的两个能力缺口)

- `shrewd_lv_view_bind_label_int()`:**把数字绑到 label**。没有它,`int32_t` 交给
  `bind_label_text` 会被当成 C 字符串读(demo 的电量列就是这么坏的)。
- `shrewd_lv_view_ref_sync()`:**安全地重广播槽位现值**。等价于
  `ref_set(ref, ref->slot, size)`,但那种写法是 `memcpy(x, x, n)` —— 重叠拷贝是 UB。

### 工程:示例自检 —— 堵住"CI 只验退出码"的盲区

四轮审查里有一条 bug(**原型的设备列表一直是空的**)而 **CI 全程是绿的** ——
因为 CI 只看进程退出码,界面坏了照样 `exit 0`。现在两个示例**自己验自己**:

- 原型:列表行数必须等于设备数、栈深必须对;
- demo:设备列表必须非空、栈必须非空。

**退出码非零就红** —— CI 那两步本来就在跑它们,不用改 workflow。
变异验证过:把列表置空,立刻 `FAILED list has 0 rows, expected 4`。

### 测试工具(不引测试框架)

- **`tests/check.h`**:共享断言。`check_eq_i32/u32/ptr/str` **带期望值与实际值** ——
  以前只有 `FAIL <描述>`,看不到差多少,排查时得自己临时加 printf。
- **`tests/fault_alloc.{h,c}`**:**分配器故障注入**。四轮审查里至少五条 bug 躲在
  "分配失败"这条路上,而测试一次都没走过 —— 缺的是注入器,不是测试框架。
  注入器**直接定义 `malloc`/`calloc`/`realloc`**,静态库里来的调用也解析到这里
  (试过 `-Wl,--wrap`,对 `libshrewd-basic.a` 里的调用一个都没接到)。
- `tests/test_fault.c` 三条:error path 的 push 不许弄坏栈、失败的 bind 不许留
  悬垂钩子、坏快照不许半截生效。**变异验证过**:摘掉 `entry_abort` 立刻红。

**为什么不引 GTest / CMock**:GTest 是 C++,而"纯 C"是本项目的产品属性;
CMock 的 mock 掉 LVGL 等于不测了 —— 依赖都得真跑才可信。缺的从来不是组织方式。

### 修复(四轮代码审查,含 valgrind 实测的 use-after-free)

**内存安全**

- **`binding_apply` 会在 effect 运行中释放它自己** —— 绑定里嵌着 effect,而
  `react_effect_run` 在 fn 返回后还要写 `effect->react_flags`。上一轮的"延后释放"
  改得不彻底(valgrind 实测仍在读写已释放的 `react_flags`)。现在改成**挂进待释放
  队列**,在下一个安全点(新一轮绑定开始 / `shrewd_lv_view_bind_gc()` / `app_step`)统一放。
- **`changed_event == 0` 被 LVGL 当成 `LV_EVENT_ALL`** —— 通用 `shrewd_lv_view_bind`
  若给了 `read` 却不给事件,读回会在每次绘制/删除时都跑一遍,删除那次还会摸到刚
  释放的绑定。现在**没给事件就当单向**。

**语义**

- **`pop_until` 遇守卫 CONSUME 会死循环** —— `nav_pop` 被吃掉时返回 OK 但深度不变,
  循环就一直弹同一个。现在认出"深度没变"就收手。
- **`nav_pop` 忽略 GUARD_REDIRECT** —— 守卫说改道却被当成放行。现在改道到
  `req.redirect`,没给目标就拒绝这次 pop。
- **`switch_branch` 不问守卫** —— tab 一点就把没保存的改动丢了。现在换分支也算
  "离开当前页",问一次守卫。
- **`nav_replace` 失败后没把下一层重新激活** —— 那层还藏着,界面空白,下次 pop
  还会把 exit 跑第二次。现在退层后重新激活新的栈顶。
- **`enforce_cache` 在模态压着时会拆掉分支顶层** —— 它虽然被盖住但还活动着。
  现在两个都算受保护。

**示例 / 工具**

- **原型的设备列表一直是空的**:`home_at`/`home_key` 把 `home_page_t *` 强转成
  `home_source_t *`,等于拿 `base.desc` 当 `device_t **` 读。**进程仍退出 0,CI 看不出来**。
- **原型的采集线程**:`g_running` 没同步(数据竞争)、`pthread_create` 失败后
  `stop` 还去 join 空句柄 —— 同 demo 那两条。
- 两个示例的收尾顺序:`nav_dispose` 前后壳的 widget 要拆,否则重跑 `nav_init`
  会丢订阅链。
- `bench.c` 里"删了会崩"的注释已过时(根因是 lv_conf 不一致,已定位并加门禁),
  改成不误导人的说法。
- 已被外部删过的行不再二次 `teardown`;写回回调注册失败不再**静默降级成单向**。

### 修复(三轮代码审查)

**内存安全**

- **`binding_apply` / `list_apply` 的尾部写回是 use-after-free**:`target.write`
  的回调可能同步把 widget(连带本绑定)删掉 —— 例如控件 setter 发事件、
  事件处理器弹掉页面。现在 DELETE 钩子发现"正在写"就只标 `disposed`,
  由 apply 那边**在回调返回后**收尾释放。
- **激活半途失败会漏 widget 树**:`create()` 建完树才返回错误、或 `create` 成了
  而 `enter` 失败,树会永远挂在 host 上、`desc->destroy` 也不跑。现在有 `entry_abort` 收尾。

**语义**

- **`stack_clear` 不再给失活层重复跑 `exit`**:只有**真活动**的那层栈顶还活动着,
  其余分支的顶层早在 `switch_branch` 时就 exit 过。
- **`nav_restore` 整体生效或整体不生效**:解析一半失败就**回滚成空栈** —— 断电
  恢复拿到的正是半截文件,半截生效会留"幽灵页面",`persist.c` 说的
  "坏文件不会半截生效"现在是真的。
- **`nav_restore` 不再漏掉多余的分支栈**:快照里的分支比现在少时,多出来的
  `entries` 数组会被释放(之前只有 dispose 够得着)。

**其余**

- **采集线程的时序**:`g_running` 必须在 `pthread_create` **之前**置 1,否则新线程
  可能先跑起来读到 0、一次都不进循环就退出。
- `bind_tab_bar` 补上 ref 宽度校验(与其余便捷绑定一致)。
- 详情页的 id 越界时不再沿用上一台设备。
- `stack_push` 的注释与代码不一致(说"旧栈顶先失活",实际是新页先激活)—— 已对齐,
  并写清为什么是这个顺序。
- **`nav_dispose` 的约定**:它会把 nav 内嵌的 ref 一并清零,壳的标题/tab 高亮若还
  绑着,要先拆再 dispose(否则重跑 `nav_init` 会丢订阅链)。

### 修复(ASAN 进 CI 时顺带查出来的)

- **测试从不调 `nav_dispose`** —— 6 个用例的 `stack->entries` 全漏着(每个 448
  字节)。`nav_dispose` 本来就负责连 widget 一起清,是测试没用对。已补齐。

### 修复(二轮代码审查:测试 / 示例 / 脚手架)

**脚手架(这两条让生成的工程根本编不过)**

- **占位符写成了 `@APP_PREFIX @` / `@APP_GUARD @`**(多一个空格),而 `new-app.sh`
  的 sed 只认 `@APP_PREFIX@` —— **每个生成的工程都编不过**,13 处字面量原样留着。
- **`--bare` 生成的工程编不过**:删掉 home 之后 `app.c` 还 include 它、CMakeLists
  还把 `src/views/home.c` 列进源文件。现在 home 在 CMake 里按"文件还在不在"决定
  加不加,`--bare` 只负责删文件与摘引用。

**示例 / 组件库**

- **demo 点行进详情看不到那台设备**:`g_detail_desc.param_type` 是 NULL,导航层会把
  参数丢掉,`create()` 永远拿到 NULL。已声明 int32 参数类型,并给 id **加了范围校验**
  (`--visit` 与快照里的 id 不可信)。
- **demo 的电量列显示的是乱码**:把 `int32_t` 绑给了 `bind_label_text`。改用新的
  `bind_label_int`。
- **`demo_card_create` 在 `title` 为 NULL 时崩**(只传 `level_ref` 的 v-model 用法)。
- **`panel_summary_create` 失败路径留悬垂指针**,之后 dispose 会二次删除。
- **`demo_tokens` 出厂是全 0**,不调 `demo_theme_init` 就做出高度 0 的卡片。
  现在出厂即默认值,与 `demo_tokens_default` 同源。
- **采集线程的 pthread 错误路径**:`pthread_create` 失败后 `stop` 还会去 join 一个
  没启动过的句柄。原型的 `feed.c` 同病。
- **采集线程的数据竞争**:它读 UI 线程也在写的 `battery_val`;`g_running` 也没同步。
  改成 `_Atomic` + 采集线程用自己的计数。

**工具 / 测试**

- **`template/` 被排除出格式检查** —— clang-format 会把带 `@VAR@` 占位符的模板改坏
  (之前 `home.h` 那处怪改动就是这么来的)。
- `bench.c` 的注释说「不能删 box」,代码却删了 —— 对齐成不删。
- **拿槽位当源的 `ref_set`**(`memcpy(x, x, n)`)全部改成 `ref_sync`,共 20 处。
- `SHREWD_APP_BUILD_TESTS` 之前是个没人声明的 option,已补 `option(...)`。

### 工程

- **ASAN 进 CI**:框架测试在 `-fsanitize=address` 下再跑一遍,自动抓
  use-after-free / 越界 / 双重释放。**变异验证过**:引入一个 double-free 立刻红。
  - `allocator_may_return_null=1`:`test_errors.c` 会故意申请 `SIZE_MAX` 验错误码
    透传,ASAN 默认把超大分配当错误报。
  - **`detect_leaks=0` 暂时关着**:`shrewd_basic_dbus_mount` 有已知泄漏(4 字节
    store,`unmount`/`destroy` 后仍在),那是 **shrewd-basic** 的问题、被
    `deps/versions.lock` 钉住,开着会让门禁天天红。**待办**:那边修好、钉子往前
    挪之后,把 `detect_leaks` 改回 1。

### 修复(一轮代码审查清出来的 13 个)

**崩溃 / 内存安全**

- **恢复不再信快照的 count**:按栈深上限先拒,`stack_reserve` 的倍增也加了溢出
  保护 —— 坏快照在 32 位上会让它绕回 0 **死循环**。
- **恢复的 `params_size` 要与页面声明的宽度一致**(`0` 表示无参数):否则
  `create()` 会拿一个比结构还小的缓冲去读。
- **`bind` / `bind_list` 的失败路径会摘掉已挂的事件钩子**再释放 —— 之前会留着
  指向已释放绑定的回调,删 widget 时 use-after-free。
- **失败的 `push` / `replace` 不再把栈弄坏**:先激活、成功才提交;失败时条目
  原样(或退一层),不留半截。

**语义 / 泄漏**

- **同一 page 实例可以同时在栈里两层**(递归 `a→b→c→a`):widget 树改记在**栈条目**
  上,不再共用 `page->root` —— 之前后一次 create 会覆盖先一次,销毁时还会拆错。
- **出栈即销毁**:`nav_pop` 现在无条件拆掉离开的那层。释放策略只管"被盖住"
  那一下;RESIDENT/CACHE 的树之前会永远挂在 host 上。
- **列表的 `teardown` 不再漏**:容器删除 / 外部删除那两条路也会调它(之前只有
  对账那条调),而且**没有实例也调** —— 它是"拆子项前的收尾",不只是释放钩子。
- **虚拟化滚动不再攒死槽**:槽位表会复用空壳,之前只往后追加,滚一遍长列表
  就攒下几万个。
- **`stack_clear` 不再重复 `exit`**:只有栈顶走失活,其余的早已失活过,直接丢。
- **`nav_replace` 同名页整层重建**而不是只换 params —— 之前界面显示旧内容、
  快照存的是新参数,两边对不上。
- **`enforce_cache` 的预算改成按 desc 算**,并且**不动当前栈顶** —— 之前会把
  用户正在看的那页的 widget 树拆掉。
- **被盖住的 RESIDENT/CACHE 现在会隐藏**(`lv_obj_set_hidden`)—— 之前还看得见、
  还点得到。

**小问题**

- `nav_publish` 不再 `memcpy(x, x, n)`(重叠拷贝是 UB)。
- `bind_label_text` / `bind_slider_value` / `bind_textarea_text` 补上 ref 宽度校验。
- `shrewd_lv_view_nav_register` 在 `view.h` 里声明了两次,删掉一处。

---

## [0.1.0] — 2026-11-29

首版。API 仍处 pre-1.0,**自由演进**。

### 新增

- **绑定**:机制单点 `shrewd_lv_view_bind()` + 便捷函数
  (`bind_label_text` / `bind_slider_value` / `bind_textarea_text` / `bind_tab_bar`);
  v-model = 把 ref 递进参数里。`applying` 抑制、`LV_EVENT_DELETE` 自清都在机制里。
- **`shrewd_lv_view_bind_prop()`**:任意 LVGL property 直接接上绑定(自定义控件的
  属性也一样),**带类型校验** —— ref 宽度与属性声明的类型不一致直接拒。
- **列表**:对账原语 `shrewd_lv_view_bind_list()`(按 key 增删复用、顺序只挪不重建、
  条件渲染退化形态),以及**虚拟化**(`item_height > 0`,内存 O(可视) 而非 O(总数))。
- **跨线程桥**:`post`(任意线程)/ `drain`(UI 线程),`bind_dbus` 一行接 sb_dbus。
- **页面管理**:四阶段生命周期、三种释放策略、`push` / `pop` / `pop_until` /
  `remove_until` / `replace` / `modal_push`、分支(tab)、守卫四种结果、栈快照
  `nav_save_size` / `nav_save` / `nav_restore`。
- **壳**:`shrewd_lv_view_shell_create()` / `shell_add_tab()` —— 标题栏与 tab 高亮
  都是导航状态的绑定,不手动同步。
- **组件生态**:`shrewd_lv_view_slot_fn`(槽);片段(状态 struct + 创建/销毁)与
  控件(`lv_obj_class_t`)两种产出物;组件库是普通 C 库、`find_package` 导入
  (`examples/component-lib` 是样板)。
- **脚手架** `tools/new-app.sh`:默认 main + 可切的线程形态。
- **样例**:`examples/prototype`(倒推 API 手感)与 `examples/demo`
  (可交互 SDL 窗口)。
- **门面**:CI 全链路、doxygen 文档站、`docs/api.md` 与 `docs/guide.md`、
  性能/内存基线 `docs/benchmarks.md`。

### 变更(影响消费者)

- **`shrewd_lv_view_target_t` 的 `write` / `read` 多了一个 `void *ctx`**,
  且 `shrewd_lv_view_bind()` 改为**按值拷贝** target —— 每条绑定可以有自己的配置,
  不再需要一个比绑定活得久的静态表。自定义 target 的写法要跟着改。
- **`shrewd_lv_view_nav_remove_until()` 的语义定为「压栈并清下层」**(对齐 Flutter
  `pushAndRemoveUntil`),签名是 `(nav, page, params, pred, ctx)`;`pred` 传 NULL
  表示锚点以下全清。
- **`shrewd_lv_view_list_desc_t` 多了 `item_height`**:0 是原行为(全量建),
  `> 0` 开启虚拟化。
- **错误码段定为 `-0x6000..-0x6fff`**(仓内再按 `-0x6Mxx` 分模块);
  **shrewd-basic 的失败原样透传,不跨层重编码** —— 之前被压成 `ARG_INVALID` 的
  上游错误现在会原样回来。
- `demo_card_create()` 多了 `slots` 形参(该样板已移入 `examples/component-lib`)。

### 修复

- 列表绑定的**容器删除路径 use-after-free**:容器的 DELETE 先释放绑定,子项的
  DELETE 钩子还在读它(ASAN 实测)。释放前先摘钩子。
- `lv_conf.h` 与已安装的 lvgl **不一致会静默写坏内存**(它是 lvgl 的 ABI 配置)。
  加了 configure 期一致性门禁;**改了 `config/lv_conf.h` 就要重跑
  `tools/build-deps.sh`**。

---

## 版本策略

| | |
|---|---|
| **`0.x`(现在)** | **API 可以变**。每次破坏性改动都进上面的「变更(影响消费者)」,不藏在 git 里。 |
| **`1.0` 起** | 同一 major 内**源码兼容**。**ABI 不承诺** —— 嵌入式上大家都是从源码编。 |
| **依赖** | 由 `deps/versions.lock` 钉住。升依赖不算破坏性改动,但会记在这里。 |
| **配置** | `config/lv_conf.h` 是 lvgl 的 **ABI 配置**;改它必须 `tools/build-deps.sh` 重建依赖(CMake 有门禁会咬)。 |

**什么时候到 1.0**:等真实项目用过一轮、`docs/guide.md` 里那些坑都填平之后。
在那之前别把版本号当承诺。
