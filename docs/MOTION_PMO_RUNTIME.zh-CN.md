# P1.4.2d.19b–i — PMO 图层运动集成候选

## 资源协议及部署
可选 `motion.pmo`，固定目录 `aster/themes/prism.fairy`。PAL/PAC/PAD/PEN/PZC 与现有 manifest 不改；旧资源没有 PMO 则维持稳定原样。Studio V5.4 保存同一 V5 工程格式，PMO 由编译器产生，不需手工编辑二进制。

- PMO/1 little endian header: `<4s4B2I` magic PMO1, track count ≤26, sprite kind=0..8 或 255（无）, day/night tint strength 0..96, day/night RGB 24-bit。
- 每轨 `<4B` target (0 背景、1 人物、2 宠物、3..10 Widget、11 后景、12 前景), day/night mask (1..3), loop (0 repeat/1 once/2 pingpong), key count (2..8)。
- 每关键帧 `<IhhHhBB` 时间 ms、相对原始位置 dx/dy、scale 千分比、角度 0.1°、opacity 0..255、出段 easing 0..4。起点 0，终点 200..600000，末帧 easing=0。重复 target/period 拒绝；位姿和精灵 FPS 独立。
- 人物、宠物、前/后景位置±128 px、scale 500..1500、angle ±45°，中心轴；Widget 位移±24，仅非交互 Widget 在 runtime 生效。互动控件保持既有 hit box。背景必须 1000..1100，禁止旋转/透明度变化，使用安全超扫和量化后偏移夹紧。
- 可选 16×16 RGB565+A8 planar 粒子贴图，768 bytes；实际天气决定 PEN 效果，替换指定一种效果的几何形状，不修改真实天气服务，也不提高当前天气/时段 24 粒子上限。
- 文件尾部 2 个 `<4H` 矩形 x,y,w,h（全零=未配置）。有尺寸时，附 `motion/rear.rgb565a8` / `motion/foreground.rgb565a8`，planar RGB565+A8，单图≤128×128；两图合计≤98304 bytes。后景在背景和人物之间，前景在人物和环境之间。两张图通过 mount worker 一次装载；不完整、格式错误则整个可选 PMO 回退静态原布局。

## Runtime 与性能保护
- UI owner 根据独立时间轴对现有 PAL 图片对象更新 transform 和 image opacity；底层帧 cache identity 仍为原 path/帧/原始尺寸及锚点，不因几何变化触发读取。UI 不接管 worker 或像素 bank；使用原显示 drain、回收和 FLUX 救援。
- 运动最高 10 Hz，背景及染色最高 5 Hz；环境维持原 5 Hz；覆盖页面、触摸、PCM pressure 非 NORMAL 或 QoS 不允许时暂停可选运动/光照时间推进。人物基础序列仍由原 10 FPS worker 和 QoS 管理。背景全图变换和 LVGL 软件 rotation/recolor 仍有渲染开销，不能宣称零成本或真机无卡顿。
- 染色仅人物和宠物，day/night RGB/strength 可分别设置，8 秒三角脉动，未启用时无额外染色。不是逐像素实时灯光或阴影系统。
- 两层图片计入 renderer+codec scratch 的 3 MiB 准入预算、统计 live/peak 计入图层；粒子贴图和轨道为 mount job 元数据（PSRAM），LVGL 自身临时 transform 缓冲不在像素预算中。卸载显示 drain 后清除 image cache，再回收 job。
- Studio V5.4: 运动标签、关键帧表、示例、时间定位、循环、缓动、昼夜光照、独立前后景、透明粒子图片、撤销/重做、直接导出及既有固定目录部署。编辑模式显示基准布局，交互预览显示轨道。Studio 不等价于真机 LVGL 图像采样。当前非任意多图层、非逐粒子贴图、非事件驱动入退镜、非交互 Widget transform；这些为后续工作。

## 验收
本地主机通过 23 scene contract、8 Prism2D、9 Fairy/PAL/PAD/稳定路径、6 PZC、1 PEN、1 board renderer；Studio 15 项主机测试通过，Tk GUI 1 项缺 display 跳过。白天/夜晚 Studio 导出实际 C parser 交叉验证通过。新增 native 脚本 `desktop/smoke_scene_motion.py` 检查 PMO mount、人物位姿、sprite/前后景、PCM 模拟压力、昼夜恢复、缺图 fallback 与 FLUX 释放；完整原生 CI、Windows GUI 及 S31 真机编译和 96kHz/24bit 音频实测待执行。没有改变音频核心/DMA/采样率，不标记 d.19i 真机通过。
