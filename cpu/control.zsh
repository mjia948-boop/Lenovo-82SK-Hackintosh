#!/bin/zsh -f
# Run as the console user. Only a fixed sysctl operation may request sudo.
emulate -R zsh
set -eu
set -o pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
export LC_ALL=C
cd "${0:A:h}"

fail() { print -u2 -r -- "$*"; exit 1; }
case "${1:-status}" in
    status|enable|disable) mode=${1:-status} ;;
    *) fail '用法为 zsh control.zsh [status|enable|disable]' ;;
esac
(( $# <= 1 )) || fail '只接受一个参数。'

check_system() {
    [[ "$(sw_vers -productVersion)" == 26.7.4 && "$(sw_vers -buildVersion)" == 25G429 &&
       "$(uname -r)" == 25.6.0 && "$(uname -m)" == x86_64 ]] ||
       fail '只支持 macOS 26.7.4 正式版 25G429，未做任何改动。'
    (( EUID != 0 )) || fail '用当前用户运行，请不要用 sudo 启动整个脚本。'
    local loaded
    loaded=$(kmutil showloaded --list-only 2>/dev/null) || fail '无法核对已加载的插件。'
    [[ "$loaded" == *' local.adlhwp.ADLHWPScale (1.2.0) '* ]] ||
       fail '没有加载 ADLHWPScale 1.2.0，请检查测试盘和 Lilu 的加载顺序。'
    if [[ "$mode" != disable ]]; then
        [[ -f build/plugin.uuid ]] || fail '没有找到本次构建的插件标识，请先运行 make。'
        local uuid=$(<build/plugin.uuid)
        [[ ${#uuid} == 36 && "$loaded" == *" local.adlhwp.ADLHWPScale (1.2.0) $uuid "* ]] ||
            fail '加载的插件与本次构建不符，请检查实际使用的测试盘。'
        [[ "$loaded" == *' as.vit9696.Lilu (1.7.2) '* ]] || fail '需要 Lilu 1.7.2。'
    fi
}
check_desktop() {
    [[ "$(sysctl -n hw.model)" == MacBookPro16,2 &&
       "$(sysctl -n hw.logicalcpu)" == 20 && "$(sysctl -n kern.safeboot)" == 0 ]] ||
       fail '要求与测试机相同的机型设置、20 个线程及正常启动。'
    [[ "$(stat -f %u /dev/console)" == "$EUID" ]] && pgrep -xu "$EUID" Dock >/dev/null ||
       fail '必须在本机正常登录图形桌面后开启。'
    [[ -x build/check-adlhwp ]] && build/check-adlhwp ||
       fail '调频接口未通过预检，请检查构建和内核。'
    local expected
    expected=$(xcrun dwarfdump --uuid /System/Library/Kernels/kernel |
        awk '/^UUID: .* [(]x86_64[)]/{print $2; n++} END {exit(n!=1)}') ||
        fail '无法读取正式内核标识。'
    [[ ${#expected} == 36 && "$(sysctl -n kern.uuid)" == "$expected" ]] ||
        fail '运行内核与预检文件不一致。'
}
probe() {
    local values key
    (( $(sysctl -n machdep.cpu.signature) == 0xA0655 )) ||
        fail '系统 CPU 识别与预期的逐核配置不符。'
    sysctl -n debug.adlhwp.dump | awk -f scripts/check-cores.awk ||
        fail '要求全部 20 个线程正常且处于逐核模式。请检查 pkg_ctrl、pm_en 和核心能力。'
    values=" $(sysctl -n debug.adlhwp.stats) " || fail '驱动状态不可用。'
    for key in route_ok=1 writes_772=0 read_errors=0 write_errors=0; do
        [[ "$values" == *" $key "* ]] || fail "未满足 $key。请关闭调频并检查引导。"
    done
    print -r -- "$values"
}
write_count() {
    print -r -- "$1" | awk '{
        for (i=1;i<=NF;i++) if ($i ~ /^writes_774=[0-9]+$/) {
            split($i,p,"="); count=p[2];n++
        }
    } END { if(n==1) print count; else exit 1 }'
}
verify_activity() {
    local values before after i
    for i in {0..6}; do
        values=$(probe) || return 1
        [[ "$values" == *" enable=1 "* && "$values" == *" pcore_highest=63 ecore_highest=38 "* ]] || return 1
        after=$(write_count "$values") || return 1
        if (( i==0 )); then
            before=$after
        elif (( after>before )); then
            print "性能核请求实际更新 $((after-before)) 次。请另测性能、温度和耗电。"
            return 0
        fi
        (( i==6 )) && break
        /usr/bin/cksum /System/Library/Kernels/kernel >/dev/null || return 1
        sleep 0.25
    done
    return 1
}
rollback() {
    if (( armed )); then
        if sudo -n /usr/sbin/sysctl -w debug.adlhwp.enable=0 &&
           [[ "$(sysctl -n debug.adlhwp.enable)" == 0 ]]; then
            print -u2 '已停止调频转换。'
        else
            print -u2 '未能确认关闭。请正常重启并换回原 EFI。'
        fi
    fi
}
check_system
if [[ "$mode" == disable ]]; then
    sudo /usr/sbin/sysctl -w debug.adlhwp.enable=0
    [[ "$(sysctl -n debug.adlhwp.enable)" == 0 ]] || fail '关闭失败，请正常重启并换回原 EFI。'
    print '已停止转换，恢复原 CPU 识别方式还需用原 EFI 重启。'
    exit 0
fi
if [[ "$mode" == status ]]; then
    sysctl -n debug.adlhwp.stats
    probe >/dev/null
    print '逐核模式和插件路由检查通过。请另看 enable 与 writes_774。'
    exit 0
fi
check_desktop
prior=$(probe) || exit 1
[[ "$prior" == *' enable=0 '* ]] || fail '状态不符或已经启用。请用 status 查看，保持现状。'
[[ -t 0 ]] || fail '仅支持交互式启用。'
print '仅限 82SK i9-12900H。确认已验证备用引导和睡眠唤醒。仅对本次启动生效。'
read -r 'answer?输入 YES 开启并复测 > ' || exit 1
[[ "$answer" == YES ]] || fail '已取消。'
sudo -v || fail '未取得授权。'
armed=1
trap rollback EXIT
trap 'exit 1' INT TERM HUP
sudo -n /usr/sbin/sysctl -w debug.adlhwp.enable=1 || fail '系统拒绝开启。'
verify_activity || fail '负载下未能确认有效写入，正在关闭转换。'
armed=0
