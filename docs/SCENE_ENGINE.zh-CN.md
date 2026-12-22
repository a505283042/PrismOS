# Prism UI 场景引擎 — P1.4.2d.1

## 目标与运行边界

统一外部主题的渲染协议。每套主题是 SD 卡上独立的数据资源，不需要专用 C 主题实现。实验 desktop shell 只注册一个数据引擎 `prism.scene` 与现有 FLUX 启动/故障救援入口。选择 `prism.storybook`、`prism.flux` 或其他主题资源 ID 并不改变引擎代码。原 schema 1 Storybook 资源、旧 layout.json 不是新引擎的兼容格式。物理板已有固件开关不动；在真机安全与性能门通过前不移除现有 FLUX 或其他硬件主题。

当前使用 `--scene-theme prism.<name>` 指定资源身份，程序每次启动显式发送选中的 ID。Shell 保存的是 `prism.scene` 路由而非资源 ID；不指定有效资源 ID 不会默默加载另一套主题，而是救援 FLUX。主题目录发现、持久化具体主题身份、安装签名/生命周期、在线天气、正式分层原画均在后续阶段。

## schema 2

目录 `/SD:/aster/themes/<id>/manifest.json`。必须匹配 manifest.id。字段示例见 `tests/fixtures/theme_scene/manifest.json`。最大 manifest 16 KiB，ASCII 严格 JSON，无未知键/重复键/代码/路径逃逸。屏幕当前限定 S31 460×460。

- `sky`：dawn、morning、afternoon、dusk、night 五张纯天空 RGB565，路径 `backgrounds/bg-*.rgb565`，每份恰好 423200 字节。只加载当前一张。
- `layers`：最多 32 个小图层，前后顺序由数组定义，均为 `layers/ly-*.rgb565a8`（小端 RGB565 两字节加独立 alpha 一字节，帧顺序连续）。每图层 `x,y,width,height,frames,fps`，1 帧的 fps 必须 0，多帧最高 10 帧/秒、最多 16 帧。完整几何及移动范围必须在屏幕内。
- `role`：celestial/cloud/landscape/tree/ground/character/foreground/weather/effect；角色标签本身不改变绘制顺序或执行权限。
- `periods`：位掩码，清晨1/上午2/午后4/黄昏8/夜晚16；31=全部。时段按 05:00 / 08:00 / 12:00 / 17:00 / 20:00 边界。
- `weather`：位掩码，未知1/晴2/多云4/阴8/雨16/雪32/雾64；127=全部。组合通过按位或：例如白天太阳 periods=15, weather=7；阴雨雪雾不显示太阳。
- `when`：always 或 playing；与时段和天气掩码同时生效。
- `motion`：still / sway-x / sway-y；travel、cycle_ms（still 均 0；其他为正数，周期 200–600000ms）。从给定坐标到 travel 的有界往返运动，不需要多帧位移素材。角色姿态单独使用帧动画。
- `ui`：brand/clock/date/status/apps/settings/rescue/catalog 八个位置矩形 [x,y,w,h]；day_text、night_text、panel_bg、panel_fg、panel_surface、panel_accent 为 24 位 RGB 整数。系统 APP 列表、设置和救援操作由 C UI owner 提供，不允许主题调用任意系统命令。按钮最小触控尺寸、互不重叠且不遮挡目录面板。当前采用固定系统字体大小，下一阶段增加字体/样式选择。
- 雨雪仍用程序粒子；新版引擎不再压暗全屏、不再用矩形模拟雾。多深度雾应作为半透明纹理层提供。太阳/月亮、光照颜色、雨伞/积雪均由独立资源和掩码组织。

## 缓存和安全

实验默认 2 MiB，可选 1/2/3 MiB；硬上限 3 MiB 不可由 manifest 提高。验证 5×7×2 个可达状态的实际 expanded ARGB8888 峰值（背景 423200 + 同时激活图层全部帧每像素4B + 16KiB 预留），所有文件都精确长度预检，即便当前天气不显示。激活状态切换时先释放离开状态的图层，再加载进入状态的图层，未变图层复用，因此不会同时持有两套天气缓存。按 UI owner 更新位置/帧，失效帧缓存后再更新描述符；主屏隐藏/APP 进入释放所有缓存。发生读错误或内存分配失败回到 FLUX，无静默接受旧格式。缓存预算不包括字体、UI 对象和显示缓冲；不是 S31 RAM/PSRAM 全系统测量。

`F <id>` 选择资源根、`G 1|2|3` 设置实验档位（仅引擎未挂载时）、`G ?` 查询当前 schema/limit/resident/peak，`D <minute>` / `J <weather> <playing> <motion>` 预览状态。无 APP ABI 变化。

## 验收

- C 合约严格解析、UI 矩形、多个主题 ID、32 层位掩码、所有时间天气音乐状态、色彩展开、峰值/拒绝、运动边界、粒子控制测试。
- Native LVGL synthetic diagnostics：两个独立主题根，同一个引擎、不同 UI 按钮位置/天空与景物色；太阳/月亮/天气条件、位置移动、层级覆盖、实际缓存峰值与卸载/APP 返回、错误资源回退。
- Windows 本机视觉验收、正式原画分层、S31 真机 dirty-region/TE/PSRAM/96kHz 音乐并发仍待进行。合成诊断素材仅测试显示管线，不是最终手绘 UI。

2026-12-22 CI 证据：原生 LVGL 构建及统一引擎两套独立主题数据、图层像素运动/遮挡/时段天气、UI 动作、1 MiB 缓存峰值/卸载及旧格式/非法资源回退均通过 [native scene gate](https://github.com/a505283042/prism-sim/actions/runs/51076839601)；[跨仓库精确锁与兼容门](https://github.com/a505283042/PrismOS/actions/runs/51076892169) 整体通过。首轮夹具因固定云朵探针未在 100ms 节流下覆盖预期位置失败，修改为同一屏幕坐标实际颜色的进入/离开验证，重跑通过。其余完整 Qt/SDK/固件流水线及 Windows/S31 实机尚未确认。
