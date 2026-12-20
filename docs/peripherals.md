# 联想 82SK 外设与睡眠排错

这份记录来自小新 Pro 16 IAH7 的一台 82SK，处理器为 i9-12900H，核显为 Iris Xe 46A6。即使机型相同，触控板、无线网卡、声卡接线和固件也可能不同。先对照设备，再选对应条目。

**实测范围**　macOS 15.8.3（24H241，Darwin 24.6.0）有开机和设备记录。macOS 26.7.4（25G429，Darwin 25.6.0）只核对了候选配置、部分上游驱动和内核组件，尚未在这台机器启动。下文的设备名、版本和 ACPI 文件名用于对照。本仓库不提供整套 EFI、这些外设的定制二进制或个人设置。

| 遇到的现象 | 优先检查 |
| --- | --- |
| 键盘能打字，触控板不动或开盖失灵 | [PS/2 键盘与 I²C 触控板](#input) |
| 鼠标会动，侧键没反应 | [鼠标映射](#mouse) |
| 一个口能读外盘，另一个口超时 | [两组 USB 控制器](#usb) |
| 升级后 Wi-Fi 消失，蓝牙鼠标无法配对，隔空投送找不到设备 | [AX211 和蓝牙](#wireless) |
| 能选扬声器却无声，或者能输出却录不到声音 | [模拟音频与数字麦克风](#audio) |
| 界面比例不对，能唤醒系统却没有画面 | [显示与睡眠](#wake) |

## 先留一份能启动的配置

在独立测试盘上改自己的 OpenCore 配置，保留原引导和原系统。先确认能用启动菜单选回原引导，再逐组测试。若已抹掉原系统，只换 EFI 无法恢复它。改动前后保存相应的 `config.plist`、驱动和 ACPI 表，使用与 OpenCore 同版的 `ocvalidate` 检查。它只验证配置结构。

以下命令只读取本机状态。终端里确认当前版本、实际加载项，再按相应小节检查设备是否绑定。公开反馈时只贴相关行，遮住设备序列号、网络名称、地址和用户路径。

```sh
sw_vers
uname -r
kmutil showloaded --list-only 2>/dev/null |
  grep -Ei 'Voodoo|PS2|S0ix|DeepIdle|AppleALC|AppleHDA|LatSOF|Itlwm|BlueTool|BluetoothFirmware|BTLEAdv'
```

OpenCore 的 `Kernel → Add → MinKernel / MaxKernel` 填 Darwin 版本。上限为 `24.99.99` 的条目在 26 上会被跳过。即使配置放行，驱动内部也可能检查系统构建号。具体字段见 [OpenCore 配置说明](https://github.com/acidanthera/OpenCorePkg/blob/master/Docs/Configuration.tex)。

<a id="input"></a>
## 键盘正常，触控板失灵

这台机器的内置键盘走 PS/2。触控板为 `ELAN0662`，在 `TPD0` 下兼容 `PNP0C50`，经 Intel `8086:51E8` I²C 控制器连接。两者分别加载，键盘能输入只能说明 PS/2 路径可用。

1. **键盘**　15 使用 [VoodooPS2 2.3.7](https://github.com/acidanthera/VoodooPS2/releases/tag/2.3.7)。本机依次启用了 `VoodooPS2Controller.kext` 和其中的 `VoodooPS2Keyboard.kext`。触控板由 I²C 接管，PS/2 鼠标和触控板插件未参与。
2. **触控板**　15 的定制包基于 [VoodooI2C](https://github.com/VoodooI2C/VoodooI2C) 和 [VoodooI2CHID](https://github.com/VoodooI2C/VoodooI2CHID)。本机加载顺序为 VoodooGPIO、VoodooI2CServices、VoodooInput 1.1.7、VoodooI2C 2.9.1、VoodooI2CHID。前三项取自 I²C 包的 `Contents/PlugIns`。若 PS/2 包也含 VoodooInput，检查同一标识只加载一份。包名带 `-82SK` 的本地构建不能仅凭版本号视为上游同一构建。
3. **有设备却无手势**　先排查控制器、设备节点和 HID 驱动。设备存在但中断不稳定时，可按 [VoodooI2C 安装指南](https://github.com/VoodooI2C/VoodooI2C/blob/master/Documentation/Installation.md) 单独试 `-vi2c-force-polling`。本机还在 `DeviceProperties → Add → PciRoot(0x0)/Pci(0x15,0x0)` 记录了 `force-polling`，类型 Data，值 `01`。这两项在本机同时存在，未证明缺一不可。先核实本机路径。轮询可能增加耗电，不能弥补控制器完全未匹配。

```sh
ioreg -w0 | grep -E 'ApplePS2Keyboard|VoodooI2CPCIController|TPD0|VoodooI2CHIDDevice|PrecisionTouchpad'
ioreg -r -n TPD0 -l -d 1 | grep -E 'IOName|compatible|Interrupt Mode'
```

本机可见 `ELAN0662` 和 `Interrupt Mode = Polling`，下游能看到 PrecisionTouchpad 驱动。用内置键盘输入中英文、试修饰键，再测单击、双指滚动、拖动和合盖后重复操作。若仅唤醒后失效，记录输入设备是否还在及实际崩溃栈，不能仅凭黑屏认定触控板出错。**退回**时恢复原插件组、轮询参数和对应设备属性，再重启。

<a id="mouse"></a>
## 鼠标能移动，侧键无效

指针移动正常但应用收不到快捷键时，先分开检查鼠标事件和应用快捷键。15 使用 [LinearMouse](https://github.com/linearmouse/linearmouse) 的按设备规则。该鼠标标为第 4 键的物理侧键，在这条配置中对应 `button = 3`，由本地辅助程序转成右 Option。其他鼠标应重新识别按键编号。

- 在目标应用直接按右 Option，先确认预期动作。再给指定鼠标设置同一快捷键，检查辅助功能权限与登录后是否正常启动。不要照搬另一台电脑上指向用户目录的执行命令。
- 若用于语音输入，分别测试开始录音、停止录音和文字落入输入框。本机侧键触发录音有记录，完整文字回填需独立确认。若连指针都不动，先查 USB 接收器或蓝牙配对。
- **退回**时移除该鼠标的单条映射，恢复应用原快捷键。此项不需要修改 EFI。

<a id="usb"></a>
## USB-A、USB-C 和摄像头

外盘曾出现长时间写入停滞、读写报错及推出卡住。换到机身 USB-A 直接连接后完成了整机备份映像的完整读回。该现象只能帮助定位连接路径，尚不能把问题归因于某个 kext，也不能排除供电、线缆、扩展坞或存储设备。

| 这台 82SK 的连接 | 设备 | 15 绑定的类 |
| --- | --- | --- |
| USB-A 所在路径 | `XHCI@14`，`8086:51ED` | `AppleIntelICLUSBXHCI` |
| USB-C 所在路径 | `TXHC@D`，`8086:461E` | `AppleUSBXHCIPCI` |

```sh
ioreg -w0 | grep -E 'XHCI@|TXHC@|AppleIntelICLUSBXHCI|AppleUSBXHCIPCI'
ioreg -p IOUSB -w0
ioreg -r -n HS04 -w0 | grep -E 'Integrated.*Camera'
```

**配置依据**　原 EFI 中 `AppleIntelADLUSBXHCI.kext` 只含匹配规则，没有可执行文件，所以不能靠 `kmutil showloaded` 搜索其外层名称判定生效。下面是本机 `IOKitPersonalities` 中单个匹配项的字段，供已有同型号控制器的用户对照。它不负责端口映射，不能直接套到 TXHC 上。

| 字段 | 类型 | 值 |
| --- | --- | --- |
| CFBundleIdentifier | String | `com.apple.driver.usb.AppleUSBXHCIPCI` |
| IOProviderClass | String | `IOPCIDevice` |
| IOClass | String | `AppleIntelICLUSBXHCI` |
| IOPCIPrimaryMatch | String | `0x51ed8086` |
| IOProbeScore | Integer | `5000` |
| IOPCITunnelCompatible | Boolean | false |
| IOPCIUseDeviceMapper | Boolean | true |

在 OpenCore 对应项中 `ExecutablePath` 留空，`PlistPath` 使用 `Contents/Info.plist`。原上限为 `24.99.99`，测试配置把上限改为 `25.6.0`。25G429 的调试包中能找到该类，仍需实机检查绑定。内置摄像头位于 HS04，本机另有针对固件的端口能力表和限定到 HS04 的 ACPI 修改。摄像头缺失时先查实际 USB 树，避免全局替换 `_UPC`。

**验证与退回**　用同一根线、同一设备逐口测试。先从已有文件只读计算 `shasum -a 256`，与已知结果对比。写入测试只用可丢弃数据，安全推出再插入复查。若再次出现 I/O 错误，停止写入，不在唯一备份盘上反复压测。恢复原匹配项和同组 ACPI 配置，重启后再比较。

<a id="wireless"></a>
## AX211 无线、蓝牙和隔空投送

Wi-Fi 设备为 `8086:51F0`，蓝牙为 USB `8087:0033`。旧配置中的四个驱动都有 24 系列上限。升级后如果 Wi-Fi 消失，先查版本筛选和系统专版。Wi-Fi 能连接但搜索不到隔空投送设备时，还要查蓝牙低功耗广播。

| 驱动 | 15.8.3 已加载 | 26.7.4 候选 |
| --- | --- | --- |
| [IntelBluetoothFirmware](https://github.com/lshbluesky/IntelBluetoothFirmware/releases/tag/v2.5.3) | 2.5.3，lshbluesky 分支 | 同版本 |
| [BlueToolFixup](https://github.com/acidanthera/BrcmPatchRAM/releases/tag/2.7.2) | 2.7.2 | 同版本 |
| BTLEAdvFixup | 0.9.11，Sequoia | 0.9.14，Tahoe |
| ForbiddenItlwm | 0.7.0 系列，Sequoia | [0.8.0-alpha.1 预发布版](https://github.com/retropineaple/ForbiddenItlwm/releases/tag/v0.8.0-alpha.1)，Tahoe |

1. 本机使用 Lilu 1.7.2，先加载 Lilu，再按表中顺序配置。后两项从同一次发行中取目标系统专版。双系统可以给外层文件夹加系统后缀，保持内部可执行文件名不变。本例两个共用项为 `24.0.0–25.6.0`，两项 Sequoia 专版为 `24.2.0–24.99.99`，两项 Tahoe 专版只选 `25.6.0`。还要用 `sw_vers -buildVersion` 核对具体构建号。
2. 遵循[上游安装和更新顺序](https://github.com/retropineaple/ForbiddenItlwm/blob/v0.8.0-alpha.1/docs/INSTALL.md)。不要让多个 Wi-Fi 驱动争用同一张卡。BTLEAdvFixup 与 IntelBTPatcher 不同时启用。本机不叠加 IntelBTUnified，保留系统原有无线框架。
3. 更新前暂时去除 `-btleadv` 和附加广播参数，先重启一次，再更新。初次引导先验证基础联网，备好有线输入设备。构建号和专版都确认后，再加入 `-btleadv` 重启验证广播和配对。本机另有 `-itlwmlidwake`，单独测试开盖后重连。首启无广播时，新蓝牙低功耗设备可能无法完成配对。
4. 分别完成连接热点、实际下载、断开重连、合盖恢复、蓝牙鼠标重新配对和隔空投送双向传文件。出现 Wi-Fi 图标或 `awdl0` 接口都不能代替双向传输。**退回**时换回目标系统原有的整组无线驱动和参数，不跨系统混用。

<a id="audio"></a>
## 有输出但录音静音，或升级后扬声器消失

**扬声器与耳机**　15 的模拟输出使用 Realtek ALC257（`10EC:0257`）、[AppleALC 1.9.8](https://github.com/acidanthera/AppleALC/releases/tag/1.9.8) 和 AppleHDA。本机在 `PciRoot(0x0)/Pci(0x1F,0x3)` 注入 `layout-id`，类型 Data，值 `63000000`（十进制 99 的小端表示）。运行后可同时看到 `alc-layout-id = <63000000>` 和 `layout-id = <07000000>`。不要仅凭后者把配置改成 7。原机另有针对 ALC257 的布局处理，不能保证单独填 99 就能复现。

```sh
ioreg -r -n HDEF -l -d 1 | grep 'layout-id'
ioreg -r -c IOHDACodecDevice -l -d 1 | grep IOHDACodecVendorID
system_profiler SPAudioDataType
```

**26 的已知限制**　[macOS Tahoe 移除了 AppleHDA](https://github.com/dortania/OpenCore-Install-Guide/blob/master/extras/tahoe.md)。放宽 AppleALC 的版本范围不会补回该依赖。这里没有验证 26 的内置扬声器或耳机输出，也不提供系统文件。安装前若必须使用内置音频，请保留原系统。

**内置数字麦克风**　15 另装了基于 [LatSOF-Audio-ADL 的公开版本](https://github.com/artem3333kot/DMICadapt/releases/tag/v1.0.0) 调整的 LatSOFAudio 1.1.30。系统同时列出 `Built-in Input` 和 `LatSOF DMIC capture`，前者曾录到静音。选后者作为系统和实际应用的输入，本机为 48 kHz 双声道。只授予麦克风权限不会自动改掉应用选择。

- 如果完全没有输入设备，先确认扩展是否加载。曾因辅助内核缓存记录了临时路径，重启时找不到驱动。改为从正式安装位置构建缓存后恢复自动加载。仅迁移 EFI 不会安装这个独立扩展。
- 若开盖后只在外放时录音失败，分别试暂停播放和边播放边录音。该机的固件重载与播放需要共享音频控制器。定制版采用 SD8、tag 2，碰到已占用的通道时等待，确认停用后再释放缓冲区。通道编号依赖具体控制器，不能直接套到其他电脑。
- 15 上做过扬声器播放测试音并由数字麦克风采集的验证。复测时用录音工具录一段话并回放，分别检查内放、插拔耳机切换、冷启动和合盖后的录音。26 需重新验证。**退回**时恢复原输入选择，按所用驱动说明回退独立扩展及其缓存，模拟输出则恢复原布局和引导配置。

<a id="wake"></a>
## 内屏比例、刷新率和开盖黑屏

本机内屏分辨率为 2560 × 1600，2 倍缩放时逻辑桌面为 1280 × 800。显示设置里保存过某个模式，不能证明它正在生效。用 `system_profiler SPDisplaysDataType` 同时看物理分辨率、界面大小、刷新率和 Metal。15 的两次合盖复测在 60 Hz 完成。另一次桌面测量在 120 Hz 下两秒得到 240 个显示回调，不能据此推断 120 Hz 下开盖也通过。若比例或刷新异常，先切回已验证的内屏模式，再试缩放工具和外接屏。

**区分睡眠与显示恢复。** 按以下顺序排查，先用原有能点亮内屏的硬件配置作对照。

1. `pmset -g log | grep -E 'Entering Sleep|DarkWake|Wake from' | tail -n 20` 查看合盖与开盖时刻。只有后台唤醒记录时，先检查系统是否真的转入前台唤醒。完整唤醒后外接屏正常、内屏仍黑，重点看内屏供电、背光和显示缓冲恢复。
2. 这台机器的 [S0ixStandby 0.6.17](https://github.com/labrouss/S0ixStandby/blob/v0.6.17/README.md) 依赖 LPS0 设备 `PNP0D80`。本机使用 `SSDT-DEEPIDLE` 和匹配固件的 `SSDT-PEPD-82SK`，后者配合只针对 `_SB.PEPD._STA` 的改名。用 `ioreg -w0 | grep -E 'PEPD|S0ixStandby|DeepIdleInputWake|PNLF'` 检查设备链。DeepIdleInputWake 1.1.1 用于输入唤醒，本机另有 PNLF 背光表。先核对固件中的实际路径、方法名和原始状态，不全局替换 `_STA`。
3. **全程电池**　拔电等 5 秒，合盖约 1 分钟，保持拔电开盖。**合盖中接电**　拔电合盖约 2 分钟，合盖时插电，等 5 至 8 秒再打开。每次确认内屏、背光、键盘、触控板、窗口拖动、Wi-Fi 重连、录音和图形运算。15 上这两轮均能点亮并拖动窗口，图形回读和约 60 Hz 刷新通过。其余外设需分别记录。
4. **退回**　从原有可启动配置恢复成套的睡眠驱动、对应 ACPI 表和改名项。能唤醒和待机功耗低是两个结论，比较耗电时要固定合盖时长、供电条件和外设。若问题是系统已醒但内屏仍黑，继续查看[核显修复说明](../graphics/README.md)。
