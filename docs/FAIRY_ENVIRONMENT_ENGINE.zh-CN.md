# P1.4.2d.17 — 通用环境引擎 PEN/1

基于已验收的 d.16。此阶段不修改 PCM、I2S、DMA、任务栈配置或角色正常 10 FPS 目标。资源继续固定在 `state/desktop/fakepod-s31/shared/sd/aster/themes/prism.fairy`；真机 SD 为 `/aster/themes/prism.fairy`。

## 17a–17d 资源协议和渲染

可选 `environment.pen`；不存在或无效则保持原场景，不禁止 Fairy。 little-endian:
- 头 12 字节 `<4s4H>`：PEN1,1,默认天气(0未知/1晴/2多云/3阴/4雨/5雪/6雾),记录数,保留0。
- 记录24字节 `<10HI>`：kind,count,periods,weather,speed,opacity,x,y,w,h,color。
- kind 0雨、1雪、2叶、3花瓣、4萤火虫、5星光、6云、7灯光、8光晕；每种最多一条。所有条目 count 合计≤12（包括不同天气/时段），时段位1白天/2夜晚，weather 为7位掩码，速度1–5，不透明度1–255，矩形必须在460×460内，颜色0xRRGGBB。
- 独立程序化几何，圆形/圆角/细雨线与简化光晕，无全屏特效序列帧、无粒子文件流式读取、无新增任务。UI owner 保持两组静态粒子数组（384字节）；每200ms最多12个位置更新，局部失效；LVGL 对象和 draw task 仍有自身开销。覆屏或音频压力非 NORMAL 时暂停推进，不补播。
- 固定图层顺序：背景→人物→宠物→环境→Widget→系统层。效果非点击对象，不抢角色触摸。

## 17e–17f 条件及事件

Studio 默认天气 + 搭档面板天气按钮（当前会话本地循环晴/云/阴/雨/雪/雾），昼夜沿用原时间与手动模式。**无在线天气服务**；天气状态传递给原 scene planner。PAD2 新增 128雨天开始、256雪天开始、512任意天气变化。原 PAD2 仍可读取；环境事件使用原条件、优先级、冷却、单跳搭档及 QoS。仅检测稳定 worker 采样间的变化，不在首次挂载时触发；音频保护不积压动作。

## 17g Studio V5.2

环境页支持默认天气、临时预览天气、效果启停/密度、速度、颜色、透明度、区域、昼夜和天气掩码；应用之后场景预览即时更新，参加工程保存与撤销重做。V5同代工程补充默认环境字段，仍不加载 V2–V4。天气文字 Widget 仍为编辑器预览专用。云和光晕为轻量程序效果，并非照片级光照系统。

## 17h 验收

主机 `python -m unittest discover -s tests -p test_scene_environment.py`；模拟器 `desktop/smoke_scene_environment.py` 测试天气→行为、搭档、昼夜、压力停帧与 FLUX 清理。保留 d.16 回归。S31 实测 96k/24bit FLAC、44.1k MP3，观察 FAIRY ENV 计数、PCM、RAM、正常角色10 FPS目标；主机测试不等于真机实测。
