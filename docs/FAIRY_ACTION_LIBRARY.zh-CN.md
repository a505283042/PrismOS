# P1.4.2d.13 — 全动作资源库、待机行为与互动

现有 Fairy/PAL/1、PAC/1、FLUX、音频引擎和 ABI 不改。Studio V4.2 在普通 PAL/1 资源之外，按角色导出可选 PAD/1 侧车与全部动作。旧 12b 固件可读基础层，忽略 PAD；13 Runtime 读取没有 PAD 的旧资源时照常播放三个基础状态。没有新增主题。

## 契约
- `actors/a-{slot}-{ordinal}.pad`：16 字节 little-endian `<4s6H`，PAD1、版本1、slot、actor ordinal、动作数(1–32)、判定间隔秒(1–120)、触发概率(0–100)。
- 每动作 20 字节 `<10H`：x,y,w,h,frames,fps,weight,repeats,cooldown,flags。单帧允许行为 FPS 1–5；运行时 sprite 单帧 FPS 0。权重 0 支持导出但不随机播放；重复 1–5；冷却 0–600 秒；flags bit0 响应对方、bit1 触发对方。位置、尺寸、长度与 PAL 约束一致。
- 动作索引从1开始，像素路径由 slot/actor/action 编号生成：`layers/ac-{slot}-{ordinal}-{action}.rgb565a8`。人类可读名称保留 actor-index.json。每次仅加载两个活动角色索引，各最多32条；不扫描整个 SD 动作库。原有基础三个动作文件独立保留以兼容 12b，因此有额外 SD 占用。
- 可选侧车丢失/无效：退化为三状态；额外帧缺失或读取失败：在 staging bank 重建基础状态，不发布半成品，必要时使用既有 FLUX 恢复。
- 日间、停止播放时才随机触发；音乐播放/夜间基础状态优先。逻辑时钟仅在允许的 tick 前进，最大步长200ms；5 FPS 上限。一轮动作按帧数/重复次数结束后回待机。对方在空闲时可以响应一次，不递归触发。不会打断已经在播的自主动作来响应。权重与冷却独立。
- 只在现有后台 worker 读取，沿用两条持久文件流、8KiB 分块、PCM/压缩音频水位协调以及双 buffer 发布。每角色只保留当前显示帧，不预载所有动作，也不新增独立下一帧缓存；3MiB 像素缓存硬上限不变。动作索引、调度状态随 PSRAM job 释放。
- Studio V4.2 兼容 4.0/4.1 工程，启用全动作输出与配置，默认 Joy/Happy/Talk/Action 参与随机；Sad 仍可作为基础睡眠动作；权重0的动作也导出。内置背景仍无需旧包。旧 PRAC 兼容候选仍仅提供三状态，因为它不是原始全动作序列帧。

## Windows 模拟器验收
使用新分支 firmware 和 prism-sim：
```powershell
cd D:\ESP32\prism-sim
py -3.13 desktop/build_native.py --firmware ../PrismOS --wsl Ubuntu --scene-runtime --fairy
py -3.13 desktop/smoke_scene_action_library.py --core build/desktop-windows/aster-desktop-core.exe --firmware ../PrismOS
```
Studio V4.2 直接导出并启动，用包含 PAD 的独立新 state。模拟器 SR ? 输出 person_action/pet_action、person_starts/pet_starts、action_fallbacks，0 表示基础状态。自动 smoke 检查压力延迟、角色互动、夜间中断、缺额外资源退化及 FLUX 回收，不代表真机音频无卡顿。

## S31 真机验收（待执行）
先保留 FLUX 可恢复；备份 SD 旧资源。使用之前验证过的 IDF 环境构建当前分支并烧录，不改 PCM、I2S、DMA。将新包解压至 SD 根目录，设备静止时操作，不直接覆盖正在读取的目录。日间 Fairy 停止音乐观察 60s；人物欢快行为/宠物回应；切换音乐与夜间检查基础状态；先在 FLUX 再 Fairy 播放同一段 MP3 44.1k 和 FLAC 96k/24bit，各60s（曲长不足可缩短）。观察听感、内部 RAM、DMA、PSRAM、是否异常回退或重启。串口日志 scene-action: catalog/slot/optional frame rollback。真实播放卡顿与否必须由设备验证。
