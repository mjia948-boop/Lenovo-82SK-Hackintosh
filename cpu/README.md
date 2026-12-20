# ADLHWPScale 1.2.0 · 82SK 逐核调频实验

**仅针对联想 82SK 的 i9-12900H 和 macOS Tahoe 26.7.4 正式版 25G429。** 已对照该版本的 Intel 正式内核、调试符号和 Lilu 1.7.2 做离线验证，尚未在这台机器上启动 26 测试。先确认有能独立启动的备用引导和可还原的备份。不要把这里的设置直接套给其他机型。

## 故障现象与判断

在这台电脑的 15.8.3 上，旧插件 1.1.0 能出现在已加载列表里，但登录后请求开启时返回 `Operation not supported`。读状态时看到 `route_ok=1`、`enable=0`，有效写入次数始终为零。使用旧插件的机器可先执行下列只读检查。

```sh
sw_vers
sysctl -n machdep.cpu.signature
sysctl -n debug.adlhwp.stats
sysctl -n debug.adlhwp.dump
```

- `route_ok=1` 只表示找到系统的调频入口。还要看开关、每个线程的控制方式和负载下的计数变化。
- 省电试调把系统识别的 CPU 从 `0xA0655` 改为 `0x706E5` 后，20 个线程的 `pkg_ctrl` 都为 1，表示系统按整颗 CPU 请求性能。旧插件要求逐核请求，因此主动拒绝启动。新版也会拒绝这种状态。
- 旧版还要求 15 的特定内核，无法通过改大 OpenCore 的版本上限移植。本次把核对范围换到 25G429，并在独立测试配置中恢复此前可用的逐核模式。

## 插件做什么

