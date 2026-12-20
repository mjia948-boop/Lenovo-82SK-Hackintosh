"""Exercise the desktop checks with generated counters, without privileged commands."""
from pathlib import Path
import subprocess

root=Path(__file__).resolve().parent.parent
header='real_ncpus=20 max_leaf=0x20 hwp=1 hwp_pkg=1 enable=0 msr_1ad=0x32(b0=50,b1=50)'
def sample(n):
    kind,hi=('P(0x40)',63+n%2) if n<12 else ('E(0x20)',38)
    return f'cpu={n:02} type={kind} pm_en=1 cap=0x00(hi={hi},lo=1) req=0x00(pkg_ctrl=0)'
normal=header+'\n'+'\n'.join(sample(i) for i in range(20))+'\n'
for name,data,rc in [
    ('normal',normal,0),
    ('duplicate',normal.replace('cpu=01','cpu=00'),1),
    ('missing',normal.replace(sample(7),''),1),
    ('package',normal.replace('pkg_ctrl=0','pkg_ctrl=1'),1),
    ('mixed',normal.replace('pkg_ctrl=0','pkg_ctrl=1',1),1),
    ('power off',normal.replace('pm_en=1','pm_en=0',1),1),
    ('wrong cap',normal.replace('hi=38','hi=39',1),1),
    ('invalid',normal.replace(sample(9),'cpu=09 valid=0'),1)]:
    result=subprocess.run(['awk','-f','scripts/check-cores.awk'],input=data,text=True,cwd=root)
    if result.returncode!=rc: raise ValueError(name)

# Select only read and rollback functions. The rollback command is stubbed
# before zsh can parse the test. The real entry point is never evaluated.
script=(root/'control.zsh').read_text()
functions=script[script.index('probe() {'):script.index('\ncheck_system\n')]
functions=functions.replace('sudo -n /usr/sbin/sysctl -w debug.adlhwp.enable=0','fake_close')
if 'sudo' in functions or '/sbin/' in functions or 'sysctl -w' in functions:
    raise ValueError('unexpected system write path in mock')
prefix="""
set -eu
set -o pipefail
fail() { print -u2 -- "$*"; exit 1; }
sysctl() {
    case "$2" in
        machdep.cpu.signature) print $((0xA0655)) ;;
        debug.adlhwp.dump) print -r -- "$sample" ;;
        debug.adlhwp.stats)
            print "route_ok=1 enable=1 scale_min=0 pcore_highest=63 ecore_highest=38 hook_calls=3 writes_774=$ticks writes_772=0 read_errors=0 write_errors=$errors context_skips=0" ;;
        debug.adlhwp.enable) print 0 ;;
        *) exit 1 ;;
    esac
}
fake_close() { print 'mock disabled'; }
"""
end="""
armed=1
trap rollback EXIT
verify_activity || exit 1
armed=0
"""
for change,errors,rc in [(1,0,0),(0,0,1),(1,1,1)]:
    part=functions.replace('/usr/bin/cksum /System/Library/Kernels/kernel >/dev/null || return 1',
                           'ticks=$((ticks+change))').replace('sleep 0.25',':')
    if 'cksum' in part: raise ValueError('unexpected test workload')
    env=dict(PATH='/usr/bin:/bin',sample=normal,change=str(change),errors=str(errors),ticks='1')
    result=subprocess.run(['/bin/zsh','-f','-c',prefix+part+end],cwd=root,env=env,
                          text=True,capture_output=True)
    if result.returncode!=rc or result.stdout.count('mock disabled')!=rc:
        raise ValueError((change,errors,result))
print('PASS desktop readiness, progress check, automatic rollback (11 synthetic cases)')
