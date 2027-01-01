# S31 Fairy 真机天气 / 昼夜验收

在动态 Fairy 场景主页打开「搭档」，选白天/夜晚及晴朗、多云、阴天、下雨、下雪、雾。
关闭面板再观察，遮挡面板期间环境动画主动节流。选择「自动」和「真实天气」恢复正常模式。
测试仅覆盖场景的天气与昼夜资源，不修改城市、系统时钟、播放器设置或 SD 文件，重启恢复自动。

串口控制（设备终端）：
```
aster ui fairy test cloudy day
aster ui fairy test rain night
aster ui fairy stats
aster ui fairy test auto auto
```

电脑 PowerShell，关闭串口监视器后，在 PrismOS 根目录执行：
```powershell
py -3.13 tools/s31_weather_accept.py --port COM3 --seconds 5 --require-pcl3 --output artifacts/fairy-baseline/weather-idle.json
py -3.13 tools/s31_weather_accept.py --port COM3 --expect-rate 96000 --seconds 5 --require-pcl3 --output artifacts/fairy-baseline/weather-96k.json
```
第二条先播放足够长的 96 kHz/24 bit FLAC 并返回 Fairy 主页。默认测试 6 种天气 × 2 个时段；
测试单项可加 `--weather cloudy --period day`，多项可重复 `--weather`。
报告包含实际应用环境状态、环境更新 FPS、角色帧率（诊断可用时）、快照的堆内存、PCM 和 QoS 数据。
PASS 要求 12 项（或选定组合）均通过、自动恢复已获确认；音频测试要求同一播放会话、
无新增软件 PCM 空缓冲与资源调度超时。串口采样无法证明 DAC 无可闻卡顿，需人工听感与画面验收。
PCL3 只检查已加载版本及缓冲诊断，云遮罩视觉轮廓需人工确认。
如果异常断开，重新进入面板恢复真实天气/自动或重启设备。
