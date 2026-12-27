# P1.4.2d.12a Fairy Actor Library & Asset Migration

模拟器优先。Fairy 是同一主题（资源 ID `prism.fairy`），人物和宠物是独立 slot。FLUX 保持默认/救援桌面，不修改 PCM、I2S、QoS、DMA 或 SDK ABI。旧版 Fairy 目录不变。

## 旧素材迁移（不依赖 Pillow）

在 PrismOS 仓库执行（Windows PowerShell）：

```powershell
$state = "D:\ESP32\prism-sim\state\scene-fairy"
$sd = Join-Path $state "fakepod-s31\shared\sd"
$out = Join-Path $sd "aster\themes\prism.fairy"
py -3.13 tools/migrate_fairy_assets.py migrate --legacy "$env:USERPROFILE\Downloads\PrismOS_Fairy_Local_Assets_v0.1.zip" --out $out
```

也可以将 --legacy 指向原来已经解压的 `prism/themes/fairy` 文件夹（须含 scene.prac、日夜 ASTI、每个角色的 ASTI 文件或 a0.prap/a1.prap）。
PRAC/ASTI/PRAP 严格校验；原始 RGB565 不重采样，平面 A8 转为逐像素 RGB565A8。使用原有 PRAC 位置减去各动作锚点。支持原始 PRAC 导出；自定义 PRSC（含额外图层、位置或资源前缀覆盖）明确拒绝而非忽略。
输出目录不得存在；失败不留下半成品。无需覆盖原测试色块目录，通过新 state 启动即可。

## 不重排散图目录

```powershell
$raw = "D:\path\to\序列帧"
py -3.13 tools/migrate_fairy_assets.py catalog --raw $raw --out "$env:USERPROFILE\Desktop\fairy-library.json"
py -3.13 -m pip install Pillow
$state = "D:\ESP32\prism-sim\state\scene-fairy-library"
$sd = Join-Path $state "fakepod-s31\shared\sd"
$out = Join-Path $sd "aster\themes\prism.fairy"
py -3.13 tools/migrate_fairy_assets.py migrate --legacy "$env:USERPROFILE\Downloads\PrismOS_Fairy_Local_Assets_v0.1.zip" --raw $raw --person 201101 --pet BOBO --out $out
```

上例 ID 只是可替换的候选（未视觉确认宠物身份），不是强制搭配。可多次传 --person / --pet。扫描递归识别 character-action_frame 命名及其常见分隔符，索引中保留所有分组、动作、帧号和相对路径。索引不被 MCU 加载。boss 混合分组保留但不自动拆分；仅支持具有 stand、joy、sad 的完整组。缺帧、重帧、无透明像素或完全透明的选中图片会拒绝编包。原始散图不会批量修改。

每个 slot variant=1 是之前的真实搭档，附加角色从 2 开始。用户选择哪一个是人物/宠物，不猜测分类。散图使用三个动作的统一最大画布比例缩小到人物 156×180 / 宠物 70×75 内，底部居中为临时锚点；不逐帧裁剪以减小抖动，但不同动作本身的透明留白仍需视觉核验。legacy 锚点原样保留。
当前 schema2 每 slot 最多 8 variants、整个场景最多 32 layers，因此本工具每次最多增加 8 个角色（同时每 slot 最多增加 7 个），总计最多 10 个含默认搭档。其余目录可索引，尚不能在设备里即时从完整库分页选择。后续需要按需载入 actor manifest 才能打破当前限制，而不是扩大常驻数组。

## 状态与运行

新增 schema2 `when: "idle"`，仅停止播放时可见；原 always/playing 语义不变。每个 slot 每时刻只有一条 active clip。
06:00–20:00：stand/旧 idle；20:00–06:00：sad/旧 sleep；音乐播放优先（任意时刻）。tap/action 保留在旧素材中但尚未接入新场景交互。原始素材按 5fps 编包；legacy 保留不超过 10fps 的标记，S31 worker 仍遵循既有 5fps 默认上限和 QoS 自适应策略。

在 prism-sim 中重新编译 core 后启动：
```powershell
py -3.13 desktop/build_native.py --firmware ../PrismOS --wsl Ubuntu --scene-runtime --fairy
.\prism-desktop.cmd --state $state --scene-runtime --scene-minute 600
```
模拟器工具栏可切换时刻、播放状态（模拟）和人物/宠物；真实使用通过播放器状态设置。仍保留现有 APP / 设置 / FLUX 按钮，本阶段不改 UI 布局。

## 验收
```powershell
python -m unittest discover -s tests -p test_fairy_migration.py -v
```
测试使用主机 C 编译器和 synthetic fixtures（无用户素材入库）；Pillow 用于散图用例。另在本地用既有真实 ZIP 转换，C renderer 四状态转换通过，像素内存 live 峰值 1,365,396 B，释放后 live=0。不是 S31 真机内存或音频性能测量。
