#!/bin/bash
set -euo pipefail
shopt -s nullglob
cd "$(dirname "$0")"
base=$PWD/.local
mkdir -p "$base/src"
fetch() {
    local name=$1 version=$2 checksum=$3 url=${4:-https://www.scintilla.org/$1$2.tgz}
    local archive="$base/src/$name$version.tgz"
    if [[ ! -f $archive ]]; then
        curl -fsSL "$url" -o "$archive.part"
        mv "$archive.part" "$archive"
    fi
    echo "$checksum  $archive" | sha256sum -c -
    # Local fixes in patches/<name>-*.patch; changing a patch re-extracts the source.
    local patches=(patches/"$name"-*.patch)
    local stamp
    stamp=$(cat /dev/null "${patches[@]}" | sha256sum | cut -c1-12)
    if [[ ! -f $base/src/$name/.verified-$version-$stamp ]]; then
        rm -rf "${base:?}/src/$name"
        # Whatever its folder is called in the archive.
        mkdir "$base/src/$name"
        tar -C "$base/src/$name" --strip-components=1 -xzf "$archive"
        for patch in "${patches[@]}"; do
            patch -d "$base/src/$name" -p1 --forward --quiet < "$patch"
        done
        touch "$base/src/$name/.verified-$version-$stamp"
    fi
}
fetch scintilla 570 cc9a20bb7ce9fdd8f4ef32a7ba69fa252fcab47f80a149acaa4f5dd597ea1d01
fetch lexilla 560 25a093ead6b57eb0babbc0b6726e2b6919b1449441a86c476184ee1d24ecd730
fetch libyaml 0.2.5 c642ae9b75fee120b2d96c712538bd2cf283228d2337df2cf2988e3c02678ef4 \
    https://github.com/yaml/libyaml/releases/download/0.2.5/yaml-0.2.5.tar.gz

headers=
if [[ -d "$base/root/usr/include/gtk-3.0" ]]; then
    export PATH="$base/root/usr/bin:$PATH"
    export LD_LIBRARY_PATH="$base/root/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    headers="$base/root"
fi
cmake -G Ninja -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSTC_HEADERS="$headers"
cmake --build build -j "${JOBS:-6}" "$@"
