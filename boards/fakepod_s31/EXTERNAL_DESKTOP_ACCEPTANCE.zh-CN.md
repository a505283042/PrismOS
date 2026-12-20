# P1.4.1c：FakePod S31 外部桌面实验验收

## 实施边界

仅在完整 S31 固件显式设置 CMake cache 选项 **PRISM_EXTERNAL_THEME_POC=ON** 后编入第三套原生桌面 prism.preview。缺省 OFF；诊断工程、P4/S3 或不匹配的显示尺寸不支持。与 Windows P1.4.1a 共用原封不动的布局解析器、原生 LVGL 适配器、JSON 文件；继续使用原 APP owner、系统字体、媒体服务、ABI 4.5.0 及 AOT 包。不引入主题 VM、签名包、商城、第二个显示任务或额外帧缓冲。

真实 IDF VFS 将 /SD:/aster/themes/prism.preview/desktop/layout.json 映射为 /SD/aster/themes/prism.preview/desktop/layout.json。读取有上限（4096 B）且关闭文件；原端口使用 4096 B 内部 DMA bounce 把数据复制到 PSRAM。每次挂载重新读取，驻留时不轮询布局文件。缺失、非法文件、读失败均不能挂载；从 FLUX 切换失败保留 FLUX，已保存外部主题重启失败回 FLUX；从 Probe 切换失败保留可用的旧主题。物理移除 SD 卡的检测依赖板级存储状态；不承诺热拔插可安全恢复，在设备关机或正常 USB 读卡器安全弹出后操作，避免损坏曲库。显示写入失败阻止继续切换，保留先前持久化主题，按原 Shell 故障保护重启恢复。

## A. 本机编译，不烧录

使用已验证过此板的 ESP-IDF 6.1 环境，不修改原有 SDK/APP 仓库、不擦除现有固件。保留之前验收的固件镜像、编译设置与 SD 卡备份。以下为 PowerShell 示例（若 IDF 装在 WSL，则在该环境使用对应 Linux 路径）：

```powershell
cd D:\ESP32\PrismOS
idf.py --version
$build = Join-Path $PWD 'build\fakepod-s31\external-theme'
New-Item -ItemType Directory -Force $build | Out-Null
$config = Join-Path $build 'sdkconfig'
# 如已验证的板级 sdkconfig 在项目目录，复制到隔离构建配置。
# 不覆盖已有候选配置；如自定义基线配置在别处，手动指定该文件。
if ((Test-Path '.\boards\fakepod_s31\idf\sdkconfig') -and !(Test-Path $config)) {
    Copy-Item '.\boards\fakepod_s31\idf\sdkconfig' $config
}
idf.py --preview -C boards/fakepod_s31/idf -B "$build" `
    "-DSDKCONFIG=$config" -DIDF_TARGET=esp32s31 -DPRISM_EXTERNAL_THEME_POC=ON build
