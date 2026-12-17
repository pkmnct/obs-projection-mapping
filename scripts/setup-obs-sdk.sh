#!/usr/bin/env bash
#
# Builds the OBS plugin SDK (libobs and obs-frontend-api) into .deps on macOS.
#
# Downloads the OBS Studio source pinned in buildspec.json and the prebuilt
# obs-deps and Qt6 packages that release uses, builds only libobs and
# obs-frontend-api, and installs them to .deps/obs-sdk. It records the CMake
# prefix paths in .deps/prefix-path.txt, which CMakeLists.txt picks up, so
# `cmake --preset macos` works without a full OBS build.
#
# Rerunning it is a no-op once the SDK matches buildspec.json. --buildspec
# names another spec file, such as ci/buildspec-obs33.json, to build the SDK
# of a different OBS release.
#
# Usage: scripts/setup-obs-sdk.sh [--arch arm64|x86_64] [--deps-dir DIR] [--configuration RelWithDebInfo] [--buildspec FILE]
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
deps_dir="$root/.deps"
configuration="RelWithDebInfo"
arch="$(uname -m)"
buildspec="$root/buildspec.json"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --arch) arch="$2"; shift 2 ;;
        --deps-dir) deps_dir="$2"; shift 2 ;;
        --configuration) configuration="$2"; shift 2 ;;
        --buildspec) buildspec="$2"; shift 2 ;;
        *) echo "Unknown argument: $1" >&2; exit 1 ;;
    esac
done
case "$arch" in
    arm64|x86_64) ;;
    *) echo "Unsupported architecture: $arch (use arm64 or x86_64)" >&2; exit 1 ;;
esac

# json FILE KEY...: prints the value at that key path.
json() {
    python3 -c 'import json, sys
d = json.load(open(sys.argv[1]))
for key in sys.argv[2:]:
    d = d[key]
print(d)' "$@"
}

# dep_json NAME KEY: a field of a prebuilt dependency in OBS's presets.
dep_json() {
    python3 -c 'import json, sys
d = json.load(open(sys.argv[1]))
preset = next(p for p in d["configurePresets"] if p["name"] == "dependencies")
dep = preset["vendor"]["obsproject.com/obs-studio"]["dependencies"][sys.argv[2]]
for key in sys.argv[3:]:
    dep = dep[key]
print(dep)' "$presets" "$@"
}

version="$(json "$buildspec" obs-studio version)"
commit="$(json "$buildspec" obs-studio commit)"
repository="$(json "$buildspec" obs-studio repository)"

mkdir -p "$deps_dir"
deps_dir="$(cd "$deps_dir" && pwd)"
# One SDK per architecture: libobs is built for a single one.
sdk_dir="$deps_dir/obs-sdk-macos-$arch"
stamp_file="$sdk_dir/buildspec.stamp"
prefix_file="$deps_dir/prefix-path-macos-$arch.txt"
stamp="$version $commit $configuration $arch"

if [[ -f "$stamp_file" && -f "$prefix_file" && "$(cat "$stamp_file")" == "$stamp" ]]; then
    echo "OBS SDK $version ($arch) is up to date in $sdk_dir"
    exit 0
fi

# OBS source, a shallow clone of the release tag checked against the pinned
# commit.
src_dir="$deps_dir/obs-studio-$version"
if [[ ! -d "$src_dir" ]]; then
    rm -rf "$src_dir.partial"
    git -c advice.detachedHead=false clone --depth 1 --branch "$version" "$repository" "$src_dir.partial"
    mv "$src_dir.partial" "$src_dir"
fi
actual_commit="$(git -C "$src_dir" rev-parse HEAD)"
if [[ "$actual_commit" != "$commit" ]]; then
    echo "OBS $version in $src_dir is at commit $actual_commit, expected $commit" >&2
    exit 1
fi

# Prebuilt dependencies, at the versions and hashes this OBS release pins.
# They go where OBS's configure step looks for them, with the hash markers it
# checks, so it skips downloading them itself.
presets="$src_dir/CMakePresets.json"
obs_deps_dir="$src_dir/.deps"
mkdir -p "$obs_deps_dir"
prefix_paths=("$sdk_dir")
for dep in "prebuilt:macos-deps:obs-deps" "qt6:macos-deps-qt6:obs-deps-qt6"; do
    IFS=: read -r name file_prefix dest_prefix <<<"$dep"
    dep_version="$(dep_json "$name" version)"
    base_url="$(dep_json "$name" baseUrl)"
    hash="$(dep_json "$name" hashes macos-universal)"
    file="$file_prefix-$dep_version-universal.tar.xz"
    dest="$obs_deps_dir/$dest_prefix-$dep_version-universal"

    if [[ ! -f "$obs_deps_dir/$file" ]]; then
        echo "Downloading $base_url/$dep_version/$file"
        curl -fsSL --retry 3 -o "$obs_deps_dir/$file.tmp" "$base_url/$dep_version/$file"
        mv "$obs_deps_dir/$file.tmp" "$obs_deps_dir/$file"
    fi
    actual_hash="$(shasum -a 256 "$obs_deps_dir/$file" | cut -d' ' -f1)"
    if [[ "$actual_hash" != "$hash" ]]; then
        rm -f "$obs_deps_dir/$file"
        echo "Hash mismatch for $file: expected $hash, got $actual_hash" >&2
        exit 1
    fi
    if [[ ! -d "$dest" ]]; then
        # Extract into a staging directory so an interrupted run never leaves
        # a partial tree that a rerun would mistake for complete.
        rm -rf "$dest.partial"
        mkdir -p "$dest.partial"
        tar -xf "$obs_deps_dir/$file" -C "$dest.partial"
        mv "$dest.partial" "$dest"
    fi
    printf '%s' "$hash" >"$obs_deps_dir/.dependency_${name}_universal.sha256"
    prefix_paths+=("$dest")
done

# Build and install just the SDK.
build_dir="$src_dir/build_macos_$arch"
(
    cd "$src_dir"
    cmake --preset macos -B "$build_dir" \
        -DCMAKE_OSX_ARCHITECTURES="$arch" \
        -DENABLE_PLUGINS=OFF -DENABLE_FRONTEND=OFF -DENABLE_BROWSER=OFF -DENABLE_SCRIPTING=OFF \
        -DENABLE_NEW_MPEGTS_OUTPUT=OFF -DENABLE_HEVC=OFF \
        -DOBS_VERSION_OVERRIDE="$version" \
        -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY=
    cmake --build "$build_dir" --config "$configuration" --target obs-frontend-api --parallel
    rm -rf "$sdk_dir"
    cmake --install "$build_dir" --config "$configuration" --component Development --prefix "$sdk_dir"
)

printf '%s\n' "${prefix_paths[@]}" >"$prefix_file"
printf '%s' "$stamp" >"$stamp_file"
echo "OBS SDK $version ($arch) installed to $sdk_dir"
