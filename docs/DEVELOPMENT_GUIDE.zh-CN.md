# PrismOS 轻量开发指南

> 本文是日常开发入口。当前 P1.3.3 外部 Theme / APP View 分包仍处于待开发阶段。完整设计背景见 [开发计划](DEVELOPMENT_PLAN.zh-CN.md)，接口细节见 [参考文档](reference/)。

## 1. 先判断你要改什么

| 目标 | 首先查看 | 默认验证 |
| --- | --- | --- |
| 固件、Shell、主题生命周期 | common/、systems/、platform/、architecture.md | 主机测试 + 目标板构建 |
| APP 功能或默认 View | 对应 APP 仓库和 ABI 契约 | WASM 模拟器首帧 + 契约检查 |
| 主题资源、字体、提示音 | resources/、config/、distribution-config.md | 清单、哈希、尺寸检查 |
| 首次开机、下载、安装恢复 | common/setup/、systems/shared/setup/、first-boot-setup.md | host 测试 + 断点/失败路径 |
| 图形、显示、内存 | reference/gfx-engine.md | 固定负载性能和内存回归 |

不要先同时改核心、HAL、下载协议和 APP。先把改动归入一个边界，并写出一个可验证结果。

## 2. 最小工作区

七个仓库按同级目录放置，使用 config/prism-workspace.lock.json 中的锁定版本：PrismOS、prism-sdk、prism-apps、prism-sim、prism-themes、prism-fonts、prism-releases。

在 PrismOS 根目录执行：

    py -3.13 -X utf8 tools/check_workspace.py

WSL 环境：

    wsl -d Ubuntu -- env GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=true python3 -X utf8 /mnt/d/ESP32/PrismOS/tools/check_workspace.py

需要把未跟踪文件也视为错误时追加 --require-clean。该检查只读取状态和契约，不编译、不烧录、不修改 SD 卡。

## 3. 最短开发循环

1. 创建一个小分支，只包含一个可回退目标。
2. 先运行受影响的 host 测试或模拟器首帧检查。
3. 修改代码或资源。
4. 重复同一检查，再运行工作区契约检查。
5. 只有通过主机检查后才构建目标板或连接真机。
6. 真机验证使用独立输出目录，禁止覆盖日常构建产物。
7. 提交中记录验证命令、板型、ABI、资源哈希和未覆盖风险。

通用 APP/模拟器路径：

    python aster-sdk/tools/aster.py build <app> --aot
    python aster-sdk/tools/aster.py verify <app>/dist/<target>/<id>.ast --target <target>
    node aster-sim/src/cli.js <app>/dist/<target>/<id>.ast --headless --frames 5 --screenshot <out>.png

跨架构时必须重新构建。模拟器执行 WASM，不能替代目标板 AOT 验证。

## 4. 资源最省的默认策略

- 优先增量构建和单个受影响测试，不要每次全仓库重编译。
- 先用 host/WASM 验证状态机、布局和资源清单，再做 AOT、烧录和长时间压力测试。
- 复用 Aster SDK、APP、模拟器和既有下载器，不重复建设工具链或服务端。
- 使用固定 SHA 的联调依赖。分支名不能替代锁定版本。
- 保持单一 UI 所有者和单一活动桌面。
- 不为每个主题常驻全屏缓冲。主题切换只替换当前资源和短生命周期对象。
- APP Core 保存业务状态，View 只保存表现状态。切换主题不重置播放、索引和存档。
- 字体和图形采用按需加载、独立缓存和 LRU 淘汰，不整套预加载。
- 下载使用有界串行队列、临时文件、完整 SHA-256 校验和原子提交。音频优先，失败时保留旧版本。
- 外部可执行内容必须匹配 CPU、ABI、版本、权限和清单，加载失败不得删除可用包。
- 无网络、无 SD 或主题损坏时必须回退到内置 FLUX。

## 5. APP 与主题的最小适配

采用三级适配，按成本从低到高：

1. L1 通用组件：APP 通过 Prism UI 语义组件使用当前主题的按钮、图标、卡片、列表、字体角色和导航。
2. L2 局部覆盖：只提供确有需要的图标、背景或少量资源。
3. L3 独立 View：仅用于布局、动画或交互差异很大的重点 APP。

新 APP 默认从 L1 开始。没有匹配的 L2/L3 时必须使用默认 View。主题包不得复制 APP 业务逻辑，APP 也不得依赖具体主题 ID。

## 6. 质量门槛

提交前至少完成：工作区锁定版本检查、受影响 host/WASM 测试、资源清单与 SHA-256 检查、目标架构构建和包校验、失败回退路径检查。

涉及主题切换时额外记录切换前后内部 RAM、PSRAM、连续块和对象数量，后台音乐是否持续，正常返回、启动失败、断网、缺卡和损坏包行为，以及目标板、屏幕几何、CPU、ABI 和测试次数。

现有诊断命令：

    aster ui theme status
    aster ui theme flux
    aster ui theme probe
    aster ui theme stats
    aster ui mem
    aster ui theme stress 100

stress 100 只用于受控压力测试。不要在测试期间操作桌面或启动 APP。

## 7. 文档写法

- 可执行流程放在本指南或对应专项文档。
- 设计决策、范围和阶段状态放在开发计划。
- 稳定接口和数据格式放在 docs/reference/。
- 测试结果写入提交说明或独立报告，不复制到所有文档。

文档必须区分已实现、已验证、计划中和未覆盖。命令、路径、板型、ABI 和日期要与仓库当前状态一致。发布前运行：

    python tools/check_docs.py

## 8. 不做的事

当前阶段不引入通用插件框架，不重构 HAL/BSP、实时音频或服务注册，不建设新的动态后端，不把主题切换做成固件 OTA，也不为每个主题重复制作完整 APP 界面。先完成本地、可回退、可验证的路径，再扩大分发范围。