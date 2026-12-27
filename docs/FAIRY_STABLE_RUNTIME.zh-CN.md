# P1.4.2d.13f — Stable Runtime Integration

基线对比：真机听感通过的 17a55189（音频栈布局分支）是 6bc1e259（13）的祖先。音频核心、PCM/I2S/DMA/预读及 audio CMake 路径未发生变更。13f 保留这些源码，不能据此代替真机重新验收。独立工作分支；FLUX 保持默认救援。旧 PRAC/PRAP Fairy 和非 PAL schema-2 合成测试路径不移除。

## 实现
- 在相同 PAL/PAC/PAD 资源契约和异步 worker 上复用原 Fairy 的渲染模型：静态 RGB565 背景、人物及宠物各自的 LVGL image、独立前后帧。PAL 不分配整屏软件合成 canvas。不修改主题 ID、SDK ABI、音频码率或内存策略。SD 原资源直接使用。
- PAL 底层是 interleaved RGB565A8；以 8190 字节 scratch 分块转为原 Fairy 使用的 planar RGB565 + A8，最多驻留两个背景和每角色两个有界帧。像素硬上限仍为 3 MiB，包括转换 scratch。UI owner drain 后仅替换变化的图层，背景不变则不换描述符；实际 LCD 刷新面积由 LVGL 决定，尚待 S31 测量。
- 复用原自适应 governor（恶化立即、恢复需 250ms），警告/临界不提交新动画工作；保护态降帧及错峰；88.2/96k 以上保守最多每秒两次单角色请求（各约 1fps，同源帧允许跳过）。模式/角色变化不必等两个 actor 的动画帧同步。当前进行中的正式读取仍沿用既有 PCM/压缩水位 checkpoint；可选下一帧预读只在停止播放、正常压力时执行，一次一个角色，不重复失败，不排队堆积；切换/压力/退出可在块边界取消预读。
- 人物宠物选择及已有 PAD 随机行为与单跳响应不变；搭档面板增加自动/白天/夜晚（本次启动记忆，不改变主题 ID，不写 KV）。SD 背景时间与睡眠状态同步。进入 APP 调用原有 hide/stop 和 app_tick reap，释放后日志明确打印；不增加后台 worker。
- `aster ui fairy stats` 输出可选 FAIRY SCENE 记录，主机脚本支持 prism.scene、APP 状态、独立图层预算与 worker 释放检查。计数是 UI 最近交付快照，不是瞬时 DMA 数据或 DAC 欠载证明。

## 验收（物理机尚未通过）
1. 重启在 FLUX，未进入 Fairy，使用同一首 96k/24bit FLAC，播放器前台/主页分别检查 20 秒；使用已验收 384 KiB PCM、APLL、DMA16/256、DMA-aware、psram-prefer。先验证音频基线，若仍卡顿，停止新增功能排查音频。
2. 当前固件可冷启动 FLUX 后切换 prism.scene，SD 使用 Studio V4.2.1 的 aster/themes/prism.fairy 原路径。白天无播放观察随机行为，与宠物联动，切独立人物宠物和手动昼夜，恢复自动。不必重导 8751 帧或修改 SD。
3. 同一首 FLAC，运行以下短验收（关闭串口终端）。基线只衡量软件进度、水位和 PCM 空事件增量；仍必须听音。

```powershell
py -3.13 tools/s31_fairy_baseline.py --port COM3 --seconds 20 --interval 2 --label flux-player96 --expect-theme flux --expect-app foreground --require-scene-released --expect-rate 96000 --expect-codec flac --expect-pcm-buffer-kib 384 --require-audio-qos --expect-i2s-clock apll --expect-i2s-dma-desc 16 --expect-i2s-dma-frames 256 --steady-audio --max-pcm-empty-events 0 --output artifacts/fairy-baseline/13f-flux-player96.json
py -3.13 tools/s31_fairy_baseline.py --port COM3 --seconds 20 --interval 2 --label fairy96 --expect-theme prism.scene --expect-app launcher --require-stable-scene --expect-rate 96000 --expect-codec flac --expect-pcm-buffer-kib 384 --require-audio-qos --expect-i2s-clock apll --expect-i2s-dma-desc 16 --expect-i2s-dma-frames 256 --steady-audio --max-pcm-empty-events 0 --output artifacts/fairy-baseline/13f-fairy96.json
py -3.13 tools/s31_fairy_baseline.py --port COM3 --seconds 20 --interval 2 --label fairy-player96 --expect-theme prism.scene --expect-app foreground --require-scene-released --expect-rate 96000 --expect-codec flac --expect-pcm-buffer-kib 384 --require-audio-qos --expect-i2s-clock apll --expect-i2s-dma-desc 16 --expect-i2s-dma-frames 256 --steady-audio --max-pcm-empty-events 0 --output artifacts/fairy-baseline/13f-fairy-player96.json
```

等待进入 APP 数秒再采样，不能将曲尾 EOF 或换曲当作同一连续播放。若试听有卡顿，即使软件报告 CAPTURED 也不通过。正常情况下旧动画缓存诊断为 0，新 FAIRY SCENE 用于独立图层。APP 中 worker=0、live=0。最后 FLUX↔Fairy、APP 往返 3–5 次即可，不要求 100 轮。
