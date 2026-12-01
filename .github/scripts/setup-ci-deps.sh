#!/usr/bin/env bash
# Provision vcpkg and an isolated overlay directory for uarch CI.
# NEVER mutates or deletes $HOME/.local/vcpkg.
set -euo pipefail

if ! command -v cmake >/dev/null 2>&1 || [[ "$(cmake --version | head -n 1 | awk '{print $3}')" != 4.* ]]; then
    uv tool install 'cmake>=4.0,<5'
    export PATH="$HOME/.local/bin:$PATH"
    if [[ -n "${GITHUB_PATH:-}" ]]; then
        printf '%s\n' "$HOME/.local/bin" >> "$GITHUB_PATH"
    fi
fi

vcpkg_root="${VCPKG_ROOT:-$HOME/.vcpkg}"
vcpkg_baseline="aa40adda5352e87655b8583cfb2451d5e9e276fd"
default_overlay_ref="88af27a10f434f1092aefa0e19afc4816611962c"

cache_root="${CLT_CI_CACHE_DIR:-$HOME/.cache/clt-ci}"
mirror_dir="${CLT_VCPKG_OVERLAY_DIR:-$HOME/.local/vcpkg}"
overlay_ref="${CLT_VCPKG_OVERLAY_REF:-$default_overlay_ref}"
overlay_url="${CLT_VCPKG_OVERLAY_URL:-https://github.com/Central-Limit-Trading/vcpkg.git}"
ccache_dir="${CCACHE_DIR:-$HOME/.cache/ccache}"
vcpkg_archives="${VCPKG_DEFAULT_BINARY_CACHE:-$HOME/.cache/vcpkg/archives}"
vcpkg_downloads="${VCPKG_DOWNLOADS:-$HOME/.vcpkg/downloads}"
toolchain_root="${TOOLCHAIN_ROOT:-$HOME/.local/toolchain}"

mkdir -p "$cache_root" "$ccache_dir" "$vcpkg_archives" "$toolchain_root"

bootstrap_vcpkg_with_retry() {
    local root="$1"
    local attempt=1
    local max_attempts=5
    while (( attempt <= max_attempts )); do
        if "$root/bootstrap-vcpkg.sh" -disableMetrics; then
            return 0
        fi
        if (( attempt == max_attempts )); then
            return 1
        fi
        local delay=$(( attempt * 5 + (RANDOM % 4) ))
        printf 'bootstrap-vcpkg.sh failed (attempt %d/%d); retrying in %ds...\n' "$attempt" "$max_attempts" "$delay" >&2
        sleep "$delay"
        attempt=$(( attempt + 1 ))
    done
}

if [[ ! -x "$vcpkg_root/vcpkg" ]]; then
    if [[ ! -d "$vcpkg_root" || -z "$(find "$vcpkg_root" -mindepth 1 -maxdepth 1 ! -name downloads 2>/dev/null)" ]]; then
        tmp_vcpkg="$(mktemp -d "${TMPDIR:-/tmp}/vcpkg-clone.XXXXXX")"
        git clone --filter=blob:none https://github.com/microsoft/vcpkg.git "$tmp_vcpkg"
        git -C "$tmp_vcpkg" fetch --depth 1 origin "$vcpkg_baseline"
        git -C "$tmp_vcpkg" checkout --detach "$vcpkg_baseline"
        mkdir -p "$vcpkg_root"
        cp -a "$tmp_vcpkg/." "$vcpkg_root/"
        rm -rf "$tmp_vcpkg"
        bootstrap_vcpkg_with_retry "$vcpkg_root"
    elif [[ -d "$vcpkg_root/.git" || -f "$vcpkg_root/bootstrap-vcpkg.sh" ]]; then
        bootstrap_vcpkg_with_retry "$vcpkg_root"
    else
        printf 'Existing vcpkg directory has no executable at %s/vcpkg\n' "$vcpkg_root" >&2
        exit 1
    fi
fi
mkdir -p "$vcpkg_downloads"

