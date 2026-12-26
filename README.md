# PrismOS

**一个系统核心，一套 APP 功能逻辑，多种完整视觉与交互体验。**

PrismOS 是基于 [Aster 固件](https://github.com/a505283042/aster-firmware) 的轻量嵌入式系统项目。保留原有核心服务、应用兼容性及硬件支持，通过公共 UI Shell 将桌面、系统界面与 APP 表现层逐步分离。目标是让用户无需重新烧录固件即可从服务器下载、安装和切换完整主题；支持的 APP 自动匹配独立界面分包，未适配的 APP 保留自带界面。

首发验证设备为 FakePod Nano Pro（ESP32-S31，460×460 CO5300），保留 ESP32-S3 Zephyr 和 ESP32-P4 ESP-IDF 原有平台支持。

> P1.4.2d.11 整合候选：保留 FLUX 救援，Probe 已退役；S31 Fairy 异步实验与 native schema 2 场景引擎共用 Shell，板端 schema 2 尚未启用。正式安装、APP View、自动下载和商城仍待开发。详见 [统一场景运行时](docs/UNIFIED_SCENE_RUNTIME.zh-CN.md)。

## 系统架构

| 层级 | 职责 |
| --- | --- |
| System Core | 原 Aster 设备、音频、网络、存储、运行时及 HAL |
| UI Shell | 公共显示调度、输入、电源、快捷面板、应用目录、主题生命周期及回退 |
| Theme / View | 独立桌面布局、系统视觉及 APP 界面、动画和交互 |
| APP Core | 各 APP 的业务状态、数据、动作和存档；自带完整默认 View |

```text
          静态 HTTPS 资源服务器（计划）
                     │
           下载 / 校验 / 安装管理
                     │
              TF 卡独立版本包
         Theme / View / Font / Sound
                     │
      UI Shell / Theme Runtime / View Resolver
             │                    │
     内置 FLUX / 外部桌面    APP Core + 默认 View
             └────────┬───────────┘
                Aster System Core
                 现有 HAL / BSP
```

主题不仅是换色。手绘/涂鸦、黏土拟态、像素、蒸汽波等风格拥有独立桌面和一套全 APP 共用的通用 UI 皮肤。普通 APP 保留自己的页面布局，只需接入一次 Prism UI 公共组件 API，按钮、图标、背景、卡片、滑块、开关、字体角色及导航等就会随主题变化。少数需要完全不同布局、动画或交互的 APP，才额外制作独立 View。

## 独立主题与 APP 分包（计划）

| 包 | 职责 |
| --- | --- |
| APP | 功能逻辑与默认界面；保留原 .ast 安装兼容 |
| Theme | 可下载桌面主题及资源，提供建议字体/提示音、View 依赖提示 |
| UI Theme | Theme 包内的全局通用组件皮肤，所有已适配 APP 共用 |\n| APP Override | 可选的 APP 专属图标、背景及局部资源覆盖 |\n| View | 可选的 L3 独立 APP 表现层，绑定 Theme ID + APP ID + View API |
| Font / Sound | 可独立选择及更新的字体、提示音 |
| Asset | 按需共享图标、图片及动画，不要求单独包框架 |

普通 APP 只需接入一次 Prism UI，即可共用所有主题的通用组件皮肤，无需每个主题都制作专属 APP View。HiFi 的播放、索引、歌单、歌词、封面及频谱仍由同一 Core 提供；它可以进一步提供可选 L3 View，实现完全不同的播放器布局。旧 APP 无需强制升级。

用户选择服务器主题后，设备下载并验证核心桌面包，按本机已安装 APP 下载主题 L1 通用组件资源，以及可选 L2 专属覆盖和 L3 View。无需为每个 APP 下载独立 View；没有 L2 时使用通用 L1，没有兼容 L3 时保留 APP 原布局，未接入 Prism UI 的旧 APP 使用自带界面。前台 APP 不热替换 View，下次启动采用新的匹配。断网、缺卡、主题损坏时内置 FLUX 仍作为救援桌面。下载不阻塞 UI，不抢占后台音乐资源。

外部桌面与 View 的执行方式（候选 WAMR AOT 或受限布局）须先通过技术验证；尚未确定二进制格式，不假定独立 AOT 模块可以共享 C 指针或线性内存。所有可执行分包必须校验可信来源、权限、版本及资源完整性。

## APP 通用主题适配原则\n\n采用三级模型：**L1 通用主题组件（普通 APP 首选）→ L2 APP 专属资源覆盖（可选）→ L3 独立 APP View（高级可选）**。主题包提供统一按钮、图标、背景、字体角色、卡片、列表、滑块、开关、导航、对话框和进度等组件皮肤。APP 保留自己的页面布局和业务逻辑，只通过 prism-sdk 的语义组件 API 使用当前主题。prism-themes 管理全局皮肤、可选 APP 覆盖和少量 L3 View；prism-apps 不需要为每套主题重复制作完整界面。HiFi 可作为 L3 高级适配示例。详细接口、资源组织、回退和验收见开发计划第 5.1、14 章。\n\n## 多仓库工程与 Aster 复用

| 仓库 | 职责 | 来源/状态 |
| --- | --- | --- |
| [PrismOS](https://github.com/a505283042/PrismOS) | 固件、Shell、运行时、内置 FLUX、系统 ABI | 已继承 aster-firmware |
| [prism-sdk](https://github.com/a505283042/prism-sdk) | SDK、编译、打包、部署及契约副本 | 已继承 [aster-sdk](https://github.com/a505283042/aster-sdk) |
| [prism-apps](https://github.com/a505283042/prism-apps) | APP Core、默认 View、AppStore、StoreServer | 已继承 [aster-apps](https://github.com/a505283042/aster-apps) |
| [prism-sim](https://github.com/a505283042/prism-sim) | 原生桌面与 WASM 模拟、预览、截图及录屏 | 已继承 [aster-sim](https://github.com/a505283042/aster-sim) |
| [prism-themes](https://github.com/a505283042/prism-themes) | 桌面主题、全局通用 UI 皮肤、可选 APP 覆盖及独立 View、图标、动画及提示音 | 0d 已初始化，外部主题待实现 |
| [prism-fonts](https://github.com/a505283042/prism-fonts) | 字体源、cpfont 转换、字形集合及许可 | 0d 已初始化，字体迁移待实施 |
| [prism-releases](https://github.com/a505283042/prism-releases) | 统一资源索引、版本、签名及发布产物 | 0d 已初始化，发布未启用 |

优先完整继承已有 SDK、APP 和模拟器的 Git 历史、测试与许可证，不重建 AOT 工具链，不更改旧 APP ID 或 Aster ABI 4.5.0。系统 ABI 以固件 contract 为权威，通过原导出/导入工具同步 SDK；APP View 契约由各 APP 版本化维护并发布至 SDK。原 AppStore、StoreServer 和静态分发工具用于后续扩展 Theme/View 等资源类型，前台商城不等于已支持后台自动下载。模拟器使用 WASM 预览，不代替 S31 AOT 真机性能验证。

建议同级工作区存放各仓库，使用固定版本及显式依赖路径。保留内置 FLUX、救援字体、旧安装路径及首次开机资源；新发布地址、权限和签名未配置前不启用继承的发布流程。完整继承基线、职责、许可及协作规范见开发计划第 13 章。

### 固定版本联调（0e）

七仓库按同级目录组织；权威依赖版本见 `config/prism-workspace.lock.json`，其中六个外部仓库使用精确 SHA，固件使用固定源码 SHA（允许仅更新指定集成元数据的后续提交）。分支名称仅作来源记录，不能代替锁定的 SHA。

在已按清单检出且无跟踪文件修改的 PrismOS 目录运行：

```powershell
py -3.13 -X utf8 tools/check_workspace.py
```

Windows + WSL 混合开发时，如果 Windows Git 把 Linux WASI SDK 的符号链接误报为类型变化，使用已验收的 WSL 方式（以下为 `D:/ESP32` 工作区示例）：

```powershell
wsl -d Ubuntu -- env GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=true python3 -X utf8 /mnt/d/ESP32/PrismOS/tools/check_workspace.py
```

此设置仅针对本次命令，跟踪文件修改仍会导致失败，不改变全局 Git 设置。

`--require-clean` 还会拒绝未跟踪文件。检查只读取 Git 状态和契约，不下载、编译、改写用户 SD 卡或烧录。独立的 GitHub Actions 契约工作流也执行严格检查。0e 期间继承的固件/SDK/模拟器发布任务保持禁用，生产资源下载地址不变。

### S31 兼容回归（0f）

采用已经合并的 main 和 0e 锁定依赖，以 Linux x86-64（含 WSL）离线构建代表性 APP 的 RISC-V AOT 包及独立 WASM 调试包。使用未存在的新输出目录，既不覆盖日常 APP 构建产物，也不部署/烧录设备。Windows PowerShell 示例：

```powershell
$run = "p1-3-3-0f-" + (Get-Date -Format "yyyyMMdd-HHmmss")
wsl -d Ubuntu -- env GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=true python3 -X utf8 /mnt/d/ESP32/PrismOS/tools/compatibility_regression.py --out "/mnt/d/ESP32/PrismOS/artifacts/$run"
```

查看输出目录的 `report.json`、`logs/`、`aot/dist/riscv/fakepod-s31/` 及 `wasm/dist/riscv/fakepod-s31/`。使用 SDK 原校验器并检查实际 AOT/WASM、板型、资源清单及哈希；HiFiPlayer 专用字库不进入 APP 包。离线包 PASS 不能代替 Windows GUI 或 S31 真机验收。本轮 Windows GUI 与 HiFiPlayer 实际运行由用户确认；S31 代表性 AOT 安装启动、GFX 1000 次和 Surface 40 次生命周期及内存复核通过，重复部署复测通过。保留 WAMR 内存告警、历史传输超时与未覆盖项目，详见开发计划 13.13。

## 开发路线

| 阶段 | 内容 | 状态 |
| --- | --- | --- |
| P0 | 原版基线验证 | S31 用户确认通过 |
| P1.1 | 公共 UI Shell 转发 | 通过 |
| P1.2.1–P1.2.4 | 生命周期、输入、电源、应用目录、公共设置 | 通过 |
| P1.3 | 静态主题注册及安全切换 | 功能及性能回归通过 |
| P1.3.1 | 主题及内存诊断 | 命令验证通过 |
| P1.3.2 | 生命周期隔离、音频资源保护及压力测试 | 140 次切换及内存回归通过 |
| **P1.3.3.0a–0f** | **多仓库初始化、Aster 继承及兼容基线验证** | **0e、0f 限定范围验收通过（2026-12-20）** |
| P1.3.3 | 外部 Theme / APP View 分包架构设计 | 待开发 |
| P1.4.1 | 外部桌面运行技术验证 | 待开发 |
| P1.4.2 | 本地主题包、通用 2D 场景与主题生命周期 | d.11 双历史整合候选；S31 schema 2 与正式安装仍待完成 |
| P1.4.3 | 第二套正式可安装主题（含全局 UI 皮肤） | 待开发 |\n| P1.4.4 | Prism UI 公共组件库 | 待开发 |\n| P1.4.5 | 普通 APP 通用主题适配验证 | 待开发 |
| P1.5.1 | HiFi Core / 默认 View 分离 | 待开发 |
| P1.5.2 | 可选 L3 版本化 APP View 接口 | 待开发 |
| P1.5.3 | 外部 View 加载与 ID 绑定 | 待开发 |
| P1.5.4 | 默认回退及独立 HiFi 主题 View | 待开发 |
| P2 | 独立字体包 | 待开发 |
| P3 | 独立提示音包 | 待开发 |
| P4.1 | 统一资源安装、版本管理及回退 | 待开发 |
| P4.2 | 静态服务器主题及 View 索引 | 待开发 |
| P4.3 | 主题及 APP View 依赖自动下载 | 待开发 |
| P4.4 | 主题商城及个性化设置 | 待开发 |
| P4.5 | 完整系统验收 | 待开发 |

详细边界、接口候选、实施任务、安全约束及验收矩阵见 [开发计划 v0.5.1](docs/DEVELOPMENT_PLAN.zh-CN.md)，为当前唯一实施计划。

## 当前实机状态（2026-11-24）

- [整合基线 8664f26](https://github.com/a505283042/PrismOS/commit/8664f26f23fb911f01aa4a6f186d01d8e1e9c3c1) 包含 Aster 主线/F1（2ff46e1）、G1（9655a48）、H1（e97f82f）最终优化，准备工作及 P1.1/P1.2 按原顺序保留。H2 封面优化未实施。
- P1.3（b204f47）：S31 24 次切换成功，FLUX benchmark 18.3→18.2 FPS，PPA/LCD 错误为零，生产 LCD PIPE 恢复 ON。
- P1.3.1（ca6157e）：内存及主题统计命令实机通过。
- P1.3.2（c043bb6）：累计 140 次切换成功，纯桌面 100 次 internal_free 133091→133119 B、PSRAM 14669664 B 不变；FLUX hide 净释放 577584 B PSRAM、12 个分配块；最后按后台播放测试流程执行的 20 次切换，内部 RAM 97915 B、PSRAM 13597776 B 保持不变；原 player start -16 未复现。
- 以上为用户提供的 S31 实机日志结论，不能等同全平台或全部异常路径通过。后台音乐听感、重启恢复、完整 APP 返回及主机测试/其他板型仍待补充确认；早期内存下降的具体分配来源未完全追踪。

## 已实现诊断命令（ESP-IDF）

```text
aster ui theme status
aster ui theme flux
aster ui theme fairy   # 仅启用 PRISM_ENABLE_FAIRY_EXPERIMENT 的构建
aster ui theme stats
aster ui mem
aster ui theme trace on
aster ui theme trace off
aster ui theme stress 100
aster ui theme stress stop
aster ui bench 8
aster ui pipe status
```

stress 从空闲 FLUX 开始，默认交替 Fairy（须编译且资源存在），支持 2–200 的偶数切换次数，100 次即 50 次往返，每 10 次报告内存；停止时保留当前主题。测试期间不要操作桌面或启动 APP。trace 默认关闭，记录 hide/init/show/frame/KV 阶段采样，不是分配调用栈追踪。比较相同主题、页面及播放负载的预热后当前空闲量、连续块、对象及定时器数。原生 DAC 独占时跳过旧 UI 提示音，保留硬件仲裁；主题切换不触发 APP 返回音。

## 开发原则

- 保留 Aster ABI 4.5.0 旧应用兼容、原 APP 安装路径、WAMR、现有 HAL/BSP 和 LCD 16 行乒乓流水线。
- 单一 UI 所有者、单一活动桌面、无每主题常驻全屏缓冲；后台音乐状态不随主题切换重置。
- 外部代码受权限、版本及资源约束，可信签名/清单校验后方可执行；不加载任意本机代码，不建通用插件框架。
- 复用现有存储、下载、安装、字体和音效基础设施；本地可用先于网络发布，不重建 SDK 工具链或独立服务器；继承现有 SDK、APP、模拟器和分发工具。
- 下载暂存、校验、原子提交，运行版本不可覆盖；串行有界下载，音频优先，失败不影响默认界面。
- 保持首次初始化 11 项协议及旧默认下载源兼容，不格式化用户 TF 卡；无网络亦可启动。
- 每阶段独立中文提交、测试及回退，不同时重构核心、HAL、实时音频及下载协议。

## 开发文档

- [PrismOS 开发计划 v0.5.1：独立 APP 功能与可下载主题生态](docs/DEVELOPMENT_PLAN.zh-CN.md)
- [原始 Aster 项目说明](docs/ASTER_UPSTREAM_README.md)
- [现有平台适配接口](docs/platform-adapter-api.md)
- [现有首次开机流程](docs/first-boot-setup.md)
- [现有下载源配置](docs/distribution-config.md)

项目新增说明、开发记录及测试报告统一使用中文，技术标识和命令保留原文。

## 编译与开发基线

参考版本：[Aster 提交 2ff46e11](https://github.com/a505283042/aster-firmware/commit/2ff46e11bb63f12b613fc7fc071a6014d243b832)。

按各板卡原有构建说明及 SDK 版本编译；独立发布配置完成前不触发继承的 firmware-v* 固件发布工作流。

## 版权与许可

PrismOS 保留原始 Aster Git 历史、许可证及版权声明。详见 [LICENSE](LICENSE)、[NOTICE.md](NOTICE.md) 及第三方许可文件。主题、字体、音效及其他资源必须确认合法分发权并保留必要署名。
