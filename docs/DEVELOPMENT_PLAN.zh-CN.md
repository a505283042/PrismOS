# PrismOS 开发计划：独立 APP 功能与可下载主题生态

> **整合基线说明（2026-11-24）：** 新基线为 `8664f26`，包含 Aster 主线/F1（`2ff46e1`）、G1（`9655a48`）及 H1（`e97f82f`）全部分支最终优化。原准备工作与 P1.1、P1.2.1 代码已按原顺序保留，提交 ID 因重建历史而变化。整合版后续 P1.2.2 至 P1.2.4 已由用户确认实机验收通过；新增提交仍须逐阶段回归。H2 封面任务未实现，未扩大当前开发范围。


版本：v0.5.2 ｜ 2026-11-30 ｜ 当前唯一实施计划，替代 v0.5.1；补充 APP 通用主题组件与分层适配策略。
本文为设计及验收要求。实施状态以各阶段进度为准；拟议接口、目录及未验收功能不代表已通过测试。

## 1. 项目目标和范围

一个系统核心、一套 APP 功能逻辑、多种完整表现形式。保留 Aster 系统核心与现有 APP 兼容性，将桌面、系统界面及支持适配的 APP 表现层逐步与功能逻辑分离。用户从服务器选择并下载完整主题，设备同时按需下载本机已安装 APP 对应的主题 View 分包；没有匹配分包、分包不兼容或无法下载时，APP 使用自带界面。手绘/涂鸦、黏土拟态、像素、蒸汽波等风格均可拥有独立布局、动画、控件和导航，而不是仅换配色。

- 内置 FLUX 永久作为默认及离线救援桌面，外部桌面主题不要求重新烧录固件。
- APP 功能包自带完整默认 View；独立 APP View 通过稳定 Theme ID + APP ID + View API 兼容性匹配，不复制业务逻辑。
- 字体和提示音可独立下载、选择及恢复默认；主题建议值不覆盖用户明确选择。
- 本地加载及兼容回退先于网络发布；下载、校验、版本管理统一由宿主处理，复用已有 Aster 基础设施。

首发验证板为 FakePod Nano Pro（ESP32-S31，ESP-IDF 6.1，460×460 CO5300）；维持原 ESP32-S3 Zephyr 和 ESP32-P4 ESP-IDF 构建兼容。保留 Aster ABI 4.5.0 对旧 APP 的兼容性、WAMR AOT、原应用安装路径、核心音频、HAL、LCD 16 行乒乓流水线及回退开关。新增接口采用可选、版本化扩展，不修改旧 ABI 语义。

本期新增范围仅限主题及 View 的受控运行和资源分发；不建设任意代码通用插件框架，不重构 HAL/BSP、实时音频、服务注册、全局 aster_* 命名，不做 S3 IDF 移植、OTA 或重建 SDK 工具链。现有 Aster SDK、APP 及模拟器按第 13 章继承至独立仓库。现有首次开机 11 项下载协议和 Aster 默认源继续兼容，独立 PrismOS 资源发布在 P4 验证后启用，不成为启动前置。不要求自建动态后端或全新商城；优先静态 HTTPS 索引及已有下载器。

## 2. 三层架构与 APP 功能/表现分离

| 层级 | 职责 | 复用方式 |
|---|---|---|
| 系统核心（System Core） | 设备、音频、网络、存储、应用运行时及生命周期、硬件抽象 | 沿用 Aster |
| 公共界面框架（UI Shell） | 显示/输入衔接、全局覆盖层、主题注册加载、View 匹配、安全切换 | 全部主题共用 |
| 主题表现层（Theme / View） | 桌面布局、通用控件皮肤、APP 专属资源及可选完整 View | 通用主题资源优先，专属 View 可选分包 |
| APP 功能层（APP Core，跨主题共用） | 业务状态、索引、数据、动作、存档；自带默认 View，并按需调用公共 UI 组件 | 各 APP 独立实现，所有主题复用 |

APP Core 是业务逻辑边界，不是另一套系统核心。主题首先提供一套全局通用的 Prism UI 视觉资源与组件皮肤，APP 通过统一组件 API 取得当前主题的按钮、图标、卡片、滑块、开关、列表、对话框、进度及背景等表现。不同 APP 保留自己的信息架构、页面布局和业务交互，但共享同一套主题视觉语言。只有需要完全不同布局、专属动画或交互的重点 APP，才额外提供 L3 独立 View。主题/View 经版本化接口调用 Shell 或对应 APP Core；Core 不引用具体主题，不能要求 APP 为每个主题复制一份实现。

```text
 静态 HTTPS 资源索引 → 统一下载/校验/安装 → TF 卡版本目录
                  │
  内置 FLUX / 外部桌面 Theme / 独立 APP View / 字体与提示音
                  │
   UI Shell / Theme Runtime / Prism UI Component API / Optional APP View Resolver
                  │               │
    公共主题组件/资源       APP Core + 默认布局
                  └───────┬───────┘
                     Aster System Core
              现有 HAL / BSP / WAMR / APP worker
```

Shell 继续使用唯一 UI 所有者，不创建平行 LVGL 实例、不为每套主题分配全屏缓冲。外部桌面及 View 的执行方式须经 P1.3.3/P1.4.1 验证后选择；不能把原生 C 回调直接传给外部 AOT 模块，也不能假定 WAMR 模块之间共享指针或线性内存。

## 3. 职责及状态归属

| 内容 | 归属 | 处理方式 |
|---|---|---|
| LVGL 显示实例、DMA/PPA、帧缓冲 | 原核心/现有 UI 宿主 | 保留，Shell 负责衔接而非重新创建 |
| APP 前台、启动/退出/安装、后台音乐 | 原应用与音频服务 | 保留原所有权与接口 |
| 桌面显示/隐藏、空闲等待、UI 事件调度 | Shell | 沿用原 worker 及调用顺序 |
| 系统按键、全局手势、息屏/唤醒 | Shell 与原电源服务 | 复用原实现，只有公共逻辑移出主题 |
| 快捷面板、Wi-Fi、蓝牙、退出确认、配网/救援 | 公共 UI | 保留现有组件和行为 |
| APP 目录、音量、亮度、电池、网络状态 | 核心状态/公共 UI 状态 | 使用原服务或快照，不另建重复真值 |
| 主题 ID、字体 ID、提示音 ID | Shell 个性化设置 | 独立持久化，使用现有 KV |
| 选中项、滚动位置、布局、动画 | 各主题 | 私有状态，不影响其他主题 |
| 系统字体、音效资源 | 公共字体/音效选择模块 | 复用原加载和播放通路 |

输入处理顺序：现有系统紧急操作及电源逻辑 → 公共覆盖层/快捷面板 → 当前 APP 或桌面主题。具体优先级以原行为回归为准。系统 Home/退出/恢复手势不可被主题劫持。主题可消费其桌面范围内的滑动、点击和导航；APP 前台时不向隐藏主题转发桌面输入。音量、亮度、息屏时长和音乐播放状态不得保存在多个主题各自的副本中。

## 4. 当前源码切入点与目标文件结构

先读现有实现，按功能逐步提取，避免一次性搬迁。现有主要入口（实际路径以仓库为准）：
- `systems/zephyr/ui/launcher/launcher.h`、`flux.c`：现有 launcher 生命周期、FLUX 布局、导航、公共电源/输入/应用状态。
- `systems/zephyr/ui/launcher/flux_font.c`：现有字体相关实现，结合实际 cpfont 加载及缓存代码评审。
- `systems/zephyr/ui/qpanel.c`、`qpanel.h`（以实际位置为准）：已有主题 count/index/name/apply/palette hook、音量和覆盖层。
- `systems/zephyr/ui/gesture.c`（以实际位置为准）：现有手势逻辑，公共与主题行为分类。
- `systems/espidf/components/aster_ui/ui.c`：LVGL 初始化、显示提交、触摸、launcher 生命周期及性能统计。
- `systems/espidf/components/aster_apps/apps.c`：APP worker、空闲调度、运行前后桌面切换。
- 两个后端现有 UI CMakeLists.txt：同步登记公共源文件，保持既有构建。
- `common/port/`：沿用已有 device、OS、services、network 公共接口。

目标目录示意，初期在现有 launcher 目录旁新增少量文件，保留旧路径和转发入口，验证后再整理：
```text
ui/
  shell/
    ui_shell.c
    ui_shell.h
    theme_manager.c
    theme_manager.h
  themes/
    flux/                 # 原 FLUX 表现层
    external_adapter/     # 外部主题适配入口（待技术验证）
  fonts/
    font_manager.c        # 薄封装，复用现有加载器
  sounds/
    sound_manager.c       # 薄封装，复用现有音效服务
  qpanel.c                # 现有公共组件
  gesture.c
  settings/               # 现有设置组件
```
以上只是逻辑目录，不要求机械地按上述路径重命名；如果现有文件中加一个小模块即可完成，优先最小实现。Theme Manager 仅负责主题表、选择、切换事务和回退，可与 Shell 合并实现，不创建通用插件框架。

## 5. 主题接口和生命周期

P1.3 实际接口定义见 `systems/zephyr/ui/launcher/ui_theme.h`。静态注册表及切换事务位于 `ui_shell.c`，不另建独立任务或插件框架。

```c
typedef struct {
    const char *id;
    const char *name;
    int (*init)(void);
    bool (*show)(void);
    void (*hide)(aster_ui_hide_reason_t reason);
    void (*request_show)(void);
    void (*show_page)(int page);
    void (*step_page)(int dir);
    void (*tick)(void);
    uint32_t (*idle_wait_ms)(void);
    bool (*is_visible)(void);
    bool (*can_switch)(void);
    void (*palette)(aster_qpanel_palette_t *out);
    void (*art_stats)(uint32_t *, uint32_t *, uint32_t *);
    void (*power_error)(void);
} aster_ui_theme_t;
```

- 稳定 ID 与显示名称分离；旧 launcher 符号保留为 Shell 兼容入口。仅活动主题执行 tick、页面导航、配色和诊断回调。
- show 返回是否成功建立界面；hide 必须能够清理已创建或部分创建对象。沿用现有活动屏幕和共享生命周期辅助函数，不复制帧缓冲。FLUX 内原有 LVGL 分配断言行为暂未重写。
- 主题在自己的 tick 内调用公共输入分发和目录通知接口，保留既有事件顺序。公共 Home 键和电源错误根据活动主题分发，前台 APP 继续使用退出确认。
- 当前登记 FLUX 和 Probe（验证布局）。Probe 仅用来验证生命周期、切换及 APP 返回，不是正式第二套主题。
- 主题 ID 保存在原 KV 服务的 `prism.ui/theme`，启动先按 FLUX 原流程完成引导，再读取并恢复合法 ID；读取失败或无效 ID 使用 FLUX。旧亮度、息屏和音量配置路径保留。

当前已实现的是原生 C 静态注册；外部桌面主题将通过受控适配器接入同一安全切换事务。候选为现有 WAMR AOT/受限布局实现，实际机制由 P1.4.1 实验决定；不得加载任意未受约束的本机机器码。静态 FLUX 不依赖 TF 卡或服务器。Probe 暂保留为诊断布局，不作为正式外部主题。

## 5.1 APP 通用主题组件与三级适配策略

设计原则：**通用主题为主、APP 专属资源覆盖为辅、独立 View 为高级扩展。** 不要求每个 APP 为每套主题制作完整界面。绝大多数 APP 只需接入一次 Prism UI 公共组件 API，就能使用以后所有主题的视觉风格。

| 适配层级 | 名称 | 内容 | 适用范围 | 是否需要独立 APP View 包 |
|---|---|---|---|---|
| L1 | 通用主题组件 | 背景、配色、字体角色、按钮、图标、卡片、列表、滑块、开关、导航、对话框、进度等通用视觉组件 | 大多数普通 APP | 否 |
| L2 | APP 专属资源覆盖 | 指定 APP 的专属图标、背景、插图、控件状态图、局部样式参数 | 视觉上有少量特殊需求的 APP | 否；资源可按需独立打包 |
| L3 | 独立 APP View | 完全不同的信息架构、页面布局、动画、导航或交互流程 | HiFi 等重点或体验差异明显的 APP | 是，可选 |

L1 是主题必须提供的基础视觉契约；L2/L3 均为可选。APP 未实现 Prism UI 适配时继续使用自带默认界面，不影响运行。APP 接入 L1 后，主题更新按钮、图标、背景等通用皮肤时，不需要重新编译 APP。L2 只覆盖明确声明的资源，不允许暗中改变业务逻辑。L3 可以替换表现层，但仍使用同一个 APP Core 和受限 APP View API，不复制播放、索引、文件操作等功能。

### Prism UI 公共组件 API

建议在 prism-sdk 提供稳定、轻量的组件调用接口；固件 PrismOS 提供宿主实现，prism-themes 提供主题皮肤和资源。具体 API 名称、参数和 ABI 必须在 P1.3.3 结合现有 Aster SDK/LVGL 绘制接口验证后确定，以下是能力清单而非已经存在的函数声明：

| 组件类别 | 公共能力 | 主题可控制的表现 |
|---|---|---|
| Surface / Background | 页面背景、面板及卡片容器 | 纯色、渐变、纹理、纸张/像素/霓虹背景 |
| Button / Icon Button | 语义按钮、图标按钮、按下/禁用状态 | 边框、圆角、阴影、像素边缘、发光、图标风格 |
| Icon | 系统及 APP 图标语义 ID | 主题图标集、大小、色彩及状态 |
| Text | 标题、正文、辅助文字、数值 | 字体角色、字号、字重、颜色 |
| List / Navigation | 列表项、标签栏、导航及选中态 | 分隔线、选中背景、图标与动效 |
| Slider / Toggle | 进度、音量、亮度、开关 | 滑轨、滑块、开关形态及状态资源 |
| Dialog / Toast | 确认框、提示、错误及短暂通知 | 面板、按钮、图标和转场 |
| Progress | 进度条、加载状态 | 进度形态及动画 |

APP 通过语义组件及事件回调描述“这是播放按钮/切换开关”，而不是硬编码像素风或手绘风。公共组件负责绘制和通用交互外观，APP 负责页面布局、内容和业务事件。首版优先复用现有 LVGL 对象、绘制入口、公共 Shell 控件及 Aster SDK 能力，不重写 UI 引擎、不引入第二套 LVGL 实例，也不强迫所有 APP 改写为声明式 UI。

### 主题资源组织

```text
prism-themes/
  themes/<theme-id>/
    theme.json
    desktop/                 # 桌面主题
    ui/                      # 全 APP 共用的通用组件皮肤
      palette.json
      metrics.json
      backgrounds/
      buttons/
      icons/
      cards/
      sliders/
      toggles/
      navigation/
      dialogs/
    app-overrides/           # 可选 L2 APP 专属资源
      <app-id>/
    views/                   # 可选 L3 完整 APP View
      <app-id>/
    sounds/
    preview/
```

主题 UI 资源采用稳定语义 ID（如 `button.primary`、`icon.play`、`surface.card`），不要要求每个 APP 使用主题私有文件路径。缺失的 L2 资源回退到 L1；L1 资源缺失或版本不兼容时回退系统默认组件皮肤；主题不可加载则回退内置 FLUX。主题包清单声明 `theme_api`、组件契约版本、资源清单、目标能力及可选 APP overrides/views。用户全局字体/提示音选择优先于主题建议值。

### APP 主题解析优先级

启动 APP 时按以下顺序选择表现层：
1. 存在与当前 Theme ID、APP ID、View API 和设备能力兼容的 L3 View，且加载及资源校验成功：使用独立 View。
2. 否则，APP 已接入 Prism UI：使用 APP 原有布局和页面逻辑，自动套用当前主题 L1 通用组件及匹配的 L2 专属资源。
3. APP 已接入 Prism UI 但缺少某项 L2 资源：该项回退 L1，不影响其他组件。
4. APP 未接入 Prism UI、组件契约不兼容或主题资源损坏：使用 APP 自带默认 View/原生界面。
5. 主题本身缺失或无法安全加载：系统桌面回退内置 FLUX；APP 不因此失去启动能力。

主题切换只需更新 Shell 当前主题资源句柄；普通 L1/L2 APP 不需要逐个下载专属 View，也不要求重启 APP 的业务核心。正在显示的 APP 是否即时换肤，首版可选择安全重建 UI 组件或在下次 APP 启动时生效；必须遵守单一 UI 所有者及对象生命周期，不在绘制过程中释放资源。L3 View 首版仅在 APP 下次启动时匹配，不做运行中热替换。

### 性能及降级要求

- 主题公共图标、字体和纹理按资源 ID 共享缓存；资源只在需要时加载，非活动主题不保留 LVGL 对象。
- 优先使用九宫格/切片、可拉伸控件、调色板和轻量矢量/绘制参数，避免每个按钮尺寸都保存独立位图。
- 黏土拟态的复杂阴影、纹理优先预渲染静态资源；避免实时 3D、全屏多层模糊及高成本逐帧滤镜。
- 复用现有显示缓冲、PPA/DMA2D 与 LVGL 刷新路径，不为主题或 APP 增加全屏缓冲；主题切换及缓存释放不得影响音频实时任务。
- 主题资源加载失败时逐级回退；普通 APP 必须能在没有 L2/L3 包、无网络及主题包卸载后继续运行。

## 6. 主题切换事务与资源约束

所有 LVGL 对象操作和切换事务由现有 UI 所有者执行。快捷面板或其他任务只发布切换请求，不直接销毁桌面。建议流程：
1. 接收目标主题 ID，检查注册及适用性；相同主题直接返回，不重复重建。
2. 检查前台 APP、配网、安装、USB MSC、诊断或其他独占状态。不能安全切换时拒绝或延期至桌面空闲点；后台音乐播放不等同于前台 APP，原则上可切换。
3. 等待触摸释放，关闭覆盖层，重置旧手势，停止主题动画，安全完成在途显示提交。不得在 DMA 仍引用待释放缓冲时释放资源。
4. 保存旧主题私有状态，hide 旧主题；释放对象、计时器、图标/艺术资源引用。保留核心服务、公共配置和现有显示宿主。
5. 建立新主题容器，init/show；检查创建结果和有效首帧的提交状态。
6. 成功后提交活动主题 ID 和现有 KV；若写入失败，报告并保留一致状态（明确恢复旧主题或仅本次生效，不伪报已持久化）。
7. 新主题创建失败时清理半成品，优先恢复旧主题，仍失败恢复内置 FLUX/安全界面；启动时无效 ID 同样回退，禁止循环重启。

只允许一套活动主题。非活动主题不保留活动 LVGL 对象、周期定时器或全屏缓冲。460×460 RGB565 单帧为 423200 字节，双帧为 846400 字节，不含对齐/临时缓冲；不因为多主题复制现有显示缓冲。沿用 S31 16 行乒乓流水线及关闭回退机制。资源缓存受内存限制，优先释放旧主题缓存。切换不重新初始化 I2S、DAC、蓝牙、播放队列或应用运行时。

## 7. 实施路线与阶段验收

### P0：原版基线验证
状态：准备工作已合并为 bc57486d41ac723244f4a3cd5f16aa4a54d14136；2026-11-24 用户确认基线编译、实机测试通过。具体性能日志及 S3/P4 验证范围未提供，不据此宣称全平台验收。
- 按现有板级 README 和 SDK 构建。运行现有主机测试（python tools/check_docs.py、python tools/host.py、python -m unittest discover -s tests -v、python tools/export_contract.py、python tools/font_metrics.py --check）。
- S31 实测原 FLUX、HiFi、TF 卡、Wi-Fi、支持的蓝牙收发、快捷面板、应用启停、息屏及唤醒；验证显示流水线开关。
- 记录 aster ui bench 8、FPS、帧间隔 P95、渲染/刷新耗时、PSRAM/内部 RAM、音频欠载/最大间隔、PPA/DMA 错误和构建身份；条件一致时再比较。
- 执行可用 S3/P4 构建及原有平台测试，未取得真机或环境的项目标为未验证。建议确认 prism-baseline-v0.0.1 回退标签。
通过条件：原功能正常，日志完整，无未解释的基线差异。原有工作流发布仅在独立配置后使用，不触发 firmware-v* 发布。

### P1.1：建立轻量 UI Shell（行为不变）
- 先梳理现有 launcher 的 init/show/hide/request_show/pump_idle/idle_wait、APP 启停、qpanel 及 power tick 调用关系。
- 增加 Shell 转发入口，唯一主题为原 FLUX，原实现仍持有其现有状态和绘图；不在同一步重写渲染或迁移全部目录。
- ESP-IDF 与 Zephyr 两侧构建接入；保留旧 launcher 接口作为兼容转发，避免循环调用。
通过条件：原 FLUX 画面、操作、启动引导、应用覆盖层、后台音频和 bench 不变；构建回归通过。提交边界：仅公共入口接入。

### P1.2：从 FLUX 提取公共逻辑
逐项提取、逐项验证，不一口气移动全部代码。P1.2.1 新增 launcher/ui_shell_lifecycle.c 与同名头文件，提取显示前准备、隐藏前触摸释放和公共清屏，以及首次引导帧占用判断；保持原有调用顺序，包括主题字体准备、私有配置保存、图标释放和绘制缓存清理。暂留 visible、want_show、输入状态与字体预热/显示等待判断于 FLUX，避免同时迁移多个状态所有者。ESP-IDF、Zephyr 及 Linux UI 验证入口均需接入；P1.2.2 已增加 ui_shell_input.c/.h，集中桌面触摸队列、多指过滤、触摸释放、实体电源键映射、息屏唤醒状态与亮度执行；保留 FLUX 专属拖动、页面行为及旧 KV 配置，原 APP 和快捷面板继续调用兼容电源入口。P1.2.2 整合版已由用户确认验收通过。P1.2.3 新增 ui_shell_state.c/.h：接管注册表变化通知、应用记录查询及启动/卸载入口，按需读取时钟、电池、网络、存储及系统信息；集中桌面音量延迟提交、保存及诊断。继续使用原注册表拥有型记录，不复制整个目录；FLUX 的已知应用排序、分类、内置页面、图标与字体预热仍属主题。P1.2.3 已由用户确认实机验收通过。P1.2.4 新增 ui_shell_settings.c/.h，集中亮度偏好及延迟执行、息屏时间选择与保存、公共面板绑定及刷新、Wi-Fi/蓝牙设置入口、退出确认和电源请求。沿用原快捷面板的覆盖层所有权与 APP 画面恢复机制，不改变前台 APP 的面板行为。亮度仍兼容原 FLUX state 第 6 字节，息屏仍使用旧 screen-timeout 键；运行时状态已归 Shell，暂不新增持久化迁移键。FLUX 保留其 Mixer 布局、主题动画、静音行为与私有配置；独立主题启用时再统一公共配置的持久化入口。

a. 桌面显示/隐藏、应用切换时的界面清理及恢复。
b. 输入路由、实体键、全局手势及公共电源逻辑；保留原 APP 前台覆盖层的电源处理。
c. APP 注册表刷新与目录快照，公共系统状态及动作（音量、亮度、息屏）。
d. 快捷面板、公共设置、启动引导和系统覆盖层的调用协调；现有组件继续复用。
e. 按实际需要将 FLUX KV 中全局字段与主题私有字段分离，旧值只迁移一次，保留旧键和回退路径。
保留 FLUX 自有布局、光带绘制、滚动、艺术缓存、主题导航及专属动画。公共逻辑仅提取实际被两个主题共用或必须由宿主管理的部分。
通过条件：FLUX 仍为唯一活动主题且行为不变；全局状态只有一个来源，主题不再拥有应用生命周期和系统级动作的独立实现。

### P1.3：主题接口、静态注册与切换

当前实现：FLUX Mixer 滚动至底部点击“切换主题 / Theme”，Probe 提供 Return to FLUX 和公共快捷面板；ESP-IDF 串口支持 `aster ui theme status|flux|probe`（单次选择一个参数）。APP 前台拒绝串口切换，面板隐藏主题切换行；触摸未释放、主题忙碌、连接设置、退出确认、电源事务及 IDF 诊断期间延期。首帧请求与显示 drain 完成后保存，IDF flush 返回错误时禁止继续切换直至重启；KV 保存失败则仅本次生效并记录日志。可返回的创建失败清理后恢复原主题，必要时回退 FLUX。尚未验证 LVGL 内部断言或真实 DMA 故障下的恢复，不能将模拟故障测试等同真机测试。

- 按第 5、6 章实现最小接口和切换管理；将原 FLUX 包装为默认/保底主题。
- 复用 qpanel 已有 count/index/name/apply/palette 回调，注册数量与当前索引由稳定主题 ID 映射；切换请求异步交由 Shell 安全点处理。
- 使用现有 KV 持久化，启动校验主题 ID，缺失或损坏回退；保留原有配置。
- 首先用测试布局或故障注入验证 mount/hide 及失败回退，再引入正式第二主题。
通过条件：切换事务、输入释放、重复请求、失败恢复和重启恢复正确；无额外 UI 任务或常驻帧缓冲。

### P1.3.3.0：多仓库工程初始化与 Aster 继承（0a–0f 限定范围已验收，2026-12-20）
不在本阶段实现新主题 ABI 或迁移运行时。按照第 13 章的仓库职责及基线，逐项完成：
- P1.3.3.0a（已完成，2026-12-01）：完整继承 aster-sdk 至 prism-sdk，保留 Git 历史、工具链、公开 ABI、导入/导出工具、测试与许可；原 CLI、构建路径及 S31 Hello AOT 已验收，不全面改名。基准及验收证据见 13.6。
- P1.3.3.0b（继承及代表性兼容范围完成，见 13.7、13.8、13.12、13.13）：已完成 aster-apps Git 镜像、prism-apps 工作树恢复及后续主线归并、SDK/固件路径绑定、HiFiPlayer RISC-V AOT 构建/包校验和 S31 实际运行。动态歌词字体恢复事件见 13.7；未纳入本轮的 APP 及 TouchTest 专项不扩大为通过。
- P1.3.3.0c（S31 代表性桌面链路通过，见 13.12、13.13）：创建 prism-sim 并继承 aster-sim，保留原生 C/LVGL 桌面和 Node/WASM 模拟方式；接入 PrismOS Shell 源码及 S31 460×460 设备配置，验证原桌面、APP 启停与虚拟 SD。S31 媒体/蓝牙模拟能力不得虚报。
- P1.3.3.0d（已完成，2026-12-19）：初始化 prism-fonts、prism-themes、prism-releases 的 README、职责、目录说明及许可/来源登记；三个默认分支及 18 个文本文件已回读核验。未移动固件字体、未引入第三方资源、未启用发布或部署服务器。见 13.11。
- P1.3.3.0e（通过，见 13.12）：整理跨仓库路径和固定版本、CI 检出及契约同步；检查旧发布工作流和目标地址，未完成 PrismOS 独立配置前保持发布禁用，不向 Aster 源仓库或原公共资源源推送。
- P1.3.3.0f（限定范围通过，见 13.13）：建立跨仓库回归基线：原 SDK 导入 PrismOS ABI 4.5.0 契约，编译 HiFi RISC-V AOT、校验并通过串口安装至现有 S31 固件；验证原默认界面、应用退出及后台音乐。同步测试可用的模拟器 WASM 包（不等同实机 AOT 验证），记录构建及来源提交、失败项、回退路径。
通过条件：各仓库职责明确、继承可追溯、原 APP 编译/安装/运行兼容；主仓库现有构建及首启资源不因拆仓失效。未取得环境的测试须明确标记，不能当作通过。先完成基线验证再进入 P1.3.3。

