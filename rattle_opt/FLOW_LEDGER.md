# Flow Ledger: `rmind/ringbuf`

- **Repository:** `rmind/ringbuf` (`~/scratch/frontier-next25/ringbuf`)
- **Base commit:** `master` @ `245a4716aceb62142b949387a04c9ba5ebc21931`
- **License:** BSD-2-Clause (`LICENSE`; permissive, `copyleft_flag: false`)
- **Upstream activity note:** Last commit `245a471` (2019), 0 open PRs; PR branch is local-only and not published.
- **Native topic branch:** `opt-cacheline-worker-scan` @ `2a20702` (`src/ringbuf.c`, `src/t_ringbuf.c` only, +69/-16 lines)
- **Proof branch:** `rattle-opt` (this branch; local-only, sanitized)

## 1. Optimization Summary
- **Opaque layout false-sharing elimination (`src/ringbuf.c`):** `struct ringbuf` and `struct ringbuf_worker` are completely opaque in `src/ringbuf.h` (sized dynamically via `ringbuf_get_sizes`). Upstream packed `space`, `next`, `end`, `written`, `nworkers`, and `workers[0..1]` onto a single 64-byte cache line, causing severe multi-producer cache-line bouncing across `ringbuf_acquire` (`next`, `workers[i].seen_off`), `ringbuf_consume` (`workers[0..n].seen_off`), and `ringbuf_release` (`written`). Explicit 64-byte padding arrays isolate read-only config (`space`, `nworkers`), producer hand (`next`, `end`), consumer hand (`written`), and each `ringbuf_worker_t` (`sizeof == 64`) while preserving `alignof(ringbuf_t) == 8` for plain `malloc`.
- **Sentinel-based `ringbuf_consume` scan (`src/ringbuf.c`):** Initialize `workers[i].seen_off = RBUF_OFF_MAX` in `ringbuf_setup` and release-store `RBUF_OFF_MAX` before clearing `registered` in `ringbuf_unregister`. Because `RBUF_OFF_MAX` is the identity element for `MIN`, `ringbuf_consume` omits the per-worker `registered` load/branch.
- **`ringbuf_acquire` unlock & `written` ordering (`src/ringbuf.c`):** Store `next` directly instead of reloading volatile `w->seen_off & ~WRAP_LOCK_BIT`; pair `atomic_store_explicit(&rbuf->written, ..., memory_order_release)` in `ringbuf_release` with `atomic_load_explicit(&rbuf->written, memory_order_acquire)` in `ringbuf_acquire`.

## 2. Rattle Formal Proof Evidence (`#![total]`, 0 axioms)
- `//base:ringbuf_base_test`: **PASSED** (`ready_scan_base`, `acquire_unlock_off_base`)
- `//opt:ringbuf_opt_test`: **PASSED** (`ready_scan_opt` proved equal to `ready_scan_base` by induction via `opt_eq_base_prefix` under sentinel invariant `unregistered => seen_off == RBUF_OFF_MAX`; `acquire_unlock_off_opt == acquire_unlock_off_base` proved bit-exact)
- `@rattle_dsp_proofs//dsp_core:dsp_core_test`: **PASSED**
- `//:ringbuf_bridge` + `//:libringbuf_rattle.so`: **BUILT** (`0` axioms, `0` `ud2` in exported kernels, `0` duplicates via `dup_scan.py`)
- **Rattle planted-bug check:** changing `seen >= written` to `seen > written` in `opt/src/lib.rt` rejected by `bazel test --nocache_test_results //opt:ringbuf_opt_test`.

## 3. Parity, Tests, Cost & Pinned Benchmarks
Host: AMD Ryzen 9 7900X3D (x86-64 Linux), default `src/Makefile` flags (`-std=c11 -O2 -DNDEBUG`).

- **Direct C FFI parity (GCC `-O2` & Clang `-O2`):** `PARITY_OK: 5009 cases verified (C ringbuf == independent ref == rattle_base == rattle_opt)`.
- **Upstream `t_ringbuf` + `t_stress` (25 threads, 2 s):**
  - GCC `-O2` (`-Wall -Wextra -Werror`): **PASS**
  - Clang `-O2` (`-Wall -Wextra -Werror`): **PASS**
  - GCC `-O2 -g -DDEBUG -fsanitize=address,undefined`: **PASS**
- **Cross-architecture:** `zig cc -target aarch64-linux-musl -O2` + `qemu-aarch64-static`: **run — PASS** (`ARM64_OK`).
- **Native planted-bug check:** changing `rbuf->workers[i].seen_off = RBUF_OFF_MAX` to `0` in `ringbuf_setup` caused `t_ringbuf` to abort (`test_wraparound`, exit 134).
- **Cost (GCC `-O2 -DNDEBUG`):**
  - `ringbuf_get_sizes`: `worker` `16 B -> 64 B`; `ringbuf` `56 -> 256 B` (`nw=1`), `104 -> 448 B` (`nw=4`), `168 -> 704 B` (`nw=8`), `1064 -> 4288 B` (`nw=64`).
  - Stack (`-fstack-usage`): `ringbuf_consume` `40 B -> 32 B` static; all other functions unchanged.
  - `.text` (`size ringbuf.o`): `1218 B -> 1248 B` (+30 B); `nm -u` diff empty.

### Sequential Isolated Pinned Benchmarks (`master` vs `opt-cacheline-worker-scan`)
| Workload | GCC `master` | GCC `opt` | GCC Ratio | Clang `master` | Clang `opt` | Clang Ratio |
|---|---:|---:|---:|---:|---:|---:|
| `MT 1P+1C` | 96.41 M/s | 105.21 M/s | **1.09×** | 89.63 M/s | 96.18 M/s | **1.07×** |
| `MT 4P+1C` | 2.59 M/s | 10.45 M/s | **4.03×** | 2.65 M/s | 14.06 M/s | **5.31×** |
| `MT 8P+1C` | 0.94 M/s | 2.93 M/s | **3.12×** | 1.02 M/s | 3.77 M/s | **3.70×** |
| `1T nw=1` | 6.34 ns | 6.03 ns | 1.05× | 5.59 ns | 5.39 ns | 1.04× |
| `1T nw=4` | 20.65 ns | 14.90 ns | **1.39×** | 7.02 ns | 6.64 ns | 1.06× |
| `1T nw=16` | 35.68 ns | 34.07 ns | 1.05× | 34.16 ns | 32.04 ns | 1.07× |
| `1T nw=64` | 82.82 ns | 83.51 ns | 0.99× | 90.00 ns | 90.07 ns | 1.00× |

Standalone Rattle FFI scan (`rattle_scan`, GCC/Clang): `nw=16` `35.56 -> 25.11 ns` / `32.92 -> 30.13 ns` (`1.09×–1.42×`), `nw=64` `45.37 -> 40.67 ns` / `53.05 -> 45.66 ns` (`1.12×–1.29×`).
