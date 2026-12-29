#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Build & verify erhai-bt-coproc:
#   ./build.sh host    -> compile Linux host binary with ASan/UBSan and run --self-test
#   ./build.sh macos   -> cross-compile adhoc-signed macOS arm64 binary via erhai-macos-build containe
#   ./build.sh all     -> run both (default)
set -euo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SRC_DIR}/../.." && pwd)"
SDK_DIR="${MACOS_SDK_DIR:-$(xcrun --sdk macosx --show-sdk-path 2>/dev/null || echo /macos-sdk)}"
DOCKER_IMAGE="${ERHAI_BUILD_IMAGE:-erhai-macos-build:72bd104aabefd5bd}"
OUT_DIR="${OUT_DIR:-${SRC_DIR}/build}"

mkdir -p "${OUT_DIR}"

build_host() {
  echo "[1/2] Building Linux host ASan/UBSan binary & running --self-test..."
  cc -std=c17 -D_POSIX_C_SOURCE=200809L -O2 -g \
    -Wall -Wextra -Werror \
    -fsanitize=address,undefined \
    "${SRC_DIR}/erhai-bt-coproc.c" \
    -o "${OUT_DIR}/erhai-bt-coproc-host"
  timeout 15s "${OUT_DIR}/erhai-bt-coproc-host" --self-test
}

build_macos() {
  echo "[2/2] Cross-compiling macOS arm64 binary in ${DOCKER_IMAGE}..."
  docker run --rm --platform linux/amd64 --network=none \
    --user "$(id -u):$(id -g)" \
    -v "${REPO_ROOT}:/project:ro" \
    -v "${SDK_DIR}:/sdk:ro" \
    -v "${OUT_DIR}:/out" \
    "${DOCKER_IMAGE}" \
    bash -c '
      set -euo pipefail
      CC=/usr/lib/llvm-21/bin/clang
      "${CC}" -std=c17 -target arm64-apple-macos14.0 -isysroot /sdk \
        -O2 -Wall -Wextra -Werror \
        -c /project/CoProcessor/erhai-bt-coproc.c \
        -o /out/erhai-bt-coproc.o
      "${CC}" -target arm64-apple-macos14.0 -isysroot /sdk \
        -fuse-ld=lld -Wl,-adhoc_codesign \
        /out/erhai-bt-coproc.o \
        -framework CoreFoundation -framework Security -lSystem \
        -o /out/erhai-bt-coproc
      rm -f /out/erhai-bt-coproc.o
      chmod 0755 /out/erhai-bt-coproc
    '
  file "${OUT_DIR}/erhai-bt-coproc"
}

MODE="${1:-all}"
case "${MODE}" in
  host)  build_host ;;
  macos) build_macos ;;
  all)   build_host; build_macos ;;
  *)     echo "usage: $0 [host|macos|all]" >&2; exit 64 ;;
esac
