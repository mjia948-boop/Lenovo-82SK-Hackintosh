#!/usr/bin/env python3
"""Resolve Mach-O imports by symbol, without starting the kext or loading a kernel."""
import argparse
import pathlib
import subprocess

root = pathlib.Path(__file__).resolve().parents[1]
binary = root/'build/ADLHWPScaleTahoe.kext/Contents/MacOS/ADLHWPScale'
p = argparse.ArgumentParser()
p.add_argument('kernel', help='Path to the thin 25G429 release x86_64 kernel')
p.add_argument('lilu', help='Path to Lilu.kext/Contents/MacOS/Lilu')
args = p.parse_args()

def names(flags, path):
    text = subprocess.check_output(['nm', flags, str(path)], text=True)
    return {line.split()[-1] for line in text.splitlines() if line.strip()}

needs = names('-u', binary)
kernel = names('-gU', args.kernel)
lilu = names('-gU', args.lilu)
unresolved = needs - kernel - lilu
print(f'Imports {len(needs)}, kernel names {len(needs & kernel)}, '
      f'Lilu names {len((needs - kernel) & lilu)}, missing {len(unresolved)}')
if unresolved:
    raise SystemExit('Missing symbol names: ' + ', '.join(sorted(unresolved)))
print('Symbol-name check only. The Kext KPI and the running kernel need on-machine verification.')
