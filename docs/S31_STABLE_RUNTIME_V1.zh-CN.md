# P1.4.2d.20 — Stable Scene Runtime V1.0 RC
状态：候选版；完成测试工具与冻结基线后，必须等待 S31 真机验收，不能直接发布正式 V1.0。

## 20a 基线
冻结 19l 真机 96k/24 FLAC 的 12 项天气/时段报告，见 [机器可读基线](baselines/s31-19l-96k.json)。默认 10 FPS 人物/宠物、5 FPS 环境；不降低目标帧率，不修改 PCM、DMA、音频任务、19l 双缓冲/预读调度、资源协议。FLUX 保留默认救援桌面。

历史素材盘点 47 原始分组、365 动作、5905 图；实际已报告 40 人物 + 11 宠物（51 选项）。最终以当前导出 PAL 及索引为准。人物、宠物、背景都是 Fairy 内资源，不是独立主题。

## 20b–h 验收流程
1. 使用当前 Studio V5.4.4 已导出素材，无需重导出，除非核验失败。模拟器目录固定：
   `D:\ESP32\prism-sim\state\desktop\fakepod-s31\shared\sd\aster\themes\prism.fairy`。
   SD 目录 `<盘符>:\aster\themes\prism.fairy`（不能是根目录 themes）。电脑和 SD 应为同一导出版本；不删除、覆盖或移动素材的只读审核。
2. 从 PrismOS 根目录，在 SD 插入电脑时（下面以 F 为示例，确认实际盘符）：
   ```powershell
   $root = 'D:\ESP32\prism-sim\state\desktop\fakepod-s31\shared\sd\aster\themes\prism.fairy'
   $sd = 'F:\aster\themes\prism.fairy'
   $out = 'artifacts/fairy-baseline'
   py -3.13 tools/audit_fairy_scene_pack.py --root $root --compare $sd --crc --output "$out/scene20-pack.json"
   ```
   逐 actor 检查 PAL/PAC/PAD2/索引、几何、帧数、各 PZC 页及 CRC，含独立页、差分页、复用页；裸文件校验长度和两份内容 SHA256（无内嵌 CRC）。哈希覆盖导出的 manifest/actor/background/layer/environment/motion 资源，不包括曲库。报告人与宠物的实际 ordinal。此校验不等于真机已播放每个动作。不得上传私人素材。
3. 烧录候选固件后关闭串口监视、Fairy 首页、屏常亮、播放 96k/24 FLAC：
   ```powershell
   py -3.13 tools/s31_scene_lifecycle_accept.py --mode sweep --port COM3 --audit "$out/scene20-pack.json" --expect-rate 96000 --all --slot person --first 1 --last 10 --output "$out/scene20-person-1-10.json"
   ```
   可按 10 个为一批；其余人物及宠物同理。最后 ID 以审核结果为准。切歌、seek、PCM empty/fallback、QoS timeout、选角 rollback、超过 3 MiB 都 REVIEW，不跨曲目伪造连续窗口。每批回到原角色组合；不需要 100 次循环。去掉 --all 则测试区间首/末和最大帧角色，并复访最大角色，记录冷读取、缓存命中、回收计数。选择使用原 UI owner 的事务及音频闸门，不写显示 bank 或绕过 QoS。
4. 暂停音频，在主页做真实条件随机行为和一跳互动：
   ```powershell
   py -3.13 tools/s31_scene_lifecycle_accept.py --mode behavior --port COM3 --audit "$out/scene20-pack.json" --expect-rate 0 --seconds 60 --output "$out/scene20-behavior.json"
   ```
   自动按 PAD 条件寻找白天 idle 随机发信号与对方可响应的搭档。记录动作启动、信号、peer-compatible 启动、fallback；若概率未触发、条件不符则 REVIEW，调整观察时长或 Studio 规则。peer-compatible 是输入事件与动作掩码匹配，不单独证明唯一因果；既有 host 测试验证一跳规则。全部动作可读由步骤 2 证明，实际逐动作播放仍需按设定预览核对。
5. 播放 96k，跟 PowerShell 提示手动进入音乐 APP、回首页、熄屏、唤醒；脚本自动测试昼/夜/恢复真实时间及 FLUX 往返，APP/FLUX 检查 worker 和像素资源归零，熄屏检查暂停，唤醒检查恢复。实际日出/日落边界需观测真实时钟，不修改系统时间。
   ```powershell
   py -3.13 tools/s31_scene_lifecycle_accept.py --mode lifecycle --port COM3 --audit "$out/scene20-pack.json" --expect-rate 96000 --timeout 45 --output "$out/scene20-lifecycle.json"
   py -3.13 tools/s31_weather_accept.py --port COM3 --expect-rate 96000 --require-pcl3 --require-perf --require-stream --require-pipeline --min-actor-fps 9.5 --min-env-fps 4.5 --min-cloud-fps 4.5 --seconds 5 --output "$out/weather-96k-20.json"
   ```
6. Studio 预览与设备实际显示核对人物/宠物位置、尺寸、背景、动作状态、控件、昼夜；听感无卡顿；实际时钟自动切换。在真机出现 cache_evictions 前不能把大角色回收标为已验收；原有 19l host 测试另验证缓存槽边界及 LRU 淘汰。未观察到回收或随机行为时，增加针对性场景，不为造计数降低音频保护。
7. 封版门禁：`tools/scene_release_gate.py --audit ... --sweep ... --sweep ... --behavior ... --lifecycle ... --weather ... --output ...`（每个批次重复 --sweep）。真实听感、视觉、时钟确认后添加 --visual-confirmed。必须 PASS 才能讨论正式标签，脚本不自动发布或打标签。报告中的 pack fingerprint 是电脑/SD 审核证据，不是固件密码学证明；测试期间不要更换 SD 资源。建议保留烧录固件准确提交号与每个阶段原始报告。


## 20e 缓存预算压力专项（无需重新烧录）
51/51 角色与 12/12 天气、9/9 生命周期已通过；原素材没有触发整个 cache arena 回收。使用独立合法 PAL/PZC1 合成资源包触发生产分配路径，见 [专项验收](S31_SCENE_CACHE_PRESSURE.zh-CN.md)。专项工具及 host 解析/备份恢复测试通过，真机实际回收仍待报告。原素材及固件不改动。
