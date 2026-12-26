#!/usr/bin/env bash
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
RATTLE_DSP="${RATTLE_DSP:-$HOME/rattle}"
CACHE="${RATTLE_BAZEL_DISK_CACHE:-$HOME/.cache/rattle-bazel-disk-cache}"
BAZEL_EXTRA=()
if [ -f "$RATTLE_DSP/rattle/user.bazelrc" ]; then
  BAZEL_EXTRA+=(--bazelrc="$RATTLE_DSP/rattle/user.bazelrc")
fi

cd "$RO_DIR"
bazel "${BAZEL_EXTRA[@]}" test --disk_cache="$CACHE" \
  --override_module=rattle="$RATTLE_DSP/rattle" \
  --override_module=rattle_dsp_proofs="$RATTLE_DSP/proofs" \
  @rattle_dsp_proofs//dsp_core:dsp_core_test //base:ringbuf_base_test //opt:ringbuf_opt_test
bazel "${BAZEL_EXTRA[@]}" build --disk_cache="$CACHE" \
  --override_module=rattle="$RATTLE_DSP/rattle" \
  --override_module=rattle_dsp_proofs="$RATTLE_DSP/proofs" \
  //:ringbuf_bridge //:libringbuf_rattle.so
mkdir -p build
cp -f bazel-bin/libringbuf_rattle.so build/
gcc -std=c11 -O2 -DNDEBUG -D_POSIX_C_SOURCE=200809L -D_GNU_SOURCE -D_DEFAULT_SOURCE \
  -Wall -Wextra -I../src -Iinclude \
  harness/test_rattle_ffi.c ../src/ringbuf.c \
  -Lbuild -Wl,-rpath,"$RO_DIR/build" -lringbuf_rattle -o build/test_rattle_ffi
./build/test_rattle_ffi