resolve_overlay_ports() {
    (
        exec 9>"${cache_root}/vcpkg-overlay.lock"
        flock 9

        if [[ -n "$overlay_ref" ]]; then
            local snap="${cache_root}/vcpkg/${overlay_ref}"
            if [[ -d "$snap/.git" ]] && [[ "$(git -C "$snap" rev-parse --verify HEAD 2>/dev/null || true)" == "$overlay_ref" ]]; then
                printf '%s\n' "$snap"
                exit 0
            fi
            if [[ -e "$mirror_dir/.git" ]]; then
                if ! git -C "$mirror_dir" cat-file -e "${overlay_ref}^{commit}" 2>/dev/null; then
                    if [[ -n "${CI_PAT:-}" ]]; then
                        git -C "$mirror_dir" \
                            -c "http.https://github.com/.extraheader=AUTHORIZATION: basic $(printf 'x-access-token:%s' "$CI_PAT" | base64 -w0)" \
                            fetch --quiet origin '+refs/heads/*:refs/remotes/origin/*' 2>/dev/null || true
                    else
                        GIT_TERMINAL_PROMPT=0 git -C "$mirror_dir" fetch --quiet origin '+refs/heads/*:refs/remotes/origin/*' 2>/dev/null || true
                    fi
                fi
            elif [[ ! -e "$mirror_dir" && ! -L "$mirror_dir" && -n "${CI_PAT:-}" ]]; then
                mkdir -p "$(dirname "$mirror_dir")"
                local tmp_mirror
                tmp_mirror="$(mktemp -d "$(dirname "$mirror_dir")/.vcpkg-mirror.XXXXXX")"
                if git -c "http.https://github.com/.extraheader=AUTHORIZATION: basic $(printf 'x-access-token:%s' "$CI_PAT" | base64 -w0)" \
                        clone --quiet "$overlay_url" "$tmp_mirror" 2>/dev/null; then
                    mv -T --no-clobber "$tmp_mirror" "$mirror_dir" 2>/dev/null || rm -rf "$tmp_mirror"
                else
                    rm -rf "$tmp_mirror"
                fi
            fi
            if [[ -e "$mirror_dir/.git" ]] && git -C "$mirror_dir" cat-file -e "${overlay_ref}^{commit}" 2>/dev/null; then
                mkdir -p "$(dirname "$snap")"
                local tmp_snap
                tmp_snap="$(mktemp -d "$(dirname "$snap")/.snap-${overlay_ref:0:12}.XXXXXX")"
                git clone --quiet --no-checkout "$mirror_dir" "$tmp_snap"
                git -C "$tmp_snap" checkout --quiet --detach "$overlay_ref"
                rm -rf "$snap"
                mv "$tmp_snap" "$snap"
                printf '%s\n' "$snap"
                exit 0
            fi
        fi

        local dest="${cache_root}/ci-ports/uarch-clapp-f46c898c"
        if [[ ! -f "${dest}/.complete" ]]; then
            mkdir -p "$(dirname "$dest")"
            local tmp_dest
            tmp_dest="$(mktemp -d "$(dirname "$dest")/.uarch-ports.XXXXXX")"
            mkdir -p "${tmp_dest}/clapp"
            cat > "${tmp_dest}/clapp/vcpkg.json" <<'JSON'
{
  "name": "clapp",
  "version": "0.1.0",
  "port-version": 1,
  "description": "Header-only C++26 command-line parser",
  "license": "MIT",
  "supports": "linux",
  "dependencies": [
    { "name": "vcpkg-cmake", "host": true },
    { "name": "vcpkg-cmake-config", "host": true }
  ]
}
JSON
            cat > "${tmp_dest}/clapp/portfile.cmake" <<'CMAKE'
vcpkg_check_linkage(ONLY_STATIC_LIBRARY)
set(VCPKG_BUILD_TYPE release)
vcpkg_from_git(
  OUT_SOURCE_PATH SOURCE_PATH
  URL https://github.com/trunkszi/clapp.git
  REF f46c898c8dc997748361acb8519515989583b97c
  FETCH_REF main
  HEAD_REF main)
vcpkg_cmake_configure(SOURCE_PATH "${SOURCE_PATH}" OPTIONS
  -DCMAKE_INSTALL_LIBDIR=lib
  -DCLAPP_BUILD_TESTS=OFF -DCLAPP_BUILD_EXAMPLES=OFF
  -DCLAPP_BUILD_BENCHES=OFF -DCLAPP_BUILD_INSTALL_TEST=OFF
  -DCLAPP_WERROR=OFF -DCLAPP_USE_CATCH2=OFF)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME clapp CONFIG_PATH lib/cmake/clapp)
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug")
set(VCPKG_POLICY_EMPTY_PACKAGE enabled)
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
CMAKE
            touch "${tmp_dest}/.complete"
            rm -rf "$dest"
            mv "$tmp_dest" "$dest"
        fi
        printf '%s\n' "$dest"
    )
}

resolved_overlay="$(resolve_overlay_ports)"
echo "Resolved vcpkg overlay ports: ${resolved_overlay}"
if [[ -n "${GITHUB_ENV:-}" ]]; then
    {
        echo "CLT_CI_CACHE_DIR=$cache_root"
        echo "CCACHE_DIR=$ccache_dir"
        echo "CCACHE_NOHASHDIR=${CCACHE_NOHASHDIR:-1}"
        echo "TOOLCHAIN_ROOT=$toolchain_root"
        echo "VCPKG_DEFAULT_BINARY_CACHE=$vcpkg_archives"
        echo "VCPKG_BINARY_SOURCES=${VCPKG_BINARY_SOURCES:-clear;files,${vcpkg_archives},readwrite}"
        echo "VCPKG_DOWNLOADS=$vcpkg_downloads"
        echo "VCPKG_OVERLAY_PORTS=$resolved_overlay"
    } >> "$GITHUB_ENV"
fi
if [[ -n "${VCPKG_OVERLAY_PORTS_FILE:-}" ]]; then
    printf '%s\n' "$resolved_overlay" > "$VCPKG_OVERLAY_PORTS_FILE"
fi
cmake --version
"$vcpkg_root/vcpkg" version
