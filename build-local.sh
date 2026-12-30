#!/bin/sh
# Build the payload with a toolchain installed on this computer (no Docker).
#   PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk LLVM_BIN=/path/to/llvm-18/bin ./build-local.sh
set -e
cd "$(dirname "$0")"
: "${PS5_PAYLOAD_SDK:?set PS5_PAYLOAD_SDK to the ps5-payload-sdk folder}"
if [ -z "$LLVM_BIN" ]; then for d in /opt/homebrew/opt/llvm@18/bin /usr/local/opt/llvm@18/bin /usr/lib/llvm-18/bin; do [ -x "$d/clang" ] && LLVM_BIN=$d && break; done; fi
: "${LLVM_BIN:?set LLVM_BIN to the bin folder of LLVM 18}"
export PS5_PAYLOAD_SDK PATH="$LLVM_BIN:$PATH" LLVM_CONFIG="$LLVM_BIN/llvm-config"
make -C src "$@"
ls -la src/*.elf 2>/dev/null || true
