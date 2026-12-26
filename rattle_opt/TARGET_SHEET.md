# Target Sheet: `rmind/ringbuf`

## 1. Repository & Upstream Policy
- **Upstream URL:** `https://github.com/rmind/ringbuf`
- **Local checkout:** `~/scratch/frontier-next25/ringbuf` (`master` @ `245a4716aceb62142b949387a04c9ba5ebc21931`)
- **License & Copyleft Boundary:**
  - Root `LICENSE`: **BSD-2-Clause** (Copyright 2016-2017 Mindaugas Rasiukevicius).
  - `src/ringbuf.c`, `src/ringbuf.h`, `src/t_ringbuf.c`, `src/t_stress.c`: BSD-2-Clause.
  - `src/utils.h`: BSD-3-Clause (UC Berkeley `cdefs.h`).
  - `src/Makefile`: Public Domain.
  - Verdict: **Permissive only (`BSD-2-Clause` / `BSD-3-Clause`)**, zero copyleft files or flags.
- **PR Base Branch:** `master`.
- **AI Policy / Issue-first:** None stated. (Note: upstream repo has been inactive since Dec 2019; 3 open PRs `#3`, `#5`, `#6` from 2018.)
- **Warning & Sanitizer Gates (`src/Makefile`):**
  - `-std=c11 -O2 -g -W -Wextra -Werror` plus strict flags (`-Wstrict-prototypes -Wmissing-prototypes -Wpointer-arith -Wmissing-declarations -Wredundant-decls -Wnested-externs -Wshadow -Wcast-qual -Wcast-align -Wwrite-strings -Wold-style-definition -Wduplicated-cond -Wmisleading-indentation -Wnull-dereference -Wduplicated-branches -Wrestrict`).
  - `make tests` and `make stress` enable `-DDEBUG -fsanitize=address -fsanitize=undefined`.
- **Work in flight (open PRs):** PR `#3`, `#5`, `#6` (all stale from Feb 2018, untouched).

## 2. Intended Execution Environments & Build Matrix
| Target / Preset | Hot-Path Backend | Compiler / Arch | Default FP Contraction | Stack Constraints | Verification Method |
|---|---|---|---|---|---|
| Default Linux x86-64 Release | `src/ringbuf.c` C11/GCC atomics | GCC / Clang x86-64 (`-std=c11 -O2`) | N/A (exact integer) | Minimal (<128 B) | Native (`t_ringbuf`, `t_stress`, ASan+UBSan, TSan, FFI) |
| ARM64 Linux (cross) | `src/ringbuf.c` | `zig cc -target aarch64-linux-musl -O2` | N/A | Minimal | Emulated (`qemu-aarch64-static`) |

## 3. Configuration Options
- `DEBUG=1` (enables `ASSERT` + ASan/UBSan in `src/Makefile`). No other feature flags.

## 4. Shipped-Build Impact Truth Table
- `src/ringbuf.c` is the sole library translation unit (`libringbuf.la`). Every caller of `ringbuf_acquire`, `ringbuf_produce`, `ringbuf_consume`, `ringbuf_release` executes this code directly.
- `struct ringbuf` and `struct ringbuf_worker` are **opaque** in `src/ringbuf.h`; callers allocate memory using `ringbuf_get_sizes(nworkers, &rbuf_sz, &worker_sz)`.

## 5. Numerical & Concurrency Contract
- **Regime A (Exact integer offset arithmetic, 0 drift):**
  - Preserves exact contiguous-range MPSC message-passing semantics, ABA wrap-counter (`WRAP_COUNTER`), `WRAP_LOCK_BIT` serialization for `end`, and `RBUF_OFF_MAX` sentinel semantics.
  - Initializes all `workers[i].seen_off = RBUF_OFF_MAX` in `ringbuf_setup` and restores `RBUF_OFF_MAX` in `ringbuf_unregister`, maintaining the invariant that unregistered workers hold the neutral `MIN` sentinel `RBUF_OFF_MAX`.
  - Uses explicit 64-byte padding arrays (keeping `alignof(ringbuf_t) == alignof(uint64_t) == 8`, 100% UB-free with plain `malloc`!) to place `next`/`end`, `written`, and each `workers[i]` on distinct 64-byte cache lines.
  - Uses explicit C11 atomic acquire/release loads/stores on `rbuf->written` and stores `next` directly in `ringbuf_acquire` instead of a redundant volatile reload `w->seen_off & ~WRAP_LOCK_BIT`.

## 6. Stack Frame Budget
- Keep all functions minimal (<64 B stack, verified with `gcc -O2 -fstack-usage`).

## 7. Role of Rattle on Each Target
- **x86-64 Linux (`rattle-opt`):** Standalone proved Rattle crates (`//base:ringbuf_base`, `//opt:ringbuf_opt`, `//:ringbuf_bridge` -> `libringbuf_rattle.so`, `#![total]`, `0` axioms) proving exact equivalence of `ready_scan_opt` (no `registered` branch under `RBUF_OFF_MAX` sentinel invariant) vs `ready_scan_base`, plus `acquire_unlock_off` equivalence.
- **Shipped targets:** Clean C11 native backport in `src/ringbuf.c` with zero Rattle dependencies.
