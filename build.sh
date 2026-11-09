#!/usr/bin/env bash
set -eo pipefail
project=$(cd -- "$(dirname -- "$0")" && pwd)
arch=${1:-native}
if (($#)); then shift; fi
toolchain=${TOOLCHAIN_ROOT:-$project/../../toolchian}
case "$arch" in
    native) ;;
    arm|arm32) arch=arm32; source "$toolchain/rm2/environment-setup-cortexa7hf-neon-remarkable-linux-gnueabi" ;;
    aarch64) source "$toolchain/rmpp/environment-setup-cortexa53-crypto-remarkable-linux" ;;
    *) exit 2 ;;
esac
set -u
exec make -C "$project" -j"${JOBS:-$(nproc)}" ARCH="$arch" "$@"
