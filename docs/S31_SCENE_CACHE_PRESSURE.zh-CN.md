# P1.4.2d.20e — 真实缓存预算压力专项验收
真实资源 40+11 的全量切换、12 项天气及最终生命周期 9/9 均已通过 96K/24 FLAC 真机验收，idle 随机行为窗口观察到 16 次动作。真实资源最大人物帧 84,240 B，原始资源正常负载下没有触发整个缓存 arena 的预算回收，不等于回收功能失效。
本专项不改固件、音频、缓存策略和 3 MiB 限额。生成独立 PAL/PAC/PZC1 合成资源包，两个人物/两个宠物，各一个 64x64 和一个 256x256（两帧 10 FPS），昼夜两个完整背景。使用合法事务切换，保持原有 19l 分配与 QoS。理论双背景 + 小角色双 bank + scratch + 两缓存 = 2,763,064 B；大角色双 bank 增长 737,280 B，若不回收则为 3,500,344 B，高于 3,145,728 B，故预期触发真实预算回收。实际观测以固件计数和 arena 字节数为准。测试画面是两矩形，不是原主题。
## 操作步骤
从 PrismOS 根目录 PowerShell，SD 卡实际盘符以 F 为例。先关机取卡；不要在设备挂载 SD 时操作文件。模拟器固定素材目录不变。
```powershell
$out = "artifacts/fairy-baseline"
$fixture = "$out/cache-pressure-sd"
py -3.13 tools/s31_scene_cache_accept.py make --fixture $fixture
py -3.13 tools/s31_scene_cache_accept.py install --fixture $fixture --sd "F:/" --original-audit "$out/scene20-pack.json" --output "$out/scene20-cache-audit.json"
```
安装先确认原资源指纹，复制并校验临时目录，再将原目录原地改名为 prism.fairy.cache-test-original，最后启用合成资源。若存在备份/上次测试资源，拒绝覆盖。不会删除原素材或音乐；如安装失败，先核对 SD 目录，不要重复删除/覆盖。安装之后重新插卡开机，进入 Fairy（测试画面）。保持屏幕常亮、关闭快捷面板，播放至少余 46 秒的 96K/24 FLAC。关闭串口监视器。默认两角色均为 variant 1；如不是，先在搭档面板选择两个小矩形。
```powershell
py -3.13 tools/s31_scene_cache_accept.py run --port COM3 --audit "$out/scene20-cache-audit.json" --output "$out/scene20-cache-pressure.json"
```
脚本先切换昼夜，使两个 RGB565 背景 bank 常驻；确认两个完整 cache arena 暖机后，顺序切换人物最大尺寸、宠物最大尺寸，保持并观察，再切回小尺寸，确认缓存可重新使用。检查真实 cache_evictions 增长、decoded arena 缩小、最大尺寸公布、回到小尺寸时缓存可用、帧推进、PCM empty/fallback/QoS timeout、连续 96K session 与 3 MiB 上限、主题不切换；恢复时段和天气自动。缓存重新建立可按当前预算使用较少页，不强求全恢复 112 页，不要求大角色全程 10 FPS（这是瞬态压力测试，音频保护优先）。任何失败保留 JSON 与 log，不伪造 PASS。
完成后关机取卡（即使 REVIEW，也应恢复原资源）：
```powershell
py -3.13 tools/s31_scene_cache_accept.py restore --sd "F:/" --audit "$out/scene20-cache-audit.json" --original-audit "$out/scene20-pack.json"
```
恢复验证两份指纹后，以重命名恢复原目录，合成资源保留为 prism.fairy.cache-test-used。下次测试要先手动把该明确的合成目录移走。重新插卡重启，确认原角色库 40+11；无需重新导出、编译或烧录。合成资源包报告独立指纹，不能替代实际 51 角色、365 动作的验收。
封版门禁增加可选 `--cache-evidence artifacts/fairy-baseline/scene20-cache-pressure.json --cache-audit artifacts/fairy-baseline/scene20-cache-audit.json`。审核真实快照、独立 fixture 指纹与原资源指纹关系，仅实际 PASS 才可满足淘汰证据。仍需人工确认真实听感、视觉与自动时钟切换；不自动打标签。

## 真机结果及离线复核
原始真机报告 SHA256 `d5b60532e68ad52955f46e31ce5435bbb27bcb3541b71f149555e33439792794`；fixture audit SHA256 `e0a64e762b2a9e0d7e3b06664a86c93e8cf656e226df22a1dbf41fc335c3a310`。9/9 案例通过。64x64 两角色暖机 live 2763064 B，两个 256x256 角色发布后 live 2583064 B，decoded arena 917280→0 B（cache_evictions 0→1），compressed arena 917472 B 始终保留。首次缩回小人物后 decoded arena 重建到 794430 B，随后宠物缩小阶段 compressed block_hits 58→62，SD IO 仍 22 次累计值，最终 4 秒观察稳定双 bank 命中；全程 PCM empty/fallback/QoS timeouts 0，内存峰值 3131704 B（未超过 3145728 B）。大角色保持窗口平均 10.048 FPS/角色。

初版报告 REVIEW 的唯一原因是仅观察最后 4 秒的 codec 计数，两个已缓存帧在显示 bank 之间正常循环，根本不需重新解码。新规则使用实际已重建 arena 后的缩小过程和保持窗口，验证真实 reuse，未放松音频/预算/回收要求。离线复核保留原始快照和源 SHA256，不删除无关错误：
```powershell
py -3.13 tools/s31_scene_cache_accept.py recheck --report artifacts/fairy-baseline/scene20-cache-pressure.json --audit artifacts/fairy-baseline/scene20-cache-audit.json --output artifacts/fairy-baseline/scene20-cache-pressure-verified.json
```
已用原始报告离线复核 PASS。2027-01-01 用户明确确认听感、Studio/真机视觉与实际时钟跨昼夜全部通过，完整 V1.0 封版门禁 PASS。SD 合成资源恢复仍按上述操作步骤执行，不改变验收证据。无需重跑真机或烧录固件。
