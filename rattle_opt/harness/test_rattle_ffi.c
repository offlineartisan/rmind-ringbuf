#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ringbuf.h"
#include "ringbuf_rattle.h"

#define RBUF_OFF_MASK (0x00000000ffffffffULL)
#define RBUF_OFF_MAX  (0x7fffffffffffffffULL)

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "CHECK FAILED at line %d: %s\n", __LINE__, #cond); return 1; } } while (0)

static uint64_t ref_ready_scan(const uint64_t *seens, const uint8_t *regs, size_t n, uint64_t written) {
    uint64_t ready = RBUF_OFF_MAX;
    for (size_t i = 0; i < n; i++) {
        if (!regs[i]) {
            continue;
        }
        if (seens[i] >= written && seens[i] < ready) {
            ready = seens[i];
        }
    }
    return ready;
}

static uint32_t rng_state = 0x9e3779b9u;
static uint32_t xorshift32(void) {
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

int main(void) {
    uint64_t checked = 0;

    /* 1. Exhaustive + randomized parity between independent ref, rattle_base, and rattle_opt */
    const size_t nws[] = {0, 1, 2, 3, 4, 7, 16, 32, 64, 128};
    for (size_t ni = 0; ni < sizeof(nws) / sizeof(nws[0]); ni++) {
        size_t nw = nws[ni];
        uint64_t *seens = malloc((nw ? nw : 1) * sizeof(uint64_t));
        uint8_t *regs = malloc((nw ? nw : 1) * sizeof(uint8_t));
        assert(seens && regs);

        for (int trial = 0; trial < 500; trial++) {
            uint64_t written = xorshift32() % 4096;
            for (size_t i = 0; i < nw; i++) {
                regs[i] = (uint8_t)(xorshift32() & 1);
                if (!regs[i]) {
                    seens[i] = RBUF_OFF_MAX; /* Sentinel invariant */
                } else {
                    uint32_t r = xorshift32() % 4;
                    seens[i] = (r == 0) ? RBUF_OFF_MAX : (uint64_t)(xorshift32() % 4096);
                }
            }
            uint64_t r_ref = ref_ready_scan(seens, regs, nw, written);
            uint64_t r_base = ringbuf_rattle_ready_scan_base(seens, nw, regs, nw, written);
            uint64_t r_opt = ringbuf_rattle_ready_scan_opt(seens, nw, written);
            if (r_ref != r_base || r_ref != r_opt) {
                fprintf(stderr, "SCAN MISMATCH nw=%zu ref=%llu base=%llu opt=%llu\n", nw,
                        (unsigned long long)r_ref, (unsigned long long)r_base, (unsigned long long)r_opt);
                return 1;
            }
            checked++;
        }
        free(seens);
        free(regs);
    }

    /* 2. Unlock offset equivalence */
    const uint64_t offs[] = {0, 1, 2, 63, 4095, 65535, 0x7fffffffULL, RBUF_OFF_MASK};
    for (size_t i = 0; i < sizeof(offs) / sizeof(offs[0]); i++) {
        uint64_t b = ringbuf_rattle_unlock_off_base(offs[i]);
        uint64_t o = ringbuf_rattle_unlock_off_opt(offs[i]);
        CHECK(b == offs[i] && o == offs[i]);
        checked++;
    }

    /* 3. Live C ringbuf API parity with mixed registered/unregistered workers */
    {
        const unsigned nw = 16;
        size_t sz = 0;
        ringbuf_get_sizes(nw, &sz, NULL);
        ringbuf_t *rb = malloc(sz);
        CHECK(rb != NULL);
        CHECK(ringbuf_setup(rb, nw, 1024) == 0);

        /* Register only odd workers; even workers stay unregistered */
        ringbuf_worker_t *w1 = ringbuf_register(rb, 1);
        ringbuf_worker_t *w7 = ringbuf_register(rb, 7);
        ringbuf_worker_t *w15 = ringbuf_register(rb, 15);
        CHECK(w1 && w7 && w15);

        ssize_t o1 = ringbuf_acquire(rb, w1, 100);
        ssize_t o7 = ringbuf_acquire(rb, w7, 200);
        ssize_t o15 = ringbuf_acquire(rb, w15, 300);
        CHECK(o1 == 0 && o7 == 100 && o15 == 300);

        size_t coff = 999;
        CHECK(ringbuf_consume(rb, &coff) == 0);
        ringbuf_produce(rb, w1);
        CHECK(ringbuf_consume(rb, &coff) == 100 && coff == 0);
        ringbuf_release(rb, 100);

        /* Unregister w1; consumer must not stall on unregistered w1 or even slots */
        ringbuf_unregister(rb, w1);
        ringbuf_produce(rb, w7);
        CHECK(ringbuf_consume(rb, &coff) == 200 && coff == 100);
        ringbuf_release(rb, 200);

        ringbuf_produce(rb, w15);
        CHECK(ringbuf_consume(rb, &coff) == 300 && coff == 300);
        ringbuf_release(rb, 300);

        ringbuf_unregister(rb, w7);
        ringbuf_unregister(rb, w15);
        free(rb);
        checked++;
    }

    printf("PARITY_OK: %llu cases verified (C ringbuf == independent ref == rattle_base == rattle_opt)\n",
           (unsigned long long)checked);
    return 0;
}
