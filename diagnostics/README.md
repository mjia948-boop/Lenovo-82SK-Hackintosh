# 82SK 诊断工具

[返回首页](../README.md) · [故障案例](../docs/cases.md)

在仓库根目录执行。工具不需要管理员权限，不挂载引导分区，不写 NVRAM，不上传报告。构建会在本目录下生成 build。测试会使用本机核显，若设备已经频繁死机，先备份并保存工作，从配置和状态检查开始。

## 在换系统前检查配置

需要 Python 3.9 或更高版本。把自己的 EFI 拷到本地工作目录，保留完整的 OC/Kexts 目录结构。把下列示例中的路径换成工作副本。

```sh
python3 -B diagnostics/test.py
python3 diagnostics/oc_check.py /path/to/EFI/OC/config.plist --target 15
python3 diagnostics/oc_check.py /path/to/EFI/OC/config.plist --target 26
python3 diagnostics/oc_check.py /path/to/EFI/OC/config.plist --target 26 --cpu
```

前两个目标分别模拟 15.8.3 的 Darwin 24.6.0 和 26.7.4 的 Darwin 25.6.0。最后一条只在准备 CPU 联测时使用。首启配置没有 1.2.0 属正常。用 `sw_vers -buildVersion` 核实构建号，不能仅凭 Darwin 大版本判断驱动兼容。

- 读取启用状态、x86_64 架构、内核范围、实际文件、包标识和参考顺序。再对照这套核显修复使用的参数。联测模式还查 CPU 插件和仿真设置。
- 例如旧配置里的 MaxKernel 若为 24.99.99，启动 26 时会跳过该项。先确认上游和本机代码适用，不能无条件删除所有版本限制。对照 [OpenCore 的 Kernel 配置说明](https://github.com/acidanthera/OpenCorePkg/blob/master/Docs/Configuration.tex)。
- 退出值 0 表示本脚本检查的字段符合参考，1 表示应逐项复核，2 表示文件或参数不可用。它不了解你的固件、实际启动路径和所有第三方依赖。仍须使用对应版本的 ocvalidate，并在启动后确认实际加载。

## 从桌面检查

在 Intel macOS 上安装 Xcode 命令行工具，内屏设为主屏，避免测试期间切换刷新率。先构建一次。

```sh
zsh diagnostics/build.zsh
zsh diagnostics/run.zsh status
```

status 检查硬件、系统构建、供电方式、已加载扩展版本及可用的 CPU 调频计数。两个相同版本号的 WhateverXe 可以含有不同修复。可另用下面两条命令，在本机对照已加载和候选扩展的 Mach-O UUID。请将最后的路径替换为实际构建输出。

```sh
kmutil showloaded --list-only | grep -F 'org.b00t0x.WhateverXe ('
dwarfdump --uuid /path/to/WhateverXe.kext/Contents/MacOS/WhateverXe
```

确认桌面稳定、文件已保存后，按需要选择 **一条**。负载模式只允许参考 CPU、核显和 24H241 或 25G429 两个构建号。

```sh
zsh diagnostics/run.zsh metal
zsh diagnostics/run.zsh full
```

| 读数 | 如何解释 |
|---|---|
| metal | 编译并执行 3 轮 Metal 计算，核对 3,072 个结果。再画 8 帧 256 × 160 图像，逐像素回读。以 4 组在途请求累计拷回 32 MiB 数据，并测内屏刷新回调 |
| full | 包含 metal。要求本仓库核显补丁提供配套观测字段。另检查睡眠钩子、各显示接口电源状态、命令提交是否推进、超时和重置。原版驱动缺少字段时改做 metal 基线 |
| 画面与刷新 | 以 2560 × 1600 渲染尺寸、固定 60 或 120 Hz 为基准。2 秒回调频率偏差上限为 2 Hz，回调数至少为标称刷新率的 1.8 倍，最大间隔约 3 帧。不同缩放或可变刷新率可能不适用 |
| 专用引擎 | 本轮接管增量为零会提示。开机以来也没观察到接管时，full 会提示需补测。单看接管数量不能判断数据是否正确 |
| 超时与重置 | 每轮开始前和结束后都检查累计值。已有超时或重置，即使测试过程中未新增，也会提示检查此前的异常 |

测试使用离屏绘制和系统显示回调。它不能代替人眼观察亮屏、闪烁或拖动窗口。按[两种合盖流程](../docs/cases.md)分别测，每次开盖后重跑。若测试未通过，请保存输出，并记录是在升级前、CPU 关闭时还是 CPU 开启时发生。
