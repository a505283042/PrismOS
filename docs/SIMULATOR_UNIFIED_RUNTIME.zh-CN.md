# P1.4.2d.12s — 模拟器统一运行时

Windows/Linux native 的 `--scene-runtime` 构建直接编译 S31 的
`theme_scene_s31.c`、schema 2 parser、`prism_scene_board.c`、Prism2D
和当前 Audio QoS/资源调度策略。不再额外实现一套同步动画/资源切换逻辑。
宿主适配只有内存分配（malloc 模拟外部内存）、真实线程/join、虚拟 SD 文件锁、
两个注入水位和可取消的读取延迟；UI owner、双 bank、选择提交、失败恢复、
挂载取消、3 MiB 像素预算及 5fps 上限与 S31 相同。
板端 CMake 开关、FLUX 默认救援和既有音频实现没有改动。

## 开发模式
- `--scene-runtime`：在 S31 460x460 模拟器测试真机同款异步后端，
  使用固定 Fairy 资源 ID `prism.fairy`。
- `--scene-engine`：独立构建原 desktop reference renderer，仍支持高级天气、
  轨迹/粒子及 dirty rect 对照测试。两者不能在同一 native core 注册同名路由。
- `--fairy` 可与两者单独组合，保留旧 PRAP 路径。
- Qt 启动时使用同名 `--scene-runtime`，提供时段、搭档、模拟 PCM、
  SD 延迟以及场景诊断入口；真实 Qt media playing 只驱动场景播放状态，
  模拟 PCM 水位不会改变 Qt 音频本身。
- 真实 S31 的栈、DMA、PSRAM 速度、SDMMC、显示 drain 和 96kHz 音频质量
  不能由 host 推断；实际 host malloc 并不是物理 PSRAM。
- 新的 backend 仍是实验路由，不能把更换人物/宠物当成换主题。
