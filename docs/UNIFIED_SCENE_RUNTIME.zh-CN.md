# P1.4.2d.11 统一开发基线：验收与边界

本阶段将音频性能基线与 d.10 场景源码统一到独立 Git 分支，不直接发布或修改 main。

| 目标 | 路径 | 资产 |
| --- | --- | --- |
| S31 默认/回退 | FLUX | 固件内置 |
| S31 实验 | Fairy + 异步 PRAP | 现有 SD prism/themes/fairy |
| S31 可选旧外部验证 | prism.preview | schema 1，仅显式打开 |
| Windows/Linux native | prism.scene | schema 2，Studio d.10 |
| Windows/Linux native | Fairy | 原 PRAP，兼容验收 |

在模拟器同一次构建启用两个实验路径：`py -3.13 desktop/build_native.py --firmware ../PrismOS --scene-engine --fairy --wsl Ubuntu`。
旧 Fairy 命令使用 FA（查询、stats、day/night、fairy/flux），schema 2 的 F 选择独立资源 ID；M 切主题。原 Fairy 单独构建支持 F 兼容别名。

真机使用既有 96kHz 编译参数（PCM 384 KiB、APLL、DMA16、QoS、DMA planner、DMA-aware 与 PCM stack psram-prefer，Fairy ON）。不得设置 PRISM_STORYBOOK_POC=ON；先关闭 PRISM_EXTERNAL_THEME_POC，避免未实测路径干扰对照。

复测：FLUX/Fairy 96kHz 听感、短量主题切换/APP 进出；运行既有 s31_dma_planner.py 和 s31_fairy_baseline.py；继续记录 PCM stack 真实位置/回收和内部、DMA 最大连续块。无须 100 轮实机压力。原资源不需重新导出。任何卡顿或启动故障直接回到 17a55189 原验证分支。

d.11 尚未关闭 S31 schema 2 通用合成 gate；不宣传全场景真机统一。下一步将异步资源读取和显示 drain 连入 schema 2 生命周期，复用音频 QoS，迁移 Fairy 数据而非重写音频核心。
