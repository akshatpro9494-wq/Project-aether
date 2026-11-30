#!/usr/bin/env bash
set -euo pipefail

BUILD_DIR="${1:-build/linux-gcc-release}"
SANDBOX_BIN="${BUILD_DIR}/applications/sandbox/aether_sandbox"
SHADER_DIR="${BUILD_DIR}/shaders"

if [[ ! -f "${SANDBOX_BIN}" ]]; then
  echo "Error: Sandbox binary not found at ${SANDBOX_BIN}" >&2
  exit 1
fi

RAW_SIZE=$(stat -c%s "${SANDBOX_BIN}")
STRIPPED_TMP="/tmp/aether_sandbox_stripped.$$"
cp "${SANDBOX_BIN}" "${STRIPPED_TMP}"
strip --strip-all "${STRIPPED_TMP}" || true
STRIPPED_SIZE=$(stat -c%s "${STRIPPED_TMP}")
rm -f "${STRIPPED_TMP}"

SHADER_BYTES=0
if [[ -d "${SHADER_DIR}" ]]; then
  SHADER_BYTES=$(du -sb "${SHADER_DIR}" | awk '{print $1}')
fi

echo "=== AETHER Storage Efficiency Report ==="
echo "Build directory       : ${BUILD_DIR}"
echo "Sandbox binary (raw)  : ${RAW_SIZE} bytes ($(awk "BEGIN{printf \"%.2f\", ${RAW_SIZE}/1048576}") MiB)"
echo "Sandbox binary (strip): ${STRIPPED_SIZE} bytes ($(awk "BEGIN{printf \"%.2f\", ${STRIPPED_SIZE}/1048576}") MiB)"
echo "Compiled SPIR-V total : ${SHADER_BYTES} bytes ($(awk "BEGIN{printf \"%.2f\", ${SHADER_BYTES}/1024}") KiB)"
echo "Total shipping payload: $((STRIPPED_SIZE + SHADER_BYTES)) bytes ($(awk "BEGIN{printf \"%.2f\", (${STRIPPED_SIZE}+${SHADER_BYTES})/1048576}") MiB)"
echo "Shared runtime libs   :"
ldd "${SANDBOX_BIN}" || true
