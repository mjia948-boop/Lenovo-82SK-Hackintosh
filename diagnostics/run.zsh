#!/bin/zsh -f
set -eu
set -o pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
cd "${0:A:h}"
die() { print -u2 -r -- "$*"; exit 1; }
mode="${1:-status}"
case "$mode" in
    status|metal|full) ;;
    *) die '用法  zsh diagnostics/run.zsh [status|metal|full]' ;;
esac
[[ -x build/state ]] || die '请先在项目根目录运行 zsh diagnostics/build.zsh。'
build/state hardware || die '不匹配 i9-12900H 和 8086:46A6，请勿套用本机配置。'
print "macOS $(sw_vers -productVersion) ($(sw_vers -buildVersion)) / Darwin $(uname -r)"
pmset -g batt | head -n 1
drivers="$(kmutil showloaded --list-only 2>/dev/null)" || die '无法读取扩展列表。'
print -r -- "$drivers" | awk '/(WhateverXe|ADLHWPScale|AppleIntelTGL[A-Za-z]*|CpuTopologyRebuild|S0ixStandby|Lilu) \(/{for(i=1;i<=NF;i++) if($i~/^\(/) {print $(i-1),$i; break}}'
if stats="$(sysctl -n debug.adlhwp.stats 2>/dev/null)"; then
  print -r -- "$stats" | awk '{for(i=1;i<=NF;i++)if($i~/^(enable|route_ok|writes_774|writes_772|context_skips|read_errors|write_errors)=/)printf "%s ",$i;print ""}'
else
  print '未发现 ADLHWPScale 统计接口。首启不加载此插件时属正常。'
fi
if [[ "$mode" == status ]]; then
    print '只检查识别与加载状态。尚未测试调频、图形运算或开盖。'
    exit 0
fi
case "$(sw_vers -buildVersion)" in
  24H241|25G429) ;;
  *) die '该构建不在两套参考环境内。仅输出状态。' ;;
esac
if [[ "$mode" == full ]]; then
    before="$(build/state state)" || die '未找到配套观测字段或显示状态异常。普通 Metal 基线可用 metal 模式单独测。'
fi
build/compute || die 'Metal 计算未通过。'
build/render || die '绘制或逐像素回读失败。'
build/queue || die '四组在途拷贝或数据核对失败。'
build/cadence || die '内屏模式或回调节奏超出基准。请检查主屏、刷新率及系统负载。'
if [[ "$mode" == full ]]; then
    after="$(build/state state)" || die '负载后驱动或内屏状态异常。'
    print -r -- "$before"$'\n'"$after" | awk -f delta.awk || die '请核对上方的任务、超时和重置计数。'
fi
print "完成 $mode 检查。开盖后能否看到并拖动窗口仍需人工确认。"
