# P1.4.2d.12b — Dynamic Actor Streaming Library

Fairy 仍是同一主题，资源 ID prism.fairy，Shell 暂用 prism.scene。FLUX、PCM、I2S/DMA、音频 QoS 不变。模拟器先行。

## 一次批量构建（本地，不上传素材）

原始图无需重排。PowerShell 在 PrismOS 仓库：

```powershell
# $raw 可以沿用上一轮文件夹选择得到的实际路径
if (-not $raw -or -not (Test-Path -LiteralPath $raw -PathType Container)) {
    Add-Type -AssemblyName System.Windows.Forms
    $dialog = New-Object System.Windows.Forms.FolderBrowserDialog
    $dialog.Description = "选择原始5905张序列帧所在的文件夹"
    $dialog.SelectedPath = "$env:USERPROFILE\Desktop"
    if ($dialog.ShowDialog() -ne "OK") { throw "取消选择素材目录" }
    $raw = $dialog.SelectedPath
}
py -3.13 -m pip install Pillow
$state = "D:\ESP32\prism-sim\state\scene-fairy-library"
$sd = Join-Path $state "fakepod-s31\shared\sd"
$out = Join-Path $sd "aster\themes\prism.fairy"
py -3.13 tools/build_fairy_streaming_library.py `
  --legacy "$env:USERPROFILE\Downloads\PrismOS_Fairy_Local_Assets_v0.1.zip" `
  --raw $raw `
  --out $out
Get-Content (Join-Path $out "library-report.json")
```

输出是新目录。既有 scene-fairy 状态和旧 PRAC 素材不变。可复用已解压旧 PRAC 目录替代 ZIP。输出目录已存在则拒绝，任一选中角色资源失败不发布半成品；不要直接覆盖运行中的 SD 主题目录。

根据之前 47 个分组的扫描报告，默认 40 个数字组作为人物候选，6 个字母组作为宠物候选；boss 分组拆为 5 个有 stand 动作的动物（hedgehog、hedgehog2、skunk、skunk2、wildpig）。对应 51 个原始角色候选，含原始搭档共预期 41 人物 + 12 宠物 = 53 个角色资源。此分类按文件名推断，不是视觉身份确认。可重复传 `--person BOBO` / `--pet 201101` 覆盖某个角色归属；可用 `--exclude boss/wildpig` 明确排除。不可静默跳过损坏资源。

人物/宠物的 stand→idle、joy→music、sad→sleep。boss 动物只有 stand 可安全作为三个状态的替代，其余战斗动作暂未接入。原素材的全部动作仍留在源目录，完整索引保留 365 动作的元数据，本构建只转换当前支持的三状态。统一画布缩小与底部居中锚点沿用 12a，仍需视觉核验。默认原始搭档锚点无变化。

## PAL/1 文件格式和 worker 生命周期

- `manifest.json`：普通 schema2，6 个默认动作层，2 个时间区间，兼容旧版静态场景；没有把全部演员塞进去。
- `actors/library.pal`：12 字节 little-endian `<4sHHHH`，magic PAL1、版本 1、人物数量、宠物数量、保留 0。每 slot 1–128 个。
- `actors/a-{slot}-{ordinal}.pac`：48 字节 little-endian，12 字节头（PAC1, 1, slot, ordinal, 0）+ 3×12 字节 clip（x,y,w,h,frames,fps 各 uint16）。顺序 idle/music/sleep；几何、FPS、帧数严格验证。路径由 slot/ordinal/state 生成，绝不接受 descriptor 指定外部路径。像素资源是 `layers/ly-{slot}-{ordinal}-{state}.rgb565a8`。
- `actor-index.json`：PC 侧 ordinal 到原始 ID 的映射，只有打开 Qt 选择器时有限读取；MCU 不读此 JSON。ordinal 为当前不可变包内 ID，不跨包稳定，不是全局角色 UUID；同一 boot APP/FLUX 回到同一包时恢复已选 ordinal。
- `actor-library.json`：完整源目录索引，`library-report.json`：构建报告，均为 PC 使用。

无 library.pal 时保持旧 schema2 行为；有合法 PAL 标记才启用，损坏头或默认资源无法装载进入 FLUX。仅支持迁移后的两时段、6 动作固定布局为 PAL/1 base；后续场景叠加/更丰富时段需扩展契约。目录最多 128×2，当前 S31 动态内存始终仅 6 个活动描述，2 个持久流句柄，单个当前帧缓存，双 canvas；原 3 MiB 像素预算仍生效。候选 PAC 及对应三动画文件长度先由异步 worker 校验；只替换目标 slot 的 3 个描述并释放旧 slot 缓存。保留显示 bank，渲染到 staging bank，UI drain 后发布。失败恢复旧描述和缓存，恢复失败才回 FLUX。音频压力依据既有 QoS 路径暂停/延迟工作；本阶段未重新调节音频任务优先级和 PCM。

## 运行与验收

在 prism-sim 仓库编译：
```powershell
py -3.13 desktop/build_native.py --firmware ../PrismOS --wsl Ubuntu --scene-runtime --fairy
.\prism-desktop.cmd --state "D:\ESP32\prism-sim\state\scene-fairy-library" --scene-runtime --scene-minute 600
```
使用模拟器顶栏「搭档」打开按类别和 ID 命名的选择器，屏幕本身也可按序号前后切换；不同 ID 的动作独立、主题 ID 不变。选择大于 8 的编号、夜间、音频模拟压力、APP 进入返回、FLUX。新资源包重建（新目录）无需再改固件。暂不支持运行中热更新/增量追加，不能用这些测试声称真机无音频卡顿。

```powershell
py -3.13 desktop/smoke_scene_actor_library.py --core build/desktop-windows/aster-desktop-core.exe --firmware ../PrismOS
```
合成数据原生 worker 验收：48 人物 + 12 宠物，选择 48/12、PCM 临界延迟、缺描述回滚、APP/FLUX 清理。主机 C 单测实际扫 48 人物，验证前 bank 不变、人物/宠物独立、读取失败回滚、播放/夜晚、像素内存上限。私有素材没有上传到 GitHub；仅使用本地旧版 ZIP 加基于实际 ID 的合成帧试构建，实际 5905 张原图仍需用户本机编包。Windows 完整构建和 S31 真机尚待验收。
