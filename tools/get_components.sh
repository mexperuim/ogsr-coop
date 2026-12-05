#!/bin/sh
# Fetch the engine's third-party sources (upstream Update_Components.cmd), each pinned to what it was when the
# co-op build first fetched them (2026-07-19 00:57 UTC) - branch tips move, a later tip may not build the same.
# Run from the repo root: sh tools/get_components.sh
set -e
WHEN="2026-07-19T00:57:00Z"
S=engine/3rd_party/Src
get() {  # dir url ref [tag] [exact commit]
    rm -rf "$S/$1"
    if [ "$4" = tag ]; then
        git clone -q --depth 1 --branch "$3" "$2" "$S/$1"
    else
        git clone -q --filter=blob:none --branch "$3" "$2" "$S/$1"
        c=${5:-$(git -C "$S/$1" rev-list -1 --first-parent --before="$WHEN" "$3")}
        git -C "$S/$1" -c advice.detachedHead=false checkout -q "$c"
    fi
    echo "$1 @ $(git -C "$S/$1" rev-parse --short HEAD)"
}
get DirectXTex/DirectXTex https://github.com/microsoft/DirectXTex.git mar2025 tag
get DirectXMesh/DirectXMesh https://github.com/OGSR/DirectXMesh.git main
get DirectXMath/DirectXMath https://github.com/microsoft/DirectXMath.git main
get concurrentqueue/concurrentqueue https://github.com/cameron314/concurrentqueue.git master
get libsquashfs/squashfs-tools-ng https://github.com/AgentD/squashfs-tools-ng.git master
get lz4/lz4 https://github.com/lz4/lz4.git dev
get zstd/zstd https://github.com/facebook/zstd.git dev
# dev3's history can't show its Jul 19 tip (a side branch was fast-forwarded in later); its newest commit before
# then (ce440101, "wip") doesn't build on Windows - this is the one before it
get mimalloc/mimalloc https://github.com/microsoft/mimalloc.git dev3 "" 62b3769a
get NVIDIA_DLSS/DLSS https://github.com/NVIDIA/DLSS.git v310.4.0 tag
get cpputils/cpputils https://github.com/tzcnt/cpputils.git main
get DiscordRPC/DiscordRPC https://github.com/OGSR/discord-rpc.git master
get DiscordRPC/DiscordRPC/thirdparty/rapidjson-1.1.0 https://github.com/Tencent/rapidjson.git v1.1.0 tag
