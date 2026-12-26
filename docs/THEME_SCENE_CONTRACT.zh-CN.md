# P1.4.2a 动态桌面资源契约（实验草案）

当前实现为 **host-only C 契约**（`common/theme/prism_theme_scene.[ch]`），
不编入任何板级 UI/CMake，也不替换 `prism.preview` 的 schema 1 布局。
独立的 `manifest.json`（kind = desktop-scene）由未来 adapter 读取。
正式主题包、签名、版本安装事务及 SDK 导出不在本次完成范围内。

## 资源层次和清单

以 `prism.storybook` 为候选 ID；用户原始画面需要拆成无固定文字的五张
手绘背景、云/瀑布/角色/猫/天气小图集及系统 UI（由 owner 绘制）。
参考 [主机清单夹具](../tests/fixtures/theme_scene/manifest.json)；只有数据清单，
没有实际图片，也不是可安装主题。

- 严格 ASCII JSON，最大 4096 字节，schema = 1，kind = desktop-scene，
  ID 采用 `prism.<name>` 实验命名空间（不允许保留 ID prism.preview / prism.flux），
  version 为 1 至 INT32_MAX 的整型代数。首版只允许 fakepod-s31、460×460。
  未知/重复/缺失字段、转义、非整数数字、越界值、尾随数据全部拒绝。
- backgrounds 包含 dawn、morning、afternoon、dusk、night 五个唯一相对路径。
  原型使用无头部、逐行 RGB565 小端，单张 423200 B。
  仅允许 `backgrounds/bg-<name>.rgb565`，名称采用小写 ASCII、数字和 -/_。
- sprites 按画家顺序排列，最多八个；路径为
  `sprites/sp-<name>.rgb565a8`，互不重复。原型格式逐帧、逐行存储，
  每像素三个字节：RGB565 小端低/高字节及 alpha（0 透明，255 不透明）。
  文件长度严格等于 width × height × frames × 3；帧大小固定。
  每个 sprite 的 x/y/width/height 必须完全位于屏幕内，1–16 帧；
  单帧 fps=0，动画 fps=1–10。when 允许 always、playing、night、
  cloudy、overcast、rain、snow、fog。无脚本、路径表达式或主题自定义动作。
- 不允许绝对路径、额外子目录、点段、大小写别名、驱动器/ADS、URI、
  百分号转义等。资源检查回调必须由存储 owner 保证 root-relative、
  regular file、无链接、精确长度；验证至实际使用期间须保证文件身份不变。
  本次只测试回调契约，不实现 VFS 防 TOCTOU 或哈希/签名检查。
- registry 为零初始化、最多八个候选的内存记录（ID/version），重复 ID 拒绝；
  调用方必须先验证主题根目录身份和所有资产，再登记。版本替换、
  active/preferred、持久化、卸载/掉电事务仍按 P1.4.2e 开发。

以上原始像素格式为第一阶段可确定长度的测试格式，不冻结通用压缩包标准。

## 场景计划与生命周期

`prism_scene_plan` 接收本地分钟（0–1439）、天气枚举和系统播放布尔状态，
返回背景索引、可见 sprite 位掩码和对应 raw assets 字节数。不读 RTC、网络、SD，
不分配堆，不操作 LVGL。未知天气关闭天气特效；与时间、播放状态独立。
每个时段边界：05:00、08:00、12:00、17:00、20:00（夜间跨日）。
后续 adapter 使用已有系统时间和 media snapshot，禁止主题自行联网或打开音频流。
主题不可见、熄屏、APP 前台或卸载时暂停动画、释放租约并服从单 UI owner。

## 预算与 gate

五张背景存储总计 2116000 B；活动缓存只准一张，另加**全部** sprite 的所有帧，
即使天气条件互斥也不得重复利用同一未验证的配额。
再预留 16384 B 临时空间，合计不得超过 524288 B；不包含额外元数据配额。
预算校验不是实测内存通过：后续 adapter 仍需统计 stride、LVGL 对象、转换 scratch、
实际分配峰值及显示引用，超限必须拒绝或降级，严禁同时缓存两张全屏背景。

本地/CI 命令：
```sh
python -m unittest discover -s tests -p test_theme_scene.py -v
```

检查严格解析、输出事务性、恶意路径/整数/像素预算、全部 1440 分钟 × 7 天气 × 2
播放状态、回调缺失/长度不正确和 registry 上限。实际渲染/视觉质量、
天气联网、主题资产与 Windows/S31 设备验收留待下一步。
