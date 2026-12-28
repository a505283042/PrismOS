# P1.4.2d.18 — PrismOS Asset Codec Engine（实验版）

沿用 d.17.2 的 PAL/PAC/PAD 与异步 worker、FLUX 救援和 PCM/I2S/DMA/QoS。PZC1 仅替换原像素文件内容，不修改逻辑尺寸、fps、锚点或路径。旧 raw 包正常读取；新压缩包需 d.18 Runtime。不要覆盖运行中的主题目录。

## PZC1
20 字节头（magic, raw, frame bytes, page=8190, count），每页 24 字节索引（offset, stored, raw, CRC32, mode, ref）。每帧独立分块，最后一块可短；raw 文件更小则不压缩。模式 0 raw / 1 有界 LZ / 2 RGB565A8 全零三元组行程（其他像素原样）/ 3 精确 64 色 6bit / 4 精确 256 色 8bit / 5 与前一帧同页 XOR 后 LZ，只允许引用独立页、无链。相同独立页复用文件偏移。任何异常索引、长度、CRC 或 token 失败不发布残帧。无线性扫描、无全动作解压；单页缓存，最多 24570 字节 PSRAM scratch，按原 3 MiB renderer 预算额外检查合计。无透明阈值、无有损量化。动作级预读仍沿用现有异步机制；本阶段未专门缓存整动作，避免与音频竞争。

## Studio V5.3
在现有 V5 工程中可分析原始图片文件容量、全透明/半透明像素及完全重复的 RGBA 帧。导出时可选择 PZC1 或 raw；报告实际编码前后容量、每种页模式及去重统计。编码保持 RGB565/A8 像素精确，无需主观抽样画质对比；完整素材的压缩率需在用户机器运行。固定 SD 路径不改。

## 验收
- Python/C 交叉解码、随机页、重复页、差分、半透明、错误 token、原始文件退化：tests/test_prism_asset_codec.py。
- 模拟器：desktop/smoke_scene_action_library.py --compressed，检查 PAL/PAD、压力门、昼夜、选择和 FLUX 回收。
- 真机：保留原 raw 包，先验证 FLUX 96k/24bit FLAC，再 Fairy raw 和 PZC1 同曲各 20 秒。使用现有 tools/s31_fairy_baseline.py；对比听感、PCM 空事件、内存、人物帧率。串口 aster ui fairy stats 增加 FAIRY CODEC 的已解码页、缓存命中和页读取字节（不包含文件头、其他资源及文件系统开销）。不声称模拟器测试等价于真机。

## d.18.1
Studio 5.3.1 显示转帧、逐页 PZC1 压缩、打包与部署进度，编码可取消。PEN/1 校验改为每个实际天气与昼夜组合最多 12 个同时活动粒子，允许互斥天气配置合计超过 12；格式和渲染预算不变。旧 Runtime 对新环境配置可能拒绝，须同步更新。
用户实测完整资源：586462498 → 199380683 字节（节省约 66.0%），报告 pixel_exact=true；真机音频/帧率尚待复测。

## d.18.2 — PEN/2 天气色彩与密度
当前实际天气/昼夜各自最多 24 粒子。PEN2/2 沿用 12 字节头与 24 字节记录，最多 108 条（12 个状态 × 9 个效果），允许不同状态重复效果种类，但同一活动状态不允许重复；同时继续解析 PEN1/1。内置默认 39 条记录，与 Studio V5.3.2 一致，未知天气不虚构效果。文件缓冲移到 PSRAM，解析采用两遍校验以避免扩展环境表压栈；两组静态粒子缓冲从 384 B 增至 768 B。5 FPS、覆盖层暂停、音频 QoS 压力门保持不变。PZC1、PAL/PAD、目录均不变。
