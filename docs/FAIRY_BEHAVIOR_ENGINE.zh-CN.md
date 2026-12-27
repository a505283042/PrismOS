# P1.4.2d.16 — 通用行为引擎 / PAD/2

基线：P1.4.2d.14 的音频优先场景 Runtime，保留 FLUX 救援、10 FPS 正常动画、
独立人物/宠物/背景选择、异步流式资源和 Widget/1。人物与宠物仍为两个独立槽位；
不是一个角色一个主题。本阶段不改 PCM、I2S、DMA、SD 读块或任务栈。

## 协议

`actors/a-<slot>-<id>.pad`：little-endian，16 字节头 `<4s6H>`（PAD2,2,slot,id,count,interval_seconds,chance_percent）。
每条 26 字节 `<13H>`：x,y,w,h,frames,fps,weight,repeats,cooldown_seconds,flags,events,conditions,priority。
最多 32 条；flags bit1=通知搭档，bit0 为 PAD1 响应兼容标记；PAD2 响应由事件位控制。
事件位：1 随机待机、2 搭档响应、4 点击当前角色、8 音乐开始、16 音乐停止、32 白天、64 夜晚。
条件位：1 白天、2 夜晚、4 未播放、8 播放中。昼夜及播放分别至少选一项；两组同时满足。
优先级 0–15。权重 0 表示资源可导出但不自动触发。原有 `layers/ac-<slot>-<id>-<action>.rgb565a8` 不变。
PAD1 仍可读取，映射到白天未播放条件、随机/搭档事件及优先级 0。损坏的可选 PAD 或动作回退基础状态。

## 调度

- 只有最高合格优先级参与权重抽取；严格更高优先级的事件才可打断当前动作。
- 冷却、重复次数、随机间隔与概率；显式事件不使用随机概率。
- 当前条件不再满足时回归基础 idle/music/sleep；夜晚可以配置显式行为。
- 搭档信号最多一次传播，搭档来源的响应不再次发信号。两槽独立调度。
- 点击由 UI owner 提交有界 bitmask（角色矩形命中）；资源 worker 消费。无动态队列，
  不积压跨场景事件，音频压力阻塞时丢弃本次事件、暂停动作进度，不补播。
- 仅当前选中角色目录和双缓冲帧常驻；无新线程/堆分配于调度 tick。
- 正常 FPS 仍为 10（静态动作除外）；实际帧率受原 QoS governor 管理。
- 不支持任意脚本、任意数量演员、复杂表达式或任意延时动作链。后续按需扩展。

## 验收

主机 C 测试覆盖 PAD1/PAD2、音乐/夜晚条件、优先级打断、冷却、音频门控、搭档一次传播、
基础回退、可选行为在音乐状态下实际渲染及释放；继续执行稳定 PAL、48 人物流式选择、Widget 测试。
真机需以 96 kHz/24-bit FLAC 和 44.1 kHz MP3 验收听感、PCM 水位、DMA/内部 RAM、
动画正常压力 10 FPS、人物/宠物/背景独立切换；不得将主机测试当作真机结果。

Studio V5.1 输出 PAD2。模拟器资源固定：
`D:\ESP32\prism-sim\state\desktop\fakepod-s31\shared\sd\aster\themes\prism.fairy`。
不引入 V2–V4 编辑器，只允许同代 V5 工程自动补充新字段。
