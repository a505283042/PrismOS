# P1.4.2d.19k — 压缩资源流式优化
基线：19j，音频链路不重构，FLUX 救援桌面保留。PZC1/PCL3/Studio 工程不变，不需要重新导出素材。
- 19k.1：PSRAM 四个索引窗口，每窗 1365 个索引项（24 B），小动作可整个驻留，大动作按窗口滑动。文件身份隔离，索引仍逐项验证。
- 19k.2/4：8 KiB 对齐压缩数据块，96 块 LRU，共 768 KiB。相邻页面和重复动作共享缓存；并非把任意大小动作全部锁定在内存。读锁分块不超过 8192 B。保留 CRC、解码缓存、失败回退。
- 19k.3：每次物理读继续检查资源调度、压缩音频及 PCM 水位；正常压力的主动 yield 最短间隔 2 ms，压力下保持原策略。禁止在锁内等待。
- 19k.5/6：单 worker 根据人物、宠物独立 deadline 优先预读；两套各自前后缓冲不变。UI 等待发布期间只允许试探读取一个压缩块，不修改正在显示的像素；UI 确认后才解码备用帧。禁止无界排队。
- 19k.7：雨天脏矩形按最小额外面积合并，云层最多 6 个、其他最多 12 个区域；粒子数量不减少，仍覆盖全部原始脏区。实际刷新量须真机确认。
- 19k.8：亮屏起点、中点、末点三次检查，熄屏窗口排除并有限重试；自动切歌也重试，不降低帧率目标。
## 内存和诊断
新增 arena 917472 B（约 896 KiB，PSRAM），含索引及压缩块。与现有解码缓存、像素、临时解码和环境资源合计仍受 3 MiB 场景预算约束；必要时先释放压缩缓存。不改变音频 DMA/PCM 缓冲。
CODEC 新字段：stream_bytes、index_hits/index_loads、block_hits/block_loads、stream_reuse_bytes、io_seeks、qos_checks/qos_yields/qos_wait_us、warm_blocks/warm_attempts、prefetch_cancels。SCENE 分别记录人物/宠物预读尝试、成功、命中。io_bytes 为实际物理读取量（包括预读），不同于 page_read_bytes。
## 验收
先以 96 kHz/24-bit FLAC 连续播放，屏幕常亮；运行 tools/s31_weather_accept.py，参数 --expect-rate 96000 --require-pcl3 --require-perf --require-stream --period day --weather rain --weather fog --seconds 5，继而执行全天候不限定 period/weather 的测试。人物目标 10 FPS，最低验收 8 FPS；环境及云层最低 4 FPS；PCM empty/fallback 和 QoS timeout 不增加；场景峰值不超过 3 MiB。对比 19j 每秒 IO 调用、实际读取、刷新字节及演员帧率。中间熄屏无法完全检测到极短熄屏再唤醒，现场应保持常亮。若超过目标仍需真机确认，不能仅凭主机测试判定通过。
