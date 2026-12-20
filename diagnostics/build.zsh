#!/bin/zsh -f
set -eu
cd "${0:A:h}"
d=build
mkdir -p "$d"
for name in compute render queue state; do
  clang -arch x86_64 -mmacosx-version-min=15.0 -Os -fobjc-arc -Wall -Werror -framework Foundation -framework IOKit -framework Metal "$name.m" -o "$d/$name"
done
clang -arch x86_64 -mmacosx-version-min=15.0 -Os -Wall -Werror -Wno-deprecated-declarations -framework CoreVideo -framework CoreGraphics cadence.c -o "$d/cadence"
for n in compute render queue state cadence; do
  codesign --force --sign - --timestamp=none "$d/$n"
  codesign -v --strict "$d/$n"
done