### P1.3.3：外部主题与 APP 分包架构设计
- 梳理实际 WAMR/AOT 模块装载、导入导出、执行环境、线性内存、权限、APP 注册/安装、显示所有权、资源索引、版本目录及 SDK 构建入口；列明涉及仓库及依赖，不假设可以直接跨 VM 调用。
- 形成桌面 Theme API、Prism UI 公共组件 API、可选 APP View API 及包清单草案；定义组件语义 ID、主题资源契约、稳定 ID、API/ABI 兼容、架构/板型/显示能力、权限、数据交换、生命周期、错误及回退。
- 明确 L1 通用主题组件、L2 APP 专属资源覆盖、L3 独立 APP View 的边界；优先验证一个普通 APP 仅接入一次 Prism UI 后可切换不同主题，无需为每套主题生成 APP View。
- 比较独立 AOT 模块受控桥接、构建期绑定及受限布局方案；以外部包独立发布、默认 APP 兼容为目标，先验证技术可行性，再冻结具体协议。不得先重写运行时或引入通用插件框架。
- 保留 P1.3.2 的原生基线，完成重启恢复、后台音乐听感及 APP 返回补充验收。
通过条件：接口边界、技术验证用例、资源预算和失败路径明确，未解决的加载限制有明确决策门槛。此阶段不要求实现下载服务器。

### P1.4：可安装外部桌面主题
主仓库负责运行时及安全边界，prism-sdk 负责契约和构建，prism-themes 负责外部桌面包，prism-sim 负责可行的主机预览与回归。
- P1.4.1：最小外部桌面运行验证。使用本地 TF 卡测试包接入 Shell，验证输入、应用启动、显示提交、关闭/异常卸载和 FLUX 回退；保留唯一 UI 所有者。若 AOT 模块与现有 APP worker 互斥或内存超预算，先解决最小可行接入方式，不能假称外部执行已支持。
- P1.4.2：本地主题包解析、登记、选择、版本路径及卸载。限定包大小、清单字段和资源路径，拒绝非法或不兼容资源；只加载活动主题。保存稳定 ID，缺失/损坏/无卡回退 FLUX。 以第 18 章手绘五时段/天气动态桌面作为分层资源和运行时验证场景，分 P1.4.2a–e 执行。
- P1.4.3：以用户确认的 FakePod 手绘童话动态桌面为首套正式可安装主题（详见第 18 章），包含五时段、天气/可选动画及完整 L1 通用 UI 皮肤，验证无需重烧固件即可增加主题。
- P1.4.4：实现 Prism UI 第一批公共组件，优先覆盖背景/Surface、Button/Icon Button、Icon、Text、List、Slider、Toggle、Dialog、Progress；尽可能复用 Aster SDK 与现有 LVGL 控件，不重写引擎。
- P1.4.5：选取至少两个不同类型的普通 APP（例如文件管理与设置，具体以现有 APP 目录为准）进行一次性 Prism UI 接入；分别切换两套明显不同的主题，验证页面布局和业务逻辑不变、组件视觉自动变化、无 APP 专属 View 包仍可工作。未适配 APP 保持原界面。
通过条件：外部包本地安装、切换、卸载、重启恢复、100 次切换及后台播放回归；至少一套主题的桌面和 L1 组件皮肤完整；旧 APP 和公共覆盖层行为兼容。不同屏幕按能力适配，不支持时回退 FLUX。

### P1.5：HiFi APP Core / View 分离与独立界面分包
在 prism-apps 继承的 HiFiPlayer 上渐进提取，公共 View 契约随 SDK 发布；外部 View 源码归 prism-themes。
- P1.5.1：读取 HiFi APP 源码及构建链，提取业务状态、索引、播放列表、歌曲/封面/歌词/频谱查询、播放/暂停/切歌/seek/循环/音量等动作；原界面迁移为自带默认 View，先验证体验无变化。系统播放器仍是唯一播放状态来源，APP Core 不另建音频服务。
- P1.5.2：定义按 APP 版本化的可选 L3 View 契约，提供拥有型快照、分页或有界资源句柄、动作请求、错误返回；不跨模块传递 C 指针。View 只负责界面和交互，不能重复业务状态或扩大 APP 权限。L1/L2 APP 不需要实现该完整 View 契约。
- P1.5.3：验证本地独立 View 分包装载。根据 Theme ID + APP ID + View API 及目标能力匹配；模块资源生命周期、回调解绑、异常退出、APP 存档和包版本引用可追踪。不得并行创建第二 UI worker 或假定可直接动态链接 AOT。
- P1.5.4：实现可选 L3 View Resolver、兼容检查和默认回退，使用一个独立 HiFi View 展示与默认完全不同的布局和动画。缺失、损坏、版本不兼容、低内存或启动失败均退回 APP 自带 View；旧 APP 无契约则直接使用原界面。前台 APP 不热替换 L3 View，下一次启动才采用新匹配。
通过条件：同一 HiFi 功能包无需针对每个主题重编译即可使用独立 L3 View；没有 L3 包时仍可通过 L1/L2 通用主题或自带界面运行；独立更新 APP/主题/View 不破坏兼容或后台播放。其他 APP 优先采用 L1/L2，只有确有必要时才增加 L3，不强制全部迁移。

### P2：多套字体
prism-fonts 维护可选字体源及生成工具；固件保留加载器、救援字形与既有首启资源兼容，验证生成物等价后再迁移构建依赖。
- 沿用 cpfont 与现有字形缓存，不开发新字体渲染引擎。默认路径 /SD/aster/fonts/ui_<px>.cpfont 不变，旧 AOT APP 继续使用原契约，固定启动/救援字体不变。
- 扩展字体家族目录（拟议），至少默认字体和一套合法自定义字体：
```text
/SD/aster/fonts/
  ui_18.cpfont
  ...
  families/rounded/
    font.json
    ui_18.cpfont
    ...
```
- 最小 font.json 字段：稳定 ID、显示名、格式版本、可用字号及文件信息；许可随字体提供。实际文件格式以现有转换器和加载器为准；可由 P4 统一资源包安装，不另建字体专用归档协议。
- 复用现有字号和字形加载逻辑；缓存键区分 family/size/glyph，限制总体缓存；缺字号/字符回退默认字体，默认文件也不可用时使用内置救援字体可覆盖的字符。
- 第一版全局系统字体选择即可；主题可提供建议默认值，但用户选择优先。桌面、公共 UI 与支持 View 契约的 APP 可按需接入字体资源；旧 AOT APP 的字体或歌词接口不自动改变。
- 切换在 UI 安全点进行，先验证文件与必要字形、停止旧布局引用，再重建使用新字体的对象，旧引用释放后才能关闭缓存。失败保留原字体或回退默认；成功保存稳定 ID。
- 检查文字宽度、行高、基线及截断，必要时只调整相关布局。限制 TF 冷读及预热开销，避免抢占音频供给。
通过条件：两字体在两主题内独立组合、重启恢复；切换主题不强制重置字体，缺字/缺字号/损坏/无卡安全回退，长标题、中英文、数字显示正常，无持续内存增长或音频回归。

### P3：多套提示音
prism-themes 维护主题音效与独立提示音资源，固件保留播放入口及音频所有权。
先检查现有 FLUX 操作音、公共 UI 音效入口、音频所有权及实际支持格式。只封装现有播放能力，不增加 I2S 输出任务或改动实时音乐链路。
拟议资源：
```text
/SD/aster/sounds/
  classic/
    sound.json
    click.wav
    confirm.wav
    back.wav
    error.wav
  soft/
    sound.json
    click.wav
    confirm.wav
    back.wav
    error.wav
```
- WAV/PCM 为候选格式；采样率、位宽、声道、长度、解码方式按原链路能力确定，必要时离线转换。默认音效保留；自定义文件不是开机强制依赖。
- 最小 sound.json 记录 ID、显示名、格式版本、已有事件与文件对应关系。限制时长、大小、缓存和触发频率；不要求所有事件必须存在。
- 通过现有 UI 动作触发确认/返回/点击/错误等实际支持的音效，避免在滚动每帧、触摸移动重复播放。
- 当前播放链路不支持安全混音、音频忙、蓝牙路由不支持或设备无音频能力时，允许跳过；绝不暂停音乐、切换 DAC、重设蓝牙或改变全局音量来强行播放。
- 选择默认、自定义或关闭，独立保存。缺失、格式不支持或损坏回退默认/静音。开关机音和复杂混音不作为本期要求。
通过条件：至少两套提示音和关闭选项可用、重启保存；两主题一致调用公共反馈音，用户选择不随主题切换重置；连续操作无堆积、爆音或音乐中断，异常资源安全处理。

### P4：资源分发、主题商城及完整验收
优先继承 prism-apps 中 AppStore/StoreServer 与 prism-sdk 的静态分发工具，prism-releases 负责发布索引及产物；固件新增所需受控资源安装与后台协调，不复制全套商城。
- P4.1 统一资源安装和版本管理：在现有 APP 安装、TF 存储和校验机制基础上支持 Theme/View/Font/Sound 及可选 Asset 类型，优先共用归档和安装事务，不造六套解析器。版本目录暂存、完整校验、原子激活；保留正在使用版本直到引用释放，失败回退。
- P4.2 服务器主题及分包索引：优先复用静态 HTTPS 资源源及现有发布工具，增加可选主题/View 索引和可信清单；明确版本、架构、API、校验和及可用性。保留旧 Aster 下载及首次开机协议。先验证本地再发布，服务器地址和运维方案待实际部署确定。
- P4.3 主题依赖自动下载：用户选中远程主题后先检查设备能力、存储和下载授权；下载并验证核心桌面包后在安全点启用，随后按本机 APP 目录补齐匹配 View（可在同一安装任务中顺序下载）。不要求下载全部 APP 的 View；可选分包失败不影响桌面或 APP 默认界面。支持缓存、断点恢复、取消、重新尝试及可选自动下载开关。安装新 APP、更新 APP 或主题时重新检查匹配；不覆盖运行中的版本。
- P4.4 主题商城及个性化：复用现有商城/设置入口，显示主题预览、下载大小、APP 适配、安装进度及失败原因；支持离线本地安装、删除、切换、独立字体/提示音选择与仅恢复个性化默认。主题切换不清除用户明确的字体/音效选择、APP 数据、Wi-Fi、音量、亮度。
- P4.5 系统完整验收：按第 9 章执行 S31 真机、可用 S3/P4 构建及真机回归，记录外部模块和下载期间的内存、帧率、音频欠载及存储负载。未验证项明确记录；不为发布强行绕过安全或兼容性要求。

## 8. 公共配置、兼容与性能约束

| 项目 | 要求 |
|---|---|
| 主题 ID | 稳定字符串，缺失默认 FLUX，不依赖数组位置 |
| 字体 ID | 独立选择，默认沿用旧字体路径 |
| 提示音 ID | 独立选择，保留默认及关闭 |
| 主题私有状态 | 每主题独立保存，避免频繁写 TF |
| 旧配置迁移 | 版本化、幂等，不删除原有用户数据 |
| UI 所有权 | 唯一现有线程，不增加并行 LVGL 实例 |
| 音频所有权 | 现有核心服务；主题无权改实时播放链路 |
| 文件系统 | 使用现有存储接口，检测卡状态并处理错误 |
| 内存 | 仅活动主题保留对象和动画，缓存有界，沿用显示缓冲 |
| 硬件兼容 | 使用已有 HAL、实际屏幕尺寸和能力查询 |
| 首次初始化 | 原 11 项资源协议及默认源兼容；新增主题索引不是启动前置 |

性能要求以 P0 实测为基线，而非预设未经测量的 FPS。相同固件配置、板卡和播放负载比较空闲/滚动/切换阶段；分别记录冷字体缓存和热缓存。切换峰值、可用内存、最长帧间隔及音频欠载单独记录。不得通过降低默认音频稳定性或关闭现有显示优化来掩盖 UI 回归。必要时限制主题动画质量、分块加载或回退静态资源，但不要重写底层。

## 9. 验收矩阵

| 场景 | 预期结果 |
|---|---|
| 冷启动/重复启动 | 选择项正确恢复；无效 ID 回退默认 |
| FLUX → 第二主题 → FLUX | 布局独立，公共面板、应用启动和系统动作一致 |
| 连续 100 次主题切换 | 无持续内存泄漏、残留动画或触摸事件 |
| 切换时触摸未释放 | 等待或安全取消，不误触 |
| APP 前台/配网/安装/USB MSC | 拒绝或延期切换，无生命周期冲突 |
| 音乐后台播放时切换三项 | 不停止音乐、不重新初始化音频，无新增可归因断音 |
| 字体缺字/缺字号/损坏文件 | 回退默认或内置救援字体 |
| 提示音缺失/静音/输出忙 | 默认或跳过，无爆音和音乐中断 |
| 低内存、创建失败 | 清理半成品，恢复旧主题或 FLUX |
| TF 卡缺失/拔出/写保护/断电 | 安全报错、恢复既有配置，不清卡 |
| 旧 APP 运行与返回桌面 | 原 ABI、路径、安装注册表和生命周期保持兼容 |
| 不同屏幕尺寸及平台 | 原板型至少可构建；适配布局或默认回退 |
| 恢复默认 | 只恢复主题、字体、提示音 |
| 外部桌面安装/更新/删除 | 不重烧固件；离线可切换；失败保留旧版本或 FLUX |
| 通用主题切换 | 接入 L1 的普通 APP 保持原布局和业务逻辑，按钮/图标/背景等随主题变化 |
| L2 专属资源缺失 | 对应资源回退 L1 通用资源，不影响 APP 其他页面 |
| L3 View 匹配/缺失/版本冲突 | 同一 APP Core 运行；无兼容 L3 时使用 L1/L2 或自带默认界面 |
| 无网络/服务器错误/下载取消 | 现有桌面和 APP 可用，未完整安装包不执行 |
| 恶意或损坏包/越权/路径穿越 | 拒绝执行或安装；不扩大权限，不破坏既有资源 |
| 下载期间后台音乐 | 限速/暂停可选下载，优先音频供给；无新增可归因断音 |
| 下载中断电/运行版本更新 | 暂存不可见，原子提交，旧版本引用释放后才回收 |
| 性能基准 | 对照 P0，无未解释的明显回归；音频实时性优先 |

主机测试重点：静态主题注册和非法 ID、状态机、重复请求、失败清理、KV 迁移与回退、字体/音效清单边界；真实 LVGL 生命周期和 DMA 完成、字体视觉、音频、功耗必须真机验证，不能只用 mock 结论替代。每阶段记录测试项目、构建身份、结果、未测试项与回退提交。无实机环境时不宣称实机通过。

## 10. 当前进度及提交纪律

- [x] 建立 PrismOS 独立仓库并导入源码历史。
- [x] P0 基线编译、实机测试（用户确认通过；详细日志待补）。
- [x] P1.1 UI Shell 转发层（用户确认实机使用与修改前一致，原提交 1f5c926，整合后 3ce790f）。
- [x] P1.2 公共逻辑提取（用户确认四个子阶段均通过）。
  - [x] P1.2.1 公共桌面生命周期（随 P1.2.2 整合版回归验收通过，用户反馈）。
  - [x] P1.2.2 公共输入、手势及电源管理（用户确认验收通过，提交 0da174d）。
  - [x] P1.2.3 应用目录、公共状态和系统动作（用户确认验收通过，提交 793c2fa）。
  - [x] P1.2.4 快捷面板及公共设置（用户确认验收通过，提交 87e7047）。
- [ ] P1.3 主题接口与切换（S31 静态主题功能及内存压力回归通过；重启恢复、后台音乐听感及完整 APP 返回验收待补，外部包架构待设计）。
  - [x] P1.3.1 主题及内存诊断（提交 ca6157e，S31 编译烧录和命令已验证）。
  - [x] P1.3.2 生命周期、音频资源隔离及内存排查（提交 c043bb6，累计 140 次切换稳定，原 EBUSY 未复现；听感仍待确认）。
  - [x] P1.3.3.0 多仓库初始化及 Aster 继承（0a–0f 限定范围验收通过；证据与未覆盖项见 13.13）。
  - [ ] P1.3.3 外部 Theme / APP View 分包架构设计（候选 v0.1 已写入第 15 章，待评审及最小技术验证）。
- [ ] P1.4 外部桌面、Prism UI 公共组件及普通 APP 通用主题适配（P1.4.1–P1.4.5）。
- [ ] P1.5 HiFi Core/View 分离及可选 L3 独立 View（P1.5.1–P1.5.4）。
- [ ] P2 多字体。
- [ ] P3 多提示音。
- [ ] P4 资源包安装、服务器索引、依赖下载、主题商城及最终验收（P4.1–P4.5）。

后续提交说明统一使用中文。每一子阶段独立提交，先验证前一阶段，再进入依赖它的阶段。不得同时重构 HAL、LCD、实时音频、APP runtime 或下载协议。保留原始 Aster 历史、许可证和版权声明，不向参考仓库推送。本项目新增技术文档、实施记录及测试报告使用中文；技术标识和命令保持原文。

最终完成定义：内置 FLUX 和至少一套无需重烧固件即可安装的外部桌面；HiFi 单一 Core、自带默认 View 和至少一套独立主题 View；本地及服务器安装、ID 匹配、可选分包自动补齐及离线回退；两套独立字体、两套提示音及关闭选项。原应用、硬件、系统功能与后台音乐保持兼容。

### P1.3.1 实机诊断补充

S31 用户日志：FLUX/Probe 往返 12 次共 24 次；单缓冲诊断 FPS 18.3→18.2，P95 66→67 ms，艺术缓存 100800 B 不变，PPA/LCD 错误均为零，生产 LCD PIPE 恢复 ON。新增 `aster ui theme stats`（别名 `aster ui mem`），仅由 UI 所有者按需取样，benchmark 期间延期。计数自启动累计；失败切换、重建失败和 KV 失败分别统计。活动屏幕对象数包含屏幕及其子树，定时器数为全局 LVGL 值，不等同主题私有资源数。堆历史最低值不可用于单独判断泄漏；比较同一主题、相同页面、相同播放状态、充分预热后的当前空闲量和最大块。用户后续已完成 S31 编译烧录及命令验证；主机测试与其他板型未确认。

### P1.3.2 实施记录

用户日志：初始 internal_free=133171，16 次后 124503，32 次后 97503（期间启动并退出 HiFi，不能单独归因于主题切换）；PSRAM 前 16 次不变，HiFi 后下降；屏幕对象 44、全局定时器 3 保持不变。原 FLUX hide 不区分 APP 和主题切换，导致切回时触发 S_CLOSE。S31 CS43131 适配器原生所有权检查会拒绝 legacy codec/I2S 操作，返回 -EBUSY。新增 hide 原因，清理旧提示音请求；原生 DAC 持有时通过可选无锁所有权查询跳过 UI 音效，原硬件仲裁保留，未引入混音或改动媒体播放流程。所有权查询不是原子预约，仍存在启动竞态，不能保证消灭所有 EBUSY。

新增可选 trace 阶段观察器：before_hide、after_hide、after_init、after_show、after_frame、after_kv；采样不等同分配追踪。stress 仅支持 2–200 偶数切换，从 FLUX 启动，每次成功后间隔至少 300ms，每 10 次输出统计；沿用真实 KV 保存，取消、失败、低内部堆或超时终止，停止时保留当前主题，不保证回到 FLUX。测试中不操作其他界面。观察器默认关闭，无额外任务。用户后续已完成 S31 实机压力测试，见下节；早期内存下降的具体分配来源未完全追踪，主机测试及其他板型未确认。


### P1.3.2 实机验收记录（2026-11-24）

用户提供的 S31 串口日志（c043bb6）：预热 10 次、纯桌面 100 次、trace 10 次、按后台音乐测试流程 20 次，累计 140/140 次切换成功；failures/rollbacks/remount_failures/kv_failures/fault 均为 0，未再出现 player start -16。纯桌面 100 次从 internal_free=133091 到 133119 B，PSRAM 14669664 B、最大连续内部块 44032 B、屏幕对象 44、全局 LVGL 定时器 3 稳定。trace 每次 FLUX hide 净释放 577584 B PSRAM 和 12 块，show 恢复同等占用；各阶段内部 RAM 约 133059 B，after_frame 与 after_kv 无净增长。最后 20 次 internal_free=97915 B、psram_free=13597776 B、内部块 373、PSRAM 块 165 均不变。日志未包含音频欠载统计或听感直接证据；重启恢复及完整 APP 返回尚待确认。当前测试负载下未观察到持续性堆泄漏，不宣称所有运行状态或平台都无泄漏。

## 11. 可下载资源包与匹配契约（v0.5 设计约束）

以下属于计划，字段及目录是候选，P1.3.3/P1.4.1 验证前不冻结二进制格式。

| 逻辑类型 | 职责 | 发布方式 |
|---|---|---|
| APP | Core + 完整默认 View、存档及业务资源 | 沿用 .ast |
| Theme | 桌面布局、主题资源、建议字体/提示音、View 依赖提示 | 候选 .asttheme |
| View | 指定主题与 APP 的表现层代码/资源 | 候选 .astview |
| Font / Sound | 字体 / 提示音 | 独立资源，可共用归档 |
| Asset | 可选共享图标、图片、动画 | 按实际需要，不提前引入独立框架 |

```text
/SD/aster/
  apps/<现有APP ID>/<现有版本目录>/   # 原路径不变
  themes/<theme-id>/<version>/
    theme.json
    desktop.aot                       # 候选实现，未冻结
    resources/
  views/<theme-id>/<app-id>/<version>/
    view.json
    view.aot                          # 候选实现，未冻结
    resources/
  fonts/                              # 原 ui_<px>.cpfont 兼容
  sounds/
```

Theme 包清单拟议包含 id/name/version/theme_api、目标架构/板型与显示能力、入口、资源大小/哈希、许可、建议 font/sound ID、可用 View 绑定；View 包包含自身 id/version、theme_id、app_id、view_api（兼容版本或范围）、所需 APP 功能版本/能力、目标架构/AOT 格式、入口、资源大小/哈希、许可。APP 无 L3 View 契约时仍可通过 L1/L2 通用主题组件适配（若其已接入 Prism UI）；未接入公共组件的旧 APP 使用原生默认界面。L3 View 契约是可选高级能力，不是 APP 接入主题的前置条件。ID 不依赖安装顺序、路径或显示名称；同一匹配键只激活一个明确兼容版本，禁止随机选择重复包。主题不替换 APP ID、权限、存档目录或核心版本。

APP 表现层解析：先判断 APP 是否已接入 Prism UI；若接入，加载主题 L1 组件皮肤及可选 L2 覆盖资源。若存在兼容 L3 View 且校验通过，可优先采用 L3；否则保持 APP 原布局并使用 L1/L2。L1/L2 资源缺失逐级回退默认组件，APP 未接入 Prism UI 或全部主题资源不可用时运行 APP 自带界面。没有主题绑定、网络不可用、APP 更新导致不兼容，均不得阻止原 APP 启动。APP 前台运行中禁止主题切换；下载新版本不热替换当前 View。用户单独覆盖某个 APP 风格可以后续评审，首版只使用系统主题和默认回退。

## 12. 外部执行、安全与资源下载约束

- AOT 是候选，不等于可直接加载任意原生代码。核验 WAMR 架构、AOT 版本/ABI、导入导出白名单、内存隔离、执行预算、异常/超时卸载和宿主调用。外部主题与 View 仅使用最小授权的显示、输入、资源、公共动作接口；不得直接操作 DAC/DMA/HAL 或访问其他 APP 数据。跨模块使用序列化快照、有界缓冲/句柄及动作协议；明确资源所有者和引用释放顺序。
- 可执行分包须来自可信发布者；明确签名或受信任签名清单、信任根及验证策略，SHA-256 只能证明与可信清单匹配，不能单独证明发布者可信。TLS 校验不关闭。未经验证的可执行包不运行；本地开发测试包策略与正式发布区分。
- 清单/归档限制大小、数量、路径、解包总量与存储余量；拒绝绝对路径、路径穿越、重复 ID、权限扩大、版本/架构不匹配。下载到暂存目录，校验完整后原子发布；断电/取消清理未提交版本；正在运行版本保留至引用释放。禁止覆盖当前代码和格式化 TF 卡。
- 静态服务器提供主题目录及 View 索引，设备根据本机 APP ID、Theme ID、API、架构与能力计算下载计划。主题核心包必须完整可用才启用；匹配的 APP View 是可选依赖，可随同安装任务顺序下载或在启用后补齐。无绑定、下载失败或网络断开则使用自带 View；不得要求下载未安装 APP 的分包。
- 下载使用既有网络/文件任务与存储锁，原则上单包串行、分块写入、有界缓冲、可取消；不在 UI tick 等待网络或文件长操作。后台音乐缓冲低或存储争用时降速/暂停，具体阈值由 S31 实测确定。没有足够空间、供电不稳、USB MSC 或独占安装时延期；不得抢占音频实时路径。
- 启动无网络/无卡或外部主题损坏时内置 FLUX 仍可进入。原首次初始化 11 项流程不强制增加 Theme/View 下载；资源服务故障不等于固件不可用。保持原 APP 兼容和默认资源回退。


## 13. 多仓库协作与 Aster 继承规范（v0.5.1）

### 13.1 仓库职责及当前状态

