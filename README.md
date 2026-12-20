# 联想 82SK 黑苹果 · Iris Xe 与大小核调频

联想小新 Pro 16 IAH7（82SK）的一组实机故障记录、可重建的 WhateverXe 修复补丁、CPU 调频插件和诊断工具。适用于排查 **核显卡死重启、合盖后系统已醒但内屏不亮，以及睿频插件已加载却没有生效**。

参考硬件为 i9-12900H（6 个性能核、8 个能效核、20 线程）、Intel Iris Xe `8086:46A6`、2560 × 1600 内屏和 AX211。先核对硬件，再决定要不要动引导。即使同为 82SK，屏幕、网卡和触控板也可能不同。

> **实机结果来自 macOS Sequoia 15.8.3（24H241）。Tahoe 26.7.4（25G429）只做了离线适配。**
> 这里没有整套可启动 EFI、系统安装器或预编译的苹果图形驱动。请先准备能实际启动本机的备用引导和可恢复的备份，保留原系统。首次测试不建议抹盘。

## 从遇到的问题开始

| 使用时的表现 | 先检查什么 | 解决办法和验证 |
|---|---|---|
| 突然卡住、重启，报告里出现核显任务完成通知 | 看驱动栈与队列，区分单任务与双任务同编号 | [核显源码、构建与回退](graphics/README.md) |
| 处理图片、视频或 Metal 拷贝时死机 | 看是队列没空位，还是渲染先停顿 | [拷贝队列与证据边界](docs/cases.md) |
| 拔电睡眠后系统在运行，屏幕却不亮 | 对比全程拔电和合盖中接电，记录开盖后的显示状态 | [两种合盖复测](docs/cases.md) |
| 驱动已加载，但开睿频报错或计数一直为零 | 区分整颗 CPU 控制和逐核控制 | [ADLHWPScale 1.2.0](cpu/README.md) |
| 升到 26 只剩基础画面，或无线消失 | 对照内核版本上限、驱动顺序和系统配套组件 | [只读检查工具](diagnostics/README.md) |
| 触控板、键盘、鼠标、USB、声音、Wi-Fi 或蓝牙异常 | 核对控制器、设备 ID、已加载的驱动和实际功能 | [外设排错与配置](docs/peripherals.md) |

## 第一次使用

在 Intel macOS 上安装 Xcode 命令行工具，确认有 Python 3.9 或更高版本。下面仅下载源码、构建诊断工具和读状态，不会挂载 EFI 或修改驱动。

```sh
git clone https://github.com/mjia948-boop/Lenovo-82SK-Hackintosh.git
cd Lenovo-82SK-Hackintosh
python3 -B diagnostics/test.py
zsh diagnostics/build.zsh
zsh diagnostics/run.zsh status
```

1. **对照自己的配置。** 在 EFI 的工作副本上运行 `python3 diagnostics/oc_check.py /path/to/EFI/OC/config.plist --target 26`。检查 15 时用 `--target 15`。需要保留完整的 Kexts 目录。
2. **先单独验证核显。** 保存工作，稳定的桌面环境可运行 `zsh diagnostics/run.zsh metal` 留基线。按[核显说明](graphics/README.md)从指定的上游版本构建并在测试盘上替换。安装配套组件、重启、检查实际加载，再运行 `zsh diagnostics/run.zsh full`。完成两次合盖复测。
3. **再考虑逐核调频。** 只在 25G429 上按 [CPU 文档](cpu/README.md)操作。先在不加载调频插件的配置下确认核显和睡眠，再单独改 CPU 配置。对照两轮耗电、温度和唤醒。出现退化就退回。
4. **逐个恢复外设。** 先准备有线输入和备用网络。Wi-Fi 使用的是预发布适配方案。26 缺少旧 AppleHDA，内置扬声器和耳机没有在 26 上验证解决。

## 验证到哪一步

| 范围 | 已验证 | 仍需确认 |
|---|---|---|
| 15.8.3 实机 | 更新核显后 3,072 个计算结果正确，8 帧回读错误像素为 0，32 MiB 拷贝一致。内屏 60 Hz 的两种唤醒均能拖动窗口 | 罕见的原始崩溃通知能否长期不再出现 |
| 15.8.3 另一次桌面复测 | 内屏 120 Hz 时 2 秒观测到 240 次显示回调，计算、渲染、拷贝都通过 | 没有把 120 Hz 的桌面结果外推到睡眠和续航 |
| 26.7.4 图形组件 | 对照 Graphics 0.4.6 的 Tahoe 组件完成 44 项定向检查。公开补丁从上游重建出的可执行文件与 15 实测版一致 | 26 真机安装、辅助内核缓存、Metal、内屏和合盖 |
| 26.7.4 调频 | 正式内核与调试符号核对，308 项导入名称匹配，65,536 组模拟请求和异常路径测试 | 真机启用、实际性能增益、温度和能耗 |

详细记录见 [实机案例](docs/cases.md)。测试只覆盖所列机器和版本。上游也将部分内屏和睡眠路径标为实验性，见 [WhateverXe 0.8.7 的兼容范围](https://github.com/b00t0x/WhateverXe/blob/0.8.7/README.md#compatibility)。

## 怎么反馈

在 [Issues](https://github.com/mjia948-boop/Lenovo-82SK-Hackintosh/issues) 提供机型、CPU、核显 PCI ID、系统构建号、实际加载版本、供电变化顺序、是否能拖动窗口，以及能复现的最短步骤。附上已脱敏的错误摘要和诊断输出即可。请勿上传完整 EFI、整份系统报告、序列号、主板识别码、账号、网络地址或原始崩溃转储。

## 许可与来源

本仓库新增代码与文档使用 [BSD-3-Clause](LICENSE)。核显修改基于 [WhateverXe](https://github.com/b00t0x/WhateverXe)，保留 [上游许可](graphics/LICENSE.WhateverXe.txt)、[Lilu 许可](graphics/LICENSE.Lilu.txt) 和 [AppleALC 许可](graphics/LICENSE.AppleALC.txt)。CPU 目录保留 [Lilu 声明](cpu/LICENSE.Lilu)。系统组件、外部驱动和工具遵循各自的许可，按各节给出的项目主页获取。
