"""Fetch pinned public sources and reconstruct the tested release source tree."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
UPSTREAM = "9092eb48c4865df1136d5f472339ae5c8c735e5c"
LILU = "e4748cc081bf060302c7d3c44a643ce1d11b7e1d"
SDK = "05094e5e88cec7caedbfb35e8449ed0db94bf95b"
TREE = "603b2c995b932ec84300926c5fd9815707e7e14b"
PATCH = "7cd31dabaa149bcf5ad927a73d7cc04f0966dae9a8f8485beaff269dd9f7e0f1"
REFERENCE = "96fa60b33e6bdd957f864b09277cd645177da54eae967ef648130f423bfe8d0d"


def check(condition, message):
    if not condition:
        raise SystemExit(message)


def git(repo, *args):
    return subprocess.check_output(["git", "-C", repo, *args], text=True).strip()


def fetch(root, project, commit):
    dest = root / project.split("/")[1]
    dest.mkdir()
    print("Fetching", project, commit, flush=True)
    git(dest, "init", "-q")
    git(dest, "config", "core.autocrlf", "false")
    url = "https://github.com/" + project + ".git"
    git(dest, "fetch", "--depth=1", "--no-tags", url, commit)
    check(git(dest, "rev-parse", "FETCH_HEAD") == commit, "Unexpected commit")
    git(dest, "checkout", "-q", "--detach", commit)
    return dest


def verify(src):
    check(git(src, "rev-parse", "HEAD") == UPSTREAM, "Wrong WhateverXe base")
    check(git(src, "write-tree") == TREE, "Patched source tree differs")
    check(not git(src, "diff", "--name-only"), "Unstaged changes")
    check(not git(src, "ls-files", "--others", "--exclude-standard"), "Untracked files")
    print("Verified 82SK source tree", TREE, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="New workspace, outside this repository")
    parser.add_argument("--build", action="store_true", help="Build RELEASE locally on macOS")
    args = parser.parse_args()
    check(not sys.flags.optimize and sys.version_info >= (3, 9), "Use Python 3.9+ without -O")
    patch = HERE / "82sk.patch"
    check(hashlib.sha256(patch.read_bytes()).hexdigest() == PATCH, "Wrong patch or line endings")
    work = args.directory.expanduser().resolve()
    check(not work.is_relative_to(HERE.parent), "Choose a directory outside this repository")
    check(not work.exists(), "Choose a fresh directory. No existing files will be overwritten.")
    work.mkdir(parents=True)
    os.environ["GIT_TERMINAL_PROMPT"] = "0"
    src = fetch(work, "b00t0x/WhateverXe", UPSTREAM)
    git(src, "apply", "--index", "--check", "--whitespace=error", patch)
    git(src, "apply", "--index", "--whitespace=error", patch)
    verify(src)
    if not args.build:
        return
    lilu = fetch(work, "acidanthera/Lilu", LILU)
    sdk = fetch(work, "acidanthera/MacKernelSDK", SDK)
    headers = work / "Lilu.kext" / "Contents" / "Resources"
    headers.mkdir(parents=True)
    for name in ("Headers", "Library"):
        (headers / name).symlink_to(lilu / "Lilu" / name, target_is_directory=True)
    out = work / "release"
    subprocess.run([sys.executable, "-B", src / "tools/build.py", "--release",
                    "--sdk", sdk, "--lilu", work / "Lilu.kext", "--output", out],
                   cwd=src, check=True)
    kext = out / "WhateverXe.kext"
    digest = hashlib.sha256((kext / "Contents/MacOS/WhateverXe").read_bytes()).hexdigest()
    print("Output:", kext)
    print("Executable SHA-256:", digest)
    print("Matches 82SK reference executable." if digest == REFERENCE else
          "Executable differs from reference. Check toolchain and test before use.")


if __name__ == "__main__":
    main()
