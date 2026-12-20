#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
mkdir -p deps
temp="$(mktemp -d ./deps/.fetch.XXXXXXXX)"
trap 'rm -rf "$temp"' EXIT
fetch() {
    project="$1"
    commit="$2"
    digest="$3"
    dest="deps/$4"
    if [ -d "$dest" ]; then
        if [ -f "$dest/.pinned-revision" ] && [ "$(cat "$dest/.pinned-revision")" = "$commit" ]; then
            printf '%s already fetched at %s\n' "$project" "$commit"
            return
        fi
        echo "Refusing to replace $dest. Move it aside or pass your own DEPS to make." >&2
        exit 1
    fi
    url="https://codeload.github.com/acidanthera/$project/tar.gz/$commit"
    file="$temp/$project.tgz"
    /usr/bin/curl -q -fsSL --proto '=https' --proto-redir '=https' --connect-timeout 10 --max-time 120 --retry 2 -o "$file" "$url"
    printf '%s  %s\n' "$digest" "$file" | /usr/bin/shasum -a 256 -c -
    /usr/bin/tar -xzf "$file" -C "$temp"
    printf '%s\n' "$commit" > "$temp/$project-$commit/.pinned-revision"
    mv "$temp/$project-$commit" "$dest"
}
fetch Lilu e4748cc081bf060302c7d3c44a643ce1d11b7e1d 62c40578dc3eac1b39f1def5ecc0e1f81caa425034cfa061723e57c648dace85 Lilu-1.7.2
fetch MacKernelSDK 3f750085caa17ec3a7880f11c11bf4f48cd6a164 8931e622b6d16a7052cb2c2dabe16be06963a34b747f19e6cda2bbe8bc7e2557 MacKernelSDK
