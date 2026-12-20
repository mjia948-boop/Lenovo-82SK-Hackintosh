"""Read only the relevant OpenCore entries. Never print private EFI fields or mount a disk."""
import argparse
import plistlib
import re
from pathlib import Path

TARGETS = {"15": (24, 6, 0), "26": (25, 6, 0)}
# Public CFBundleIdentifier values, independent of the folder name on disk.
BUNDLES = {
    "as.vit9696.Lilu": "Lilu",
    "org.b00t0x.AMFIAnchor": "AMFIAnchor",
    "org.b00t0x.AMFIAnchorInjector": "AMFIAnchorInjector",
    "org.b00t0x.WhateverXe": "WhateverXe",
    "local.adlhwp.ADLHWPScale": "ADLHWPScale",
}
GPU = ["Lilu", "AMFIAnchor", "AMFIAnchorInjector", "WhateverXe"]
FLAGS = ("-allow3d", "-disablegfxfirmware", "-wex-tgl-s0-csb-resync",
         "-wex-tgl-gpurec", "-wex-tgl-stampfix", "-wex-tgl-ctxcache",
         "-wex-tgl-constalt", "-wex-d13-s0ix-wells")


def version(value, default):
    if not value:
        return default
    if not re.fullmatch(r"[0-9]+(\.[0-9]+){0,2}", value):
        raise ValueError
    parts = tuple(map(int, value.split(".")))
    return parts + (0,) * (3-len(parts))


def eligible(entry, target):
    return (entry.get("Enabled") is True and entry.get("Arch", "Any") in ("Any", "x86_64")
            and version(entry.get("MinKernel"), (0, 0, 0)) <= target
            <= version(entry.get("MaxKernel"), (999, 999, 999)))


def child(root, relative):
    path = (root / relative).resolve()
    if not path.is_relative_to(root) or not path.is_file():
        raise ValueError
    return path


def check(path, target, cpu=False):
    config = plistlib.loads(path.read_bytes())
    folder = (path.parent / "Kexts").resolve()
    entries = config["Kernel"]["Add"]
    found, errors = {}, []
    for number, row in enumerate(entries):
        try:
            if not eligible(row, TARGETS[target]):
                continue
            folder_name = Path(row["BundlePath"])
            info = plistlib.loads(child(folder, folder_name / row["PlistPath"]).read_bytes())
            exe = row["ExecutablePath"]
            if info.get("CFBundleExecutable") or exe:
                if not exe or Path(exe).name != info.get("CFBundleExecutable"):
                    raise ValueError
                child(folder, folder_name / exe)
            label = BUNDLES.get(info["CFBundleIdentifier"])
            if label:
                if label in found:
                    errors.append("重复加载 " + label)
                found[label] = (number, info.get("CFBundleVersion", ""), row)
        except (ValueError, OSError, KeyError, TypeError, plistlib.InvalidFileException):
            errors.append(f"检查 Kernel/Add 第 {number+1} 行的路径、版本范围和 Info.plist")
    for label in GPU:
        if label not in found:
            errors.append(label + " 不在目标内核的有效加载项中")
    if all(x in found for x in GPU):
        order = [found[x][0] for x in GPU]
        if order != sorted(order):
            errors.append("本机验证顺序为 " + " → ".join(GPU))
    add = config.get("NVRAM", {}).get("Add", {})
    flags = {flag for group in add.values() for flag in group.get("boot-args", "").split()}
    missing = [flag for flag in FLAGS if flag not in flags]
    if missing:
        errors.append("与 82SK 修复参考参数不同，未见 " + " ".join(missing))
    if target == "26" and "-btleadv" in flags:
        print("提醒  更新前先移除 -btleadv 并正常启动一次。")
    hwp = found.get("ADLHWPScale")
    if target == "26" and hwp and hwp[1] != "1.2.0":
        errors.append("26 的加载项混入未验证的 ADLHWPScale 版本")
    if cpu:
        if target != "26":
            errors.append("1.2.0 联测仅针对 26.7.4")
        elif hwp is None:
            errors.append("未开启 ADLHWPScale 联测项。首启请不加 --cpu")
        else:
            if hwp[0] <= found.get("Lilu", (len(entries),))[0]:
                errors.append("ADLHWPScale 需要排在 Lilu 后")
            if any(hwp[2].get(k) != "25.6.0" for k in ("MinKernel","MaxKernel")):
                errors.append("CPU 插件的两个内核范围端点都应为 25.6.0")
            emu = config["Kernel"].get("Emulate", {})
            if (emu.get("Cpuid1Data") != bytes.fromhex("55060a00")+bytes(12)
                or emu.get("Cpuid1Mask") != bytes.fromhex("ffffffff")+bytes(12)
                or not eligible(dict(emu, Enabled=True), TARGETS[target])):
                errors.append("CPU 模拟与 82SK 逐核配置不符，先核实机型和调频模式")
            if "-adlhwp_off" in flags:
                errors.append("启动参数关闭了 ADLHWPScale")
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("config", type=Path)
    parser.add_argument("--target", choices=TARGETS, required=True)
    parser.add_argument("--cpu", action="store_true", help="对照 26.7.4 的逐核调频配置")
    args = parser.parse_args()
    try:
        errors = check(args.config, args.target, args.cpu)
    except (OSError, ValueError, TypeError, KeyError, AttributeError, plistlib.InvalidFileException):
        print("无法解析配置。请指定含配套 Kexts 目录的 OC/config.plist。")
        return 2
    for message in errors:
        print("复核  " + message)
    if not errors:
        print("所查 EFI 路径、版本范围和参考加载项通过。仍需 ocvalidate 与真机复测。")
    return int(bool(errors))


if __name__ == "__main__":
    raise SystemExit(main())
