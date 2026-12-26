> **AI disclosure:** AI agents wrote this patch, its tests and this description, working under my direction.

Multi-producer callers of `ringbuf` see 3.1x to 5.3x higher throughput at 4 to 8 producers. Measured on x86-64 Linux in default `-O2 -DNDEBUG` builds.

## What users get

Measured on an AMD Ryzen 9 7900X3D (x86-64 Linux) against `master` (`245a471`) with default `src/Makefile` `-O2 -DNDEBUG` flags. Multi-thread runs pin each producer and consumer to a dedicated core, and single-thread runs pin to CPU-0.

| Workload | GCC pre | GCC post | Ratio | Clang pre | Clang post | Ratio |
|---|---:|---:|---:|---:|---:|---:|
| `MT 1P+1C` | 96.41 M/s | 105.21 M/s | 1.09x | 89.63 M/s | 96.18 M/s | 1.07x |
| `MT 4P+1C` | 2.59 M/s | 10.45 M/s | 4.03x | 2.65 M/s | 14.06 M/s | 5.31x |
| `MT 8P+1C` | 0.94 M/s | 2.93 M/s | 3.12x | 1.02 M/s | 3.77 M/s | 3.70x |
| `1T nw=1` | 6.34 ns | 6.03 ns | 1.05x | 5.59 ns | 5.39 ns | 1.04x |
| `1T nw=4` | 20.65 ns | 14.90 ns | 1.39x | 7.02 ns | 6.64 ns | 1.06x |
| `1T nw=16` | 35.68 ns | 34.07 ns | 1.05x | 34.16 ns | 32.04 ns | 1.07x |
| `1T nw=64` | 82.82 ns | 83.51 ns | 0.99x | 90.00 ns | 90.07 ns | 1.00x |

Single-threaded callers with 64 workers stay flat within 1% because the worker array spans 4 KiB instead of 1 KiB. Multi-producer workloads gain because `next`/`end`, `written`, and each `ringbuf_worker_t` no longer share a 64-byte cache line.

Cost on GCC `-O2 -DNDEBUG` (x86-64 Linux):
- Struct sizes (opaque via `ringbuf_get_sizes`): `worker` grows from 16 B to 64 B (+48 B/worker). The `ringbuf` header grows from 40 B to 192 B (+152 B). Total allocation grows to 448 B (4 workers, was 104 B), 704 B (8 workers, was 168 B), and 4288 B (64 workers, was 1064 B).
- Alignment: `alignof(ringbuf_t)` stays 8 bytes via explicit padding arrays, so plain `malloc(sz)` stays valid under UBSan.
- Stack frame (`gcc -O2 -fstack-usage`): `ringbuf_consume` shrinks from 40 B to 32 B static. All other functions are unchanged.
- Object size (`size ringbuf.o`): `.text` grows from 1218 B to 1248 B (+30 B), with zero new external symbols (`nm -u`).
- Diff size: +69 / -16 lines across `src/ringbuf.c` and `src/t_ringbuf.c`.

## What changed

- `src/ringbuf.c`:
  - Separated read-only config (`space`, `nworkers`), producer state (`next`, `end`), consumer state (`written`), and each `ringbuf_worker_t` slot onto distinct 64-byte padded regions. `struct ringbuf` and `struct ringbuf_worker` remain opaque behind `ringbuf_get_sizes`.
  - Initialized `workers[i].seen_off = RBUF_OFF_MAX` in `ringbuf_setup` and stored `RBUF_OFF_MAX` (release) before clearing `registered` in `ringbuf_unregister`. Because unregistered slots hold `RBUF_OFF_MAX` (the identity element for `MIN`), `ringbuf_consume` skips the per-worker `registered` load and branch.
  - Stored `next` directly when clearing `WRAP_LOCK_BIT` on `w->seen_off` in `ringbuf_acquire`, avoiding a redundant volatile reload.
  - Paired `memory_order_release` on `rbuf->written` in `ringbuf_release` with `memory_order_acquire` in `ringbuf_acquire`.
- `src/t_ringbuf.c`:
  - Added `test_unregistered_workers` covering sparse worker registration, unregistering mid-run, and `ringbuf_get_sizes`.

## Testing

> **Parity scope:** Exact output parity here means our tests found no differences on x86-64 Linux (GCC and Clang) and emulated ARM64 Linux (`zig cc` + QEMU), with the flags listed below. We have not tested other architectures.

- Upstream `t_ringbuf` and `t_stress` (25 threads): passed with GCC `-O2` (`-Werror`), Clang `-O2` (`-Werror`), and GCC `-O2 -g -DDEBUG -fsanitize=address,undefined` (all run).
- Cross-arch: `zig cc -target aarch64-linux-musl -O2` smoke test on `qemu-aarch64-static` (run, passed). Bare-metal targets and BSD kernels were not tested.
- Parity: 5,009 randomized and edge-case worker-scan and acquire-unlock states matched the unmodified reference implementation with zero differences under both GCC and Clang.
- Planted-bug check: changing the unregistered sentinel in `ringbuf_setup` from `RBUF_OFF_MAX` to `0` failed `t_ringbuf` (`test_wraparound` assertion abort).

## Proof

> **Proof scope:** the proofs cover our separate Rattle kernels, not this patch.

Our separate Rattle kernels (`ringbuf_base::ready_scan_base` / `acquire_unlock_off_base` and `ringbuf_opt::ready_scan_opt` / `acquire_unlock_off_opt`) prove that omitting the per-worker `registered` check under the `RBUF_OFF_MAX` sentinel invariant yields the exact same `ready` offset as the baseline scan, and that storing `next` directly matches `(next | WRAP_LOCK_BIT) & ~WRAP_LOCK_BIT` (0 axioms). Check locally with `bazel test //base:ringbuf_base_test //opt:ringbuf_opt_test`. The separate proof branch (`rattle-opt`) is local and not published.
