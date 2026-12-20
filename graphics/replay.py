"""Run selected WhateverXe tests on copies from the user-supplied Graphics 0.4.6 package."""
import argparse
import ast
import gzip
from hashlib import sha256
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from prepare import HERE, TREE, check, verify

GRAPHICS = "70d5045937c3d34dabf6c5b7faf001bec904f6c64b6c1d4d0d350bea62200933"
FB = "AppleIntelTGLGraphicsFramebuffer"
GPU = "AppleIntelTGLGraphics"
IMAGES = {
    "Sequoia": "1b9f425f46c2a833e3c819b1efc6b7be2f52eac80390f699f37b339d1134129f",
    "Tahoe": "115a4616e862228a8c82df6e52ba41ac02b9750f116352ff3575aadcc950888e",
}


def files(package, system):
    # The pinned XAR uses a repeated component name in macOS bsdtar.
    part = system + ".pkg/Payload"
    compressed = subprocess.check_output(["/usr/bin/tar", "-xOf", package, part + part])
    stream = io.BytesIO(gzip.decompress(compressed))
    result = {}
    while True:
        header = stream.read(76)
        check(header.startswith(b"070707"), "Unexpected cpio format")
        name = stream.read(int(header[59:65], 8))[:-1].decode()
        data = stream.read(int(header[65:76], 8))
        if name == "TRAILER!!!":
            break
        for driver in (FB, GPU):
            if name == f"./Library/Extensions/{driver}.kext/Contents/MacOS/{driver}":
                check(driver not in result, "Duplicate driver")
                result[driver] = data
    check(set(result) == {FB, GPU}, "Missing package components")
    check(sha256(result[FB]).hexdigest() == IMAGES[system], "Unexpected framebuffer")
    return result


def controls(src, tmp, old, new):
    check(old[GPU] == new[GPU], "Accelerator differs")
    check(old[FB][:2896496] == new[FB][:2896496], "Framebuffer code differs")
    test = src / "tests/display13_power_dispatch.py"
    sites = [node for node in ast.walk(ast.parse(test.read_text())) if
             isinstance(node, ast.Call) and getattr(node.func, "id", "") == "expect"]
    check(len(sites) == 11, "Unexpected wake test coverage")
    for node in sites:
        offset, encoded = map(ast.literal_eval, node.args)
        expected = bytes.fromhex(encoded)
        span = slice(offset, offset + len(expected))
        check(old[FB][span] == new[FB][span] == expected, "Wake check mismatch")
    for image in (old[FB], new[FB]):
        for offset in (None, 0x24EA7, 2938515):
            sample = bytearray(image)
            if offset is not None:
                sample[offset] ^= 1
            probe = tmp / "control"
            probe.write_bytes(sample)
            result = subprocess.run([sys.executable, "-B", test, probe], cwd=src,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            if offset is None:
                check(result.returncode == 0 and "PASS exact framebuffer Sleep exits" in result.stdout,
                      "Exact image not accepted")
            else:
                marker = "Unexpected framebuffer SHA256: " + sha256(sample).hexdigest()
                check(result.returncode != 0 and marker in result.stdout, "Bad mutation control")
    print("PASS: 11 wake checks, 2 original and 4 altered input controls", flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory", type=Path, help="Workspace from prepare.py")
    p.add_argument("package", type=Path, help="Original WhateverXe-Graphics-0.4.6.pkg")
    args = p.parse_args()
    check(not sys.flags.optimize and sys.version_info >= (3, 9), "Use Python 3.9+ without -O")
    workspace = args.directory.expanduser().resolve()
    package = args.package.expanduser().resolve()
    check(sha256(package.read_bytes()).hexdigest() == GRAPHICS, "Wrong package SHA-256")
    repo = workspace / "WhateverXe"
    verify(repo)
    old, new = (files(package, k) for k in IMAGES)
    cases = (HERE / "selected-44.txt").read_text().splitlines()
    check(len(cases) == len(set(cases)) == 44, "Unexpected selection")
    out = Path(tempfile.mkdtemp(prefix="report-", dir=workspace))
    print("Report:", out, flush=True)
    with tempfile.TemporaryDirectory(prefix="replay-", dir=workspace) as temp:
        tmp = Path(temp)
        src = tmp / "src"
        src.mkdir()
        os.environ.update(TMPDIR=temp, PYTHONDONTWRITEBYTECODE="1",
                          CLANG_MODULE_CACHE_PATH=str(tmp / "clang"))
        snapshot = subprocess.check_output(["git", "-C", repo, "archive", TREE])
        subprocess.run(["/usr/bin/tar", "-xf", "-", "-C", src], input=snapshot, check=True)
        subprocess.run(["git", "apply", "--no-index", "--whitespace=error",
                        HERE / "tahoe-046-test-only.patch"], cwd=src, check=True)
        controls(src, tmp, old, new)
        for name, data in new.items():
            (tmp / name).write_bytes(data)
        cmd = [sys.executable, "-B", src / "tools/test.py", "--jobs", "3", "--donor",
               tmp / FB, "--accelerator", tmp / GPU, "--output", out / "run",
               "--only", "kernel_os_updates"]
        for case in cases:
            cmd.extend(["--require", case])
        subprocess.run(cmd, cwd=src, check=True)
        report = json.loads((out / "run/results.json").read_text())
        passed = {k for k, v in report["jobs"].items() if v["status"] == "passed"}
        check(passed == set(cases) and not report["summary"]["skipped"] and
              not report["summary"]["failed"], "Missing, skipped or failed tests")
        print("PASS: 44 selected offline tests. Hardware testing still required.")


if __name__ == "__main__":
    main()