```

检查 CMake 输出 PrismOS external desktop POC enabled for FakePod S31，最终完整编译/链接成功，保留构建日志与候选镜像 SHA-256。没有通过板级编译不得烧录；确认下载接口/串口、现有固件备份及烧录范围以后，才进行下一步。原有 S31 build/system 目录不覆盖，不执行 erase-flash。

## B. SD 卡夹具与手动验证（烧录确认之后）

从已验收的 prism-sim/desktop/fixtures/external-theme/layout.json 复制字节到真实 SD 卡根下 aster/themes/prism.preview/desktop/layout.json。勿覆盖原系统字体、曲库、KV、APP 数据；如目录已有文件先备份。保持 UTF-8 无 BOM。先以默认 FLUX 起机（正常首次配置保留），确认串口：

```text
PRISM EXTERNAL DESKTOP enabled board=fakepod-s31 schema=1 (experimental)
aster ui theme status
aster ui theme prism.preview
aster ui mem
```

等待 UI owner 安全切换、实际出现外部页面，查询 THEME active=prism.preview pending=- visible=1 blocked=0 fault=0 app=0，记录实际颜色、时间、APP 列表、触摸分页、快捷面板、电源按键/熄屏唤醒。点击 2048、HiFiPlayer 或已安装普通 APP，退出后同一主题恢复；不要同时重新安装或运行 UI bench。用按钮返回 FLUX，再用串口选择 prism.preview，重启验证持久化。

## C. 生命周期与内存

每组从 FLUX 同一桌面开始，先退出 APP、停止音频、等待 Wi-Fi/字体/缓存预热完成。主题压力命令参数是**切换次数**（偶数 2..200），10 次=5 个往返、100 次=50 个往返。原 stress 命令仍只测试 Probe。

```text
aster ui theme flux
aster ui mem
aster ui theme trace on
aster ui theme stress-external 10
```

等待 THEME STRESS alternate=prism.preview、THEME STRESS end=complete done=10 target=10。然后关闭 trace 进行 100 次测试：

```text
aster ui theme trace off
aster ui mem
aster ui theme stress-external 100
```

每轮等待完成，不同时触摸或打开 APP；停止命令 aster ui theme stress-external stop（必要时主动恢复 FLUX）。记录最终 THEME active=flux、visible=1、fault=0、switches 的增量、failures/rollbacks/remount_failures/kv_failures 无异常增长、THEME HEAP internal_free/internal_largest/blocks/psram、THEME UI 对象及定时器数量。已有内部 heap 32KiB/最大块 8KiB 保护和 10s 单次切换截止，异常自动停止；不把“queued”或自动取消当作通过。TRACE 的 THEME TIMING 是从 before_hide 到各阶段的累计时间，包含前序 heap/log 测量开销，不等同帧延迟或 FPS；正式性能比较需 trace-off 的实测。

## D. 故障与后台音乐

退出 APP 和音乐并切回 FLUX；安全关闭设备/进入 USB 读卡模式，备份后改名 layout.json 为 layout.json.bak（不删除）。重新接管存储后选择外部，预期挂载失败而 FLUX 可用。恢复文件后成功切换；另用非法 schema 或超长临时文件重复，验证错误回退及最终恢复正常。保存外部主题后关机，备份并移走布局，再启动验证自动安全回退；真正的无卡冷启动仍遵循系统首次配置，不强行绕过。不得在写 SD、播放或安装时拔卡或测试断电。物理 LCD 传输故障不得通过人为短接或破坏硬件；宿主 fault 注入覆盖了逻辑，真实设备的 fault 状态及正常 flush 路径另行观测。

最后播放 HiFiPlayer 的 MP3 和设备已有的高码率 FLAC，回桌面后台播放，单次切换 FLUX 与外部主题并正常返回音乐 APP，记录有无可听卡顿及已有音频 underrun/错误日志。不要把未测音频写成 PASS。

最终证据：候选提交和配置、板级完整 build 日志、SD 夹具校验、正常/回退/重启截图及串口日志、10/100 次切换内存和资源统计、40 次 APP 生命周期、后台音乐听感/日志。P1.4.1c 完成后再评审生产主题包，未通过不合并 main。


## E. 外部桌面公共设置入口（补充）

外部桌面的 FLUX 救援按钮旁固定增加固件所有的“设置”入口；旧 schema 1 的 layout.json 无需修改。不允许 JSON 直接执行电源操作。设置进入现有公共控制面板的扩展视图（仅实验配置、460×460、桌面上下文），共享 Wi-Fi、蓝牙、音量、主题与 SD 状态；另提供亮度（±10%、25–100%）、息屏时间、立即熄屏和板级能力允许的 USB 读卡器、休眠、重启、关机操作。亮度沿用旧 FLUX 状态的一个字节；不覆盖其导航、动效或静音设置。普通下拉面板保持原行为。电源操作在 UI pump 安全点交给原电源服务，而非主题直接控制设备。

验证步骤：

1. 切换 prism.preview，确认“设置”和“返回 FLUX”同时可见，原布局文件、时钟、分页、APP 启动仍有效。
2. 打开设置，操作亮度、息屏、连接与音量，关闭后回同一外部桌面；重启、切 FLUX 核对亮度/息屏保存。反复打开/关闭设置，检查无残留对象、定时器或堆增长。
3. 停止音乐并退出 APP，点击“USB 读卡器”，等待电脑识别 SD 卡。保持布局完好，Windows 安全弹出后拔线；等 POWER stage=4 成功和外部桌面恢复，查 `aster ui mem`，预期 active=prism.preview。不要使用 FLUX 切换来进入 USB。
4. 再次进入 USB，备份并改名 layout.json 为 layout.json.bak，安全弹出并恢复设备。外部布局重新挂载失败应回退 FLUX。记录 remount_failures 与 rollbacks；此项是 USB 恢复/重挂载回退，**不是**缺文件冷启动。恢复文件后重新选外部主题。真正冷启动缺文件场景须在正常关机后离线更改 SD（如果可取出），不可强行断电、拔卡。
5. 验证不支持的电源模式未显示，调度失败有提示且可继续使用设置页。单独核对物理硬件，不能以宿主测试替代。
