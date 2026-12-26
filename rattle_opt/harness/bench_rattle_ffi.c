#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ringbuf.h"
#include "ringbuf_rattle.h"

#define RBUF_OFF_MAX (0x7fffffffffffffffULL)

static inline double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e9 + ts.tv_nsec;
}

static void pin_cpu(int cpu) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
}

static int cmp_double(const void *a, const void *b) {
    double da = *(const double *)a;
    double db = *(const double *)b;
    return (da > db) - (da < db);
}

static double median25(double arr[25]) {
    qsort(arr, 25, sizeof(double), cmp_double);
    return arr[12];
}

static void bench_scan_ffi(size_t nw) {
    uint64_t seens[64];
    uint8_t regs[64];
    for (size_t i = 0; i < nw; i++) {
        regs[i] = (uint8_t)((i % 2 == 0) ? 1 : 0);
        seens[i] = regs[i] ? ((i == nw / 2) ? 512 : RBUF_OFF_MAX) : RBUF_OFF_MAX;
    }
    volatile uint64_t sink = 0;
    const int iters = 100000;
    double tb[25], to[25];
    for (int r = 0; r < 25; r++) {
        double t0 = now_ns();
        for (int i = 0; i < iters; i++) {
            sink += ringbuf_rattle_ready_scan_base(seens, nw, regs, nw, 100);
        }
        tb[r] = (now_ns() - t0) / iters;

        t0 = now_ns();
        for (int i = 0; i < iters; i++) {
            sink += ringbuf_rattle_ready_scan_opt(seens, nw, 100);
        }
        to[r] = (now_ns() - t0) / iters;
    }
    printf("rattle_scan nw=%2zu | base=%6.2f ns | opt=%6.2f ns | ratio=%4.2fx\n",
           nw, median25(tb), median25(to), median25(tb) / median25(to));
    (void)sink;
}

static void bench_1t_ringbuf(unsigned nw) {
    size_t sz = 0;
    ringbuf_get_sizes(nw, &sz, NULL);
    ringbuf_t *rb = malloc(sz);
    ringbuf_setup(rb, nw, 65536);
    ringbuf_worker_t *w[64];
    for (unsigned i = 0; i < nw; i++) {
        w[i] = ringbuf_register(rb, i);
    }
    volatile size_t sink = 0;
    const int iters = 100000;
    double t[25];
    for (int r = 0; r < 25; r++) {
        double t0 = now_ns();
        for (int i = 0; i < iters; i++) {
            ssize_t o = ringbuf_acquire(rb, w[i % nw], 32);
            ringbuf_produce(rb, w[i % nw]);
            size_t off = 0, len = ringbuf_consume(rb, &off);
            sink += len + (size_t)o;
            ringbuf_release(rb, len);
        }
        t[r] = (now_ns() - t0) / iters;
    }
    printf("ringbuf_1T  nw=%2u | median=%6.2f ns/op\n", nw, median25(t));
    (void)sink;
    free(rb);
}

static ringbuf_t *G_rb;
static uint8_t G_buf[65536];
static pthread_barrier_t G_bar;
static volatile bool G_stop;
static uint64_t G_prod_cnt[16];

static void *prod_fn(void *arg) {
    unsigned id = (unsigned)(uintptr_t)arg;
    pin_cpu((int)id + 1);
    ringbuf_worker_t *w = ringbuf_register(G_rb, id);
    pthread_barrier_wait(&G_bar);
    uint64_t c = 0;
    while (!G_stop) {
        ssize_t off = ringbuf_acquire(G_rb, w, 32);
        if (off >= 0) {
            *(uint64_t *)&G_buf[off] = c;
            ringbuf_produce(G_rb, w);
            c++;
        }
    }
    G_prod_cnt[id] = c;
    ringbuf_unregister(G_rb, w);
    return NULL;
}

static void bench_mpsc(unsigned nprod) {
    double rates[5];
    for (int rep = 0; rep < 5; rep++) {
        size_t sz = 0;
        ringbuf_get_sizes(nprod, &sz, NULL);
        G_rb = malloc(sz);
        ringbuf_setup(G_rb, nprod, sizeof(G_buf));
        pthread_barrier_init(&G_bar, NULL, nprod + 1);
        G_stop = false;
        pthread_t th[16];
        for (unsigned i = 0; i < nprod; i++) {
            pthread_create(&th[i], NULL, prod_fn, (void *)(uintptr_t)i);
        }
        pin_cpu(0);
        pthread_barrier_wait(&G_bar);
        double t0 = now_ns();
        uint64_t bytes = 0;
        while (now_ns() - t0 < 250e6) {
            size_t off = 0, len = ringbuf_consume(G_rb, &off);
            if (len > 0) {
                bytes += len;
                ringbuf_release(G_rb, len);
            }
        }
        G_stop = true;
        for (unsigned i = 0; i < nprod; i++) {
            pthread_join(th[i], NULL);
        }
        double t1 = now_ns();
        rates[rep] = (bytes / 32.0) / ((t1 - t0) / 1e3);
        pthread_barrier_destroy(&G_bar);
        free(G_rb);
    }
    qsort(rates, 5, sizeof(double), cmp_double);
    printf("ringbuf_MT %2uP+1C | median=%6.2f Mmsgs/s\n", nprod, rates[2]);
}

int main(void) {
    pin_cpu(0);
    bench_scan_ffi(4);
    bench_scan_ffi(16);
    bench_scan_ffi(64);
    bench_1t_ringbuf(1);
    bench_1t_ringbuf(4);
    bench_1t_ringbuf(16);
    bench_1t_ringbuf(64);
    bench_mpsc(1);
    bench_mpsc(4);
    bench_mpsc(8);
    return 0;
}
