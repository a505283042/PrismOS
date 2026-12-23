# Prism UI 场景引擎 — P1.4.2d.1

## 目标与运行边界

统一外部主题的渲染协议。每套主题是 SD 卡上独立的数据资源，不需要专用 C 主题实现。实验 desktop shell 只注册一个数据引擎 `prism.scene` 与现有 FLUX 启动/故障救援入口。选择 `prism.storybook`、`prism.flux` 或其他主题资源 ID 并不改变引擎代码。原 schema 1 Storybook 资源、旧 layout.json 不是新引擎的兼容格式。物理板已有固件开关不动；在真机安全与性能门通过前不移除现有 FLUX 或其他硬件主题。

当前使用 `--scene-theme prism.<name>` 指定资源身份，程序每次启动显式发送选中的 ID。Shell 保存的是 `prism.scene` 路由而非资源 ID；不指定有效资源 ID 不会默默加载另一套主题，而是救援 FLUX。主题目录发现、持久化具体主题身份、安装签名/生命周期、在线天气、正式分层原画均在后续阶段。

## schema 2

目录 `/SD:/aster/themes/<id>/manifest.json`。必须匹配 manifest.id。字段示例见 `tests/fixtures/theme_scene/manifest.json`。最大 manifest 16 KiB，ASCII 严格 JSON，无未知键/重复键/代码/路径逃逸。屏幕当前限定 S31 460×460。

- `sky`：dawn、morning、afternoon、dusk、night 五张天空或合成远景 RGB565，路径 `backgrounds/bg-*.rgb565`，每份恰好 423200 字节。只加载当前一张。
- `layers`：最多 32 个小图层，前后顺序由数组定义，均为 `layers/ly-*.rgb565a8`（小端 RGB565 两字节加独立 alpha 一字节，帧顺序连续）。每图层 `x,y,width,height,frames,fps`，1 帧的 fps 必须 0，多帧最高 10 帧/秒、最多 1024 帧（d.5；有限索引及文件偏移保护，不是主题包大小限制）。完整几何及移动范围必须在屏幕内。
- `role`：celestial/cloud/landscape/tree/ground/character/foreground/weather/effect；角色标签本身不改变绘制顺序或执行权限。
- `periods`：位掩码，清晨1/上午2/午后4/黄昏8/夜晚16；31=全部。时段按 05:00 / 08:00 / 12:00 / 17:00 / 20:00 边界。
- `weather`：位掩码，未知1/晴2/多云4/阴8/雨16/雪32/雾64；127=全部。组合通过按位或：例如白天太阳 periods=15, weather=7；阴雨雪雾不显示太阳。
- `when`：always 或 playing；与时段和天气掩码同时生效。
- `motion`：still / sway-x / sway-y；travel、cycle_ms（still 均 0；其他为正数，周期 200–600000ms）。从给定坐标到 travel 的有界往返运动，不需要多帧位移素材。角色姿态单独使用帧动画。
- `ui`：brand/clock/date/status/apps/settings/rescue/catalog 八个位置矩形 [x,y,w,h]；day_text、night_text、panel_bg、panel_fg、panel_surface、panel_accent 为 24 位 RGB 整数。系统 APP 列表、设置和救援操作由 C UI owner 提供，不允许主题调用任意系统命令。按钮最小触控尺寸、互不重叠且不遮挡目录面板。当前采用固定系统字体大小，下一阶段增加字体/样式选择。
- 雨雪仍用程序粒子；新版引擎不再压暗全屏、不再用矩形模拟雾。多深度雾应作为半透明纹理层提供。太阳/月亮、光照颜色、雨伞/积雪均由独立资源和掩码组织。

## 缓存和安全

实验默认 2 MiB，可选 1/2/3 MiB；硬上限 3 MiB 不可由 manifest 提高。验证 5×7×2 个可达状态的实际 expanded ARGB8888 峰值（背景 423200 + 同时激活图层 min(frames,2) 帧每像素4B + 16KiB 预留），所有文件都精确长度预检，即便当前天气不显示。激活状态切换时先释放离开状态的图层，再加载进入状态的图层，未变图层复用，因此不会同时持有两套天气缓存。按 UI owner 更新位置/帧，失效帧缓存后再更新描述符；主屏隐藏/APP 进入释放所有缓存。发生读错误或内存分配失败回到 FLUX，无静默接受旧格式。缓存预算不包括字体、UI 对象和显示缓冲；不是 S31 RAM/PSRAM 全系统测量。

`F <id>` 选择资源根、`G 1|2|3` 设置实验档位（仅引擎未挂载时）、`G ?` 查询当前 schema/limit/resident/peak，`D <minute>` / `J <weather> <playing> <motion>` 预览状态。无 APP ABI 变化。

## 验收

