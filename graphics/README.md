# 联想 82SK 内屏与 Iris Xe 的修复补丁

适用样机为 i9-12900H、核显 PCI ID `8086:46A6`、内置 eDP 屏的 82SK。本目录提供 [WhateverXe 0.8.7](https://github.com/b00t0x/WhateverXe/tree/9092eb48c4865df1136d5f472339ae5c8c735e5c) 的第三方补丁、构建脚本与离线测试。补丁只在匹配的设备、驱动结构和启动参数下接入相应路径。相似型号、外接屏及 DSI 面板没有获得相同验证。

| 系统 | 证据 | 限制 |
| --- | --- | --- |
| Sequoia 15.8.3，24H241 | 实际加载修正版，完成桌面和两种合盖复测 | 低频死机分支仅在离线回放中触发，不能推断以后一定不会死机 |
| Tahoe 26.7.4，25G429 | 选取 Graphics 0.4.6 的 Tahoe 组件做原始文件核对与定向回放 | 尚未在这台机器上启动 26，实际内核加载、Metal、内屏和耗电仍须验证 |

**先备好能启动原系统的独立介质。** 请在独立测试盘上操作，保留内置引导、原系统卷和一份完整备份。下方脚本只准备源码、构建或运行测试，不挂载 EFI，不安装系统驱动，不自动重启。

## 按现象判断

### 1. 正常使用突然卡死，重启后发现图形中断中的内核崩溃

**识别。** 同一类崩溃中，核显的上下文状态缓冲区（CSB）上报了前后编号相同的任务。日志里恰好被中断的应用或音频服务不能据此定为元凶。需要同时核对崩溃栈、实际加载的扩展和对应任务状态。存储控制器报错、普通应用无响应要独立排查。

**处理。** 前后编号一致仍可能涉及两个不同任务。单任务的信号等待要求后面紧跟有效的完成通知。双任务场景要求两个对象各自有效、归属和描述信息均匹配，确认后只结束第一项，保留第二项继续执行。对象缺失、重复、归属错误或信息不足时继续拒绝。相关变更在 `kern_tgl_csb.hpp` 与 `kern_xe.cpp`，重点测试为 `tgl_csb_signal`、`tgl_csb_install` 和 `tgl_csb_wake_path`。可对照[同类报告](https://github.com/b00t0x/WhateverXe/issues/125)。

**复测。** 先看 `TGLCSB12Routed`、`TGLCSB12ModePatched` 和 `TGLS0SleepHookRouted` 是否就绪，再测试切换应用、拖动窗口与休眠后操作。离线回放保留了通知的状态条件，但故障时缺少全部任务对象，尚不能确认每次原始现场都符合这条新分支。

### 2. Metal 缓冲区拷贝时队列堵塞，随后崩溃

**识别。** 对应报告指向缓冲区拷贝提交失败。这类故障不要求先合盖。渲染停顿可能使拷贝队列等待，但没有崩溃瞬间的完整队列快照，首次渲染停顿的诱因仍需继续追踪。

**处理。** `kern_tgl_blit_admission.hpp` 和 `kern_tgl_push_wait.hpp` 在提交前核对队列、资源及关联的渲染任务。队列已满才尝试推动待处理任务，原生等待期内最多发七轮异步提醒。对象改变、提交暂停或已有进展时交还原有调度路径。持续没有空位且无进展时返回超时，未执行的拷贝不会被算作完成。连续超时后应用可能需要重建队列或重新打开。可对照[队列等待讨论](https://github.com/b00t0x/WhateverXe/issues/139)。

**复测。** 核对 `TGLBlitAdmissionReady`，运行下方 32 MiB 数据回读。单个命令队列同时提交四组任务，逐字节比较数据。数据一致只说明这批拷贝完成。若专用拷贝引擎的接管计数没增加，需记录本轮未观察到新的接管。满队列和超时分支另有离线用例。

### 3. 拔电合盖后系统已解锁，内屏仍黑

**识别。** 最明显的差别是合盖期间发生后台唤醒，接着插电再开盖。原先三个显示接口可能一直停在待机，开盖后约 74 秒内仍有三千多次画面提交失败。只测插电后短暂合盖很容易漏掉。

**处理。** 先前修订已经覆盖两片显示缓冲、时钟恢复和超时判断。这次继续把后台唤醒的供电恢复纳入同一条核对路径，保持合盖期间熄屏。匹配内屏、控制器及供电域后才允许继续恢复。每次等待都复核映射和资源状态，真实写入失败仍明确报告。模拟供电确认迟到 5 毫秒的用例能够恢复，这个数字是测试条件，现场日志没有记录硬件确认的实际延迟。核心路径为 `prepareDisplay13Wake`、`restoreDisplay13ResourcesLocked` 与 `kern_display13_framebuffer_power.inc`。

**复测。** 分开测全程电池与合盖中接电，分别记录合盖前、待机中和开盖后的错误。不能把合盖熄屏时的短暂失败与解锁后仍持续失败混在一起。

## 从公开源码构建

在仓库根目录打开终端。需要 Intel macOS、Git、Python 3.9 或更新版本、Xcode 命令行工具和可访问 GitHub 的网络。不要用 sudo，也不要给 Python 加 `-O`。

```sh
work="$(mktemp -d)/82SK"
python3 -B graphics/prepare.py "$work" --build
git -C "$work/WhateverXe" diff --cached --stat
```

保留这个终端的 `work` 变量供下文使用。脚本拒绝复用已有目录。只想查看补丁或跑离线测试可以省略 `--build`。脚本先按校验值核对 [82sk.patch](82sk.patch)，再在固定上游版本的全新副本应用补丁。它检查完整 Git 源码树，避免只套用最后一次改动而漏掉早期依赖。构建完成后可从临时目录取出文件，未取出前不要清理临时目录。

| 输入 | 固定版本 |
| --- | --- |
| WhateverXe | [0.8.7，9092eb4](https://github.com/b00t0x/WhateverXe/commit/9092eb48c4865df1136d5f472339ae5c8c735e5c) |
| Lilu | [1.7.2，e4748cc](https://github.com/acidanthera/Lilu/commit/e4748cc081bf060302c7d3c44a643ce1d11b7e1d) |
| MacKernelSDK | [05094e5](https://github.com/acidanthera/MacKernelSDK/commit/05094e5e88cec7caedbfb35e8449ed0db94bf95b)，仅用于构建本核显插件 |
| 配套图形组件 | [WhateverXe Graphics 0.4.6](https://github.com/b00t0x/WhateverXe-Graphics/releases/tag/v0.4.6)，由用户从上游取得原版 pkg |

可用的核显插件是 `$work/release/WhateverXe.kext`。本次重新从以上公开源码构建的插件可执行文件与样机实装版逐字节一致。脚本打印 SHA-256 供复核。工具链不同可能造成构建差异，出现差异时先核查原因。构建目录中的 `Lilu.kext` 仅提供编译用的头文件链接，不能放入 EFI。不要把额外生成的 `AppleIntelTGLCompat.kext` 再加入 OpenCore，系统侧组件由上游图形包管理。

## 离线测试

下载 [原始图形包](https://github.com/b00t0x/WhateverXe-Graphics/releases/tag/v0.4.6) 后按实际位置修改下面的路径。测试只读取 pkg，不安装，不运行包中的程序。测试会在工作目录内创建报告和临时副本。

```sh
pkg="$HOME/Downloads/WhateverXe-Graphics-0.4.6.pkg"
python3 -B graphics/replay.py "$work" "$pkg"
```

[replay.py](replay.py) 先核对整个包的 SHA-256，再读取两版帧缓冲和加速器。两版帧缓冲在签名前的 2,896,496 字节相同，另逐项验证 11 处唤醒相关指令。原测试仅接收 15 的完整文件校验值。[测试补丁](tahoe-046-test-only.patch) 只给临时副本增加 26 的准确校验值。两个原件必须通过，四个单字节改动的测试样本必须被拒绝。

预期输出为 [选定的 44 项检查](selected-44.txt) 通过且没有跳过。看终端打印的报告目录下的 `run/results.json`。本次范围不含其余 292 项，报告中的 `fully_executed` 指整个上游套件。不要删除断言或改成接受未知版本来消除失败。

## 引导和上机

1. 先查 [WhateverXe 原版说明](https://github.com/b00t0x/WhateverXe/blob/0.8.7/README.md#installation) 和 [AMFIAnchor 配置](https://github.com/b00t0x/AMFIAnchor#install-with-opencore)。核对真实设备、内屏、DVMT 预留显存及现有安全配置。上游要求特殊的 SIP 配置，会降低部分系统保护，请在独立测试环境评估。保留 AMFI，不与 WhateverGreen 同时启用。
2. 将完整的 `WhateverXe.kext` 放到测试盘 `EFI/OC/Kexts/`。在 `Kernel → Add` 中按顺序核对真正的 Lilu 1.7.2、AMFIAnchor、AMFIAnchorInjector 和本插件。插件条目使用 `BundlePath=WhateverXe.kext`、`ExecutablePath=Contents/MacOS/WhateverXe`、`PlistPath=Contents/Info.plist`。原有同标识条目不得与新版同时加载。用与 OpenCore 同版本的 ocvalidate 检查配置，然后检查实际文件是否存在。
3. 只测试 15.8.3 时可把插件的 `MinKernel` 和 `MaxKernel` 都设成 `24.6.0`。另试 26.7.4 时用独立配置，两者都设成 `25.6.0`，并核对其他必需项的范围。Darwin 版本不唯一对应系统构建号，应另用 `sw_vers` 核对。只放宽上限不能补齐系统图形组件。
4. 核对引导参数。上游要求 `-allow3d -disablegfxfirmware`。本机在此基础上使用下面两行。第一行对应睡眠期间的核显状态和内屏供电，第二行属于本机已有的调度、计算及恢复配置，尚未逐项拆开验证。不要整串覆盖已有的输入设备或其他参数。显存相关的 `-igfxdvmt` 只适用于上游所述的固定 60 MB 方案，需要同时匹配设备属性。

```text
-wex-tgl-s0-csb-resync -wex-d13-s0ix-wells
-wex-tgl-nomc -wex-tgl-gpurec -wex-tgl-stampfix -wex-tgl-gpgpu-cmd -wex-tgl-constalt -wex-tgl-ctxcache
```

5. 用测试盘启动目标系统。原本已安装并在使用匹配图形组件的 15 系统只替换 EFI 中的插件。全新系统按[上游图形组件安装说明](https://github.com/b00t0x/WhateverXe-Graphics#install)从目标桌面安装原包再重启。不要从 15 直接复制系统扩展、图形缓存和本地改造的 Metal 组件到 26。样机 15 的用户态图形栈有本地差异，公开版只重建 EFI 插件，干净系统上的完整效果仍需另测。
6. 在目标系统确认加载。先单用核显配置，保持 CPU 调频、其他电源设置不变，等显示正常后再单独试 CPU 改动。

```sh
sw_vers
uname -r
kmutil showloaded --list-only | grep -E 'WhateverXe|AMFIAnchor|AppleIntelTGL'
ioreg -r -c AMFIAnchor -l | grep -E 'InstallStatus|LoadedAnchors'
ioreg -l -d1 | grep -E 'WhateverXeGraphicsABI|TGLCSB12Routed|TGLCSB12ModePatched|TGLS0SleepHookRouted|TGLBlitAdmissionReady'
zsh diagnostics/build.zsh
zsh diagnostics/run.zsh full
```

上游锚点应报告 `InstallStatus = 1` 并列出 `b00t0x`，插件接口应显示 `<01000000>`。就绪项应为 `Yes`。如要核实加载的是新插件，比较 `kmutil` 显示的扩展 UUID 和 `dwarfdump --uuid "$work/release/WhateverXe.kext/Contents/MacOS/WhateverXe"`。自编译插件仍保留上游版本号，不能只看 0.8.7 判断替换成功。

## 实机验证与回退

- 内屏设为主屏，保存工作，先测正常桌面。断开电源等 5 秒，合盖约 1 分钟后保持电池供电开盖。解锁并拖动窗口，再跑 `zsh diagnostics/run.zsh full`。
- 再拔电合盖约 2 分钟，合盖期间接上电源，等 5 至 8 秒才开盖。重复亮屏、拖动窗口和同一组检查。记录有没有后台唤醒，可用 `pmset -g log | grep -E 'DarkWake|Wake from|Entering Sleep'` 在本地核对。提交反馈时先删去个人信息。
- 样机在 15.8.3 共做了四轮检查。每轮 Metal 计算 3,072 个值正确，8 帧共 327,680 个像素无误，32 MiB 拷贝一致，内屏 2560 × 1600、60 Hz。两种开盖都有人工确认。合盖中接电那轮，熄屏和待机中出现过 6 次画面提交失败，开盖后约 87 秒内为 0 次。没有观察到新的核显重置。双任务同编号、队列长时间满和超时分支仍仅有离线证据。
- 启动失败、黑屏、出现新崩溃或新超时时停止切换。关机后选原启动介质及原系统卷。还原测试盘原来的插件、加载路径和参数。若目标系统内已安装 Graphics，单独换回 EFI 不会撤销该安装，按[上游卸载说明](https://github.com/b00t0x/WhateverXe-Graphics#uninstall)处理，或者恢复已验证的原系统备份。未保留原系统时无法只靠更换引导降级。

## 来源与许可

[完整补丁](82sk.patch) 包括原有机器适配及后续的队列、供电修复和测试，基于 [WhateverXe 的 BSD 三条款许可](LICENSE.WhateverXe.txt)。包含的 ALC257 布局适配来自早期本机配置，只有匹配对应编解码器和布局时才起作用。布局常量与 AppleALC 公开的 [Platforms99.xml](https://github.com/acidanthera/AppleALC/blob/ff01db21749271916d44605503499ceaa61d94b2/Resources/ALC257/Platforms99.xml) 和 [layout99.xml](https://github.com/acidanthera/AppleALC/blob/ff01db21749271916d44605503499ceaa61d94b2/Resources/ALC257/layout99.xml) 去掉行首尾空白后拼接、以 zlib 级别 9 压缩的结果逐字节一致，保留 [AppleALC 许可](LICENSE.AppleALC.txt)。这部分依赖 AppleHDA，不能用来恢复 26 已移除的 AppleHDA。

构建使用 [Lilu 入口与头文件](LICENSE.Lilu.txt)、[MacKernelSDK](https://github.com/acidanthera/MacKernelSDK/tree/05094e5e88cec7caedbfb35e8449ed0db94bf95b)。SDK 及其头文件保留各自许可。分发衍生产物时应保留适用的版权、条件与免责条款。此目录不包含可启动 EFI、Apple 系统驱动、固件或重签名证书。