HWP 是处理器按操作系统给出的目标和上下限自行选择性能的机制。本机的性能核和能效核对同一数值的解释不同。按 [Linux intel_pstate 的 Alder Lake 系数](https://github.com/torvalds/linux/blob/master/drivers/cpufreq/intel_pstate.c)换算，系统给出上限 50 时，性能核采用 `ceil(50 × 100000 / 78741)`，再受本机最低性能核能力 63 限制。实际写入的是性能请求，**63 不是 6.3 GHz，也不保证实际频率或跑分提高**。

系统先完成自己的请求。只有当前逻辑核为性能核、线程未换核、中断状态符合要求、HWP 开启且系统上限恰好为 50 时，插件才换算最高值和非零目标值。保持最低值和能效偏好，跳过能效核、整包请求、系统已下调的上限和重复换算。寄存器写入失败后本次启动拒绝再次启用。修改 CPU 识别方式本身也可能改变休眠功耗。

## 编译和离线检查

在 Intel Mac 上安装 Xcode 命令行工具和 Python 3。已验证 Apple clang 17、macOS SDK 15.5、Python 3.9。以下命令均在本仓库的 `cpu/` 目录执行，不需要管理员权限。

```sh
make deps
make
make test
```

- `make deps` 从 [Lilu 1.7.2](https://github.com/acidanthera/Lilu/tree/e4748cc081bf060302c7d3c44a643ce1d11b7e1d) 和 [MacKernelSDK](https://github.com/acidanthera/MacKernelSDK/tree/3f750085caa17ec3a7880f11c11bf4f48cd6a164) 的固定提交下载源码并在解压前校验 SHA-256。具体版本和校验值见 [deps.sh](scripts/deps.sh)。如果上游重打包导致校验失败，请先查清差异。已有同版本离线依赖时可跳过下载，用 `make DEPS=/path/to/deps` 和 `make test DEPS=/path/to/deps`，其下应有 `Lilu-1.7.2/Lilu` 和 `MacKernelSDK/Headers`。
- 产物是 `build/ADLHWPScaleTahoe.kext`、`build/check-adlhwp` 和 `build/plugin.uuid`。保留整份构建目录，桌面工具要核对加载插件是否与它一致。
- 默认测试使用合成 CPU、模拟寄存器和构造的匹配区域，不访问实机调频接口。覆盖 65,536 种上限与目标组合、缺失与重复特征、换核、读写错误，以及 11 组桌面检查和自动关闭模拟。源码不含 Apple 内核或实机转储。

要复核实际 26 内核，可自行从 [Apple Developer](https://developer.apple.com/download/all/) 获取与 25G429 配套的 KDK。指定独立的 Intel 正式版 `kernel`，保留同目录里的 `kernel.dSYM`。第二个路径指向计划由 OpenCore 加载的 Lilu 主程序。以下示例须替换前两行路径。

```sh
KERNEL=/path/to/KDK/System/Library/Kernels/kernel
LILU=/path/to/Lilu.kext/Contents/MacOS/Lilu
build/check-adlhwp "$KERNEL"
CHECK_KERNEL="$KERNEL" make test
python3 tests/imports.py "$KERNEL" "$LILU"
```

在实机 i9-12900H 上可增加 `CHECK_HARDWARE=1 CHECK_KERNEL="$KERNEL" make test`，此时读取用户态 CPUID，寄存器读写仍为模拟。这次 25G429 离线预检核对了 9 个符号，找到唯一入口并与 dSYM 中的调频函数地址一致。308 个导入名中内核提供 298 个、Lilu 提供 10 个。导入名匹配不能代替实际加载。

## 分阶段安装

1. **先测基础系统。** 使用单独的测试 U 盘，保留原 EFI。先不注入本插件，确认目标系统能进桌面、核显加速和合盖正常，记录待机耗电与同一任务的耗时。进入目标桌面运行 `build/check-adlhwp`，它只读当前系统内核。失败就停在这步。
2. **只改测试盘。** 本机以 `MacBookPro16,2` 作为机型设置，真实 CPU 签名是 `0x906A3`。在 [OpenCore 的 Kernel → Emulate](https://github.com/acidanthera/OpenCorePkg/blob/master/Docs/Configuration.tex) 中，测试用的 `Cpuid1Data` 为 `55060A00 00000000 00000000 00000000`，`Cpuid1Mask` 为 `FFFFFFFF 00000000 00000000 00000000`，两者都是 16 字节的 Data。事先保存整份原配置，不要改动其他项目。真实硬件签名仍由插件独立核验。
3. 把 `build/ADLHWPScaleTahoe.kext` 复制到测试盘 `EFI/OC/Kexts/`，在 `Kernel → Add` 中排到 Lilu 1.7.2 后面。旧版与新版标识相同，禁止同时注入。停用旧版登录助手，不要设置开机自动调频。

| 配置项 | 测试值 |
|---|---|
| BundlePath | `ADLHWPScaleTahoe.kext` |
| ExecutablePath | `Contents/MacOS/ADLHWPScale` |
| PlistPath | `Contents/Info.plist` |
| Arch | `x86_64` |
| Enabled | `true` |
| MinKernel 和 MaxKernel | 均为 `25.6.0` |

4. 用同版 `ocvalidate` 检查测试配置，从测试 U 盘重新进入 26。插件默认关闭换算。先在普通用户桌面执行 `zsh control.zsh status`，应看到 `route_ok=1`、`enable=0`。检查逐核请求时，6 个性能核共 12 个线程、8 个能效核共 8 个线程都需满足 `pm_en=1` 和 `pkg_ctrl=0`。
5. **可选启用。** 确认尚能从原 EFI 启动，使用 `zsh control.zsh enable`，读完提示再输入 YES。只有最后的固定开关操作需要管理员权限。工具不改 EFI、不装常驻服务、不修改 sudoers。开启后执行短负载并复核写入次数，未观察到增长会尝试关回去。手动关闭用 `zsh control.zsh disable`。不要以 root 身份运行整个脚本。

## 验收和回退

| 观察结果 | 处理 |
|---|---|
| 找不到 `debug.adlhwp` | 核对系统构建号、真实硬件、Lilu 和 EFI 加载顺序。 |
| `route_ok=0` 或预检失败 | 保持关闭，换回原配置。不同构建号须重新核对内核。 |
| `pkg_ctrl=1` 或某个线程失效 | 保持关闭。先确认实际使用的是测试盘和预期的 CPU 识别方式。 |
| `enable=1` 且 `writes_774` 随负载增长 | 才能确认换算路径发生过写入。还要确认 `writes_772=0`、读写错误都为零，并对比实际耗时。 |
| 只有 `context_skips` 增加或无有效更新 | 当前调用环境不满足换算条件。不要强制开启，先检查系统运行状态。 |

保持同样的供电、温度和负载，分别记录原配置、测试配置未开启、开启后三组结果。每组重复三次单线程任务，并观察温度和风扇。分别做一次拔电合盖开盖和合盖中接电再开盖，复查亮屏、拖动窗口、待机耗电和计数。不要用单个瞬时频率判断收益。

遇到异常先运行 `zsh control.zsh disable`。关闭只会停止后续换算。本次启动的转换开关重启后自动复位，EFI 的机型设置仍保留。要完全撤回，请从原 EFI 重启并恢复原配置。若测试盘无法正常开机，关机拔掉测试盘，从事先验证过的备用引导启动。

## 来源

原创代码沿用仓库根目录许可证。Lilu 插件入口采用 BSD 三条款，见 [LICENSE.Lilu](LICENSE.Lilu)，构建时同时放入插件。MacKernelSDK 的[根许可为 APSL 2.0](https://github.com/acidanthera/MacKernelSDK/blob/3f750085caa17ec3a7880f11c11bf4f48cd6a164/LICENSE.txt)，使用未修改头文件，未打包 SDK。接口和控制语义参考 [XNU 的寄存器访问](https://github.com/apple-oss-distributions/xnu/blob/main/osfmk/x86_64/locore.s)、[多核回调](https://github.com/apple-oss-distributions/xnu/blob/main/osfmk/i386/mp.h)及 [Linux HWP 文档](https://github.com/torvalds/linux/blob/master/tools/power/x86/x86_energy_perf_policy/x86_energy_perf_policy.8)。