| 仓库 | 来源 | 职责 | 当前状态 |
|---|---|---|---|
| [PrismOS](https://github.com/a505283042/PrismOS) | aster-firmware | 固件、HAL/BSP、WAMR、Shell、内置 FLUX、资源加载安装及权威系统 ABI | 已继承 |
| [prism-sdk](https://github.com/a505283042/prism-sdk) | aster-sdk | SDK 头文件及契约导出副本、编译/打包/部署、主题和 View 模板 | 已继承，0a 基础验收通过；固定基准 `33df68f`（见 13.6） |
| [prism-apps](https://github.com/a505283042/prism-apps) | aster-apps | APP Core、自带默认 View、应用源码/资源、AppStore、StoreServer 及测试 | 已完成 Git 镜像及工作树恢复；0b 路径绑定与全仓库回归进行中（2026-12-02，见 13.7） |
| prism-sim | aster-sim | 桌面 UI 与 WASM 模拟器、虚拟 SD、预览、回放、截图与录屏 | 拟新增，尚未创建或验证存在 |
| [prism-themes](https://github.com/a505283042/prism-themes) | 新主题工程 | 桌面 Theme、全局 L1 组件皮肤、可选 L2 APP 覆盖、可选 L3 View、图标/动画/提示音 | 0d 已初始化；无可安装主题 |
| [prism-fonts](https://github.com/a505283042/prism-fonts) | 固件既有字体资源及工具 | 字体家族、字形集合、cpfont 生成、许可与预览 | 0d 已初始化；未迁移字体 |
| [prism-releases](https://github.com/a505283042/prism-releases) | 继承 SDK/APPS 静态分发工具 | 发布配置、版本目录、资源索引、兼容矩阵、构建产物及签名清单 | 0d 已初始化；发布未启用 |

状态以各阶段实际验收记录为准；prism-sdk 已于 2026-12-01 完成 0a 基础迁移验收，三个独立资源仓库已于 2026-12-19 完成 0d 文档与目录核验；其他阶段不因本次初始化而标记通过。本计划只规定后续工作，不增加额外 prism-views/prism-sounds/服务器源码仓库。

### 13.2 已核对的继承来源

| 原仓库（只读参考） | 核对时 main 提交 | 已有可复用能力 |
|---|---|---|
| [aster-firmware](https://github.com/a505283042/aster-firmware) | `2ff46e11bb63f12b613fc7fc071a6014d243b832` | ABI 4.5.0、硬件、AOT、首启、资源安装、字体 |
| [aster-sdk](https://github.com/a505283042/aster-sdk) | `9e8d1e9fd1ed11d3fb94b12ddbb58fbb1976ce42` | WASI SDK/wamrc/Binaryen、Xtensa/RISC-V、build/pack_ast/deploy/import_contract、静态分发、测试 |
| [aster-apps](https://github.com/a505283042/aster-apps) | `f0f217f3428d086071fd0574446f7220f8e09d3b` | HiFiPlayer、AppStore、StoreServer、StoreDemo、TouchTest、Xiangqi、GoldMiner、PAL、OutRun、PixelWheels、OpenOMF、OpenTyrian |
| [aster-sim](https://github.com/a505283042/aster-sim) | `6fa647953aff8e3731e9abd13a7c155205af3222` | PySide6 桌面、固件 C/LVGL 原生核心、Node/WASM、虚拟 SD、输入回放、PNG/MP4 |

迁移时复核源及目标 HEAD，以明确提交固定基线；若改用更新提交，记录差异及原因。保留全部可合法继承的历史、源码、测试、许可证、NOTICE、第三方署名及上游标识；不得覆盖非空目标历史或默认强推。原 Aster 仓库只读，不因 PrismOS 发布修改其源码、配置、标签或资源。继承 Git 历史不等于继承仓库密钥、Actions 权限、发布资产、子模块依赖或外部授权；分别核对，禁止复制凭证。特别遵守 aster-apps GPL-3.0-or-later 及各第三方素材许可，字体和主题资源须确认分发权。原 SDK 文档引用 hello-myj/aster-releases；a505283042/aster-releases 查询返回 404，不能假定已有可直接继承的发布仓库或权限。

### 13.3 接口权威、目录与版本纪律

- PrismOS 的 `contract/include/aster`、`contract/abi-baseline.json`、`contract/package-format.json` 及运行时实现是系统 ABI 权威；沿用 `tools/export_contract.py` 导出，prism-sdk 使用继承的 `tools/import_contract.py` 同步，不手工维护两套冲突契约。新 Theme API 在固件实现验证后版本化导出；各 APP 的 View 契约以 prism-apps 中该 APP 的版本化定义为权威，SDK 发布固定版本开发副本。
- 工作区建议同级目录 PrismOS、prism-sdk、prism-apps、prism-sim、prism-themes、prism-fonts、prism-releases；使用显式参数或配置定位依赖，保留旧 aster-* 目录/CLI 兼容入口，避免硬编码某台电脑路径。实际目录以继承项目为准，不强制大规模重命名。
- 跨仓库构建固定 commit/tag、SDK 契约摘要、目标架构/板型、WAMR AOT 格式及必要工具链版本；发布清单记录源码及工具版本。固件与 SDK 双向兼容测试、APP 与 View 接口版本检查纳入 CI；任何破坏性改动必须明确版本升级及默认回退。
- prism-apps 保留原 app.toml、store.toml 与稳定 ID（尤其 aster.hifi）、默认 View、存档及现有资源目录。游戏无需主题适配即可使用原界面。prism-themes 不复制业务实现，仅通过公开契约开发 View。APP 与主题源仓库不直接依赖对方内部 C 头文件；普通 APP 通过 prism-sdk 的 Prism UI 语义组件 API 接入 L1/L2，不需要为每套主题开发专属 View。
- prism-fonts 从现有 resources/fonts、build_cpfont.py、build_system_fonts.py、build_ui_ttf.py、font_metrics.py 等逐步复用；先检查脚本依赖、默认字体哈希及许可，不从固件直接删除资源。prism-themes 管理独立主题、L1 通用组件皮肤、可选 L2 APP 资源覆盖及 L3 View；内置 FLUX 保留固件。具体包扩展名仍以第 11 章为候选。
- prism-sim 复用固件原生桌面源码和现有 POSIX/桌面端口，不复制另一套 Shell；现有主要完整板型配置为 P4/S3，S31 需补设备能力及 460×460。模拟器执行包含 WASM 的包，不执行设备 RISC-V/Xtensa AOT；截图、输入回放、主机 CI 不等于真机内存、DMA、实时音频或蓝牙验证。

### 13.4 下载及发布复用边界

复用 prism-apps 继承的 AppStore、StoreServer、tools/prepare-publication.py、tools/build-market.py，以及 prism-sdk 继承的 tools/static_distribution.py、tools/setup_server.py、tools/pack_ast.py、tools/publish_release.py 等。已有能力包括板型/架构/ABI/能力筛选、分页目录、Range/ETag、SHA-256、分块写卡、下载进度/取消、不可变版本及非活动版本安装。新增 Theme/View/Font/Sound 类型及匹配字段，保持旧 APP 安装协议兼容。

现有商城为前台 APP，不能直接视为已具备桌面自动后台下载；P4.3 需要固件侧受控任务协调及音频优先策略。StoreServer 是可信局域网开发服务，不直接作为生产公网服务器。prism-releases 负责独立发布配置、静态索引、兼容矩阵、来源/签名清单及发布自动化；大体积安装包和固件使用 GitHub Releases 或 HTTPS/OBS 对象存储，不长期堆积在 Git 历史。沿用现有静态源描述符及不可变版本思路，发布完整后才更新活动索引。正式下载源、签名机制、权限和密钥由后续实际部署确认；不触发原 Aster 发布工作流，不提前改设备默认源。

### 13.5 跨仓库开发与验收

开发流程：PrismOS 定义并实现契约 → prism-sdk 导入固定版本 → prism-apps / prism-themes / prism-fonts 生成包 → prism-sim 主机预览与自动化 → S31 真机回归 → prism-releases 校验、签名及发布。每阶段记录各仓库提交及构建标识，只有匹配的组合才标为通过。保留原始迁移提交与已验证组合，独立回退，不要求一次跨仓库大改。P1.3.3.0 仅初始化和兼容基线，P1.3.3/P1.4.1 才决定外部模块实际执行方式，P4 才启用新资源发布与下载。


### 13.6 P1.3.3.0a SDK 迁移验收记录（2026-12-01）

**结论：0a 基础迁移验收通过，进入 0b；不代表 0f 跨仓库完整回归通过。** 固定来源为 aster-sdk `9e8d1e9fd1ed11d3fb94b12ddbb58fbb1976ce42`，Prism SDK 已验证基准为 [`33df68f8a76389a7398f453ed11015791341afca`](https://github.com/a505283042/prism-sdk/commit/33df68f8a76389a7398f453ed11015791341afca)。保留公开 ABI 4.5.0、aster_* 接口、原 APP ID 和安装路径；本次未修改固件。

| 验收项目 | 实测结果 |
|---|---|
| Git 迁移及提交 | 完整继承上游历史；main 已推送，用户确认本地工作区干净 |
| Windows 环境 | Python 3.13、MSYS2 UCRT64 GCC 16.2.0、WASI SDK 24.0 / Clang 18.1.2；原生 C 测试及 Hello WASM 构建通过 |
| WSL2 Ubuntu 环境 | Ubuntu 26.04.1、GCC 15.2.0、Python 3.14.4；ASan、UBSan、POSIX 串口及 Pillow 测试通过 |
| Linux 完整回归 | 134/134 通过，17.369 s，无失败、错误或跳过 |
| GitHub CI | [运行 46458321391](https://github.com/a505283042/prism-sdk/actions/runs/46458321391)，success |
| RISC-V AOT | WASI SDK 24.0、wamrc 2.4.3；Hello WASM 485 B、AOT 1752 B（Target 2）、AST 2676 B，3 个导入均可解析 |
| S31 真机 | 用户实测串口传输 2676 B、安装及启动成功、AOT ready、收到帧回调、生命周期通过、退出 result=0；未记录本次固件精确提交号 |

本次 SDK 提交仅涉及三处：`lib/aster/aster_text.h` 复用统一 libc 声明以解决 Windows LLP64 类型冲突；`contract/lock.json` 同步上游新增 JPEG V2 头文件哈希（仅修复锁定一致性，不代表固件 V2 功能已验收）；`tests/test_portable_release.py` 使用无序计数比较验证目标文件集合，不削弱覆盖。

环境复现：Windows 保留原生 WASI SDK；Linux 将 Git 中的 WASI 工具链通过 `git archive HEAD toolchain/wasi-sdk-24.0-x86_64-linux` 提取到 WSL 原生文件系统，通过 `ASTER_WASI_SDK` 指定路径，避免 Windows `core.symlinks=false` 将 clang 链接检出为文本。AOT 使用继承的 Linux `toolchain/wamrc`，通过 `ASTER_WAMRC` 指定。使用 SDK 自带 requirements.txt 和 requirements-assets.txt 安装依赖；Linux 执行 `python -m unittest discover -s tests -v`，再执行 `python tools/build.py apps/hello --target riscv --aot`。Windows 以 `py -3.13 tools/deploy.py dist/riscv/aster.hello.ast --target riscv --port auto --run` 完成真机部署。当前 Windows GCC 无 ASan/UBSan 运行库，相关测试由 Linux 执行，不删除 Sanitizer 参数或降低测试要求。

待验证及回退：运行时仍有既有警告 `Cannot override max memory with value greater than module max memory`，本次 Hello 正常结束，暂不修改 WAMR 内存机制。Hello 未覆盖 JPEG V2、复杂图形、音频、后台播放、大型 APP 内存和模拟器；上述功能及固件精确提交/契约组合留待 0e/0f 记录与验收。Windows 与 Linux Hello WASM 体积不同，原因及字节级可复现性尚未核实。保留原继承提交与已验证 SDK 基准，后续依赖绑定在 0e 完成；如发生回归，优先回退依赖至 `33df68f`，不得修改原 Aster 仓库。下一步为 0b APP 仓库迁移，不提前重构 HiFi Core/View。

### 13.9 P1.3.3.0c.3 Prism Sim API 差异审计（2026-12-05）

**阶段结论：完成首轮 ABI 4.5.0 静态源码审计；尚未完成 S31 profile 实现或 0c.3 全部验收。** 审计基于 Prism Sim `work/0c-sdk-path-binding`，提交 `9a6d1c78c7ef7cc1164e58b1828c6d2b53704471`，以及 prism-sdk 固定契约提交 `cb12da0878bb51e969b0f6c587a7dbdba0082700`。详细兼容性矩阵及源码定位见 [Prism Sim ABI 4.5.0 兼容性审计](https://github.com/a505283042/prism-sim/blob/work/0c-sdk-path-binding/docs/PRISMOS-ABI-4.5-COMPATIBILITY.zh-CN.md)。

#### a. 已确认的可用模拟范围

- 基础 display/surface/GFX、RGB565 绘制、触摸/按键事件、timer/event、app sandbox FS/KV、IMU 回放及部分图片绘制均有宿主实现和对应主机测试，可用于 APP 逻辑与 ABI 调用回归。
- 字体只有在提供 CPFONT v4 资源目录时才按固件字形/指标渲染；否则退回主机字体。图片 BMP/PNG/JPEG 走主机内存解码，不代表固件常数内存流式解码。
- Wi-Fi、摄像头、音频输入、系统时间、后台音频、网络均属于配置夹具或主机替代模型，不能视为真实设备外设/实时行为。
- 系统媒体播放器 imports 明确返回不支持；Bluetooth feature 不开放；Audio Stream 五个 imports 返回 -16；PSRAM feature 不开放。
- 虚拟 FS/MemoryFS 不能验证 S31 FATFS、真实 SD、USB MSC ownership、拔卡、掉电或文件系统一致性。

#### b. 发现的 S31 关键缺口

1. 当前 Prism Sim 未定义 `fakepod-s31` 设备 profile。README 列出的既有完整 profile 为 P4C5 480×480 和立创 S3 240×320；CLI 的自定义分辨率仅改变画布尺寸，不能代表板级身份、能力位或外设行为。
2. `src/graphics.js` 的 GFX frame staging 面积限制按 SOC 分支：非 P4 153600 pixels，P4 230400 pixels。S31 460×460 = 211600 pixels，会超过当前非 P4 限制。因此不能把 460×460 仅作为 resolution 参数就标记为 S31 支持，也不能伪装 P4 绕过限制。
3. `aster_img_probe` 当前完整解码图片，和 SDK 头文件描述的 header-only probe 不一致；`aster_img_render` 当前没有设备专属 cover V2 快速路径。
4. `aster_gfx_fonts_pending` 固定返回 0；没有提供固件 CPFONT 时的主机字体 fallback 不能作为像素级一致性验收。

#### c. 后续实施边界

- 先定义 S31 profile 的 board/soc/arch、460×460、方向、刷新/格式、触点数、feature map 与 graphics staging 预算；每项硬件事实必须来自 PrismOS 板级配置或明确标记待确认。
- 为 460×460 GFX frame transaction 设计独立、可解释的预算和测试边界，不按像素面积简单放大而忽略宿主/guest 内存。
- 固定与 PrismOS 同来源/哈希的 CPFONT 测试资源，补齐 image probe/render 差异测试；设备专属 V2 cover path 可以继续标记为 unsupported，不要求模拟器伪造硬件加速。
- 对 Bluetooth、media-player、audio-stream、PSRAM、真实 Wi-Fi、SD/FATFS/USB MSC 明确显示 unsupported 或 fixture；不通过伪实现误导 APP 能力探测。
- 分开记录三种验收：Prism Sim WASM 主机测试、PrismOS 固件构建、S31 真机验收。主机 PASS 不替代后两者。

**本节状态：** API 差异首轮审计已记录；S31 profile、460×460 staging、字体/图像一致性和完整回归尚未实施。当前不修改 ABI 4.5.0，不新增 aster_* import，不宣称 0c.3 全阶段通过。

### 13.10 P1.3.3.0c.3.2 FakePod S31 设备 Profile（2026-12-05）

**阶段结论：standalone WASM host 的 S31 Profile 已实现，ABI 信息与 CLI 选择通过 CI；不代表桌面 Python/Qt launcher 已接入，也不代表 S31 真机验收。**

实现仓库：`a505283042/prism-sim`  
分支：`work/p1-3-3-0c3-s31-profile`  
当前提交：`4a2929821d3c3d5ec4f36e35454801c6cfc0e91a`  
ABI/SDK 固定基线：4.5.0 / `cb12da0878bb51e969b0f6c587a7dbdba0082700`  
实现说明：[FakePod S31 设备 Profile](https://github.com/a505283042/prism-sim/blob/work/p1-3-3-0c3-s31-profile/docs/FAKEPOD-S31-DEVICE-PROFILE.zh-CN.md)；[ABI 4.5.0 差异审计更新](https://github.com/a505283042/prism-sim/blob/work/p1-3-3-0c3-s31-profile/docs/PRISMOS-ABI-4.5-COMPATIBILITY.zh-CN.md)。

#### a. 已实现

- 新增 `src/device-profiles.js`，注册 `generic` 与 `fakepod-s31` 两个 profile；保留 generic 原有 240×320 默认行为。
- standalone CLI 新增 `--profile fakepod-s31`，默认 460×460；`--resolution` / `--width` / `--height` 只覆盖画布尺寸，不篡改 board/soc/arch 身份。
- ABI `aster_system_get_info` 返回 platform=`esp-idf`、board=`fakepod-s31`、soc=`esp32-s31`、arch=3（RISC-V）；N16R8 容量元数据 external RAM=8 MiB、flash=16 MiB。
- 未确认的 CPU 频率、核心数、internal SRAM、DPI 均返回 0；不把推测值写入 profile。
- ABI display info 返回 460×460、RGB565、nominal refresh 60 Hz。CO5300、QSPI 80 MHz、TE 59.86 Hz 作为模拟器 profile metadata，不冒充 ABI 字段或真实时序。
- Touch 当前以 2 点作为模拟输入 fixture，不宣称是物理触控 IC 最大触点数。
- PSRAM 容量元数据与模拟能力分离：PSRAM feature bit 13 仍关闭，不提供虚构 allocator。
- GFX frame staging 预算改为从 profile 读取；S31 暂保留 153600 pixels，460×460 完整事务仍拒绝，留待 0c.3.3 完成内存预算后调整。

#### b. 自动化验收

- 新增 `test/device-profiles.test.js`，覆盖 profile 注册、CLI 默认尺寸与显式覆盖、未知 profile 拒绝、ABI system/display/input 信息、N16R8 容量和未开放能力位，以及 generic 兼容性。
- GitHub Actions：[运行 47501645154](https://github.com/a505283042/prism-sim/actions/runs/47501645154)，success；SDK contract check 通过，4 个 pinned SDK APP 构建通过，主机测试 127 项（109 pass、0 fail、18 skipped）。
- 本轮早期中间提交曾因源码插入的转义换行造成 SyntaxError；已修复，最终通过的提交为 `74bd1b179fde2c38b7d13a4cc0327423cbfa975f`。最终 Profile 文档提交后 HEAD 为 `4a2929821d3c3d5ec4f36e35454801c6cfc0e91a`；文档变更不影响已通过的代码。

#### c. 未完成与下一步

- 桌面 Python/Qt launcher 使用独立 profile 路径，本次没有接入 `fakepod-s31`；本阶段只验收 standalone WASM host。
- 不模拟 CO5300/QSPI/TE 电气行为、LCD DMA/PPA、真实 PSRAM allocator、真实触摸采样或设备音频实时性。
- 当前 460×460 GFX frame staging 仍受 153600 pixel 上限约束。下一步 P1.3.3.0c.3.3 应先计算 guest/host staging 的峰值内存、生命周期及安全边界，再决定 460×460 是否可启用完整帧事务。
- 后续独立阶段再评估桌面 launcher profile 复用与外设 fixture；不得把 profile 身份报告等同硬件模拟。

**本节状态：** 0c.3.2 standalone host profile 实现及 CI 通过；桌面 launcher、GFX 460×460 staging 和真机验收仍未完成。

## 14. 通用 APP 主题组件与独立 View 的边界（v0.5.2）

本章是 v0.5.2 的新增正式约束，优先于早期将每个 APP 都视为独立 View 分包的笼统表述。

### 14.1 核心原则

一个主题包应同时为桌面和所有已适配 APP 提供统一的视觉语言。按钮、图标、背景、字体角色、卡片、列表、滑块、开关、导航、对话框和进度条等由 Prism UI 组件 API 统一呈现。APP 自己决定页面内容、信息架构和控件位置；主题决定这些组件的皮肤。这样普通 APP 只需接入一次公共组件 API，未来可以自动使用任意兼容主题，无需每个主题都制作该 APP 的整套 View。

### 14.2 三层适配模型

| 层级 | 内容 | 分发方式 | 是否必需 |
|---|---|---|---|
| L1 通用主题 | 全局背景、配色、按钮、图标、字体角色、卡片、列表、滑块、开关、导航、对话框及状态样式 | 随 Theme 包提供一套共享资源 | 主题基础能力 |
| L2 APP 专属覆盖 | 某 APP 的专属图标、插图、背景、局部控件资源 | Theme 包中的可选 APP ID 资源目录或按需子包 | 可选 |
| L3 独立 APP View | 完整自定义布局、导航、动画和交互 | 独立 View 包，按 Theme ID + APP ID + View API 匹配 | 可选高级能力 |

普通 APP 的首选路径是 L1，必要时使用 L2。只有希望打破 APP 原有布局或交互时才开发 L3。L3 仍调用同一个 APP Core，不复制业务状态、索引、文件操作或播放服务。没有 L3 不代表不能换主题。

### 14.3 接口与职责

- PrismOS 实现公共组件宿主、资源加载、缓存、主题切换和默认皮肤回退。
- prism-sdk 发布稳定的语义组件 API、资源 ID、事件及版本契约；复用现有 Aster SDK/LVGL，不重建 UI 引擎。
- prism-themes 提供 Theme 的 L1 资源、可选 L2 覆盖及可选 L3 View。
- prism-apps 中的 APP 保留布局和业务逻辑，按需逐步将基础控件调用替换为 Prism UI API；默认 View 始终随 APP 保留。
- prism-sim 增加通用主题切换预览与组件状态测试，但模拟结果不替代 S31 真机验证。

组件 API 使用语义而非主题私有样式，例如 APP 请求 primary button、play icon、list item 或 progress，而不是直接引用 doodle/button.png。组件外观可由主题决定，APP 可通过有限布局参数设置尺寸、位置和状态。主题不得改变 APP 动作语义、权限或数据。

### 14.4 主题切换、回退与下载行为

下载一套主题时，L1 通用组件资源随主题核心包一并安装；L2 只下载当前已安装且主题清单声明支持的 APP 覆盖资源，可选延后下载；L3 只下载当前已安装 APP 对应的兼容 View。不得为每个 APP 强制下载独立 View。用户安装新 APP 后重新解析当前主题的可选 L2/L3 依赖。无匹配资源时按 L2→L1→系统默认组件逐级回退；APP 未接入公共组件时使用 APP 自带界面。主题核心包必须完整校验后才能激活。

### 14.5 验收要求

1. 一套 Theme 包含桌面和完整 L1 通用组件皮肤，能被 Shell 及已适配 APP 共用。
2. 至少两个不同类型普通 APP 只接入一次 Prism UI，即可在两套主题间切换；APP 页面布局和功能不因换肤而改变。
3. 缺失 L2 覆盖时对应控件回退 L1；没有 L3 View 时普通 APP 仍能完整使用通用主题。
4. L3 View 仅用于 HiFi 等高级示例；卸载/损坏/接口不兼容时回退原 APP 默认 View。
5. 主题切换不增加每 APP 一套全屏缓冲，不引入额外 UI 所有者；缓存可释放，后台音乐无新增可归因断音。
6. 旧 APP、未接入 Prism UI 的 APP 仍使用原界面，系统及首次开机流程不受影响。


### 13.7 P1.3.3.0b 继承进度与 SD 卡字体恢复记录（2026-12-02）

**阶段状态：P1.3.3.0b 进行中；本节记录已验证事实，不代表整个 0b 验收完成。**

#### a. prism-apps Git 继承与工作树

- 来源仓库 aster-apps 的固定 main 基线：`f0f217f3428d086071fd0574446f7220f8e09d3b`。目标仓库 `a505283042/prism-apps` 的 `main` 已核对为同一提交。
- Git 镜像共检查 8,049 个对象；`git fsck --full` 完成，无对象损坏。保留 `main`、`feat/hifi-cover-audio-priority-20261123` 两个分支及两个 archive 标签。源仓库的 `refs/pull/*` 属于 GitHub 隐藏引用，目标仓库拒绝推送是平台限制，不视为普通分支/标签迁移失败；不尝试覆盖 GitHub 隐藏引用。
- 已从本地镜像恢复工作树至 `D:/ESP32/prism-apps`，并设置 origin 为 `git@github.com:a505283042/prism-apps.git`。当前开发分支为 `work/0b-sdk-path-binding`，跟踪 `origin/work/0b-sdk-path-binding`；此前检查工作区干净。
- 采用同级仓库布局：`D:/ESP32/PrismOS`、`D:/ESP32/prism-sdk`、`D:/ESP32/prism-apps`。WSL2 中 SDK 环境已通过 `source /mnt/d/ESP32/prism-sdk/env.sh` 激活，`aster doctor` 报告 Python、serial、cryptography、clang、wamrc 正常，支持 riscv/xtensa。

#### b. HiFiPlayer 构建与设备验证

| 项目 | 已取得证据 |
|---|---|
| SDK 依赖定位 | 构建环境变量 `ASTER_SDK=/mnt/d/ESP32/prism-sdk` |
| HiFiPlayer 构建 | `aster build HiFiPlayer --target riscv --aot` 成功；版本 `0.5.0-alpha.10` |
| ASTR 包 | `HiFiPlayer/dist/riscv/aster.hifi.ast`，1,063,532 bytes；RISC-V AOT Target 2 |
| 离线校验 | `aster verify` 通过；31 个 `aster_*` 与 4 个 libc-builtin 导入均可解析 |
| HiFiPlayer 主机测试 | 22 passed（0.42 s） |
| S31 真机部署 | COM3 串口传输完成；安装成功、APP start 成功，日志显示 AOT ready、HiFi catalog scan start、HiFi home ready |
| 当前限制 | 上述证据验证了 HiFiPlayer 单个 APP 的构建、安装和启动，不等于 prism-apps 全部 APP、商城发布链或 0b 全阶段回归完成 |

#### c. SD 卡 FAT32 修复及动态歌词字体恢复

本次设备维护事件已解决，记录如下：

1. Windows 对 F:（FAT32）执行只读 CHKDSK 时发现 `\\aster\\shared` 第一个分配单元无效，并提示存在可修复的文件系统错误。
2. 随后执行 `chkdsk F: /f`，选择将丢失链转换为文件后，Windows 报告“已更正文件系统。无需采取进一步操作”。修复前后文件/文件夹计数变化，故该盘曾存在目录/FAT 分配信息不一致。
3. 从 `prism-apps/HiFiPlayer/text` 将两个字体文件复制到 `F:/aster/shared/hifi/fonts`，并完成源/目标 SHA-256 一致性校验：

| 字体 | 文件大小 | SHA-256 | 结果 |
|---|---:|---|---|
| `paper-serif.bin` | 2,518,748 bytes | `454CC2E3B7B5B2510B16FE4D46159A3109282485BF71FB68F52E48969772391F` | 通过 |
| `paper-bold.bin` | 1,766,506 bytes | `5311EE34EEAF3446EC205007C2BCB475943DAC7E7BA989AE7603F6E03A4B55B7` | 通过 |

4. 用户在 S31 真机确认 HiFiPlayer 动态歌词字体已恢复正常。字体恢复故障关闭。

**根因状态：未确认。** USB MSC 与固件 FATFS 并发访问是需要检查的风险假设，不得仅凭本次 CHKDSK 结果断言为根因。后续存储层任务记录为 **SD Storage Ownership & USB MSC Safety**：核对 USB MSC 启停时 FATFS 的卸载/挂载与访问锁；MSC 活跃期间禁止固件文件系统并发读写；异常断开后验证重新挂载与文件系统一致性。此项作为后续独立整改/回归，不阻塞当前恢复后的 HiFiPlayer 使用。

#### d. 回到 0b 主线的下一步

- 当前 `work/0b-sdk-path-binding` 相对 `prism-apps/main` 超前 8 个提交、无落后提交；GitHub 比较显示改动集中于 `AppStore/tools/build.py`、`OpenTyrian/tools/build.py`、`tools/build-market.py`、`tools/prepare-publication.py` 和 `docs/market-apps.zh-CN.md`。下一步逐文件审查路径解析及回退行为，再检查 prism-sdk/PrismOS 依赖绑定和测试；不切换回旧 Aster 路径。
- 核对 `tools/build-market.py`、`tools/prepare-publication.py` 及各 APP 构建脚本对 SDK、固件和资源仓库根目录的默认定位；使用显式参数/环境变量或仓库布局配置，避免硬编码某台机器的绝对路径。
- 对可构建 APP 逐项执行构建/校验及现有测试；保留第三方许可证、NOTICE、素材来源和原 APP ID。尚未验证的 APP、工具链和发布流程逐项标为未验证。
- 只有在路径绑定、全仓库回归、Git 历史/标签/工作流核对完成后，才将 P1.3.3.0b 标记为通过；随后进入 0c，不提前重构 HiFi Core/View。


### 13.8 P1.3.3.0b 范围收敛与 SDK 路径审计（2026-12-03）

**阶段状态：P1.3.3.0b 继续进行；本次明确收敛验收范围，并完成首轮远程源码审计。尚未标记 0b 通过。**

#### a. 范围调整（用户确认）

P1.3.3.0b 当前目标是继承 prism-apps 工作树、绑定 Prism SDK 并验证应用开发基础链路；**不要求现阶段将仓库内全部 APP 移植或编译通过**。游戏类 APP 的引擎移植、第三方依赖准备和专项构建，延后至实际制作/适配对应游戏 APP 时开展。

当前保留的代表性验证对象：
- **HiFiPlayer**：复杂现有 APP 回归基准；已在本节前的 13.7(b) 记录 RISC-V AOT 构建、ASTR 校验、22 项主机测试及 S31 安装启动证据。后续路径清理后需复验。
- **Hello**：使用 prism-sdk 自带示例，验证 SDK 基础 WASM/AOT/ASTR 工具链；不将其误记为 prism-apps 内的 APP。
- **TouchTest**：验证应用层触摸接口和基础 APP 构建/部署链路；先检查其 README 与构建入口的 SDK 路径，不要求当前开展多板完整触摸验收。

明确暂缓：OpenTyrian、OpenOMF、OutRun、PixelWheels、GoldMiner、PAL 等游戏/大型移植项目的完整构建与第三方依赖下载。不得因这些项目尚未构建而判定 0b 失败；也不得将其未验证状态写成通过。

#### b. 当前远程分支身份

- 仓库：`a505283042/prism-apps`。
- 工作分支：`work/0b-sdk-path-binding`，远程 HEAD：`486e9b710c2cacfec3807047f2551101c753e8ac`（2026-12-03，提交说明：`fix(opentyrian): honor proxy environment during dependency downloads`）。
- 相对 `prism-apps/main`（`f0f217f3428d086071fd0574446f7220f8e09d3b`）：ahead 12、behind 0。此前已知的 12 项提交改动涉及 AppStore、OpenTyrian、商城构建/发布脚本及商城构建文档；当前分支仍是独立工作分支，不代表已合并 main。

#### c. 首轮 SDK/固件路径审计（以该分支远程源码为准）

已确认的现状：
- `tools/build-market.py`、`AppStore/tools/build.py`、`OpenTyrian/tools/build.py` 已优先解析同级 `prism-sdk`，但仍保留同级 `aster-sdk` 回退。
- `tools/prepare-publication.py` 已优先解析同级 `prism-sdk` 和 `PrismOS`，但仍保留 `aster-sdk` 与 `aster-firmware` 回退。
- `GoldMiner/tools/build.py` 与 `PAL/tools/build.py` 的默认 SDK 路径仍直接指向同级 `aster-sdk`，需修正。
- `OpenTyrian/tools/prepare.py` 仍以 `ASTER_SDK`、同级 SDK 路径和 `ASTER_WASI_SDK` 定位依赖准备工具；该游戏依赖准备流程本轮不作为构建验收项，避免为完成 0b 而继续下载大型游戏依赖。
- `TouchTest/README.md` 仍使用 `../../aster-sdk/tools/aster.py` 和 `../../aster-sdk/tools/deploy.py`。
- `HiFiPlayer/README.md` 含多处开发机绝对路径 `D:\ESP32\aster-sdk-4.5.0\env.ps1`；其中固件仓库/历史来源的 `aster-firmware` 说明不等同于 SDK 路径，须按语义分别处理，不做机械全局替换。

路径绑定修正原则：
1. SDK 解析优先级统一为显式 `--sdk` → `ASTER_SDK` → 同级 `prism-sdk`；不得静默回退至旧的同级 `aster-sdk`，避免误用旧 SDK。
2. 固件仓库解析优先级统一为显式 `--firmware` → `ASTER_FIRMWARE` → 同级 `PrismOS`；不得静默回退至旧的同级 `aster-firmware`。
3. 保留 SDK 当前实际使用的 `aster` CLI、`ASTER_SDK` / `ASTER_FIRMWARE` 环境变量名、ABI 4.5.0、`aster_*` 接口、APP ID 与安装路径；本阶段只统一路径解析，不进行 API/ABI 改名或 APP 业务逻辑重构。
4. 文档使用可迁移的相对路径、环境变量或 SDK 激活方式，不保留指向个人机器旧 Aster SDK 安装目录的操作示例。
5. 不修改第三方上游源码、许可证、素材或游戏引擎实现；不为暂缓的游戏 APP 下载/构建第三方依赖。

#### d. 本轮执行顺序与验收边界

1. 修正并测试通用商城构建/发布入口及 GoldMiner、PAL 等仍指向旧 SDK 的路径解析；清除无意的旧 Aster SDK/固件默认回退。
2. 更新 TouchTest、HiFiPlayer 和商城构建文档中的旧 SDK 路径示例；保留明确标注的上游来源、固件历史分支及 ABI 兼容说明。
3. 对路径解析建立主机单元测试，覆盖显式参数、环境变量、同级 Prism 仓库默认路径、缺失路径时报错，以及不会选中旧 Aster 同级目录。
4. 运行 Python 语法检查及相关路径/构建脚本测试；再以 HiFiPlayer 为主 APP 做 RISC-V AOT 构建、`aster verify` 和必要的真机安装启动回归。Hello 继续使用 prism-sdk 自带示例验证。
5. TouchTest 按当前可用目标执行基础构建与接口校验；实机触摸专项结果单独记录，不将其扩大为所有板型验收。
6. 对未纳入本轮的游戏 APP 仅做路径静态审计并标记“暂缓/未构建”，不运行会触发大型依赖下载的 prepare/build 流程。

**0b 通过条件：** Prism Apps 的基础 SDK/固件路径解析明确且可测试；不再因同级旧 Aster SDK 目录存在而误选旧 SDK；HiFiPlayer 代表性构建与校验回归通过；Hello 工具链验证通过；TouchTest 基础构建链路可复现；相关文档和本节日志同步。全仓库所有游戏 APP 编译、游戏资源准备、商城完整发布、跨板真机测试均不属于本轮必要条件，后续按项目需要独立验收。

### 13.11 P1.3.3.0d 独立资源仓库初始化验收（2026-12-19）

本轮依据 0d 的限定范围执行，三个仓库由空仓开始初始化 main，最终固定提交如下；不把文档脚手架视为运行时功能。

| 仓库 | 已回读的 main 提交 | 文件数 | 核验结果 |
| --- | --- | ---: | --- |
| prism-themes | [`53a4ad5da44d1ddb8a57bc0320710a1af0c178fa`](https://github.com/a505283042/prism-themes/commit/53a4ad5da44d1ddb8a57bc0320710a1af0c178fa) | 5 | PASS |
| prism-fonts | [`7c9923eb3312781c97743119c202e2ffbad334ae`](https://github.com/a505283042/prism-fonts/commit/7c9923eb3312781c97743119c202e2ffbad334ae) | 6 | PASS |
| prism-releases | [`9508edf78716ac37e3f534e2b8f1a8f32a17b926`](https://github.com/a505283042/prism-releases/commit/9508edf78716ac37e3f534e2b8f1a8f32a17b926) | 7 | PASS |

- themes：目录规划覆盖桌面、L1 通用皮肤、L2 局部覆盖、L3 独立 View、声音和预览；未冻结 Theme/View ABI、包格式或清单 schema，内置 FLUX 仍归固件。
- fonts：记录现有 cpfont v4 系统 UI 与 HiFiPlayer ALV1 艺术歌词字体分别管理。ALV1 保持 `/sd/aster/shared/hifi/fonts/` 安装路径，普通 APP 安装包不再引入专用大字库；保留现有读者对旧包的回退。没有搬运字体或修改首启资源、转换器、APP 或用户 SD 卡。
- releases：建立配置、索引、来源及验收清单、工具目录；未部署服务器、设置活动下载地址、创建签名密钥或启用发布工作流。沿用经过后续核验的旧分发工具，不修改 Aster 上游。
- 许可：已建立来源及许可登记规范；未复制第三方源码、字体或素材，新增仓库统一代码/文档许可待维护者确认；实际资源必须先核实许可与来源再迁移。
- 验收方法：确认三个空仓的缺省分支；创建 README 后提交目录及登记文本；重新读取三个 main 的 HEAD 以及 18 个文件，全部与预定文本一致。此阶段不涉及运行时代码，未进行固件、APP 或模拟器编译和 S31 实机测试，不声明 0e/0f 或外部主题验收通过。

结论：0d 初始化范围完成。下一步 0e 整理实际跨仓库依赖路径与精确提交、契约同步及发布禁用核验，继而 0f 进行兼容回归，之后才设计并实现外部主题加载。


### 13.12 P1.3.3.0e 跨仓库依赖绑定（2026-12-19，进行中）

**当前结论：已建立独立 0e 工作分支、第一版精确依赖锁及本地校验入口；尚未完成跨仓库构建回归、CI 和 S31 真机验收，不标记 0e 通过。**

- PrismOS 分支：`work/p1-3-3-0e-cross-repo-dependency-binding`，起点为 0d 已验收文档提交 `25cf8a0beb256018248f37b2af6485ac5031418c`。
- 模拟器分支：`prism-sim/work/p1-3-3-0e-cross-repo-dependency-binding`，起点为 S31 系统媒体队列/虚拟 IMU 提交 `80a1175a344cb4aa07a653833e7482cf2d8a4e34`。
- 工作区权威清单：`config/prism-workspace.lock.json`。仓库路径采用同级目录；分支名只作来源记录，实际依赖只按完整 40 位 commit SHA 锁定。禁止自动跟踪分支、隐式回退旧 Aster 仓库；Theme/Font/Release 仍是 0d 脚手架，不代表存在可安装资源或已启用发布。

| 仓库 | 锁定分支 | 锁定提交 | 绑定说明 |
|---|---|---|---|
| PrismOS | 本阶段工作分支 | 0d 基线 `25cf8a0` | 系统 ABI 与运行时实现权威 |
| prism-sdk | `work/s31-surface-lifecycle-acceptance` | `50e3ee1e4501fb3fefcab018318cd74beb491ac2` | 相对 main ahead 49 / behind 0；用于 S31 Surface/GFX 验收工具链 |
| prism-apps | `main` | `b6e4f6b2c05d3c13728c1122800d9ae9247406b3` | 0b 路径绑定分支已包含于 main；继续使用显式参数、ASTER_SDK/ASTER_FIRMWARE 或同级 Prism 仓库 |
| prism-sim | 本阶段工作分支 | `ba302d677bd6d5851cd4c8b6299aefeff943d223` | S31 Qt/Node host；移除自动探测 `aster-firmware`，显式旧路径仍可用于兼容诊断 |
| prism-themes | `main` | `53a4ad5da44d1ddb8a57bc0320710a1af0c178fa` | 0d 文档与目录脚手架 |
| prism-fonts | `main` | `7c9923eb3312781c97743119c202e2ffbad334ae` | 0d 文档与目录脚手架 |
| prism-releases | `main` | `9508edf78716ac37e3f534e2b8f1a8f32a17b926` | 0d 发布目录脚手架，未启用生产发布 |

#### 已实施

1. 新增 `config/prism-workspace.lock.json`，集中记录六个 peer 仓库的来源、相对路径、分支元数据和精确 commit；固定 ABI 4.5.0、SDK API 摘要及 `aster/system.h` 摘要。
2. 更新 `contract/release-matrix.json`，将历史 `hello-myj/aster-sdk` 与 `hello-myj/aster-sim` 引用替换为已迁移 Prism 仓库及固定提交，保留原工具链 profile 和必需测试包定义。
3. 新增 `tools/check_workspace.py`：检查各同级仓库 origin/HEAD、SDK contract lock 中的文件哈希、PrismOS 与 SDK 头文件字节一致、由 PrismOS 重新导出的 runtime API 与 SDK API 一致，以及 release matrix 与 workspace lock 一致。
4. 新增 `tests/test_workspace_dependencies.py`，覆盖完整 SHA、仓库集合、ABI/发布矩阵一致性、禁止分支自动漂移及 SSH/HTTPS remote 归一化。
5. 在 prism-sim 移除自动选择同级 `aster-firmware` 的旧路径；保留显式 `PRISM_FIRMWARE`/参数兼容。新增测试确保只有旧 Aster 目录时不会被自动选中。

#### 当前待验收

- 远程源码已回读；GitHub Actions 状态尚未取得有效 PASS，尚未在用户的 `D:/ESP32` 同级工作区执行 `py -3.13 tools/check_workspace.py`。
- 尚未执行 PrismOS 导出 → prism-sdk 导入的实际同步流程；当前锁定头文件和 API 摘要来自现有 SDK lock，必须由校验脚本复核，不能仅凭 ABI 字符串认定同步。
- 尚未执行 PrismOS host/firmware tests、SDK 全量测试、prism-apps HiFiPlayer RISC-V AOT/verify、prism-sim npm tests；尚无 S31 烧录或听感证据。
- `config/distribution.json`、原首次开机 11 项下载流程、设备默认下载源、签名密钥及发布工作流均未更改或启用。
- `contract/abi-baseline.json` 是现有 ABI 兼容基线，不因其历史快照版本字段而手工改写；ABI 权威仍由 `contract/include/aster/system.h` 和导出的 runtime API 决定。

**0e 通过条件：** 所有 peer 仓库固定 SHA 和 origin 可复现；路径解析无隐式旧 Aster 回退；SDK contract lock、PrismOS headers/runtime API 字节级一致；release matrix 与 workspace lock 一致；对应主机测试、代表性 APP AOT/verify 和模拟器测试通过。S31 实机结果及未覆盖项单独记录，不以主机 PASS 替代。


#### 0e 依赖基线校正（2026-12-19）

首次生成 workspace lock 时，prism-apps 错误地锁定 main（`b6e4f6b`），未反映正在进行的 HiFiPlayer alpha12 开发分支。现已校正为远程分支 `work/hifi-alpha12-performance` 的精确提交 `411c0b02bec1b01e27bacce06274a5600bf7e36a`。GitHub 分支查询确认该分支 HEAD 与本地 HEAD 一致；本地 `git rev-list --left-right --count HEAD...origin/main` 为 `22 0`，即本地分支包含 main 且领先 22 个提交，无落后提交。工作区 `git status --short` 为空。执行 `git fetch origin` 时 SSH 返回 `Permission denied (publickey)`，因此本次不以本地 fetch 成功作为依据；远程分支 SHA 已通过 GitHub 仓库 API 独立核实。

同步更新 `contract/release-matrix.json` 增加 `apps` 项，并扩展 `tools/check_workspace.py` 与 `tests/test_workspace_dependencies.py`，确保 apps 的 repository/revision 也必须与 workspace lock 一致。该校正保留 HiFiPlayer alpha12 工作成果，不切回 main、不修改 prism-apps 工作区。


#### 0e 主线归并后的依赖绑定（2026-12-19）

用户确认所有先前 Prism 分支均已归并到 main 并清理。以下固定版本取代上面的历史阶段记录，不重新建立被删除的旧工作分支；本次四个候选工作分支统一从各自最新 main 建立，供验收后归并。依赖以 SHA 为准，即使分支随后被清理也不漂移；合并时应保留被锁定的 Git 提交，不使用会丢失其可达性的 squash/rebase 合并。

| 仓库 | 固定源码/依赖提交 |
| --- | --- |
| PrismOS（源码） | `2a7e71ebb8c9105ebf7277d625d29847d15918ab` |
| prism-sdk | `7cccd186b7ee0f3ee6c201c6414ae43af8fcf39d` |
| prism-apps | `7fc9feffc3d0c746a82bfc8e745739ab5d07e548` |
| prism-sim | `13ecc6e831a83cd01f0c409c6c9feffe079421ea` |
| prism-themes | `53a4ad5da44d1ddb8a57bc0320710a1af0c178fa` |
| prism-fonts | `7c9923eb3312781c97743119c202e2ffbad334ae` |
| prism-releases | `9508edf78716ac37e3f534e2b8f1a8f32a17b926` |

- 实际使用固件 contract exporter 及 SDK importer 同步 ABI 4.5.0；SDK 的 `player.h` 对齐已有系统队列能力、队列模式命令及枚举，`img.h` 对齐上游空行，38 个受锁定文件逐项校验通过。没有升级 ABI 主/次版本，也没有改写历史 ABI baseline。
- SDK、APP、模拟器以同级 Prism 仓库为默认路径，显式参数优先，其后兼容 `ASTER_*` 和 `PRISM_*` 环境变量，不自动回退旧同级 Aster 仓库。模拟器 SDK 快照及 CI 固件/APP pin 更新。S31 CPU 为 RISC-V，沿用现有 RISC-V AOT profile（其名称仍为历史 esp32p4-wamr-2.4.3-v6），不表示实际板型是 ESP32-P4。
- HiFiPlayer alpha.12 APP ID、S31 target、SD 权限保持；ALV1 大型专用字库不进入普通 APP 安装包。未搬运字体、主题或修改 APP 功能。
- 发布工作流显式禁用，APP 分发准备要求明确的非历史生产目标；旧设备默认下载源和原首启流程不变。
- `tools/check_workspace.py` 复核七仓库 checkout、完整 SDK lock、固件导出/SDK 导入后的文件、模拟器 API 快照、HiFiPlayer manifest、发布矩阵及工具链 catalog；Windows CRLF 与 LF 等价。固件锁定源码接受仅指定元数据变化的后代提交，解决自引用问题；任何运行时源代码差异须更新源码锁。跟踪文件修改直接拒绝，`--require-clean` 额外拒绝未跟踪文件。
- 新增只读 GitHub Actions `workspace-contract.yml`，按 SHA 检出并验证上述依赖。SDK Standalone SDK 以及模拟器 Simulator and pinned SDK、PrismOS native desktop shell 的本轮 CI 均已回读为 success；APP 路径测试 10 项、模拟器路径测试 11 项、PrismOS workspace policy 测试 8 项通过，实际源码快照的 38 项 contract 校验和 release matrix 通过。
- 仍待独立 workspace CI 完成及用户 Windows 同级工作区验收；PrismOS 合并后的 main 既有 host CI（[运行 50494484918](https://github.com/a505283042/PrismOS/actions/runs/50494484918)）存在 3 项测试夹具错误：launcher 元数据测试与两项 LCD partial window 测试。不可据此宣称 0e 整体通过。0f 代表性 HiFi AOT 构建与 verify、完整兼容回归及真机性能/稳定性仍需独立验收，不烧录、不发布。

Windows 在固定工作区执行 `py -3.13 -X utf8 tools/check_workspace.py`；如使用严格模式，在不删除个人配置的前提下另建干净的工作树执行 `--require-clean`。用户本地工作区未被本轮远端操作修改。

后续验收：七仓库 [精确 workspace contract CI（50496641385）](https://github.com/a505283042/PrismOS/actions/runs/50496641385) 已验证七个 Git checkout 均为 clean、ABI 4.5.0、SDK/模拟器/HiFiPlayer 清单及 release matrix 全部 PASS，8 项锁策略测试通过。原 main 的三个主机测试失败为旧夹具编译缺失：将 FLUX 测试 stub 对齐 UI Shell catalog API，并让两个 CO5300 测试使用当前生产 LCD profile/pipe 声明和主机 FreeRTOS/ESP stub；不改动固件运行时代码，不跳过原断言，额外覆盖单缓冲及乒乓模式各 100 次随机局部矩形。相关 4 项 C 主机测试在源码快照中通过；全量 CI 重新执行中。


#### 0e 联合工作区本机验收（2026-12-19）

**结论：0e 精确依赖绑定、ABI/API 同步、主机回归与 Windows/WSL 同级工作区验收 PASS。** 代表性 HiFiPlayer RISC-V AOT 构建与 verify、Windows 模拟器实际交互回归以及 S31 真机兼容性和性能，归入紧接的 0f 兼容基线验证；不以本次工作区 PASS 声称这些项目已完成。

- 完整的 [PrismOS host CI（50496873523）](https://github.com/a505283042/PrismOS/actions/runs/50496873523) 通过：244 项测试，6 项按既有条件跳过，未通过为 0，契约导出成功；[七仓库严格工作区 CI（50496873507）](https://github.com/a505283042/PrismOS/actions/runs/50496873507) 通过。SDK [50495803865](https://github.com/a505283042/prism-sdk/actions/runs/50495803865)、模拟器 [50496016184](https://github.com/a505283042/prism-sim/actions/runs/50496016184)、原生桌面 Shell [50496016194](https://github.com/a505283042/prism-sim/actions/runs/50496016194) 通过。
- 本机 Windows 同级工作区位于 `D:/ESP32`，使用 WSL2 Ubuntu、Python 3.14.4。Windows Git 对 WSL 创建的 Linux WASI SDK 软链接报告 T（类型变化）且无法 hash；WSL Git 确认 clang 指向 clang-18，SDK 的 13 个 M 在临时 `core.autocrlf=true` 下消失，仅剩未跟踪 artifacts 目录。未 reset、stash、删除工具链、修改全局 Git 配置或绕过跟踪文件检查。
- 本机从 HTTPS 获取四个 0e 工作分支，按精确 SHA 分离 HEAD 检出。用户提供如下真实验收输出：

```powershell
wsl -d Ubuntu -- env GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=true python3 -X utf8 /mnt/d/ESP32/PrismOS/tools/check_workspace.py
```

```text
Prism workspace: PASS
  PrismOS: 8e22bf5536363ffcb0e5c4077eb7f365e9095d7b (dirty)
  prism-sdk: 7cccd186b7ee0f3ee6c201c6414ae43af8fcf39d (dirty)
  prism-apps: 7fc9feffc3d0c746a82bfc8e745739ab5d07e548 (clean)
  prism-sim: 13ecc6e831a83cd01f0c409c6c9feffe079421ea (dirty)
  prism-themes: 53a4ad5da44d1ddb8a57bc0320710a1af0c178fa (clean)
  prism-fonts: 7c9923eb3312781c97743119c202e2ffbad334ae (clean)
  prism-releases: 9508edf78716ac37e3f534e2b8f1a8f32a17b926 (clean)
  ABI: 4.5.0 (headers and runtime API match)
  simulator contract and HiFiPlayer manifest: PASS
  release matrix: PASS
```

- 本机默认模式允许未跟踪文件，但任何跟踪文件差异均会失败，因此三处 dirty 仅反映存在未跟踪文件，不代表受锁源码有差异。未逐项确认所有未跟踪文件的内容，不宣称本机 `--require-clean` 通过；CI 已验证严格模式。原 Windows Git 原生命令未通过，实际本机验收由 WSL Git/Python 完成。
- 本记录只更新集成文档，不改变已验收的固件源码、SDK、APP、模拟器或资源。四个候选分支均可从对应 main 快进合并（ahead 2/1/1/1、behind 0，记录提交前查询），应优先采用 fast-forward 保持 Git SHA 不变；不使用 squash/rebase。生产发布及下载源保持不变。

下一阶段 P1.3.3.0f：以锁定版本验证 Hello、HiFiPlayer（RISC-V AOT/AST verify 与 WASM 桌面执行）、代表性图形与 IMU APP、系统首次初始化和 APP 生命周期、S31 实机基本兼容。各项按真实结果登记 PASS/FAIL/SKIP，未覆盖的硬件特性不计为通过。未经用户确认不发布或烧录固件。


### 13.13 P1.3.3.0f 全系统兼容性回归（2026-12-20，限定范围验收通过）

0e 联合依赖锁已验收并快进合并。0f 使用 `PrismOS/main@5644c66228944860055d8ba23dead30ff0076d4b` 为集成基线；SDK/APP/模拟器继续使用 0e 精确 SHA，三个资源仓库保持 main 锁定版本。不引入新的主题运行时或替换系统下载地址；不自动签名、发布、烧录、格式化或覆盖用户数据。

#### 已核验合并后的主机基线

- PrismOS [Firmware contract and host runtime](https://github.com/a505283042/PrismOS/actions/runs/50500558248) 与 [Prism exact workspace contract](https://github.com/a505283042/PrismOS/actions/runs/50500558262) 成功。
- SDK [Standalone SDK](https://github.com/a505283042/prism-sdk/actions/runs/50500549568) 成功（含 GFX/Surface RISC-V 验收包构建和验收准备）。
- 模拟器 [Simulator and pinned SDK](https://github.com/a505283042/prism-sim/actions/runs/50500555472)、[PrismOS native desktop shell](https://github.com/a505283042/prism-sim/actions/runs/50500555379) 成功。Linux Qt offscreen 真实构建/运行 2048 与 HiFiPlayer，测试 460×460 原生桌面、独立虚拟卡、WAV/96 kHz 24-bit FLAC/MP3、播放暂停/恢复、后台播放与返回 APP；此结果并非 Windows 实机 GUI 或 S31 音频性能结果。

#### a. 离线 APP 包与源代码兼容 gate

新增 `tools/compatibility_regression.py`，先运行七仓库依赖检查，强制使用 SDK catalog 中的 Linux x86-64 WASI 24.0 / WAMR 2.4.3 RISC-V 工具链及 wamrc SHA256；通过已有 SDK build/verify 生成隔离产物。清除签名环境变量，绝不复用旧包；检查实际 AOT 格式、RISC-V 目标和 WASM section、APP ID/version、板卡能力和内存上限、独立资源清单、SHA256。HiFiPlayer alpha.12 的大型 ALV1 专用字体仍不打入 APP。

| APP | S31 AOT + WASM | 纯 WASM 调试包 |
| --- | --- | --- |
| Hello | 必测 | 必测 |
| 2048（继承的 SDK 样例） | 必测 | 必测 |
| IMU Cube | 必测 | 必测 |
| S31 GFX Acceptance | 必测 | 不作为完整硬件模拟 |
| S31 Surface Lifecycle Acceptance | 必测 | 不作为完整硬件模拟 |
| HiFiPlayer alpha.12 | 必测 | 必测 |

CI 上传 10 个 APP 包、逐项 build/verify 日志及 `report.json`；不通过的条目保留失败原因，未执行的设备交互 gate 独立列为 PENDING。新增 7 项主机单元测试验证拒绝旧产物、错误架构/AOT 版本、错误资源/签名和缺少 AOT 等情形。此外运行 HiFiPlayer 自身 host/source 测试。实际构建 CI 待执行，不把单元测试等同实际 APP 构建。

Windows/WSL 本地运行（新目录，不覆盖 `dist`）：

```powershell
$run = "p1-3-3-0f-" + (Get-Date -Format "yyyyMMdd-HHmmss")
wsl -d Ubuntu -- env GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=true python3 -X utf8 /mnt/d/ESP32/PrismOS/tools/compatibility_regression.py --out "/mnt/d/ESP32/PrismOS/artifacts/$run"
```

#### b. Windows 桌面本机验收（待用户执行）

先完成 a；在一个新虚拟卡 state 目录测试，不清理现有曲库/字体/配置。启动前将 `$wasm` 指向 a 的实际输出 `wasm/dist/riscv/fakepod-s31`，例如：

```powershell
cd D:\ESP32\prism-sim
$wasm = "D:\ESP32\PrismOS\artifacts\$run\wasm\dist\riscv\fakepod-s31"
$state = "D:\ESP32\prism-sim\state\$run"
.\prism-desktop.cmd --wsl Ubuntu --state $state --app "$wasm\aster.hello.ast"
```

退出窗口后，同一 state 分别运行 `aster.game.2048.ast`、`aster.imucube.ast`、`aster.hifi.ast`。也可在相同 state 省略 `--app` 启动正常桌面并验证 FLUX 与首次设置（不强制下载、不重复格式化）。记录首次开机与返回桌面、截图、IMU 输入、独立虚拟卡/安装及冷启动重载；HiFi 样例曲库放入 `$state/fakepod-s31/shared/music/`（任选用户有权使用的歌曲及 LRC），专用字体从 APP 源 `HiFiPlayer/text` 独立复制至 `$state/fakepod-s31/shared/sd/aster/shared/hifi/fonts/`，保持系统 CPFONT 字体目录不变。分别记录无专用字库降级、有字库动态歌词、封面、播放/暂停/切歌、列表与后台返回是否正常。该交互验收独立于 CI。

#### c. S31 真机兼容基线（待用户确认设备与固件版本）

仅使用 a 已生成并验证的 AOT 包、现有安全安装/调试流程；先确认设备当前固件与 ABI、存储已挂载、可恢复旧版，必要时再由用户确认是否烧录。以 Hello、2048、IMU、HiFi、GFX 和 Surface 验收 APP 验证安装/启动/停止/返回、录屏或串口证据、真实曲库/字体、背景音频、图形事务与内存。仍沿用 SDK S31 GFX/Surface 工具及实机报告，不把 Linux/Windows WASM 运行或 AOT verify 当作实机性能。P4/S3 现有兼容边界另记，未做硬件运行的板型为 PENDING；外部主题、字体下载、正式发布和未构建游戏不是本轮完成项。

**阶段结束条件：** 七仓库精确依赖、主机 CI/APP 包与 HiFi host 测试、Windows 本机关键交互以及 S31 代表性 APP 兼容证据已记录。所有未覆盖项目标为 PENDING/SKIP 并注明原因，不能以主机通过代替真机通过。


#### d. 0f 主机及 APP 包阶段验收记录

候选分支 `work/p1-3-3-0f-compatibility-regression` 的 [代码提交 044e135](https://github.com/a505283042/PrismOS/commit/044e135cdfa7773cd042705a7f6dd8b326f8a0db) 已完成 CI：

- [完整固件主机 CI](https://github.com/a505283042/PrismOS/actions/runs/50503383923) PASS：251 项测试、6 项既有条件跳过、0 项失败。
- [精确工作区及 S31 APP 包 CI](https://github.com/a505283042/PrismOS/actions/runs/50503383916) PASS：8 项 workspace policy、7 项离线包 gate 单元测试、30 项 HiFiPlayer source/host C 测试均通过。SDK 带资源 ASTP 的 flags bit 2 与 bit 0 签名标志不应混淆，首轮候选工具误拒带 ASTR 的 2048/HiFiPlayer，第二轮修正并增加回归断言，保留签名拒绝检查；未修改 APP、SDK 或固件运行时代码。
- CI 实际重新构建并使用 SDK verify 复核 10 个包，不使用缓存旧包。6 个 AOT：Hello、2048、IMU Cube、S31 GFX、S31 Surface、HiFiPlayer；4 个纯 WASM：Hello、2048、IMU Cube、HiFiPlayer。全部 PASS，物理板型描述、AOT 格式 6、RISC-V target、HiFiPlayer 外置字库及 ASTR 清单的额外检查通过。
- CI artifact `prism-s31-0f-packages`（ID 17315902387，见上述工作流）包含 `report.json`、逐包 build/verify 日志、所有 10 个 AST；只上传测试产物，不创建 GitHub Release 或更新设备生产分发。

**当前 0f 状态：主机及 APP 包 gate PASS；Windows 本机交互、S31 硬件固件构建/实际安装运行与性能回归 PENDING。** Linux Qt 既有自动化结果不能替代 Windows 本机或物理硬件。用户本地 DevSpace 未能连接，本轮远端操作不修改用户电脑、设备或虚拟卡。

固件编译可按 `boards/fakepod_s31/README.md` 所记独立 ESP-IDF 6.1 工具链执行 S31 build（仅 build，不 flash）；取得设备版本、备份和用户同意后再决定是否烧录。


#### e. Windows/WSL 本机构建验收（2026-12-19）

用户提供本机 `D:/ESP32` 联调输出：

```text
PASS aster.hello aot
PASS aster.hello wasm
PASS aster.game.2048 aot
PASS aster.game.2048 wasm
PASS aster.imucube aot
PASS aster.imucube wasm
PASS aster.s31.gfx.acceptance aot
PASS aster.s31.surface.acceptance aot
PASS aster.hifi aot
PASS aster.hifi wasm
S31 package gate: PASS; report: /mnt/d/ESP32/PrismOS/artifacts/p1-3-3-0f-20261219-232329/report.json
```

据此 Windows/WSL 本机离线包 gate（6 个 AOT、4 个纯 WASM）PASS。报告路径由用户提供，未远程读取报告附件或擅自检查用户本地文件。候选分支文档提交 [57ccf53](https://github.com/a505283042/PrismOS/commit/57ccf5395c3ec9818748c5b4ad3deb988e129639) 的 [工作区与包 CI](https://github.com/a505283042/PrismOS/actions/runs/50503544430) 及 [固件 host CI](https://github.com/a505283042/PrismOS/actions/runs/50503544431) 亦已成功。下一步执行 Windows GUI（新虚拟卡、此次 WASM 包、实际虚拟 IMU 和音乐、专用字库缺失降级/独立安装后的动态歌词）及 S31 真机测试；均尚待用户验证，不把主机编译 PASS 写为设备 PASS。


#### f. Windows 模拟器本机交互验收（用户确认）

在上一轮已向用户给出独立虚拟卡 `state/0f-acceptance`、本机刚构建的 4 个 WASM 包、原生桌面重新构建及 Hello/2048/IMU Cube/HiFiPlayer 的交互验收清单（含曲库、96 kHz FLAC、独立字体和动态歌词、后台播放、返回桌面、截图与重启）。用户回复“验收完成 完成”，据此登记 **0f.4 Windows 模拟器交互验收：用户确认完成（PASS）**。未收到逐项勾选结果、截图或串口/录屏附件，不虚构具体帧率、音频性能、测试时长或独立日志证据。该结果为用户确认，不是远端直接操控 Windows 得出的记录。

[文档及本机包验收记录提交 da0c49e 的 workspace/package CI](https://github.com/a505283042/PrismOS/actions/runs/50504945947) 与 [firmware host CI](https://github.com/a505283042/PrismOS/actions/runs/50504945955) 均成功。仍需独立验证 **0f.5 S31 真机兼容性回归**：先只读探测当前固件的 Aster ABI、目标、SD 状态及串口；使用此前本机真实构建的 AOT 包安装 Hello、确认启动和退出后再逐步验收其他 APP；不自动烧录或更新用户已有音乐 APP，未做实机验收不得将 0f 整体标为完成。

#### g. 0f.5 S31 真机兼容性回归及收尾（2026-12-20，中国标准时间）

用户在既有 FakePod S31 固件上以 COM3 执行验收，未要求重新烧录。只读探测：`PONG sd=1 product=aster target=riscv abi=4.5 caps=fffee3 serial=shared transfer=packages board=fakepod-s31`。设备运行时 ABI/板型与候选包匹配；未读取设备固件精确源码提交或镜像哈希，不宣称此次重新构建/烧录了锁定固件。

全部实机安装使用 13.13(e) 的同一批本机 AOT 产物：`D:/ESP32/PrismOS/artifacts/p1-3-3-0f-20261219-232329/aot/dist/riscv/fakepod-s31/`，由用户在 SDK 下执行 deploy 等验收工具。以下证据为用户提供的真实串口输出、报告与人工确认，未远程读取其本地附件。

| 测试包 | 字节数 | 真机证据及结论 |
| --- | ---: | --- |
| `aster.hello` | 2676 | 串口完整传输、安装、AOT ready、Frame received、lifecycle passed、result=0；PASS |
| `aster.game.2048` v1.3.0 | 254796 | 安装与 AOT 运行、460×460 初始化、MP3 16 kHz 双声道解码启动；PASS。复测安装目录 .v1 → .v0，best=16 表明读到了非零最高分；未单独取得触控全流程/退出的独立录像 |
| `aster.imucube` | 73324 | 安装、AOT ready、460×460 初始化；IMU sample seq=1 err=0（加速度/陀螺仪均有返回值）；启动与传感器读取 PASS，未独立记录旋转画面 |
| `aster.s31.gfx.acceptance` | 28908 | 1000 次事务、500 commits、500 cancels、500 cancel_verified、0 errors；PASS |
| `aster.s31.surface.acceptance` | 见 SDK 验收报告 | 40 cycles、395 stale checks、39 live stale calls、40 busy checks、0 failures；功能与内存复核 PASS |
| `aster.hifi` v0.5.0-alpha.12 | 1066200 | 串口全量传输，6 个资源、647628 B，安装 .v1；AOT ready、ABI min/target 4.5。用户明确回复“音乐 APP实际运行正常”，记为用户确认实际运行 PASS；不据此填写每种码率、字体、后台时长或性能的独立测量结果 |

**GFX 详细证据：** board=fakepod-s31、460×460、pitch=920、format=4098；guest_surface=423200、frame_staging=423200、app_ring=6144、app_arena=131072 bytes；copy_peak=137216、logical_peak=1120832，COPY 与 MAX_BATCH（256 条 commands）result=PASS。DONE cycles=1000 commits=500 cancels=500 cancel_verified=500 errors=0 elapsed_ms=34055；STOP surface_destroy=0，APP finished result=0。比较 after_ui_before_app 与 after_runtime_run：内部 free 132543 → 132263 B（−280），blocks 324 → 330；PSRAM 15247248 → 15247248 B、blocks 118 → 118。该比较是运行时边界，不等于 UI 重建后的稳定快照；未取得独立视觉记录，不报告物理 FPS。

**Surface 详细证据：** SDK `s31_surface_acceptance.py` 使用 prebuilt AOT package；SHA-256 `2330a3b2de77d411fe23cd017ce25c2f4eaf841b28f085861be82c3c3f8c7f8d`。报告目录 `D:/ESP32/prism-sdk/artifacts/s31-surface-acceptance/0f-20261220-010106/`；Tested UTC 2026-12-19T17:02:27+00:00。10 simple、10 cancelled、10 active_destroy、10 scale_fit，failures=0；STOP active_surface=0、cleanup_rc=0、result=0。用户提交 `report --run-dir $surfaceRun --memory-result PASS` 的正式 Overall: PASS，8 个验收 checks 全部 PASS。

| UI-owner heap snapshot | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Internal free (B) | 132571 | 132463 | -108 |
| Internal largest (B) | 43008 | 52224 | +9216 |
| Internal blocks | 322 | 326 | +4 |
| PSRAM free (B) | 14613336 | 14613336 | 0 |
| PSRAM largest (B) | 14417920 | 14417920 | 0 |
| PSRAM blocks | 132 | 132 | 0 |

本轮功能/内存通过，仅证明本次测试范围内的资源回收表现，不宣称无限次运行无泄漏。报告列出的 device.log、memory-before.log、memory-after.log、acceptance.json 保留在用户本地，未上传至仓库。

**重复部署与遗留风险：** 首次 2048 完整安装运行后，紧接一次部署在 205824/254796 B 处返回 `ERR -110`，未安装成功；根因未确认。后续 HiFi 1066200 B 完整传输成功，按返回桌面后再安装的操作指导，2048 连续两次全量传输、安装、AOT 加载成功（.v1、.v0），第二次有 2048 初始化与音频输出日志；本轮复测 PASS，保留历史传输异常，不宣称已修复根因或验证活动 APP 下并发传输。多款 APP 仍出现 WAMR `Cannot override max memory with value greater than module max memory` 警告，未阻止本轮 AOT 加载；后续单独核对 WAMR 内存上限策略，不在本阶段改变运行时。

#### h. 0f 兼容基线结论与下一阶段

**P1.3.3.0f：限定的 S31 代表性兼容基线验收通过（2026-12-20）。** P1.3.3.0a–0f 的七仓库初始化、继承、契约绑定与代表性回归范围完成。该结论不扩大为每个 APP、每种编码/码率、所有板型、物理固件重建、完整触控/IMU 视觉回归、主题切换专项、外部主题、下载/签名发布或所有资源的完整验收；TouchTest 与未纳入本批的游戏/板型专测、独立性能/听感量化、固件镜像精确指纹及未记录的交互子项保留未独立验证状态。Windows GUI 与 HiFi 实际运行是用户确认，不虚构细项日志。

0f 代码提交 044e135、用户确认 Windows GUI 的文档提交 [0b1ea81](https://github.com/a505283042/PrismOS/commit/0b1ea81361a0623cb8b92b4bb93c900dab86fd9e) 已通过主机与包 CI（[50508168241](https://github.com/a505283042/PrismOS/actions/runs/50508168241)、[50508168254](https://github.com/a505283042/PrismOS/actions/runs/50508168254)），本节新增内容仅为验收归档。锁定的六个 peer 提交仍为 13.12 的归并后基线；固件运行时代码与公开 ABI 不变，旧生产发布保持禁用。保留 0f 代码/测试与实际锁定历史，优先快进合并到 main，不重写历史，不自动删除分支、发布或烧录。

下一步按第 7 章既有顺序先开始 **P1.3.3 外部 Theme / APP View 分包架构设计**，以已验证的 PrismOS/SDK/模拟器基线审计模块隔离与安全边界；之后进入 P1.4 最小外部桌面可行性验证。HiFi 优化、字体独立分发及 NAS 商城按原路线独立开展，不在本轮提前更改代码。

## 15. P1.3.3 外部 Theme / APP View 分包架构设计（2026-12-20，候选 v0.1）

**状态：独立架构设计分支，源码审计与首版方案草案完成；待评审及 P1.4.1 最小技术验证。** 此章细化第 5.1、6、7、12、14 章，不冻结公开 ABI、资源二进制格式或发布协议，不代表设备已能安装外部主题。不修改固件运行时、SDK、APP、模拟器或其他六仓库。P1.3.3.0f 的限定兼容范围已通过，遗留 WAMR 警告和单次串口传输超时继续保留为独立问题。

### 15.1 基线与源码审计

建分支基点为 PrismOS [95d3199](https://github.com/a505283042/PrismOS/commit/95d3199edc7b21ffc831ee9081162ddd40fa428d)（0f 已合并 main；主机与工作区/包 CI 均 success）。下表路径均相对于对应仓库，按固定 SHA 读取；不是与上游动态同步的设计。实际设备使用 S31 RISC-V、460×460 CO5300，运行既有 ABI 4.5 固件；不把本机测试包的源码哈希当作已烧录固件镜像哈希。

| 仓库 | 源码/契约基线 |
| --- | --- |
| PrismOS | `95d3199edc7b21ffc831ee9081162ddd40fa428d` |
| prism-sdk | `7cccd186b7ee0f3ee6c201c6414ae43af8fcf39d` |
| prism-apps | `7fc9feffc3d0c746a82bfc8e745739ab5d07e548` |
| prism-sim | `13ecc6e831a83cd01f0c409c6c9feffe079421ea` |
| prism-themes | `53a4ad5da44d1ddb8a57bc0320710a1af0c178fa` |
| prism-fonts | `7c9923eb3312781c97743119c202e2ffbad334ae` |
| prism-releases | `9508edf78716ac37e3f534e2b8f1a8f32a17b926` |

| 审计位置（链接见固定基线） | 实际实现 | 对新架构的限制 |
| --- | --- | --- |
| PrismOS `systems/zephyr/ui/launcher/ui_theme.h`、`ui_shell.c` | 原生 C 函数指针主题结构；静态 `themes[]` 仅 FLUX、Probe，原子 pending index；保存 `prism.ui/theme` 稳定 ID（恢复缓冲为 32 字节）。切换前 drain，旧 hide、新 init/show、首帧 drain、再 KV；失败回滚或 FLUX；显示故障锁止至重启 | 外部数据不能直接写入 native 函数指针；新增宿主 adapter 由 UI owner 调用。目录注册需用稳定 ID/版本/代际，不能将旧索引跨动态目录更新使用；扩展 ID 长度前须评估原 KV 兼容 |
| 同目录 `ui_shell_lifecycle.c`、ESPIDF `components/aster_ui/ui.c` | 现有统一清屏/输入释放、qpanel、手势、音效资源清理；`aster_idf_ui_before_app` 设置 app_active 并 hide，`after_app` 请求重新显示；UI、安装进度与 APP worker 共用所有权 | 主题不能新增独立 UI task、LVGL 实例或显示所有者；前台 APP 下不做主题切换；保留系统接管退出、恢复和快捷面板 |
| ESPIDF `components/aster_runtime/runtime.c`（54–185、301–322、401–550、571–735） | `active_instance`、exit/stop/pause、callback deadline、fps、image budget 单例；每次 run 调用 WAMR full_init、注册 native、load、instantiate_ex、create_exec_env，运行后 destroy_exec_env/deinstantiate/unload/runtime_destroy；init/event 必需，其他生命周期可选；运行时 AOT profile 要可中断 | 现有 runner 不是常驻多 VM 管理器，无法让桌面 AOT、APP Core AOT、View AOT 同时独立运行而保持当前生命周期。模块实例各有线性内存，不能传 native 指针或 guest offset 给另一模块 |
| 同目录 `files.c`、`apps.c`、`graphics.c` | 文件权限 `app_id`、`permissions`、8 文件/4 目录句柄为静态上下文；guest ranges 校验、assets 只读；appmgr start 受权限限制并请求退出当前 APP 交接；surface/frame/触摸队列与 gfx 清理为共享状态，cleanup 释放当前实例拥有资源 | 外部 View 不能继承 APP 或系统的原始文件权限、调用卸载/安装/启动任意 APP 或自行抢 Surface；当前全局状态不可无条件共享多实例。新资源由专用只读 resolver 暴露 |
| `contract/include/aster/app.h`、`surface.h`、`gfx.h`、`player.h` | 既有生命周期、Surface/GE、可选系统 media session（退出 APP 后存活）；Surface buffer ptr 只对该 APP 线性内存有效；panel-canvas 与 SCALE_FIT 是有条件能力 | 首版复用既有宿主渲染、系统音频和 APP 图形路径，不改现有 ABI 4.5 的结构/导入；主题不能成为新的解码/播放服务 |
| `systems/zephyr/services/aster_pkg.c`、`common/package/aster_pkg_format.h`、`contract/package-format.json` | ASTP v1（64/72 字节头、WASM/AOT/assets、flag signed=1/assets=4）。APP 运行时安装拒绝 busy，写 inactive .v0/.v1、校验 manifest CRC、新 .activeN 序列提交记录，保留 base 用户数据 | 资源包不是 APP；不可把主题当可运行 ASTP 安装进 APP registry。借鉴版本目录、校验与提交记录，但另设资源登记；不要假定 FAT 上 rename 天生掉电原子 |
| prism-sdk `tools/aster.py`、现有 build/verify、公开头文件 | SDK 是 APP 编译/验证及部署入口 | 后续扩展独立资源 validate/pack/verify 链路；PrismOS 先决定契约、SDK 按固定版本导入，不修改旧 ASTP 解析语义 |
| prism-apps `HiFiPlayer/app.toml`、`src/main.c`、`music_catalog.c`/`music_browser.c`/`music_groups.c`/`lrc.c`/`paper.c` 等 | alpha.12、4 MiB initial / 5 MiB max 线性内存，1 MiB heap；main 中同时持有 Surface/GE、player snapshot、目录、歌词动画、交互状态，`player_command` 走 `aster_player_control`，`play_index` 封装曲库有效性判断；已拆文件但尚未完成 Core/View 契约 | v0.1 不重构 HiFi；P1.5 须渐进提取业务状态与动作，由默认 View 先验证；L3 只能访问 Core 快照和有限动作，保持系统原有单一播放器 |
| prism-sim `desktop/native/CMakeLists.txt`、`desktop/build_native.py`、`desktop/main.py`、`src/host.js` | Qt 管理原生 Shell 子进程和 WASM bridge，native 编译直接包含 PrismOS Shell/FLUX/Probe；Node Host 通过 WebAssembly.Instance 运行 APP；Windows 与设备可共享 C parser/宿主布局实现，但 Node WASM 非 S31 AOT | 优先在 native Shell 上验证外部桌面，再在 Node Host 验证 Prism UI 解析及装配。应显式绑定候选固件 SHA；发现 raw CMake 默认路径仍可回退同级 aster-firmware，而 build_native.py 显式传选定固件，P1.4.1 核对直接 CMake 路径，不在本设计提交改变它 |
| themes/fonts/releases README（0d） | 资源、字体、发布职责脚手架；无安装运行时、正式签名或生产发布 | 只定义起始约束，后续按验证结果再更新各仓库，不虚报可安装资源 |

### 15.2 执行模型决策：首版使用受限资源布局，不直接增加 AOT 实例

| 方案 | 是否能改变布局/动画 | 兼容/资源代价 | 决策 |
| --- | --- | --- | --- |
| 编译期绑定 native C/APP 逻辑 | 是，需要重新编译固件/APP | 最接近 FLUX 和当前 APP，但新主题必须部分重刷或重装，不满足独立安装最终目标 | 仅保留内置 FLUX、默认 View、诊断 adapter 与对照基线 |
| **受限声明式布局 + 宿主 C adapter / APP 内 SDK 组件** | 是：位置、尺寸、层级、图标、状态、列表、预设导航、有限动画与明确动作。不能执行任意逻辑 | 不需要桌面 VM；普通 APP 可保留现有布局；L3 解释器可在现有 APP 实例内共享 Core 访问接口；需验证 parser、renderer、资源读和安全限额 | **优先验证；P1.4.1 首选** |
| 独立受控 WASM/AOT View | 理论上可实现更复杂自定义动画和交互 | 当前 ESP runner、权限与图形全局状态不支持并发隔离；另需内存、生命周期、native 边界、看门狗、可中断 profile 与认证审计 | 暂不承诺。仅在声明式能力不足且多实例实验通过后另立任务；不得加载任意原生机器码 |

原则：不把任意代码放入主题包首版，不引入 Lua/JS/HTML 等通用解释器，不把主题绘制变成第二套 APP 运行时。声明式不是“只能换颜色”：可提供完整不同桌面布局，L3 能提供完全不同的播放页面结构、导航和有界状态动画；不受支持的复杂效果由宿主/SDK 经版本化新增组件扩展，或留给默认 View。方案为设计候选，下一阶段通过最小实现测出失败边界后再定稿。

### 15.3 系统拓扑与所有权

```text
              设备系统服务（音频、曲库接口、存储、输入、设备状态）
                                    ^
                            现有 ABI 4.5
                                    |
         系统 Shell / 单一 UI owner + 现有 APP worker（时序互斥）
          |                |                 |
   原生 FLUX 保底      外部桌面 Adapter      APP 运行（一份 guest）
   快捷面板/安全退出     宿主 LVGL           APP Core + 默认 View
                        ↓                    + SDK 组件 / L3 layout reader
              只读 Theme Resolver      只读 L1/L2/L3 资源快照
                        |                    |
                      版本资源 registry （不直接控制系统服务）
```

- 桌面：新 adapter 是固件内已编译的 `aster_ui_theme_t` 实现候选，外部数据仅提供布局和样式，永远不含函数指针。优先宿主 LVGL + 已有 Shell API。UI owner 消费有界输入/事件，并映射到宿主允许的系统动作；启动 APP 仍走现有 launch callback / app manager。桌面 hide 后销毁节点、定时器及资源租约，保留轻量主题 ID/偏好/描述；APP 停止后按 ID 重新解析可用版本、重建桌面。
- 普通 APP：保留原来的一份 guest、Surface/GE、布局和业务回调；后续 SDK 提供语义组件薄层，按会话获取只读主题快照、解析资源并使用已有 GE/绘制接口。不得在 guest 中创建宿主 LVGL 对象或把它的指针跨 VM 传递；通用组件优先使用 host/guest 共用的样式描述与两条现有渲染后端。后端一致性通过语义状态/布局断言及截图测试，不承诺跨后端像素完全相同。
- L3：首选将受限布局解释器/组件链接在 APP 内部（不是第二份 guest），从只读 View 包获取数据；由 APP Core 显式注册可展示的状态、动作和受限资源查询，布局只消费接口，不可执行 APP 内任意函数、导入 native 或重建播放器。默认 View 永远在 APP 安装包内；未适配 APP 不调用新接口。
- 公共系统覆盖层（返回键/快捷面板/电源/退出确认/首次设置）继续由 Shell 控制且可优先消费触点；主题仅允许经校验的 palette/组件样式，不得画一个仿系统错误/权限确认来接管真正动作或隐藏救援入口。
- 字体角色由系统/APP 现有路径及独立资源解析提供。用户选定字体/提示音优先于主题推荐；HiFi ALV1 不进入普通 .ast 或所有主题资源。保留系统 cpfont、ALV1 原读路径及缺字/缺包默认回退；独立字体包 P2、提示音 P3 再定义。

### 15.4 Theme 核心 + L1/L2/L3：明确什么可独立更新

| 分包 | 必需 | 匹配键/职责 | 独立更新后 |
| --- | --- | --- | --- |
| Theme core | 是 | Theme ID、版本、Theme API、板型/尺寸/能力，桌面布局、完整 L1 视觉契约 | 整套主题无须重装已接入 APP；切换经 Shell 安全点 |
| L1（随 core） | 是 | Component API、稳定语义 ID，如 `button.primary`、`icon.play`、`surface.card`、`text.title` | 颜色、形状、切片、字体角色、图标和状态样式改变；普通 APP 页面位置及业务保持 |
| L2 override | 否 | Theme ID + APP ID + Component API + 兼容 APP/Theme 版本；仅覆盖白名单资源 | 只改变声明的图标、插图、背景、局部样式，不修改按钮动作/布局/权限 |
| L3 view | 否 | Theme ID + APP ID + 明确 View contract ID/版本 + 兼容 APP/Theme 版本 + Component API + 设备能力 | 更换完整布局、受限导航和动画；同一个 Core 与默认 View 保留，不复制曲库/歌词解析/播放逻辑 |
| Font / Sound | 否 | 各自资源 ID + 版本 + 格式；Theme 仅声明可选推荐角色 ID | 用户独立安装、选用、升级，各角色失败回默认；禁止重复打进 APP/每套主题 |

解析规则（首版 APP 会话固定快照，无运行中热切换）：
1. 启动桌面：校验 active Theme core 和缓存引用；缺卡、无版本、错误 API/能力、布局解析/首帧失败时走上一可用版本或 FLUX。FLUX 与救援入口不依赖外部卡/服务器。
2. APP 启动：检查 APP 是否声明并实现 Prism UI / View 契约。没有声明/适配则完全走旧 APP；不为它强行套用主题。
3. 有适配时选兼容 L3，创建失败在 UI 安全点销毁部分 View，回 APP 默认 View（仍可用 L1/L2）。不重启或重建音频服务；若 Core 本身 trap 按原 runtime 退出，不假称 View 回退能修复 Core 错误。
4. 单资源查找：L2 → L1 → APP/系统默认值；字体/提示音先用户选择再主题推荐。L2/L3 缺失/不兼容不影响 Theme core/其他 APP；校验失败不允许混用不同 generation 的资源。
5. 无网络时使用完整已验证本地版本。首次下载安装 Theme core（带完整 L1），按已安装且宣告适配的 APP 选取 L2/L3；不强制下载所有 APP 的 View。未来服务器索引由 P4 完成，P1.4 只验证本地 TF 卡/虚拟 SD。

### 15.5 候选契约与组件语义

这里的 API 名称、参数、数值均为 v0.1 草图，**不是已经导出的 SDK 函数或承诺的正式 ABI**。独立版本轴：现有 Aster ABI 4.5.0；Theme API；Component API；每个 APP 自己的 View contract ID + major/minor；资源 schema；包格式版本。大版本不兼容则拒绝，支持的次版本才可按 size/version 进行有界扩展；前后兼容语义由测试冻结，不只比较数字。新增导入必须经过固件 exporter、SDK importer、模拟器契约和能力检查。WASM 静态导入即使运行时分支不调用也可能在旧固件实例化失败，因此需保留原始 .ast 构建，或使用明确的新最低 ABI/目标能力发布兼容变体；不把“运行时 if 检查”误当旧固件导入兼容。

**Theme adapter 生命周期（宿主内部）**
- register/resolve(id, version, display_caps) → verified descriptor；固定已验证 generation，校验资源上限与状态机。
- preflight：文件/清单/签名策略、布局语法、组件语义、适配屏幕、可用内存；不提前创建另一全屏 UI。
- prepare/show/hide/tick → 复用 `aster_ui_theme_t` 原生回调，外部文件只描述数据，adapter 负责请求帧、排入动作和错误上报；hide 可清理部分初始化且幂等。
- snapshot：palette、font role、部件默认样式及图标 ID，提供宿主控制的版本/代际，用于 APP session，不能保存 native 对象地址。
- 系统动作首批候选：`desktop.page`、`app.catalog`（只读分页）、`app.launch`（仅已登记 APP 的稳定 ID，由宿主校验并排队）、`settings.open`（固定白名单）、`system.home`。不提供任意 shell、URL、路径、权限提升、电源关机或 APP 安装/卸载的自由命令；系统敏感动作仍走原系统入口。

**Prism UI 组件 API（候选 SDK 薄层）**
- 逻辑对象由 APP 布局持有：语义角色、rect/布局约束、状态（normal/pressed/disabled/selected/focused/progress）、文本/数值/图标 ID、触摸语义动作。主题只提供 style token，不改变业务 action 与内容；组件主题量子化为有限参数、九宫格/切片、固定预设状态过渡。
- 第一批语义：`surface.background/card`、`button.primary/secondary`、`icon.play/pause/next/previous`、`text.title/body/caption/value`、`list.item`、`navigation.tab`、`slider.progress/volume`、`toggle.default`、`dialog.confirm`、`progress.loading`。按可访问性/禁用状态保持可辨识，默认实例必须可用。普通 APP 不需要为了这些角色实现 L3。
- 候选调用边界（非实际导出）：`ui_theme_snapshot(out,size,version)` 获取本次会话小快照；`ui_style_get(role,state,out,size)` 返回有界结构/默认值；`ui_asset_open(role,slot,handle)`、`ui_asset_read(handle,dst,count)`、`ui_asset_close(handle)`。宿主授权实际 caller APP ID 与 pinned theme generation，不接收未经验证的任意文件路径/APP ID；返回错误用现有 ASTER_E* 风格，资源不存在可回退，过期句柄失败。用户字体独立 resolver 不经 APP 任意路径提升。若新增导入不合适，P1.4/P1.5 将先验证宿主只读、有界的现有存储适配方式，不能跳过权限隔离。
- 资源 ID、文本和布局参数全部按长度校验、整数溢出防护、UTF-8 校验；宿主/guest 只复制有界值或经过 owner+generation 标记的 opaque handle；不直接返回 LVGL 指针、文件指针、guest offset 给另一个 guest。所有资源引用在 View detach/APP exit/卸载后按租约释放（原生对象只能在 owner 安全点释放）。

**L3 APP View 接口（候选；以 HiFi 第一个案例）**
- Core 唯一掌握真实播放状态、曲库、选中曲目、歌词源、搜索/分组、队列、进度、音频输出、持久化。系统 `aster_player_get_info/control` 仍为播放权威；Core 发出请求后以系统反馈刷新，View 不乐观改成虚假播放状态。
- Core 公开拥有型、版本化快照，例如 contract=`prism.hifi.view` 1.x；header {size, version, generation, changed_mask, capabilities}，正文包括 track_id/title/artist/album、position_ms/duration_ms/rate/bits、player_state、can_seek/can_next、cover_token、lyrics_generation、queue_mode、output_mode、spectrum 的有限采样。版本化字段可用次版本扩展；时间用 ms，文本 UTF-8 有界，状态枚举有 unknown，错误与禁用状态可见。
- 歌曲列表分页 query(view_generation, cursor/index, limit)；返回最多 16/32 行（待测），由 Core 执行筛选/排序；item 用稳定 track_id + catalog_generation 而不是 UI 行号；过期列表操作拒绝并刷新。歌词按需查当前/邻近有限行，封面用 Core 发布的受限 token 解析为数据/图形资源，不给 View 整份 FLAC 或 SD 路径；频谱只传已有 bin/采样，View 禁止再做独立解码。
- action {contract/version, view_generation, action_id, request_id, bounded args} 如 toggle_playback, next, previous, seek_ms, select_track(id,generation), set_queue_mode(mode), show_page；由 Core 校验状态、能力与范围，排到原 guest 事件安全点，返回 result、request_id，并在新快照中确认。滑条 drag 只更新 View 预览，release 合并/限速一次 seek；按钮 down/up 序列由组件处理，拒绝重复或过期事件。无任意函数调用、脚本 eval、任意文件或网络 API。动画仅在 View 层变化，不增加 Core 解码器负担。
- View 生命周期（同 APP 实例）resolve → validate → init/layout → input/update/render → suspend/resume → detach；失败时 abort 未提交的绘制，释放 View 对象/资源/订阅，回默认 View，保留 Core 会话及用户存档。禁止跨 theme/app version 的 callback/handle 泄漏。Core trap/APP 退出仍调用原 runtime cleanup；扩展 View 不能劫持 app_exit。
- 若未来确有必要独立 AOT，另行证明模块实例 per-context 文件/权限/图形/定时器/stop/watchdog、loader 共享生命周期、严格 imports AOT profile、资源配额、无跨 VM 指针、所有动作排队及回退。未证明三项（独立实例+权限隔离、内存/时序、trap 后回退），不得启用。S31 与 Node 模拟器需分别验证，不从 Node 双 WebAssembly 实例推断 WAMR 支持。

### 15.6 资源清单、布局与安装目录（候选数据规范）

源树沿用 prism-themes 现有规划，示例（ID 仅用于 POC，不是发布主题）：

```text
themes/prism.preview/
  theme.json
  desktop/layout.json
  ui/palette.json
  ui/metrics.json
  ui/icons/
  app-overrides/aster.hifi/override.json   # 可选 L2
  views/aster.hifi/view.json               # 可选 L3
  views/aster.hifi/layout.json
  preview/
  LICENSES/                               # 素材来源和许可证
```

候选 Theme core 清单示例（逻辑 JSON、不是生产包 schema）：

```json
{
  "schema": 1,
  "kind": "theme",
  "id": "prism.preview",
  "version": "0.1.0",
  "compat": {
    "theme_api": 1,
    "component_api": 1,
    "board": ["fakepod-s31"],
    "display": {"width": 460, "height": 460},
    "requires": ["display", "touch"],
    "runtime": "declarative"
  },
  "desktop": "desktop/layout.json",
  "l1": {"palette": "ui/palette.json", "metrics": "ui/metrics.json"},
  "optional": {"overrides": [], "views": [], "font_roles": {}, "sounds": {}}
}
```

正式包需要独立不可变资源清单（relative path、type、byte size、SHA-256）、总包大小、清单摘要、来源/许可，及签名/可信 key ID 与版本匹配信息（本例不伪造哈希/签名）。core 分包只引用可选 font ID/role 等；L2/L3 各自身份与依赖 Theme ID + Theme compatible range + APP ID + APP range + Component API + [L3] View contract ID/major/minor；按固定清单依赖校验，不按显示名称匹配。不使用 ASTP app 包 magic/registry 存资源；未来决定正式 magic/扩展名/二进制载体、版本与验签格式；P1.4.1 可用严格验证的本地测试目录，不作为生产安装机制。

候选布局示例（与上述候选 manifest 配合，单页最小 POC；字段/组件上限待实测）：

```json
{
  "schema": 1,
  "page": "home",
  "layout": {
    "type": "column",
    "role": "surface.background",
    "children": [
      {"type": "text", "role": "text.title", "bind": "system.clock"},
      {"type": "list", "role": "list.item", "bind": "desktop.apps",
       "item_action": "app.launch"},
      {"type": "button", "role": "button.secondary",
       "label": "设置", "action": "settings.open"}
    ]
  }
}
```

- 布局仅有已知组件/容器、rect/栅格/row/column、受限状态绑定、白名单动作、固定动画（opacity/translate/scale 的预设 easing/时长/范围）及有限列表模板；无通用表达式/脚本、无递归引入、无任意外部链接、无加载二进制可执行内容。桌面 bind 由宿主提供时间、状态或分页 APP ID；L3 bind 只由对应 Core 提供。未知必需组件/动作拒绝；可选资源/装饰允许明确降级。适配不是简单拉伸 460×460，后续 board 按 capabilities/viewport 合法重新布局；未适配则退 FLUX/默认 View。
- 启动 POC 限 S31 460×460。候选初始护栏（不是冻结的产品规格）：manifest ≤32 KiB，单 layout ≤64 KiB，最多 8 页、总 256 node/活动页最多 128，嵌套深度 ≤8，单列表活动窗口 ≤16（Core 页上限 ≤32），每事件队列 ≤32（满则合并可合并状态或拒绝新请求），单包文件数 ≤128。Theme core 存储预估上限 8 MiB，L2/L3 各 ≤4 MiB，单个解码像素不超过已批准 viewport/资源上限；即使压缩文件很小也验证解码后的乘法/长度。未验证宽高、整数范围、未知类型、超限时在分配前拒绝；播放期间读/解码按帧/时间片，不能每帧打开 SD 文件或持续阻塞 UI owner。
- 建议设备安装命名空间（物理 SD 上的逻辑路径，与现有 FAT 挂载大小写映射由 port 处理）：`/sd/aster/themes/<theme-id>/.v0`、`.v1`、`.active0/.active1`；L2 和 L3 有独立 key/slot（`/sd/aster/theme-overrides/<theme-id>/<app-id>/...`、`/sd/aster/views/<theme-id>/<app-id>/...`），不直接覆盖 APP 的 `/assets` 或存档。字体现有 `/sd/aster/fonts` 与 `/sd/aster/shared/hifi/fonts` 不改。Windows 虚拟 SD 映射到 profile state 的 shared/sd；保持首启文件及虚拟曲库独立。
- ID 先限制 ASCII 字母数字、下划线、短横/点且不允许首点、连续 '..'，Theme ID 暂限 31 个字节以兼容现有 KV；禁止绝对路径、盘符、反斜杠、空段/..、NUL/控制字、多重编码绕过、FAT 大小写冲突、重复条目、超深目录、符号链接/重解析点、未列清单的文件及超限压缩。所有读取由只读根与归一化路径解析，校验版本内容摘要及引用。APP 私有数据不迁移、不删除，禁止 Theme/L2/L3 读写不属于其角色的数据。

### 15.7 安装、激活与错误恢复事务

安装/激活分开：即使包已验证和登记也不会自动激活。包安装期间保持现有 active 版本；优先禁止前台 APP、USB MSC 活跃/SD 未挂载、资源引用或显示 busy 时写覆盖。不能单靠“文件存在”或文件 CRC 当作来源可信；本地仅开发诊断显式允许无签名的非执行测试目录（生产构建默认拒绝未知来源）；正式分发需受信验证、哈希与签名，P4 前禁用自动发布/下载；无签名测试不得被标为生产可信。完整包验证需包含内容和 manifest，防止替换/TOCTOU，运行时不读取未经登记文件。

- staging：检查空间、manifest/文件清单、路径、数量、大小、哈希、能力/接口；写入 inactive slot、关闭/sync 并回读校验，最后发布带 sequence+manifest digest/CRC 的提交记录。FAT 不假定单次 rename 掉电安全；启动扫描只选完整记录，忽略 staging/installing、坏记录与掉电残留。保留上一可用 slot，引用未释放不得覆盖或卸载；所有切换/安装从 UI/App owner 所协调的安全点进入。
- activate：先 preflight（只读/轻量 metadata），检查 touch 全释放、无前台 APP/快捷面板/连接/退出确认/电源与 LCD 故障。记录 activation-pending ID/version（与已提交偏好分开），drain 前一帧 → hide 旧主题并释放对象/租约 → 装载新活动页 → 首帧并 drain → 保存 `prism.ui/theme` 稳定 ID/候选版本记录 → 清 pending（KV 失败按原行为暂时生效并告知；重启从最后有效记录恢复）。不提前把 active KV 指向未成功首帧的数据；无故障时也不得持有两套全屏 UI。
- 启动默认先显示 FLUX；确认存储/布局完整后再恢复。pending 表示意外中断时优先 FLUX 或上一 verified version，限制重试次数，保留用户手动恢复入口；防止损坏包使设备反复崩溃。无卡/资源读取失败时 L2/L3 局部回退，活动桌面回到 FLUX，在安全点清除引用。
- mount/parse 或预算失败：销毁部分创建资源（幂等、逆序），旧主题重建或 FLUX。若显示 drain 失败、DMA 可能仍引用旧缓冲，必须遵循现有 Shell 锁止切换并提示安全重启，不强行释放在途资源或冒充已完成回退。卸载活动主题时先切 FLUX 成功，再释放/删除；不能格式化 TF 卡、删除曲库/字体或修改现有首启资源。

### 15.8 S31 资源预算、性能与诊断 gate

基线来自 0f：460×460 RGB565 每整屏 423200 B；GFX 事务 copy_peak=137216 B、logical_peak=1120832 B，1000 次事务零错误，34.055s（不是屏幕 FPS）。Surface 40 次 UI-owner before/after PSRAM free 均为 14613336 B、largest 14417920 B，内部 free 132571→132463 B，largest 43008→52224 B；HiFi 线性内存上限实际 manifest 5 MiB。以上是当次实测，不是所有设备永远可用预算。

首版目标/实验护栏：
- 一份 UI owner，零新增常驻全屏缓冲/任务/第二 LVGL/第二 AOT；现有屏幕及 Surface 由当前 owner 控制。非活动主题无 LVGL 节点/动画/解码缓存。只加载活动页面资源，预渲染昂贵阴影/纹理，有限分辨率，复用 PPA/DMA2D、16-row LCD pipe、原有显示路径；不可遮蔽系统返回层。
- POC 桌面新增 metadata/layout/对象 PSRAM 目标 ≤256 KiB，活动解码/资产缓存额外预算 ≤512 KiB（含临时内存，合计增量目标 ≤768 KiB 且不含既有 FLUX/LVGL 准确重用部分），用实测与 owner 诊断确认。首次 preflight 同时保留旧 metadata 也计入峰值；配额不足则缩小资源/组件并安全回退。内部稳定占用增量目标 ≤8 KiB，记录 largest/min/blocks，禁止新增 DMA SRAM 或 stack 使现有 LCD/音频路径恶化，不能从 16 MB 硬件标称值推断可用空间。
- HiFi 保持现有 APP linear memory ceiling 及系统 media service；L1 样式读取/资源处理有界，L3 必须先测 Core 默认 View 内存/冷启动/播放时延基线，不能简单将主题预算与 5 MiB guest 最大值相加承诺满足。L3 若超限回默认 View，不更改本阶段已验收的 ABI/栈/内存参数。
- UI update 使用 dirty 标记与现有帧调度。POC 初始目标：简单桌面交互截图/事件可达，P95 输入处理与首帧时延在相同刷新模式、相同资源情况下对比 FLUX/简单基线，报告增量和最长阻塞，不虚构 60 FPS。记录 cold/warm mount、PSRAM peak、internal largest/min/blocks、对象/定时器数量、frame/drain 错误、自动回退原因；在播放同时切换的听感/underrun/音频状态与未切换基线对照，不将未记录的零断音写作通过。
- 稳态内存以 FLUX→外部→FLUX 的回到同一页、相同音频/网络条件的 UI-owner 快照比较，预热后执行 10/100 次（5/50 往返）与 40 次 APP/View 生命周期，随循环采样并核对资源句柄/对象/定时器回到基线；不得出现单调泄漏趋势或新的异常重启，真实阈值按实测波动评审，不把某次 +/− 小值视为绝对零泄漏。

### 15.9 实施边界与验证矩阵

先做技术验证，不先实现生产主题商城或完整 HiFi 重构。所有实验以新分支和固定 SHA，避免改动 main 已验证的运行时或依赖锁；需新增固件源码时在实验分支更新精确 source lock 及 CI gate，不为了通过而放开所有文件。Windows simulator 先使用独立虚拟 SD state，真实原有曲库/字体不被覆盖；S31 只在用户确认固件/备份和烧录范围后执行。

| 阶段 | 最小产物 / 通过条件 | 依赖及证据 |
| --- | --- | --- |
| **P1.3.3 设计评审** | 当前 v0.1、源审计、模型决策、版本/权限/缓存/失败契约；明确独立 AOT 不为首版前提。确认用户希望的主题可表达布局/交互，记录未决项 | 本章设计证据，不声称运行验收；补 P1.3.2 主题重启恢复/后台音乐与 APP 返回专项，0f 用户确认不替代专项量化 |
| **P1.4.1a 共享 parser/adapter PoC（下一步）** | 新 host 测试夹具：本地最小 core 目录；严格受限布局/语义动作。只生成一页文本、可滑动 APP 列表、设置与返回入口，基础 L1 角色可读；原生 FLUX+Probe 行为不变；异常数据拒绝/无文件回退 | PrismOS 主机 C 单测（路径、重复键/未知版本、UTF-8、长度、溢出、树深/节点/图像上限、销毁失败）；锁定共享 C 实现。此步不引入 WAMR 新 runtime、SDK 导入或资源发布 |
| **P1.4.1b Windows 原生 Shell PoC** | Qt 工具栏/系统主题选择经现有 owner；显式指向候选 PrismOS checkout，460×460 独立 SD；实际点击 APP、回桌面、进入设置、系统返回、切换、异常/缺卡回退；截图/事件回放/重启/资源计数 | prism-sim native CMake、desktop bridge、必要适配；先核对 raw CMake 遗留默认 fallback，确保源码固定。旧 Node WASM Hello/2048/IMU/HiFi 不变。主机布局验证不替代真机 |
| **P1.4.1c S31 最小外部桌面实机** | board/API/预算检查，校验 local test core；10/100 切换、APP 启停、触摸/显示 drain 错误故障注入、卡移除/冷启动/回退、后台音乐。保留 FLUX，不改系统 media/首启；如不达标暂停正式包实现 | 候选固件 host CI + S31 build；经用户同意后烧录测试、串口及 UI-owner 快照；报告真实帧/延迟/内存/听感。P4/S3 未测不写 PASS |
| P1.4.2–4.3 | 资源 registry/本地包、版本/安装/卸载/恢复，五时段手绘动态桌面、天气与完整 L1 独立主题（第 18 章） | 先收口 P1.4.1，再 Windows-first、S31 实测；通过资源与回归 gate 后冻结文件格式/版本政策 |
| P1.4.4–4.5 | Prism SDK 语义组件、只读资源机制、两类普通 APP 各接入一次；Theme A/B 换肤不改 APP 布局/业务/包；缺 L2→L1，缺 L1 fallback | 更新契约 exporter/importer、SDK + sim 精确绑定，运行既有 ABI4.5/10 包回归；新增 API 对旧 APP 与旧固件的发布变体验证 |
| P1.5.1–5.4 | HiFi Core/default View 等价，再版本化数据/动作、L3 resolver 和完整差异布局；缺/失效 View 回默认，曲库、歌词、后台音乐保持正常 | 单独 alpha.12 对照 AOT/WASM，MP3/96kHz FLAC、歌词/字体、seek、封面、IMU、列表、后台/返回、40 生命周期；若声明式不能满足需求才立独立 AOT 隔离实验 |
| P2/P3/P4 | 独立字体/提示音，NAS 资源服务、签名/索引/版本及按需分包下载 | 仅后续阶段；保留旧生产下载源与首启，未启用自动发布 |

未决项评审清单：
1. P1.4.1 验证与宿主 LVGL 最合适的最小组件/布局语法后，才冻结 Theme API 和资源包二进制协议；当前 JSON 示例不用于生成生产包。
2. APP 侧可用既有 GFX/Surface 作 SDK 组件后端，资源 resolver 最小导入/兼容变体由 P1.4.4 技术验证决定；不将所有 APP 改为声明式，不在本阶段冻结 C 函数名/结构大小。
3. L3 进一步的效果（歌词动态滚动、封面变换、频谱组合）是否可被声明式预设表达，由 P1.5 的实测和实际 UI 需求决定；功能不足时讨论新增受控组件或独立 AOT，不直接启用执行任意代码。
4. 资源安装路径、配额、ID 长度、完整性信任与失败记录均为候选，须有故障注入和数据回退证据；发布信任根、正式压缩容器及签名留至 P4。
5. 本阶段只新增本开发计划章，符合 0e 精确源锁中的既有元数据白名单。未新增公开契约、代码、字体文件、主题素材或固件镜像，未安装/烧录真实设备。

**当前结论：P1.3.3 候选架构草案可供评审，非最终 ABI 冻结；下一次实施为 P1.4.1a 的最小共享 parser、受限外部桌面 adapter 和故障测试。** 核心选择是将普通 APP 的 L1/L2 与高级 View 的 L3 差异保留，用实际 S31 单所有者架构决定执行实现，而非为每个主题/APP 常驻一个 VM。

## 16. P1.4.1a 外部桌面最小预览（Windows-first）

- 源码候选：PrismOS `c590f0ee4f226a25a2aa19b758d04db6e88b5445`，prism-sim `dc925060c290221d3880ce5331d49b22d2fc4fa9`（同名分支 `work/p1-4-1a-external-desktop-poc`）。原 ABI 4.5.0 及其他五仓锁保持不变；保持 0e 锁格式的 milestone 标识，不放宽严格校验。
- 共享 C 解析器读取固定 `/SD:/aster/themes/prism.preview/desktop/layout.json`，schema 1、最大 4096 字节、受限组件/颜色/动作、严格 UTF-8、未知/重复字段拒绝、解析失败输出不变。最小预览只支持 460×460，时钟、可分页 APP 列表、返回 FLUX、可选标题。字体继续使用系统字体，APP 安装包不变。文件缺失/非法则回 FLUX。
- 适配器只在原生模拟器显式编译 `--external-theme-poc` 后可用；启动时 `--theme-poc` 选主题。使用 LVGL 单 owner、既有应用注册和启动/返回，未接入 WAMR 新 runtime、任意脚本、资源安装/签名/商城或真机固件。隔离 SD state 中编辑 JSON 后重启或重新挂载即可验证布局变化。
- 隔离 Linux 工作区共享 parser 5 组测试通过，原有 host Shell 单测通过；Windows 本地操作、实际 WASM APP 交互、字体和时钟视觉、故障回退及重启均待验收。原生 core CI 增加真实 LVGL 文件布局及点击/交接/回退测试；另增 Qt 空虚拟 SD（本地字体，无需商城）安装 2048、主题点击启动实际 WASM 并返回原桌面测试；CI 结果独立于 Windows 本机与 S31 真机验收。
- P1.4.1a 验收后进入 P1.4.1b 补足 Windows 生命周期、设置及资源指标；再 P1.4.1c 验证 S31（暂不烧录）。

### 16.1 自动化验收（2026-12-20，北京时间）

候选锁提交 `5e4db6ea69c15b21adeb44e5fa7d899ea9b24f97`，模拟器 `dc925060c290221d3880ce5331d49b22d2fc4fa9`：四个工作流均成功。

- [固件契约与宿主运行时](https://github.com/a505283042/PrismOS/actions/runs/50522645642)；[精确工作区契约](https://github.com/a505283042/PrismOS/actions/runs/50522645647)。
- [模拟器与 SDK](https://github.com/a505283042/prism-sim/actions/runs/50522616447)；[原生 LVGL 与完整 Qt/2048、HiFiPlayer 回归](https://github.com/a505283042/prism-sim/actions/runs/50522616436)。原生测试通过文件布局/换色/顺序、触摸启动/返回、重启恢复、缺失/非法/符号链接拒绝与 FLUX 退回；Qt 在独立空虚拟 SD 中读取外部主题、安装 2048、点击启动真实 WASM、返回同一主题，截图与日志作为 CI artifact 保存。
- 结论：自动化 Linux host gate PASS；Windows 本机（MinGW/Qt）仍待用户验收，S31 真机未测试未烧录，不将本步骤视为正式主题包发布或 ABI 更改。主分支不改动。

## 17. P1.4.1c S31 外部桌面实验候选（2026-12-20）

### 17.1 模拟器基线

用户在 Windows PowerShell 中实测 `prism.ui.theme` 先返回 `flux`，以 `--theme-poc` 重启后返回 `prism.preview`；外部主题选取、持久化状态及切回 FLUX 的相关证据已提交。当前能够确认主题状态切换，时钟/APP 视觉与长循环 Windows 实测没有单独日志，完整 Qt/WASM 路径已由 16.1 CI 验证。继续 S31 实验，不将 Windows 主题状态当作 S31 验收。

### 17.2 S31 适配实现

- 独立分支 `work/p1-4-1c-s31-external-desktop`，固件源码 `7c9a1355116ceb35190ef13670cdfde638c690d1`，保持 prism-sim `dc925060c290221d3880ce5331d49b22d2fc4fa9` 与其余五仓 pin、ABI 4.5.0 不变。解析器与原生 LVGL adapter 文件逐字节沿用 P1.4.1a，默认固件不启用。
- S31 全系统 IDF 构建显式 `-DPRISM_EXTERNAL_THEME_POC=ON` 才将现有 parser/adapter 编入原 UI 组件；要求 fakepod-s31、ESP32-S31、460×460，拒绝独立 AOT 诊断；不改 LCD、媒体、USB、APP SDK、设备 ABI 或首次配置。现有同步 present 已完成源读，UI flush 错误通过现有 Shell 报告，失败时不强制清理仍被引用的资源。
- 同一物理布局路径，VFS 映射 /SD: 到 /SD。挂载失败回原有效主题，重启/回 APP 失败回 FLUX。尚无生产签名或热拔插恢复保证。
- 独立串口命令 `aster ui theme stress-external 10` / `100`，偶数切换次数而非往返次数，复用原 UI owner mailbox、低 heap/超时/故障退出、资源统计及持久化检查。原 `stress` 仍往返 Probe；trace 追加各阶段累计时间（含诊断开销）。
- 本地测试：共享 parser 5 组，实际 ESP-IDF VFS host 夹具 6 个情形，原 UI Shell 和实验第三主题、100 次切换及故障注入（真实 Shell + 假主题）通过；本机无 CMake，component CMake guard 测试由 CI 执行。物理 ESP-IDF 6.1 工具链仅在设备开发环境，板级 build/flash/显示/内存/后台音乐仍待实测，不宣称通过。

板级构建、备份和验收步骤见 [S31 外部桌面实验验收](../boards/fakepod_s31/EXTERNAL_DESKTOP_ACCEPTANCE.zh-CN.md)。先编译独立目录，取得用户确认后再烧录。主线不动，不进入正式主题包分发。

### 17.3 宿主 CI 验收（2026-12-20）

候选锁提交 `7a003bb92901544f2403363759ec43f2b5ddbb9f`：
- [Firmware contract and host runtime](https://github.com/a505283042/PrismOS/actions/runs/50527245925)：PASS，258 项测试（6 项按条件跳过）。S31 component CMake opt-in/board guard、真实 IDF VFS host、第三主题 Shell 回退与切换测试均通过。
- [Prism exact workspace contract](https://github.com/a505283042/PrismOS/actions/runs/50527245929)：PASS，依赖锁及既有 S31 AOT/WASM 包回归通过。
- **宿主 gate PASS；ESP-IDF S31 板级实际编译、刷机及设备验收未进行。** 下一步使用已验证的本机 6.1 工具链在隔离 build/fakepod-s31/external-theme 目录编译，确认后再安排烧录。

### 17.4 用户实机证据与后续门槛（2026-12-22 汇总）

- 用户在 ESP-IDF 6.1.0 下完成 S31 实际编译（镜像 `0x3292c0` B，最小 APP 分区 `0x600000` B，约 47% 剩余），烧录后观察到 `prism.preview` 挂载成功。连续 stress 100 次及补充 20 次均完成，累计 140 次切换、failures/rollbacks/remount_failures/kv_failures 均为 0；回到 FLUX 时 PSRAM free 13571840 B 不变，内部 free 有小幅波动，不据此宣称绝对无泄漏。
- HiFi 在 S31 AOT 启动、372 首曲库恢复、IMU、歌词及硬件 JPEG 封面有效；APP 在前台时主题请求返回 -5，退出后恢复桌面且可再次切换。用户日志显示重启后可恢复 `prism.preview`；改名再重启后回退 FLUX。该项是已有实机证据，不替代完整故障注入/播放听感/资源门槛。
- 设置入口补丁 `d50b41b18e28f098182f8d5860d424914feaf417` 使预览主题可进入共用系统设置（包括 USB 存储入口），仍需重新编译、烧录并验收设置/USB 退出与回桌面。该提交 [宿主固件 CI](https://github.com/a505283042/PrismOS/actions/runs/50619389174) PASS；[精确工作区契约](https://github.com/a505283042/PrismOS/actions/runs/50619389163) FAIL，原因是设置补丁涉及的源码/验收文档未与锁定源清单同步。后续先修复精确 source lock 并复跑，禁止以放宽校验替代修复；不把 17.3 旧锁的 CI PASS 延伸到最新补丁。P1.4.1 完整关闭条件仍以验收文档为准。

## 18. P1.4.2–P1.4.3 手绘童话动态桌面与天气主题（2026-12-22）

**方向已确认，当前为设计及开发路线，尚未实现。** 以用户提供的 FakePod 插画 `001.webp` 为母版：耳机女孩、小猫、浮空城堡、瀑布、树木、云朵和草地。保留构图与手绘纸质笔触，不使用海浪或潮汐画面，不移植 ShoreUI 的视觉素材。借鉴 [ShoreUI](https://github.com/a505283042/ShoreUI) 的程序化动态场景、定时刷新及局部更新思想；不直接移植其像素海岸渲染器，也不因此升级 PrismOS 的 LVGL 版本。暂称主题 `prism.storybook`（候选 ID，最终命名待确认）。

### 18.1 五时段与天气

五时段默认依据系统本地时间（可在模拟器手动预览，后续允许按季节/日出日落调整；以下时间为设计默认值而非最终配置）：

| 时段 | 默认时间 | 画面变化 |
| --- | --- | --- |
| 清晨 dawn | 05:00–08:00 | 淡金晨光、薄雾、柔和天空 |
| 上午 morning | 08:00–12:00 | 明亮蓝天、白云、绿树与花草 |
| 午后 afternoon | 12:00–17:00 | 阳光、清晰远景、云层缓慢移动 |
| 黄昏 dusk | 17:00–20:00 | 暖橙天空、城堡与树木晚霞 |
| 夜晚 night | 20:00–次日 05:00 | 深蓝天空、星月、城堡窗灯与萤火虫 |

同一场景的光照、天空及局部素材随时段切换，尽量使用短渐变或小区域过渡，不做整屏双图常驻交叉淡化。日期、时间、工作日、Wi-Fi、电池、耳机标识和分页点由 UI 动态绘制，母版背景须去除固定数字、文字及状态图标，不能直接把截图上的 20:36 当作壁纸时钟。

天气与时段正交：晴/多云/阴/雨/雪/雾作为独立天气覆盖层；可扩展风及雷雨效果（避免高频闪烁）。雨滴、雪花、云雾及积雪等改变局部气氛，不制作 5×N 套完整背景，也不每帧重绘完整场景。先接入模拟器预设，无网络仍按本地时间运行。后续使用系统持有的天气服务，用户选择城市或明确授权定位，仅对主题提供只读、有界的天气快照（类别、气温、云量、风等可选字段及更新时间）；默认低频更新（如 30–60 分钟）、缓存/超时退避、过期或无数据采用中性天气，不阻塞 UI 或音乐、不把 API 密钥嵌入主题包。服务供应商、缓存期限及权限政策未定。

### 18.2 图层与音乐交互

- 底层：基于母版制作完整无文字场景及五时段资源，优先保留 460×460 手绘清晰度；不将所有插图都转成固件 C 数组。静态部分预渲染，云/瀑布/树叶/人物与小猫等需单独拆分透明素材或小帧图集，避免重复大背景。
- 动态层：云缓移、瀑布流水、风吹树叶、女孩眨眼、小猫摆尾、夜间灯光；优先小范围的位移/透明度/帧动画，动画密度可调，熄屏/进入 APP/切换主题时暂停并按生命周期释放。状态联动可让音符、耳机或人物在播放时变化，暂停时平静；未来频谱通过受控系统只读快照接入，不由主题重新解码、采集 PCM 或占用音频任务。
- 交互层：时钟、系统状态与手绘风 UI 独立于背景，点击女孩或音乐入口通过已有应用注册与合法动作启动 HiFiPlayer；猫等装饰不获得额外权限。保留 APP 列表、分页、返回、系统设置（USB 模式）、系统快捷面板及 FLUX 救援入口，手势冲突由 Shell 统一仲裁。APP 原包、音乐服务及系统字体独立，不把主题资源或字体塞入 APP 安装包。

### 18.3 资源契约与运行方式

继续采用 P1.3.3 的受限声明式布局及原生 C/LVGL adapter，仅由现有 UI owner 持有动画定时器和显示对象；不新增独立 VM、第二 LVGL、任意脚本、常驻主题任务或固件内固化大批图片。主题驱动读取受控本地资源及系统快照，宿主负责绘制/动作；未来设计器可生成布局/动画数据而非为每个主题重新编译固件。

候选资源结构（仅示例，不是已支持的生产格式；现有 schema 1 仍严格拒绝未知字段）：

```text
prism.storybook/
  manifest.json
  desktop/layout.json
  backgrounds/        # dawn / morning / afternoon / dusk / night
  sprites/            # 云、瀑布、角色、猫、灯光等小素材
  weather/            # 天气覆盖、局部素材
  animations.json     # 有界时长、帧率、图层与触发条件
  ui/                 # P1.4.3 的 L1 皮肤
```

prism-themes 维护原图与可分发主题资源/清单（发布前核对授权），prism-sdk 提供版本化契约/校验与资源转换工具，PrismOS 拥有加载、渲染、安全和系统服务，prism-sim 共享渲染实现以及时间/天气模拟、截图和资源指标。候选 PNG/JPEG、RGB565 与透明小图集等格式由解码能力、清晰度/峰值实测选定；清单中限定文件数量、解码尺寸、路径、像素、帧数、帧率、总资产大小和允许的语义动作。查验登记、升级/卸载、版本恢复及签名政策仍依第 15 章和 P4。

### 18.4 FakePod S31 性能预算

- 460×460 RGB565 一张 = 423200 B（约 413.3 KiB），五张未压缩共 2116000 B（约 2.02 MiB 存储）；两张全屏解码缓存 = 846400 B，已超过 15.8 的资产缓存配额。因此只加载当前时段，其他存 SD，需要时顺序切换或小块更新，解码临时内存同样计入预算；不承诺无代价的全屏混合。
- 延续 15.8：metadata/layout/对象 PSRAM 增量 ≤256 KiB，活动解码/资产缓存（含临时空间）≤512 KiB，合计 ≤768 KiB；内部稳定占用增量 ≤8 KiB。若超预算，缩减图层、采用瓦片/小精灵或降低部分资源分辨率；仅在独立实测评审后才调整预算。优先保留手绘背景清晰度，不强制像素化。
- 动画起始目标 5–10 FPS（仅动画层、可动态降级），时钟按实际可见变化更新，天气不按帧联网；dirty 区域与现有帧调度合并。静态时不持续刷新，不在每帧读取 SD 或重新解码背景；UI owner 对资源与 SD 卸载负责。S31 以实际 QSPI/TE、LCD pipe、PPA/DMA 能力及实测耗时为准，不承诺 60 FPS。
- 后台 HiFi 优先：实测 MP3、96 kHz FLAC、主题切换/天气动画/APP 返回的听感、underrun、帧与输入 P95、heap min/largest/blocks、PSRAM 峰值、对象/定时器计数；音乐负载或资源紧张时减帧/停装饰层，必要时回退静态桌面，再回 FLUX。100 次主题切换、40 次 APP 生命周期及长时间运行无单调泄漏、无异常重启方可评估通过。

### 18.5 分阶段实施与验收

| 阶段 | 实施目标与门槛 |
| --- | --- |
| P1.4.2a | 先收口 P1.4.1 设置/USB、精确工作区契约与剩余验收；定义本地 registry、主题 manifest、安全资源路径/动画限制及回退规则；将母版分层列入资产制作，不覆盖现有主题。 |
| P1.4.2b | Windows-first，在隔离虚拟 SD 读取手绘场景、五时段、实时钟/状态及 APP/设置/返回入口；支持手动时间、重启恢复、缺资源与非法输入回退。 |
| P1.4.2c | 模拟器加入小范围角色/云/瀑布动态、晴阴雨雪雾预设、系统音乐状态联动和资源诊断；天气联网服务后续经独立权限/缓存检查接入，不是离线 PoC 的前提。 |
| P1.4.2d | 共享渲染器在 S31 实机验证显示、动画、音频共存、内存峰值、睡眠恢复、USB/无卡/损坏资源及切换压力；经用户确认构建/烧录，不以主机 FPS 代替硬件数据。 |
| P1.4.2e | 完成受限本地主题包的安装/登记、版本选择、卸载、掉电/失败回退事务，严格验证配额与兼容性；通过原 ABI4.5、S31 包及模拟器回归。 |
| P1.4.3 | 交付首个正式手绘童话独立主题（完整桌面和 L1 通用 UI 皮肤），验证无需为图片/布局/配色变化重烧固件；后续 P1.4.4–4.5 公共组件与多 APP 换肤计划保留。 |

本次仅更新开发文档；未将用户原图、ShoreUI 素材、天气服务或动态渲染代码写入仓库，未改变 ABI、固件、APP、现有主题和发布策略。时段边界、主题候选 ID、动画速度及天气更新频率均为可验证的设计建议，待实际预览和性能验收后冻结。

### 18.6 P1.4.2a 首个资源契约候选（2026-12-22）

- 独立分支 `work/p1-4-2a-theme-resource-contract`，继承设置入口与第 18 章；先完成可独立测试、无 LVGL/硬件依赖的 C 数据层，未开启桌面渲染。详见 [动态桌面资源契约](THEME_SCENE_CONTRACT.zh-CN.md)。
- 新增严格有界 manifest parser、五时段/七天气状态（含未知）、播放联动场景计划、资产长度前置检查回调和有界内存候选 registry。拒绝重复 ID/路径、非法目录、未知字段、超大像素/帧数/缓存、越界坐标及不支持动作。试验 raw RGB565/RGB565A8 不冻结生产格式。
- 夹具 `prism.storybook` 只有清单，不含用户原图；单背景 423200 B，所有示例 sprite 37920 B，预留 scratch 16384 B，预算合计 477504 B ≤ 512 KiB（账面预算，非设备实测）。
- 隔离本地 C11 编译（Wall/Wextra/Werror/pedantic）及 7 项 host 单测 PASS，包括 20160 种时间/天气/播放组合。所有资产字节/路径、候选登记逻辑的真实 VFS、安全装载、完整包事务及渲染仍待后续步骤；未修改 ABI 或 APP。后续更新精确 firmware source lock 后由 CI 复验，其他六仓 pin 保持不变。
- P1.4.1 设置/USB 真机补验和剩余验收 gate 未关闭，不启用新主题；P1.4.2a 主机契约初版不等于 Windows 或 S31 视觉验收。

**宿主 CI 证据（2026-12-22）**：精确锁定候选 `c067829781bd42323762418844bfb17613e6afbd`（源 `c7d617990ba7db007faba30d507dd098148865b4`）。[固件契约与宿主运行时](https://github.com/a505283042/PrismOS/actions/runs/51062675537) PASS，267 项单测（6 项条件跳过），新增 7 项均通过；[精确工作区契约](https://github.com/a505283042/PrismOS/actions/runs/51062675720) PASS（此前设置补丁导致的源锁差异已在本分支通过固定 source revision 修复），S31 十个 AOT/WASM 包、HiFiPlayer 30 项主机测试通过。仍未完成 P1.4.1 设置/USB 真机复验，也未实施 Windows 动态画面或 S31 渲染验收。后续记录为仅文档元数据，不更改源码 pin。

### 18.7 P1.4.2b Windows 手绘五时段场景候选（2026-12-22）

- 独立 `work/p1-4-2b-storybook-desktop`：原生 Shell 的 `prism.storybook` 实验 adapter 只由模拟器 `CONFIG_PRISM_STORYBOOK_POC` 选项启用；默认固件与物理 S31 不启用。复用既有 UI owner、系统设置、快捷面板、APP 注册表、启动/返回事务与 FLUX 回退，不增加 VM 或主题任务。
- 从独立虚拟 SD `/SD:/aster/themes/prism.storybook/manifest.json` 严格解析清单，并核验全部五张 460×460 RGB565 文件长度；验证无链接/重解析点（可信本地测试根目录，不支持并发篡改）。仅加载当前背景 423200 B，切换时顺序复用同一缓存，当前仅同步原生桌面，真机 drain/峰值必须重新评审。该阶段拒绝含 sprite 的清单，动画/天气实际渲染留至 4.2c。
- 用户原图重绘为无文字五时段底图，保留女孩、猫、浮空城堡、瀑布、树与草地；生成资产专供用户本地虚拟 SD 使用，不提交原始/生成插画到公开 GitHub。时钟、日期、Wi-Fi/电池文本与 APP/设置/FLUX 入口由真实 Shell 绘制，模拟器时段下拉菜单支持真实本地时间和手动预览；女角色点击仅在 HiFi 已登记时接到现有 APP 启动动作。未引入伪造电量或天气联网服务。
- 自动化使用独立 SD 与纯色合法夹具验证真实 LVGL 像素、时段切换、APP 启动/返回、持久偏好、缺失/非法资源回退。真实插画包、Windows 本机视觉/点击、USB 模式设置补验、S31 真机均不得仅用宿主测试代替；待 CI/用户验收证据归档。

**2026-12-22 候选证据**：共享源码 `302e71e1feb5bd3e32c0a1d4043ff94d87baaa92`、模拟器 `7270392a03c5fd499388efb2a7b3d6b74651d7b1`、精确工作区锁 `397f210ed7c32b22c54cb72fcf18ebaf27230099`。[固件宿主 CI](https://github.com/a505283042/PrismOS/actions/runs/51064988519)、[精确工作区/十个 S31 APP 包与 HiFi 回归](https://github.com/a505283042/PrismOS/actions/runs/51064988526)、[模拟器 SDK CI](https://github.com/a505283042/prism-sim/actions/runs/51064909889) 均 PASS；[原生模拟器 CI](https://github.com/a505283042/prism-sim/actions/runs/51064909929) 的 LVGL 原生构建、原桌面/外部 preview 回归、Storybook 五时段像素/APP 返回/坏资源 gate 已 PASS，完整 Qt/WASM 阶段仍运行中。本地资产包经 C parser 及全部文件长度 preflight PASS：五底图共 2116000 B，活动 raw+预留 scratch 439584 B，`prism.storybook-p1.4.2b.zip`（1553277 B）SHA256 `0ce2e3c5c59083845047c586a25c62acd58c63e2d98c9196bff22ea2c64c7e03`；仅用户私有资源，不进入 Git。Windows 本机和 S31 仍未验收，切换为单缓冲直接换图，不含跨时段淡化或天气/精灵动画。


### P1.4.2c：Storybook 动态画面（Windows 原生模拟器）

- 保留同一套五时段 RGB565 底图，时钟和日期仍由系统绘制。透明云、瀑布水光、树叶、音乐音符、夜间萤火虫、雪花使用独立小精灵帧；天气雨雪雾有确定性、数量有界的程序粒子，阴雨/雾的光照色调独立于底图。
- 数据契约维持 schema 1、ABI 4.5.0；新版资源 version 2；主题目录在虚拟 SD 卡独立分发，不加入固件、APP 安装包或源代码仓库。
- Native 预览实际 LVGL ARGB8888 缓存计算：单张背景 423200 B + 展开 sprite 帧（4 B/像素）+ 16384 B 保留，合计不超过 524288 B；资源预检按精确长度，禁止链接、路径越界，失败回退 FLUX。LVGL 对象、字体及帧缓冲为独立成本，512 KiB 不是整机总内存测量。
- UI owner 按 100ms 动画节流，变更帧才让对应小图层重绘；天气切换才更新全屏色调。在 APP 列表、设置、快捷面板、接触操作及熄屏期间暂停；APP 交接/卸载释放所有主题缓存。
- 模拟器通过 J weather playing motion 注入预览状态；真实 system-owned Qt 播放器的 PlayingState 或显式音乐预览驱动音符；真实时钟/五时段预览保留。天气目前手动设置，没有在线服务。
- 本地 C 合约测试与私有素材校验已通过：11 项测试（包括 65536 种颜色的原地展开、展开缓存上限、时间和粒子、非法输入）；新版示例六图层展开预算 516128 B（约 504 KiB）。新增 LVGL 实际像素验收及坏 sprite 回退测试，Linux native CI 已通过（含原生编译、旧外部布局、五时段回归、真实 LVGL 动画/暂停/音乐和雪花条件像素、坏 sprite 与展开缓存限额回退）；Windows 本机验收待执行。女孩眨眼、猫尾巴等角色骨骼/姿态需要专门透明分层素材，尚未实现。
- S31 真机适配单独阶段完成：先测 dirty area / flush、PSRAM、播放并发及功耗后才启用；本阶段不修改真机默认配置。

- CI 证据（2026-12-22）：[native 桌面回归](https://github.com/a505283042/prism-sim/actions/runs/51068644337) 的原生构建和上述渲染步骤成功；后续 Qt 音频环境与 APP 联合回归仍在执行。[Simulator and pinned SDK](https://github.com/a505283042/prism-sim/actions/runs/51068644315)、[Prism exact workspace contract](https://github.com/a505283042/PrismOS/actions/runs/51068692237) 整体通过。首轮像素夹具在静态画面未产生新 flush 时无样本；修正为查询时保留已显示帧后重跑通过。这不代表真实 S31 显示或功耗通过。


### P1.4.2d.1：统一 UI 场景引擎（调整后）

用户确认所有正式主题统一走场景引擎，不再兼容旧 Storybook schema 1。采用通用路由 prism.scene、独立资源 ID（prism.storybook、未来 prism.flux 等），使用 schema 2 声明纯天空、最多 32 个有序图层、时段/天气/音乐条件、位移动画以及 UI 位置与配色。旧实机 FLUX 启动与安全回退暂保留，待新引擎真机验证后迁移；不启用 S31 新渲染路径或破坏已验收系统。详见 [场景引擎协议](SCENE_ENGINE.zh-CN.md)。
- 1/2/3 MiB 实验档位，默认 2 MiB，按 70 种状态校验展开内存峰值，先释放离开状态再加载进入状态；不对图层包总容量套用旧 512 KiB 上限，不取消运行时预算。
- 本阶段使用合成诊断素材，非最终手绘风格。分类选择、原画分层资产、主题安装/持久化、实机适配分后续实施。
- 本地 C schema 2 合约门及 Python 语法检查通过；新增真实 native 场景像素及 Qt APP 联合回归等待 CI / Windows。本阶段不影响 ABI 4.5.0。

2026-12-22 CI 证据：原生 LVGL 构建及统一引擎两套独立主题数据、图层像素运动/遮挡/时段天气、UI 动作、1 MiB 缓存峰值/卸载及旧格式/非法资源回退均通过 [native scene gate](https://github.com/a505283042/prism-sim/actions/runs/51076839601)；[跨仓库精确锁与兼容门](https://github.com/a505283042/PrismOS/actions/runs/51076892169) 整体通过。首轮夹具因固定云朵探针未在 100ms 节流下覆盖预期位置失败，修改为同一屏幕坐标实际颜色的进入/离开验证，重跑通过。其余完整 Qt/SDK/固件流水线及 Windows/S31 实机尚未确认。

### P1.4.2d.3：分层原画、角色槽位、场景光照与遮挡（2026-12-23）

用户确认采用 Storybook 手绘风格，但不把它写死进场景引擎。设计母版来自 PS，每层保持 460×460 参考坐标，配合 Prism Scene Studio 导出裁剪矩形与 painter order。正式素材由用户独立制作；合成夹具只用于回归测试。

- 五时段背景（清晨/上午/午后/黄昏/夜晚）可以包含天空、远景、城堡、远处流水；五张城堡位置/轮廓必须对齐。前景保留独立云彩、女孩、动物、树、草地；白天四时段共享素材，按各时段轻微色彩混合；夜晚独立前景与单独窗灯/灯光图层，不暗化整个画面。太阳/月亮使用独立素材与条件掩码；阴雨雪雾隐藏太阳。
- 深度顺序由主题指定：背景 → 远云 → 城堡异形 A8 遮罩（由当前背景回填轮廓）→ 近云 → 树/人物/动物/近草等有序图层 → 雨雪粒子/系统 UI。遮罩只在载入/时段切换重建，不增加全屏中间缓冲；半透明边缘为近似混合，原画需检查边缘。夜间灯效在遮罩之后、近云之前，单独图层可闪烁；雾用不同深度的半透明薄雾素材，雨伞、积雪等由天气条件选择。
- 人物、动物成为两个独立角色槽，各可选择 1–8 个主题内变体，同一变体允许多层、昼夜与天气变体、帧动画、音乐动作。每一变体在所有可达时段/天气/播放状态需至少有一个可见图层。分别保持人物/动物槽的连续 painter band，位置由制作者对齐。
- 出场 400ms 淡出并向侧面移动至多 24px，完成时释放旧角色再载入新角色、入场 400ms 淡入移回锚点；不同时驻留两套角色数据。动画暂停状态下立即交换，遮挡/熄屏时冻结动画时钟，单次只允许一个槽切换，切换完成前拒绝新请求。角色选择在同一模拟器进程 APP 卸载/返回时保留，进程重启或换主题不保证保留。
- 引擎新增可选 schema 2 字段（详见 [场景引擎协议](SCENE_ENGINE.zh-CN.md)）；保持数据驱动，旧 schema 1 不支持，未添加 APP ABI。默认 expanded 缓存 2 MiB（可选 1/2/3），70 种状态按“公共层 + 两个角色槽各自最大变体 + 背景及 scratch”验证；不限制整个 SD 素材包至 512 KiB，但同时驻留量与对象/帧数仍有硬限制。
- 实施顺序：d.3 引擎契约、原生 Windows 渲染/角色选择入口、像素与缓存回归；d.4 Scene Studio 分层导入/自动裁剪坐标、图层排序、五时段灯光、遮罩工具、人物/宠物预览与资源导出（保留用户源 PNG）；d.5 独立角色资源包登记/兼容锚点与持久选择、动作状态（idle/walk-in/walk-out/react/music 等，由资产提供）、落地主题管理；d.6 S31 测量 dirty area、TE/flush、内存峰值/碎片、96kHz 后台播放并发、熄屏/APP 返回与故障回退。真机默认 FLUX 暂保留；通过实测后才启用通用引擎，正式主题最终统一走引擎。
- 本轮已执行 C11 严格编译及 13 项 host 单测，通过角色掩码、最坏并发预算、合法性、遮罩 RGB565 到 BGRA、Alpha 保留、灯光、时钟回绕与无动画切换。Native CI/Windows 视觉与 S31 实机仍待验收，不能以 host 单测代替。正式手绘资源、独立角色包、Studio 新导出功能不在本次引擎提交中。

### P1.4.2d.4：转向轻量级 2D 游戏场景渲染（2026-12-23）

用户确认参考经典 2D 游戏的场景开发方式，不为每个动态元素重复构建 UI 控件。架构变为 Prism 2D 软件合成核心 + LVGL 系统界面，继续使用同一 schema 2 数据及 UI owner，现有 d.3 角色槽、异形遮罩、五时段、昼夜资源与缓存规则保留。详细架构与阶段安排见 [Prism 2D Engine](PRISM_2D_ENGINE.zh-CN.md)。

- 独立 C11 核心 `common/gfx/prism_2d.*`：RGB565 目标、RGB565/RGB565A8/BGRA8888 精灵、painter order、Alpha、背景回填遮罩、损坏矩形追踪（旧/新覆盖区域、裁剪、合并、超限全屏）、无动态分配。支持分条带提交，不需要核心自己持有全帧缓存。
- Native 实验开关 `--scene-renderer 2d`，同一主题素材交给新合成器，合成画布作为一个 LVGL image；系统 UI、天气粒子与动作事务保持原路径。参考 LVGL renderer 默认不变，仅用于验证；不恢复旧资源 schema。当前 native 多一个 423200 B 画布，普通未着色精灵使用原始 packed 3B/pixel，额外内存按原预算保守预检并实际计账。只有脏区重绘，不替代真机总线/TE 测试。
- 本地 C11 严格编译及新增 7 项像素与 damage 测试 PASS，包括 100 帧随机移动/隐显/顺序与全量重绘逐字节一致，460×460 的 16 行条带工作区 14720 B 与全帧等价。提交后的 native A/B 真实像素门、Windows 与 S31 实际性能待验收。
- 后续顺序调整：d.5 角色动作状态机与角色包数据；d.6 Scene Studio 2D 编辑器；d.7 天气/粒子/视差；d.8 S31 条带/TE/硬件加速/音频并行与功耗验证；P1.4.3 主题/角色正式安装、版本及持久化。没有改变系统 ABI、真机默认 FLUX 和 APP 安全隔离。

2026-12-23 候选 CI 证据： [原生桌面 A/B 回归](https://github.com/a505283042/prism-sim/actions/runs/51225815461) 的 native 构建、460×460 shell 生命周期以及同素材 LVGL/2D 像素、角色切换、局部合成计数、内存和回退步骤均 PASS；[精确工作区](https://github.com/a505283042/PrismOS/actions/runs/51225850931) 的依赖/ABI/发布矩阵及锁政策检查 PASS。完整 APP 包、Qt 联合回归与固件流水线尚在执行；Windows 本机、真实手绘素材、S31 TE/音频并发/性能仍待验收。



### P1.4.2d.5：动态资源管理与长动画（2026-12-23）

用户确认主题总容量按 SD 卡空间管理，而非以 512KiB/场景缓存作为素材包总大小。采用经典 2D 游戏的按需资源管理，磁盘资源与驻留峰值分离。技术详见 [场景引擎协议](SCENE_ENGINE.zh-CN.md) 和 [Prism 2D Engine](PRISM_2D_ENGINE.zh-CN.md)。

- 主题不设置固定总容量门；安全边界仍是 schema 2、清单 16KiB、32 有序层、460×460、1–1024 帧、1–10FPS 动画、完整文件长度与路径检查。长文件允许大于 3MiB，但不意味着放开 PSRAM；仍对五时段/七天气/播放两状态及角色最大变体做缓存预算。
- 静态/双帧资源整载，长动画双 bank 按需 seek；保存当前 bank，目标帧按偏移精确读取、扩展和着色成功才切换。常驻预算基于 min(frames,2)；2D 另计合成画布。未活动素材只预检不装载；切换/APP/隐藏卸载。保持 1/2/3MiB profile，默认 2MiB，不增加 ABI 或真实板端启用范围。
- 15 项 C11 严格 host 资源测试（包含 60/180/1024 帧文件、实际索引/长度、70 状态驻留、两 bank 切换/损坏读保留当前、越界拒绝）及 7 项既有 2D 像素/损坏矩形回归本地 PASS。
- 原生模拟器新增 60/120 帧实文件夹具：两种后端实际像素切帧、天气替换、packed/expanded 驻留、APP hide/remount、截短的非当前资源拒绝。提交后的 native CI、完整跨仓库门、Windows 本机测试与真实 H3 素材待验收。
- 下一步：异步低优先级 I/O 和可取消预取、独立动作组与角色包、Scene Studio 更长序列的低内存导入与资源预算；S31 真机必须检查音乐（特别 96kHz）优先、SD 争用、调度/TE/drain、功耗及故障恢复。当前是 native 同步需求读取，不是异步预取，不能推断硬件帧率或音频无卡顿。

2026-12-23 实际 native CI 证据：[原生桌面与 Qt 联合回归](https://github.com/a505283042/prism-sim/actions/runs/51231518193) 及 [模拟器 SDK CI](https://github.com/a505283042/prism-sim/actions/runs/51231518194) 全部 PASS。60/120 帧、160×180 两天气片段合计 15552000B，参考 renderer 实际 resident 653600B，Prism2D 非着色 1019200B、着色 1076800B，卸载 resident=0、返回恢复；截短非当前文件回退通过。包含 Qt S31 APP workflow 与 HiFiPlayer backend 回归，不是 S31 上边播音乐边流式加载的实测。匹配源码 c5ef750671d46291d2b99641ef5b99b719de234e，模拟器 ce37382d5049c37cfc1c015e4cadbe78ea288a0a。Windows/S31 真机待验收。

### P1.4.2d.7：通用精灵路径与变换动画（2026-12-23）

决定采用 2D 游戏式混合动画：H3/PS 离线生成美术姿态、透明精灵序列（飞鸟拍翅、人物/动物待机、树叶形变）；运行时仅计算轨迹、锚点位置、缩放、透明度并按原画层级合成。不预生成每一种飞行路线或远近组合，不在 S31 上做 AI 生成或复杂实时变形。取消实时旋转（包括小精灵及大图层）；方向变化、姿态与形变如有需要均由离线精灵帧表达，不增加旋转参数或运行时旋转采样。

- d.7 第一版：schema 2 可选 `motion:"path"`，2–8 个线性关键帧，独立于动作帧 FPS；源图和缩放后的矩形均不超过 128×128，支持屏外进出、固定锚点、透明度插值，默认中心锚点。原画 Z 顺序、条件掩码、城堡遮挡及角色切换保持原有语义；路径不会自动改变 Z。
- 采用整数插值、最近邻采样、旧/新矩形局部重合成；不额外生成或缓存缩放帧，不在每 tick 申请内存。缩放后的矩形超出视口时剪裁，零透明或完全离屏跳过需求读与合成；路径与逐帧动作时钟同时工作。缓存按源帧计费、长动作继续双 bank；不取消 1/2/3 MiB 驻留预算。键帧元数据另计，真机前复核解析栈及静态内存。
- 首先在 Windows/Linux native Prism2D 验证（LVGL 对照后端拒绝路径资源并走安全回退）。之后 Scene Studio 增加关键帧/路径编辑、预览、自动匹配原素材锚点；再增加曲线/缓动、粒子发射与风场（落叶、花瓣、萤火虫等）；Scene Studio 不增加旋转控件，粒子亦不要求实时旋转，按画面需要使用离线姿态和实时变换，不重复造专用引擎。
- 实机验证门：S31 全屏/局部像素传输、显示稳定性、实际 PSRAM/内部堆/解析栈、主题卸载恢复、音频尤其 96kHz 并行播放与 SD I/O 争用、熄屏暂停和功耗；未通过前不启用新真机默认路径。当前无实机性能承诺。
- 本地严格 C11 主机合约及合成回归 25 项 PASS，含坐标/缩放/Alpha/锚点/循环、拒绝非法关键帧、随机 100 次带缩放的 dirty replay 与全量合成逐像素一致。原生完整构建、Windows 和 S31 实机验收另行记录。详见 [场景引擎协议](SCENE_ENGINE.zh-CN.md)。

2026-12-23 验收证据：匹配 native source `221d43df1d858b2038009ab9d6971c613af4abda` 与 simulator `768eeceb107e84219832c5c6d72a6d96330eb071`，[原生桌面/Qt APP 联合回归](https://github.com/a505283042/prism-sim/actions/runs/51271961312) 和 [SDK host CI](https://github.com/a505283042/prism-sim/actions/runs/51271961505) 完整 PASS。实际帧像素检查输出 `PASS: signed path, scale, occlusion, dirty replay, source cache and LVGL rescue`；同时保留 d.5 长片段、角色与 HiFiPlayer 联合回归。首次 workspace 门发现 release matrix 与新模拟器锁不符，已对齐；[重跑](https://github.com/a505283042/PrismOS/actions/runs/51272301809) 整体 PASS（含 exact checkouts、S31 AOT/WASM 打包与 HiFiPlayer 回归），[固件契约与 host runtime](https://github.com/a505283042/PrismOS/actions/runs/51272301868) 亦整体 PASS。Windows 本机、S31 真机及美术素材编辑器尚未验收。


### P1.4.2d.8：Prism Scene Studio 可视化路径编辑器（2026-12-23）

- 工具 v0.5 在独立 v0.4 源包上增量开发；使用现有 d.7 schema 2、Prism2D、源帧流式读取/缓存设计，无固件或 SDK ABI 变更。取消实时旋转，不添加旋转字段。
- 路径编辑窗口提供 460×460 当前场景预览（含屏外坐标区）、2–8 点拖拽/数值编辑、时间轴播放暂停/定位、插入/删除中间点、10–200% 跨帧缩放、0–255 透明度、中心/底部中心/自定义锚点和飞行模板。源/目标最大边长 128；分段线性、整数插值及最近邻采样与 d.7 一致。动作 FPS 与路径时长独立。末帧可在编辑器检查，runtime 按终点时间循环。
- 保存只修改图层 options，路径/锚点写入 scene-settings.json 及 manifest，自动选择 2d renderer；PS 原画、Alpha、Z 顺序、视频精灵序列及原版设置保持。取消不改动场景；主题包创建到新目录。非路径旧项目仍可加载；错误坐标、大小、时间、后端、缓存及 manifest 超限拒绝。编辑器临时强制所选精灵显示以便定位，主窗口及真正 runtime 保持条件筛选。
- 30 项主机 Python 测试 PASS（含生成包经 d.7 C parser/asset check 和 1200 组 C/Python pose 对比），JSX mock PASS，诊断主题生成/CLI 打包 PASS。GUI 交互为可执行自测脚本，当前无可用图形 display，Windows 本机视觉与交互验收、正式手绘素材及 S31 真机待确认。编辑器 RGBA 预览不等于最终 RGB565 和 LVGL UI/粒子实机画面。
- 下一步先进行 Windows 用户素材验收；曲线/缓动（需同引擎契约）、通用粒子发射、风场为后续可选能力，异步 I/O 和播放并发、栈内存、LCD/功耗等仍属 S31 验收范围。

## P1.4.2d.9 — 可配置时间轴与共用背景
- 主机实验：统一 schema 2 增加 `timeline`（替换 `sky` 和可选 `lighting`），1–16 个按起始分钟严格递增的区间，最后一区间跨午夜。旧 schema 2 五时段清单保留同一解析/渲染引擎；不恢复 schema 1 或旧主题执行器。
- 每行 `[start_minute, background_path, tint_rgb, tint_strength, night_text_flag]`；RGB 0..0xffffff、强度 0..255、夜间 0/1。图层 `periods` 第 i 位对应时间轴第 i 行。未声明位、越界、重叠起点、混用两种时间契约全部拒绝。缓存峰值遍历每个时段及天气/播放状态。
- Storybook 九时段默认 05:00 晨曦、06:00 日出、07:30 上午、11:00 正午、13:30 午后、16:30 傍晚、17:30 黄昏、18:30 暮光、19:30 深夜。03/05 共用 `backgrounds/bg-morning.rgb565`；九时段八张素材文件。缓存只加载当前天空，连续时段共享同路径时跳过天空读盘，仍刷新着色精灵、文本和状态。
- Scene Studio v0.6 支持九时段预设、逐行启停及修改起始分钟/背景引用/RGB/强度/夜间标志、滑杆预览、相同图像去重；保留原图层位置、路径和精灵动画。人物及宠物使用昼夜动画，落地阴影暮光和深夜隐藏；着色为按层 opt-in。引擎通用 16 区间，编辑器本版提供 9 个命名作者槽位。
- 延后：背景交叉淡入淡出、日出日落联网服务、S31 真机性能和后台音乐压力验收；不把主机测试当作真机通过。
- 验证：本阶段本地 18 项场景 C 合约及 8 项 2D 内核测试通过；模拟器原生画面 CI、Windows Studio GUI 和物理 S31 仍待验证。


### P1.4.2d.10 — Scene Studio v0.7 / 天气底图

- 作者端：PS 简短命名 .day/.night，自动分配人物槽 1、宠物槽 2 与默认变体，音符随播放；支持 Ctrl/Shift 多选及 全天/白天/夜晚 快捷选择、字段级批量编辑，保留 Z 顺序/坐标/动画/路径；无须落地阴影。
- 保留九时段八张时间背景（上午午后共用），新增雨天、雨夜、雪天、雪夜四张独立全画布 RGB565 背景。按天气+时间轴夜间标记优先选择，夜图缺省回退普通天气图，缺省天气图回退时间背景。四张增加约 1.61 MiB SD 占用，不增加底图驻留缓存或 APP ABI。
- 兼容策略：使用 weather_sky 字段需要 d.10，新引擎读取旧 schema 2 包照常；旧 d.9 可继续使用无天气背景的新编辑器包。正式在线天气取值及 S31 设备性能仍待后续验收。
- 本地门：scene C 19、Prism2D 8、Studio 35、JSX mock 通过。真实 Tk GUI 测试跳过（无 display）；native 像素 CI、Windows 与 S31 真机待验证。

### P1.4.2d.11 — 统一场景运行时与性能基线整合（第一阶段）

- 两条已独立开发的历史以双父提交合并：S31 音频与 DMA/PSRAM 栈基线 `17a55189c03ae9d624bcc210e47dde617624bf9d`，Scene Studio d.10 `b40bfe25fe3ef42f1a991d5d612684fe96d2cda7`。保留原独立分支和 FLUX 启动/救援。Probe 不再注册或编译；历史保存的 Probe ID 回退 FLUX。
- 同一 UI owner 注册 FLUX、受控外部 route（桌面 schema 2 或板端 schema 1 POC）和可选 Fairy（最后一项，缺资源不占选择位置）。共用安全切换、准备任务取消/回收、显示 drain、APP hide/remount、失败回退。Fairy 不持久化为开机主题。旧 Fairy/PRAP 资源保持原格式，不自动修改 SD。
- S31 仍走已实测的 Fairy 异步资源路径与音频优先策略；不把 native schema 2 同步背景/帧读取直接移植到 S31。板端 CMake 拒绝 PRISM_STORYBOOK_POC；外部 schema 1 POC 保持显式 opt-in，默认关闭。后续 d.11b 将 schema 2 的后台 I/O、缓存提交、取消代际、显示 drain 和音频 QoS 适配为真机通用 Runtime，再进行 Fairy 资源格式桥接及迁移。当前不是 schema 2 已能在真机运行的声明。
- 模拟器支持 `--scene-engine --fairy` 同时构建；FA 命令用于旧 Fairy 生命周期/诊断，F 保留 schema 2 数据根选择，M 为统一主题切换。无 schema 2 时原 F Fairy 命令仍可用。
- 本地主机：19 项 scene contract、8 项 Prism2D、5 项 layout、2 项 settings、1 项实际 IDF VFS 主机桩，以及 Shell 六种编译配置与故障场景通过。缺少 CMake/完整 LVGL/ESP-IDF 环境，完整 native CI、S31 固件编译、Windows UI 和真机音频/性能复测待验证。上一阶段 96kHz 采样中最低内部 RAM 约 100 KiB、DMA 约 69 KiB，是独立实机基线，不是本合并固件实测。保持 PCM 384KiB、APLL、DMA16 与 PSRAM-prefer 编译档位。


### P1.4.2d.11b — S31 通用场景引擎真机后端（实验候选）

- 新增独立 S31 schema 2 worker、音频水位门、PSRAM 双 bank 提交、取消后 join 和 FLUX 救援；原 Fairy 与 FLUX 路径不改。默认关闭。人物/宠物/背景是 Fairy 内部资源，不是新增主题。
- 源码 6d7755034b2db3bb2ba6b87468bb40525e5cfdf6；本地主机 scene 19、Prism2D 8、S31 renderer 1 项 PASS；ESP-IDF 编译、96kHz/24bit 播放、显示 drain 及真机内存回收尚待验收。
- 诊断资源生成、编译开关及验收边界见 [S31 Scene Backend](S31_SCENE_BACKEND.zh-CN.md)。


### P1.4.2d.12 — Fairy 人物与宠物资源库（S31 实验候选）

- 同一 Fairy 场景内独立切换人物/宠物槽，使用原后台 worker、音频优先、显示 drain 和回退；不新增主题。每槽最多 8 个 variant；合包工具保留背景、UI、锚点与时段合同。未导入全部 47 个角色。
- 源码 8708262c81c2634b4db4f938ab164f768091230f。主机 parser 19、Prism2D 8、settings 3、S31 renderer 1、合包 2 项 PASS；板端完整编译、96kHz 实测仍待验收。详见 [资源库验收](FAIRY_ACTOR_LIBRARY.zh-CN.md)。


### P1.4.2d.12s — Simulator Unified Runtime（同款异步后端）

- Windows/Linux native 新增 --scene-runtime，直接编译 S31 通用 scene adapter、worker、双 bank、actor 资源选择及 Audio QoS 策略，旧 --scene-engine 原生参考继续独立构建。Qt 增加模拟 PCM 水位、SD 延迟、时段和诊断工具；不等于实测真机音频或 DMA。
- 固件源码 83c98aa7cfe085f325bf6ae9e0a0c39472b5acd1，模拟器 76dbf78f94d7315851fc2c90e1695fdc62350da7。本地真实 pthread/QoS 主机测试 PASS，Python 入口语法验证 PASS；完整 native CI 和 Windows、真机待验收。详细 [开发模式](SIMULATOR_UNIFIED_RUNTIME.zh-CN.md)。


### P1.4.2d.12a — Fairy Actor Library & Asset Migration

- 已实现：旧 PRAC/ASTI/PRAP 迁移、原始混合图像目录索引、按选中角色编包、idle/playing 互斥状态；Fairy 内人物宠物独立资源，不影响 FLUX、音频核心与 SDK ABI。
- 当前每 slot 8 variants、总 32 layers 上限；完整索引不等于全部角色可即时切换。真机验收待后续里程碑。
- 使用说明：[FAIRY_ASSET_MIGRATION.zh-CN.md](FAIRY_ASSET_MIGRATION.zh-CN.md)。
- 源码绑定：dc8700f51ad18192695416c30e339237f77ec225；模拟器：c3bfe3a5777f5eee3c51860e035fd8772b10af56。


### P1.4.2d.12b — Dynamic Actor Streaming Library

- PAL/1 动态描述：每 slot 128 资源，当前 manifest 仅 6 动作描述，人物宠物独立切换；异步 worker 检查并回滚，音频优先与 FLUX 救援保持。
- 本地工具编完整混合目录，保留完整源索引；boss 按 stand 拆分，分类按文件名可覆盖。未改 SDK ABI；未做 S31 真机验收。
- 使用说明：[FAIRY_STREAMING_LIBRARY.zh-CN.md](FAIRY_STREAMING_LIBRARY.zh-CN.md)。
- 源码绑定：86654c45156d4dd7e4aca2649f70509f01f9cdfd；模拟器：4fe553e41ffd7fb728d5f3e352c5039a813db54c。


### P1.4.2d.13a–e — 全动作动态资源与行为调度

- 可选 PAD/1 侧车，全部动作流式访问；PAL/1 基础三状态兼容；日间待机权重、间隔、冷却、单次伙伴响应；音频 QoS 复用现有 worker，Pixel 3MiB 硬上限不变。
- Studio V4.2 全动作配置与独立资源导出。原始素材保留本地，不入 Git。
- 本地主机 C 合约/调度/渲染、旧 PAL 和全规模合成编包通过；完整 native CI、真实 Windows GUI、S31 物理音频待验收。参见 docs/FAIRY_ACTION_LIBRARY.zh-CN.md。


### P1.4.2d.19a–c — Prism Motion Engine 第一阶段

- 扩展 schema 2 关键帧缓动与 repeat/once/pingpong 播放方式；保留动态 PAL 稳定路径、10 FPS、PZC1、天气及音频 QoS。现有合成后端支持位置、缩放和透明度；旋转与动态 PAL 接入待后续。
- 本地 C/Python 位姿一致性、实际像素与缓存读盘、Fairy/PZC1/环境主机回归通过；完整 Windows/S31 真机验收待执行。
- 详见 [Motion Engine](MOTION_ENGINE.zh-CN.md)。


### P1.4.2d.19b–i — PMO 高性能图层运动与 Studio V5.4 候选

- 稳定 PAL 平面对象变换、独立前后景、背景视差、昼夜染色、图片粒子、非交互 Widget 动画；可选 PMO/1，保持旧包、PCM/QoS、10 FPS 和 FLUX。Studio V5.4 支持编排、导出和固定目录部署。
- 48 项主机固件回归通过；Studio 15 项通过，Tk 1 项跳过；C/Python 导出交叉验收通过。原生 smoke 已加入自动门，Windows 及 S31 真实音频/内存/帧率尚未验收。细节与限制见 [PMO Runtime](MOTION_PMO_RUNTIME.zh-CN.md)。


### P1.4.2d.19j — 自然环境粒子

- 27 张内置 A8 图形、独立速度与柔边、昼夜天气色，PEN2/PMO 兼容，无新增 SD 读取；保留 24/5 FPS 与音频优先。Studio V5.4.1 同步。主机合约/运动一致性通过，原生及 S31 性能待验收。详见 [环境图形](ENVIRONMENT_ART.zh-CN.md)。


### P1.4.2d.19k — 云彩遮挡与天气测试

- 模拟器临时天气选择，云彩独立远景层、PCL1 昼夜矩形可见区和 Studio V5.4.2 可视化遮罩。旧 PAD 默认档 7 秒/90%/6 秒，保留 QoS 与条件；主机合约及实际像素预览通过，真机待验收。详见 [CLOUD_OCCLUSION](CLOUD_OCCLUSION.zh-CN.md)。


### P1.4.2d.19l — 云彩真实轮廓遮罩

- PCL2 双时段 A2 像素遮罩，树叶空隙与山脊轮廓、软边，PMO 背景逆变换；Studio V5.4.3 配套原版遮罩及导入。固定 PSRAM 151888 字节计入 3MiB、动画无新增 SD 读取。PCL1 备用。主机测试通过，原生像素、真机音频验收待执行。详见 [CLOUD_PIXEL_MASK](CLOUD_PIXEL_MASK.zh-CN.md)。


### P1.4.2d.19m — 天气云形与裁剪遮罩
实现天气/昼夜云彩配色、PCL3有效区域遮罩和按云数量分配缓存；Studio V5.4.4 独立升级云彩。详见 [CLOUD_WEATHER_PRESETS.zh-CN.md](CLOUD_WEATHER_PRESETS.zh-CN.md)。S31 96kHz/24bit 真机验收待执行。


## P1.4.2d.20 — Stable Scene Runtime V1.0 正式封版（2027-01-01）

- 20a–20i：完成。完整封版证据门禁 PASS（51/51、missing_actors=[]、findings=[]）；用户明确确认真实 96kHz/24bit FLAC 听感无卡顿、Studio/设备视觉一致及真实时钟自动昼夜切换三项人工验收均通过。
- 40 人物 + 11 宠物真实切换全覆盖（47 原素材分组、365 动作、5905 图；75469 CRC 页面校验，不等于每个动作均在真机逐一播放）。12/12 天气、9/9 生命周期、随机行为/伙伴响应、独立缓存压力专项均通过。
- 96k/24 FLAC：角色加权 10.061 FPS，环境/云 5.014 FPS，worker 6.139 ms，UI render 34.261 ms；稳态 SD IO、PCM empty、fallback、QoS timeout 均为 0。原场景峰值 2983888 B，专项压力峰值 3131704 B ≤ 3145728 B；真实预算淘汰 1 次，decoded arena 回收并重建，压缩缓存保留且重新命中，恢复阶段无额外 SD IO。
- 冻结 Runtime 及音频策略：10 FPS 角色、5 FPS 环境、3 MiB 场景预算，FLUX 默认/救援，Fairy 内独立人物/宠物/背景/昼夜资源；不修改已验收 Runtime。后续新功能从本基线分支开发，禁止以降低目标帧率或放松音频 QoS 代替性能修复。
- 版本标签：`stable-scene-runtime-v1.0.0`（专属场景 Runtime，不代表整个 PrismOS 操作系统 1.0）。测试固件源码 `bb8742a5b7ff8c276798c88d88ea970b7167bb3c`；锁定源 `73d96417888ac231e3be38ac4a2c64bac86db86b`（工具复核修正，Runtime 不变）；模拟器 `6eb6e9fa76e643480fabbb624d2bb0084e9029d1`。标签目标为当前封版文档提交；仅文档/证据变化，保留原源码锁。
- 机器可读证据：[s31-stable-scene-v1.json](baselines/s31-stable-scene-v1.json)，详细验收：[S31 Stable Runtime V1.0](S31_STABLE_RUNTIME_V1.zh-CN.md)；[缓存压力专项](S31_SCENE_CACHE_PRESSURE.zh-CN.md)。私人素材、曲库、原始串口报告不入 Git。
