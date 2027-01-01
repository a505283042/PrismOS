# P1.4.2d.19l — S31 real-time scene scheduling and 10 FPS recovery
基于 19k 实测：人物 8.10、宠物 7.37、环境 4.55 FPS；Worker 11.25 ms；稳态场景读取 0；96k/24 bit FLAC PCM empty/fallback/QoS timeout 均 0。继续保留 FLUX，原 PZC1/PCL3/PAL/PAD 资源可直接使用。
- 19l.1：UI owner 每角色单槽 latest-only deadline mailbox，独立时间戳、覆盖旧的到期请求；worker 按角色掩码计算，完成银行使用每角色 ready bit 发布，正常模式默认对齐两角色时钟以合并 DMA fence 和刷新。仍为一个 worker / 双缓冲 / 事务级确认，不是同时写两个显示 bank 或二条并行线程。角色选择、昼夜、行为转换继续以一致场景事务提交。
- 19l.2：35 ms 提前派发，按最早 deadline 优先预读，同 deadline 轮换优先级；下次派发前 8 ms 不启动新的 idle 预读。正常帧使用 deadline 时间采样，避免 UI tick 抖动造成重复帧。压力时维持旧节流和 QoS，不提前派发。
- 19l.3：备用帧保留经过成功读/CRC（PZC）/转换的完整像素前缀，同一文件/帧/几何续传；不匹配时丢弃前缀，任何未完整帧不得发布。PZC 已验证页面照旧复用；不承诺在单个压缩页面解码中途续传。
- 19l.4：早派发与 LVGL pump 重叠，到 deadline 后发布；normal/请求中或已就绪时 idle wait 5 ms，其余保持 20 ms；不修改核心任务优先级、PCM/DMA/音频保护。所有 bank 写回仍等待 UI 确认，禁止无 fence 复用。
- 19l.5：非云粒子 dirty rectangles 合并上限 12（雨云仍 6），保留所有原始脏区和 24 粒子，不改变素材；200 ms 环境 deadline 保持相位，不累积晚 tick 漂移；合并可能增加局部包围盒面积，需真机对比实际刷新量。
- 19l.6：PSRAM decoded LRU 动态 16–112 页（约 128–896 KiB），预留原完整压缩 arena 与 128 KiB 余量；像素/解码/环境/缓存合计 3 MiB；必要时先回收 decoded 缓存保护压缩缓存，2 秒后才允许重新尝试。不新增完整帧 bank，不更改音频内存。页数小于 16 时不启用 decoded LRU。
- 19l.7：RGB565+A8 顺序指针分离色彩/alpha；位置不变则不重复设置 LVGL 坐标；记录 converted_pixels、resumed_pixels、publish_pixels、publish_us、publish_late_ms，结合已有 UI render/flush 诊断。没有修改 LVGL blend 核心或使用未验证的 SIMD 加速，无法从 publish_us 单独推导 alpha blend 耗时。
- 19l.8：Weather accept 新 --require-pipeline，保留熄屏/切歌采样规则。最低 9.5 FPS/角色、4.5 FPS 环境及云层作为本轮建议门槛，实际目标为角色 10 FPS / 环境 5 FPS。若固定动作是单帧，需要注明，不能人为增加相同帧发布次数。先快速雨/雪/雾测试，随后 12 项全天候测试，96k/24 bit FLAC 必须无 PCM empty/fallback/QoS timeout，并检查音频听感。不要用计数缺失或跨 session 的窗口宣称通过。
## 验收命令
从 PrismOS 根目录，设备在 Fairy 首页屏幕常亮，播放长 96k/24bit FLAC，关闭串口监视器。
```powershell
py -3.13 tools/s31_weather_accept.py --port COM3 --expect-rate 96000 --require-pcl3 --require-perf --require-stream --require-pipeline --min-actor-fps 9.5 --min-env-fps 4.5 --min-cloud-fps 4.5 --period day --weather rain --weather snow --weather fog --seconds 5 --output artifacts/fairy-baseline/weather-19l-quick.json
```
全量验收去掉 period/weather，输出 weather-96k-19l.json。对比 19k 每角色 requests/frames、coalesced/unchanged、resumed_frames/pixels、cache_evictions、publish_mean_us/late、ENV damage_rects、UI bytes/render_us、CODEC io_calls。全部实测前不宣称达到 10FPS。
