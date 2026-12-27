# P1.4.2d.12 — Fairy 人物与宠物资源库（S31 实验候选）

主题不变：`prism.scene` 是暂时的统一场景真机验证路由，
固定挂载 `/SD:/aster/themes/prism.fairy/manifest.json`。人物 slot 1 和宠物 slot 2
是同一 Fairy 主题中的独立资源选择，绝不使用主题切换来更换搭档。
FLUX 救援及原 PRAC/PRAP Fairy 路径保留。

- 点击主页右上角「搭档」，在人物、宠物各自的左右箭头间切换。
  一次只接受一个选择，实际显示的编号仅在完整帧 drain 后更新；
  等待音频水位、请求加载、失败回退均有提示。
- 记住当前上电期间的已提交组合，包括 APP 进入退出以及离开后重新进入实验桌面。
  关闭电源后不保存，正式 KV 保存、资源名称和缩略图属于后续个性化开发。
- 后台使用同一 worker、两画布、3 MiB 像素上限及 8 KiB 音频优先 I/O。
  不加载所有变体；切换目标仅替换一个选择，保留另一槽及不变背景缓存。
  失败后重建旧组合于非显示 bank，成功才发布；恢复失败由 Shell 回归 FLUX。
  原图层画布可持续显示，未修改 PCM/I2S/DMA。
- 当前 schema 2 每槽最多 8 个变体、32 个总图层、16 KiB manifest。
  不声称 47 个素材已经全部导入；更大资源索引分页与原始图像/PRAP 桥接另行开发。
- 两个画布仍完整合成、5 fps 物理上限，局部刷新和更高帧率仍待实机数据。

## 诊断包：两个角色、两只宠物

先返回 FLUX 且正常关机/卸载 SD，再使用全新的临时 SD 根目录生成：
```powershell
py -3.13 tools/make_s31_scene_fixture.py --sd D:/ESP32/fairy-d12-test
```
将生成的 `aster/themes/prism.fairy` 拷贝到测试 SD。备份原目录，不能覆盖个人素材。
人物 1 红/黄，人物 2 蓝/紫；宠物 1 绿/青，宠物 2 品红/白（均为诊断色块）。
两槽独立，共 4 个组合。旧 d.11b 合法仅 1 个变体的包仍可显示，不强制重导出。

## 合并已有 schema 2 导出资源

使用 Studio 已经导出的 schema 2 包目录运行：
```powershell
py -3.13 tools/build_fairy_actor_library.py `
  --base D:/Assets/FairyBase `
  --person D:/Assets/CharacterA `
  --person D:/Assets/CharacterB `
  --pet D:/Assets/PetA `
  --out D:/Assets/FairyLibrary/prism.fairy
```
每个来源必须已有相应 slot 的角色图层，工具按输入顺序导入每个来源的所有变体，
保留锚点/坐标、状态掩码与背景合成顺序；背景和其余 UI 由 base 保持。
基准和来源需使用相同时间段边界和昼夜标记；不重新缩放或转换原图。
若未提供某种来源，则保留 base 中该槽资源。
输出目录必须不存在；拒绝路径逃逸、错误字节长度、数量/manifest 超限。
`actor-index.json` 记录编号对应的源文件夹及变体，不参与 Runtime 挂载。
设备严格 parser 是最终资产验证门，尤其是缓存预算与完整时段/天气/播放覆盖。
旧 PRAP/PRAC 及 47 人物的散帧不是 schema 2 包，不能直接输入此工具。

## 短量验收

1. 启动 FLUX，进入 Scene Engine (S31)，点「搭档」，分别更换人物和宠物各 3 次。
2. 播放 96kHz/24bit FLAC，切换组合和进出 APP；检查听感和 `aster ui mem`。
3. 从实验桌面离开再返回，本次开机选择应保持；重启回 FLUX，实验默认组合复位。
4. 主机模拟缺失新资源的回退测试已通过，不建议在设备挂载时拔卡/删除文件强制故障。

本地严格 C11：scene parser 19、Prism2D 8、settings 3、S31 renderer 1、
合包 2 项 PASS。未进行新的 ESP-IDF 完整编译、GUI 上板或 96kHz 实机并发验收。
