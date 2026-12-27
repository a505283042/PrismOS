# P1.4.2d.14 — Widget Engine / 1

本阶段以已定版的 13f.6 + 音乐卡片为基线，PrismOS/Prism-sim 绑定同一固件源修订。音频、DMA、PCM、I2S、PAL 动画 10 FPS 调度不改。Studio V5.0 为下一阶段 15，不在本次替换。

## 14a：协议
原有 schema=2 的 manifest.json 可增加可选顶层字段：
```json
{"widgets":{"version":1,"items":[
  {"kind":"music","rect":[20,184,226,164],"visible":1,"font":20,"opacity":230,"radius":18,"z":3,"action":"transport","day":[3552558,16775653,7640396],"night":[15986907,2307918,4743546]}
]}}
```
上面为片段，不是完整 manifest。每种控件最多一个，字段必须完整，未配置种类使用旧默认（clock/date/partner/music 可见；battery/volume/audio 默认关闭）。禁止未知类型/字段/事件、重复类型及越界；显式可见控件不能覆盖 APP/设置/FLUX 底栏。两个交互控件不允许重叠。旧版资源包无需迁移。旧固件不识别新字段，所以请保留原 manifest 备份。

## 14b/14c：控件与数据
- clock/date：现有系统时钟，默认旧位置。
- partner：搭档入口；绑定 partner 动作时打开现有角色/背景面板。
- music：现有真实播放器状态、歌曲/歌手、进度、上一首/暂停继续/下一首；transport 动作启用控制，none 仅显示。
- battery：真实电量状态，无法获取则显示 --。
- volume：真实系统音量，无法获取则显示 --。
- audio：真实播放器的采样率、位深，无法获取则显示 --。
天气、网络、蓝牙独立状态、封面、拖动进度、第三方 Widget 与多实例尚不在 Widget/1 中。

## 14d/14e：样式与事件
rect=[x,y,w,h]，460x460 屏幕像素；font=12..56（music=16..24）；opacity=0..255 仅背景；radius=0..32；z=0..15（相同 z 依固定种类顺序）。所有控件位于人物/宠物之上、系统 dock 和弹出面板之下，不支持任意跨场景图层插入。day/night=[文字RGB24,背景RGB24,强调RGB24]，音乐强调色用于按钮/进度；音乐最低尺寸200x150。action=none/settings/partner/transport，后两者分别仅限 partner/music；settings 仅文本控件。无脚本或动态代码。固定白色按钮线形图标。实际字体由系统字体服务选择。
复用现有 UI tick，正常音频水位下音乐/音频状态500ms，设备状态2s，覆盖或压力模式不刷新非必要状态；无新增线程、帧缓冲或独立音频链。静态对象数有界。支持同一 S31 后端的模拟器和真机；旧 Storybook 等仅解析协议，不会渲染 Widget/1。
## 14f
严格解析、旧清单兼容、PAL 动态角色、UI 帧缓冲像素检查、自定义位置/样式/显隐、资源释放、压力注入。真实 96kHz 音频听感、有效双角色 FPS、堆内存及触摸验收须在 S31 完成。
