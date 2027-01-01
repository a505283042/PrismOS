# P1.4.2d.19j — S31 Scene Performance

基线：weather-96k.json，12 个组合；角色平均约 4.50 FPS（目标 10），环境平均 3.90 FPS（目标 5），白天雨/雾 0.78/0.20 FPS。PCM empty/timeout=0。第一项跨曲末尾，旧脚本重复使用首快照导致 12 项 REVIEW。不能从稀疏快照确定跳帧的唯一根因。

## 实现
- 19j.1 云层与非云粒子分别发布。云遮罩 fence 或容量失败时只保留旧云层，雨雪花叶等仍更新；过渡时合计不超过 24。分别记录 covered / QoS / drain / capacity；天气与昼夜必须在两层均提交后标记 applied。
- 19j.2 云遮罩几何键不含颜色/透明度，色彩仍由绘制描述符使用；按行裁剪 PCL3，2-bit alpha 精确乘积，整组全透明/不透明快速路径，背景变换按坐标轴预计算。未改变 PCL3 分辨率、颜色、资源协议。
- 19j.3 人物宠物各自 100 ms 目标截止时间，初相位错开 50 ms，共用原单 worker；超期合并，不排积压帧；原压力档位/音频许可保留，压力时保持原串行节流。预读轮转公平。
- 19j.4 每层粒子 dirty rect 逐个加入、相邻且联合面积合理才合并，绘制先判断 clip；同 UI tick 成功 DMA drain 复用，绝不省略跨 tick fence。LVGL 仍负责实际刷新；这是粒子 dirty rect 优化，而非全屏驱动重构。
- 19j.5 PZC 64×8190B = 524160B 可选 PSRAM LRU；只缓存已过 CRC 的角色页面，重复 payload 与非差分基准可复用，背景不污染缓存。资源优先，3 MiB 像素/缓存预算内分配，超预算释放可选缓存；退出时 join 后释放。无 SD 格式或 Studio 迁移。
- 19j.6 ENV 分原因计数 / cloud FPS / mask reuse / dirty 面积；CODEC 读取时间/字节/次数、纯解码与 CRC 时间、worker 等待在内耗时；SCENE 双角色请求/发布、drain 次数/耗时/错误。UI render/flush 既有微秒计数用于对比。真实 S31 使用微秒 IO/CPU 计时，host 只有毫秒精度；计数是累计值，用无符号差分。
- 19j.7 验收逐天气等待同采样率/位深/codec、PCM/QoS active、剩余时长足够；跨会话窗口保存 diagnostics 并重试当前天气，不把之前歌曲状态传播到后续组合。单窗口音频空缓冲、超时、fallback、进度差仍为硬检查。不代表换歌边界自身音频已经验收。
- 19j.8 主机测试及真机脚本。未测实机前不能宣称达到 10 FPS 或已经消除雨/雾异常。

## 真机（PowerShell，从已配置 ESP-IDF 的 PrismOS 根目录）
原 system-scene 构建目录及原 SD 资源继续使用。保留 PCM、I2S、Audio QoS、FLUX 救援桌面。
先关闭串口监视器，返回 Fairy，无面板，播放足够长的 96k/24bit FLAC。
```powershell
py -3.13 tools/s31_weather_accept.py --port COM3 --expect-rate 96000 --require-pcl3 --require-perf --seconds 5 --output artifacts/fairy-baseline/weather-96k-19j.json
```
先复测异常天气可加 `--period day --weather rain --weather fog`。
默认通过线 8 FPS 角色、4 FPS 环境/云层（目标仍 10/5），可通过 --min-actor-fps 9 --min-env-fps 4.5 --min-cloud-fps 4.5 收紧。实际 10/5 目标仍待验证。
对比旧 JSON 的帧率及堆内存，重点检查 skip_covered、skip_qos、skip_drain、skip_capacity、cloud_updates、CODEC reuse/base_hits/io_us/decode_cpu_us、SCENE drain_errors。无新增 PCM empty、fallback、QoS timeout，实际听感无卡顿；检查 PCL3 云前景遮挡，雨/雾不冻结，FLUX 释放缓存。
