#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SLANG_VERSION="v2026.23"
SLANG_ARCHIVE="slang-2026.23-linux-x86_64-glibc-2.27.tar.gz"
SLANG_DIR="${ROOT_DIR}/third_party/cache/slang"

mkdir -p "${ROOT_DIR}/third_party/cache/deps"

if [[ ! -x "${SLANG_DIR}/bin/slangc" ]]; then
  echo "Downloading Slang ${SLANG_VERSION}..."
  mkdir -p "${SLANG_DIR}"
  curl -sL "https://github.com/shader-slang/slang/releases/download/${SLANG_VERSION}/${SLANG_ARCHIVE}" \
    -o "${ROOT_DIR}/third_party/cache/slang.tar.gz"
  tar -xzf "${ROOT_DIR}/third_party/cache/slang.tar.gz" -C "${SLANG_DIR}"
  rm -f "${ROOT_DIR}/third_party/cache/slang.tar.gz"
fi

echo "Slang compiler ready: $("${SLANG_DIR}/bin/slangc" -version)"

if [[ "${1:-}" != "--slang-only" ]]; then
  echo "Pre-populating CMake FetchContent cache in third_party/cache/deps..."
  cmake -S "${ROOT_DIR}" -B "${ROOT_DIR}/build/_deps_cache" -G Ninja -DAETHER_BUILD_SANDBOX=OFF -DAETHER_BUILD_TESTS=OFF -DAETHER_BUILD_BENCHMARKS=OFF
  rm -rf "${ROOT_DIR}/build/_deps_cache"
  echo "All pinned dependencies cached under third_party/cache/."
fi