- C 合约严格解析、UI 矩形、多个主题 ID、32 层位掩码、所有时间天气音乐状态、色彩展开、峰值/拒绝、运动边界、粒子控制测试。
- Native LVGL synthetic diagnostics：两个独立主题根，同一个引擎、不同 UI 按钮位置/天空与景物色；太阳/月亮/天气条件、位置移动、层级覆盖、实际缓存峰值与卸载/APP 返回、错误资源回退。
- Windows 本机视觉验收、正式原画分层、S31 真机 dirty-region/TE/PSRAM/96kHz 音乐并发仍待进行。合成诊断素材仅测试显示管线，不是最终手绘 UI。

2026-12-22 CI 证据：原生 LVGL 构建及统一引擎两套独立主题数据、图层像素运动/遮挡/时段天气、UI 动作、1 MiB 缓存峰值/卸载及旧格式/非法资源回退均通过 [native scene gate](https://github.com/a505283042/prism-sim/actions/runs/51076839601)；[跨仓库精确锁与兼容门](https://github.com/a505283042/PrismOS/actions/runs/51076892169) 整体通过。首轮夹具因固定云朵探针未在 100ms 节流下覆盖预期位置失败，修改为同一屏幕坐标实际颜色的进入/离开验证，重跑通过。其余完整 Qt/SDK/固件流水线及 Windows/S31 实机尚未确认。


## P1.4.2d.3 可选扩展：遮挡、局部光照、独立人物/动物

schema 仍为 2；无扩展字段时行为与 d.1 相同。五张 sky 底图允许包含合成城堡和远景，不再要求纯天空。仍为小端 RGB565，每张 423200 B。

| 字段 | 约束与含义 |
|---|---|
| manifest.lighting | 可选，恰好五组 `[RGB24, strength]`，按 dawn/morning/afternoon/dusk/night 顺序。strength 0–255，默认 0；建议白天仅 0–40 微调，夜间单独画面优先。 |
| layer.lit | 可选整数 0/1，默认 0；1 表示按当前时段混色，BGRA 每个 RGB 通道线性混合，A8 不变。只在装载时执行，时段变化读原素材重新混色，不累积。 |
| layer.occluder | 可选整数 0/1，默认 0；1 表示静态背景回填遮罩。frames=1、fps=0、motion=still、when=always、lit=0、slot=0；RGB565 输入颜色忽略，从当前天空/城堡背景对应矩形取 RGB，保留输入 A8。可用 periods/weather 控制显示。 |
| layer.slot | 可选整数 0/1/2，0 普通层、1 人物槽、2 动物槽。非零要求 role=character 且 variant 非零。同一槽的所有图层必须在 layers 中连续，不允许跨公共层重进。 |
| layer.variant | 可选 0 或 1–8，slot=0 时必须 0；每槽编号从 1 连续，不允许缺号。每个变体在全部 70 状态至少有一个活动层。 |

遮罩在远云上、近云下，透明区域保留远云，实心区域恢复背景。必须使用与当前底图匹配的轮廓及裁剪位置；若五时段轮廓不同，可各自输出遮罩并通过 periods 选择。软边 Alpha 是把已绘制远云与背景线性混合，并非重新构建独立城堡图像；PS 需要检查半透明边缘。遮罩按普通展开缓存计费，不新增全屏图。灯效不照亮其他图层，不是光线追踪；建议独立夜间 periods=16 的半透明窗灯层。白天角色/宠物/树草可 lit=1，独立夜间版 periods=16 不着色。按照角色槽位分组导出，雨伞/音乐附件也要放在所属角色槽及变体。

`V ?` 返回 person/pet 可用变体数、各 active 编号及 phase（0 idle、1 exit、2 enter）；`V 1 2` 选择人物 2、`V 2 2` 选择动物 2。预览 toolbar “角色”选择，忙时拒绝请求；默认 variant=1，未定义槽为 0。采用已有 UI-owner 动画时钟，400ms 出场与 400ms 入场，淡化和至多 24px 水平位移（人物向左/动物向右）；不需要专门帧即可演示，实际走路/眨眼/尾巴等必须另制动画素材。动画关闭时立即换角。APP 返回到同一资源身份时保留已生效的角色选择；尚无磁盘持久化或外部角色包安装器。

所有 cache profile 使用两槽独立最大活动变体，而非所有变体的总和；非活动层先卸载，时段改变释放所有 lit/occluder 并从原始文件重建。保持背景单缓冲，与现有所有素材预检和失败回退一致。默认 2 MiB，不突破 3 MiB 硬上限；仅 Windows/native 实验。Studio 下一版负责从 PS 导出图层、裁剪位置、深度和角色变体，以及逐时段预览；角色独立资源包与持久化选择后续实现。

## P1.4.2d.4：Prism 2D 合成器（同一 schema 2）

本阶段不改变资源导出格式。新增独立 [2D 渲染架构](PRISM_2D_ENGINE.zh-CN.md)，由纯 C 合成器管理 packed RGB565A8 精灵、混合、背景回填遮罩与脏矩形。Windows 用 `--scene-renderer 2d` 选择实验后端；同一资源可用默认 `lvgl` 作为回归参考。2D 原生 adapter 的不可变背景和合成画布各 423200 B，都计入实验缓存预算；不直接启用物理 S31。角色动画及 UI 壳保持已有行为，不增加 SDK ABI。



## P1.4.2d.5：磁盘规模与运行时驻留分离（2026-12-23）

主题目录/素材包不设固定容量门槛，不再以旧 512 KiB 或 3 MiB 运行时预算限制完整文件。每个主题仍限制 manifest 16 KiB、最多 32 层、每层 1–1024 帧（多帧 1–10 FPS）、460×460 范围及严格文件名。全部帧的精确文件长度仍为 width×height×frames×3，最长单层文件 650035200 B，超过契约/存储或整数校验即拒绝，不接受任意文件。

- 静态层及两帧短动画完整驻留；3–1024 帧长动画使用两个等尺寸帧 bank（当前画面、下一次需求的 staging），按时钟计算目标帧，再 seek/read 该帧。仅成功读取及扩展/着色后发布新 bank；相同帧不重复读取、跨帧跳转及循环末尾直接定位，无累计追帧。暂未实现提前预取或异步 I/O。
- 所有清单文件即使非当前状态也需按完整长度预检；每次流式帧读取重复 stat、范围检查、seek、分块精确读取（最多 32KiB/次）、关闭。错误走原安全回退；非活动层、主题隐藏、APP 交接释放 bank。不可并发修改正在挂载的素材。
- 每状态的驻留 packed/expanded 预算分别为每像素 3/4 字节 × min(frames,2)，加一张当前背景和 16KiB reserve；2D native 额外加 423200B 合成画布。仍对 70 状态及人物/宠物各最大变体做验算，默认 2MiB、最高 3MiB，运行时实际申请再次检查。不将文件大小当作内存大小，也不允许任意驻留。
- 例如 160×180×60 帧的文件为 5184000B，而 expanded 双帧 bank 仅 230400B；packed 为 172800B。当前仅同步 native adapter。真实 S31 需验证 SD I/O 调度、UI drain/TE、低优先级预取、音频优先及超时/掉帧；未通过不得打开板端新路径。
- 当前阶段不提供额外角色独立包、动作状态机或签名安装器；所有现有 schema 2 字段/ABI 不变。

## P1.4.2d.7：精灵路径（Prism2D 实验）

在 schema 2 图层中新增 `motion:"path"`，其他现有必填字段保持。动作帧文件仍是原来的 RGB565A8，每帧相同源宽高；轨迹与动作帧 FPS 相互独立。示例（鸟素材名及尺寸仅示意）：

```json
{
  "path": "layers/ly-bird.rgb565a8",
  "x": 0, "y": 180, "width": 48, "height": 32,
  "frames": 6, "fps": 8,
  "role": "effect", "periods": 15, "weather": 7,
  "when": "always", "motion": "path", "travel": 0, "cycle_ms": 0,
  "anchor": [500, 500],
  "track": [
    [0, -40, 235, 500, 255],
    [1800, 170, 185, 1400, 255],
    [3600, 500, 205, 400, 255]
  ]
}
```

- track 每项为 `[ms, x, y, scale_permille, opacity]`。2–8 项，首项时间 0，时间严格递增，末项 200–600000ms；屏幕锚点 x/y 允许 -460..920；scale 100..2000 为 0.1–2 倍，opacity 0..255。源宽高与每个关键帧缩放后的宽高均 ≤128；四舍五入到整数像素，最少 1px。线性插值后从末项时刻回到 0；要无跳变，首尾姿态相同或均在屏外。
- anchor 可省略，默认 [500,500]（中心）；[500,1000] 表示底部中心，适合落地角色。x/y 原字段仍定义原素材在参考画布的合法位置；路径坐标是运行中的锚点而非左上角。track/anchor 不允许存在于 still/sway，path 必须有 track 且 travel/cycle_ms 为 0；静态背景回填遮罩禁止路径。
- 运行时最近邻采样，仅在需要绘制的区域访问原始精灵像素；路径透明度乘角色过渡透明度，再乘原图 Alpha。图层顺序、天气和时段仍由旧规则决定。完全离屏或全透明的层停止当 tick 的需求读，仍遵守已挂载资源驻留预算，不承诺释放其缓存；重新入屏恢复当前动作帧。
- 当前仅 2D 后端支持，LVGL 参考 renderer 拒绝含路径清单并回退。动画 tick 仍约 100ms，暂停与已有 UI 生命周期一致；无新增 ABI、无外部可执行脚本、无真机默认启用。Scene Studio 路径编辑/导出、非线性轨迹、旋转、通用粒子发射器留待后续；可先手写 manifest 验证。
