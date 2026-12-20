#!/usr/bin/env python3
"""Compile original policy, activation and route functions against memory-only stubs."""
import os, plistlib, re, struct, subprocess
from pathlib import Path

root = Path(__file__).resolve().parents[1]
build = root / 'build'
source = (root / 'src/ADLHWPScale.cpp').read_text()
tests = root / 'tests'
live_id = os.environ.get('CHECK_HARDWARE') == '1'
target = 'CHECK_KERNEL' in os.environ
kernel = Path(os.environ['CHECK_KERNEL']).resolve() if target else build / 'synthetic.bin'

def output(*args):
    return subprocess.check_output([str(x) for x in args], text=True)

def check(value, message):
    if not value:
        raise RuntimeError(message)

def section(start, end):
    start = source.index(start)
    return source[start:source.index(end, start)]

def kernel_window():
    syms = {}
    for line in output('nm', '-gn', kernel).splitlines():
        fields = line.split()
        if len(fields) >= 3 and len(fields[0]) == 16:
            syms[fields[-1]] = int(fields[0], 16)
    for name in re.findall(r'symbol\("(_\w+)"\)', source):
        check(syms.get(name), 'missing kernel symbol ' + name)
    start, end = syms['_xcpm_enable_pstate_ctrs'], syms['_xcpm_get_deadline']
    check(0 < end-start <= 0x2000, 'unexpected kernel symbol range')
    dsym = Path(str(kernel) + '.dSYM') / 'Contents/Resources/DWARF/kernel'
    if dsym.is_file() and 'CHECK_KERNEL' in os.environ:
        expected = [i for i in output('nm','-n',dsym).splitlines() if i.endswith(' _xcpm_set_pstate')]
        check(len(expected)==1, 'KDK dSYM must contain exactly one XCPM setter')
        actual = int(expected[0].split()[0],16)
        check(start < actual < end, 'XCPM dSYM symbol outside the validated window')
        os.environ['EXPECT_RELATIVE'] = str(actual - start)

    with kernel.open('rb') as f:
        magic, cpu, _, _, count, size, _, _ = struct.unpack('<8I', f.read(32))
        check((magic, cpu) == (0xfeedfacf, 0x1000007), 'expected thin x86_64 kernel')
        cmds, cursor = f.read(size), 0
        for _ in range(count):
            cmd, n = struct.unpack_from('<II', cmds, cursor)
            if cmd == 0x19:
                addr, vsize, off, fsize = struct.unpack_from('<4Q',cmds,cursor+24)
                if addr <= start < end <= addr+min(vsize,fsize):
                    return off + start - addr, end-start
            cursor += n
    raise RuntimeError('XCPM symbol range is outside the file')

kext = build / 'ADLHWPScaleTahoe.kext/Contents'
info = plistlib.loads((kext / 'Info.plist').read_bytes())
binary = kext / 'MacOS' / info['CFBundleExecutable']
check(info['CFBundleIdentifier'] == 'local.adlhwp.ADLHWPScale', 'wrong bundle')
check(info['CFBundleVersion'] == info['CFBundleShortVersionString'] == '1.2.0', 'wrong version')
check(info['OSBundleLibraries']['as.vit9696.Lilu'] == '1.7.2', 'Lilu version drift')
check((kext / 'Resources/LICENSE.Lilu').read_bytes() == (root/'LICENSE.Lilu').read_bytes(), 'missing licence')
check(output('lipo', '-archs', binary).strip() == 'x86_64', 'unexpected architecture')
check(not re.search(r'\s(?:rdmsr|wrmsr)\b', output('xcrun', 'llvm-objdump', '-d',binary)), 'raw MSR I/O')
os.environ.pop('EXPECT_RELATIVE', None)
check('KernelVersion::Tahoe,\n    KernelVersion::Tahoe,' in source, 'plugin must be Tahoe-only')
check(source.count('try_write(') == 1 and 'try_write(0x774, new_req)' in source, 'unexpected MSR write')
check(source.count('g_enable = 0;') == 1 and source.count('store_n(&g_enable, 1,') == 1,
      'unexpected activation path')

if target:
    start, length = kernel_window()
else:
    # Exercise the matching logic with a fabricated region. Never save a KDK
    # excerpt and never need administrator privileges or the local kernel.
    guard = (root / 'src/guard.hpp').read_text()
    region = bytearray(0x1800)
    for offset, pattern in [(0x510, 'prologue_sig'), (0x510 + 0x168, 'write_sig')]:
        fields = guard.split(pattern + '[] = {', 1)[1].split('}', 1)[0].strip()
        data = bytes(int(n, 0) for n in fields.split(','))
        region[offset:offset+len(data)] = data
    kernel.write_bytes(region)
    start, length = 0, len(region)
print('Kernel input:', 'local KDK image' if target else 'synthetic fixture', flush=True)
print('CPU input:', 'hardware CPUID' if live_id else 'synthetic CPUID', flush=True)
cpp = (tests / 'mock.hpp').read_text()
cpp += section('#define HWP_MAX_CPUS', 'static inline void cpuid_leaf')
if live_id:
    cpp += section('static inline void cpuid_leaf','// XNU x86_64')
else:
    cpp += (tests / 'mock_cpuid.hpp').read_text()
cpp += section('// XNU x86_64', 'static void probe_cpu_cb')
cpp += section('static void probe_cpu_cb','static const char *core_type_name')
cpp += section('static int adlhwp_enable_handler','SYSCTL_NODE(_debug,')
cpp += section('static void on_patcher_load','static void adlhwp_plugin_start')
cpp += (tests / 'test.cpp').read_text()
(build / 'replay.cpp').write_text(cpp)
# The test has no macOS kernel headers or access to the running kernel.
subprocess.run(['clang++','-std=c++17','-O2','-arch','x86_64','-Wall','-Wextra','-Werror',
                '-Wno-unused-parameter','-Wno-unused-variable',str(build/'replay.cpp'),
                '-o',str(build/'replay')], check=True)
subprocess.run([str(build/'replay'), str(kernel), str(start), str(length)], cwd=tests, check=True)
print('PASS bundle, Lilu, architecture, no direct RDMSR/WRMSR.', flush=True)
checker = build / 'check-adlhwp'
for bad in (binary, checker, root / 'Info.plist'):
    result = subprocess.run([str(checker), str(bad)], capture_output=True)
    check(result.returncode == 1, 'checker accepted an invalid file or crashed')
print('PASS malformed and non-kernel inputs rejected.',flush=True)
if 'CHECK_KERNEL' in os.environ:
    subprocess.run([str(checker), str(kernel)], check=True)
else:
    print('Fixture-only replay. Set CHECK_KERNEL to require the exact 25G429 preflight.')
