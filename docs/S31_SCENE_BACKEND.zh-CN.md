# P1.4.2d.11b — S31 通用场景引擎真机后端（实验候选）

这是独立的 S31 schema 2 后端，不打开原 native 同步 POC，不修改音频核心及 SDK ABI。
使用 `PRISM_ENABLE_S31_SCENE_BACKEND=ON` 显式启用，同时开启 PCM buffer、Audio QoS、
audio-priority load。默认 OFF；FLUX 永远是启动/救援桌面；原 Fairy 实验路径仍独立可用。
Scene Engine (S31) 是迁移验证入口，最终不是另一个 Fairy 主题。其当前固定读取
`/SD:/aster/themes/prism.fairy/manifest.json`，不同角色/宠物/昼夜不改变主题 ID。

## 后端边界

- 共用 schema 2 严格解析、布局、资产尺寸检查、时间/播放状态规划、轨迹和 Prism2D 合成。
  带独立 slot 的人物/宠物默认选择 variant 1；后续 d.12/d.13 提供资源列表、选择与持久化；
  当前没有用户切换按钮、真实天气来源和天气粒子。
- 一个低优先级可取消 worker；读取、解析及合成不碰 LVGL。解析 scratch/manifest
  及像素明确使用 PSRAM，不隐式回退到 internal RAM。工作线程 6144B internal 栈，
  用现有 task API 管理；所有 8192B 以内的读和每 8 行合成重新检查音频水位。
  最多 2 个流式文件句柄，连续读取跳过寻址；超过 2 个流式资产按轮转关闭。
- 背景 423200B + 两个完整合成画布各 423200B = 1269600B；
  像素上限 3 MiB，另有小量 PSRAM 解析/工作元数据和 UI 对象。
  不同时保留未选择角色的帧；每个当前图层只驻留一帧，无全剪辑加载。
- Worker 仅写未显示 bank，UI owner 检查 drain 后交换描述符。完整帧先于提交，失败时
  不发布残缺画面；取消后必须 join 才释放缓存；显示 drain 失败停止并隔离。
  APP 返回重新后台准备。无变化不提交；动画暂定 5fps 上限，压力高时延迟，
  暂不启用 dirty LCD 局部刷新、并行预读下一帧、Fade 或自适应多档 FPS。
- 不支持运行中修改 SD 文件；包/SD 切换前先返回 FLUX 并等待 worker 释放。
  旧 Fairy PRAC/PRAP 不会被自动替换；d.12/d.13 负责资源库与格式桥接。
- 诊断：`aster ui mem` 的主题 ID 和 art cache 指标；日志 scene-s31 mount bytes/prepare_ms。
  现有 DMA/PCM 诊断继续使用。独立 scene worker 性能计数待实机基线后补齐。

## 诊断素材与首轮验收

`py -3.13 tools/make_s31_scene_fixture.py --sd E:/`（替换为实际 SD 根目录）
只创建合成测试资源，不覆盖已有 prism.fairy。两个纯色动画块验证人物/宠物分别存在、
时段背景变化、资源生命周期，并非美术最终效果。SD 上旧 prism/themes/fairy 不变。

1. 上电 FLUX，切换 Scene Engine (S31)；可见时钟、两块动画、APP/设置/FLUX 控件。
2. 96kHz/24bit FLAC 正常播放，短量切换 FLUX↔Scene、进入退出 APP 各 3–5 次；
   记录听感、异常、内部 RAM/DMA 连续块、PSRAM 回收及切换时长。
3. 无播放时去除诊断包（先卸载并关闭设备）、重新启动并尝试切换，应留在 FLUX；
   恢复包后重试。重新上电应始终先显示 FLUX。
4. 现有硬件 PCM/DMA 脚本仍可执行，不要求 100 轮。

主机测试：原 scene 19 项、Prism2D 8 项、S31 renderer 1 项（含像素、
双 bank、时间、缓存不重读、取消、分配失败、文件缺失、回收）PASS。
当前未在 ESP-IDF 或真实 S31 上编译/运行，不是实机音频/性能已通过的声明。
