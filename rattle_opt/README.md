# Worker layout experiment

The proposed C patch changes the spacing of fields. It keeps the original worker scan and synchronization. The Rattle code separately models ready offsets and explores an alternative scan under a sentinel assumption. Neither concurrency nor cache layout is proved. The harness compares scan and unlock models against reference computations and separately exercises a live C ring with a subset of workers registered.

To run the proofs use `RATTLE_DSP=/path/to/rattle bash rattle_opt/scripts/check.sh`. The reference checkout used revision 2bf953f98f2ade10b7aca31f5a43814709d453fe.

To benchmark, first bring the native patch into this checkout. Run on Linux with CPUs 0 through 8 available.

```sh
git restore --source=origin/perf/optional-padding -- src/ringbuf.c src/t_ringbuf.c
gcc -std=gnu11 -O3 -DNDEBUG -pthread -Isrc rattle_opt/harness/bench_layout.c src/ringbuf.c -o compact
gcc -std=gnu11 -O3 -DNDEBUG -pthread -Isrc -DRINGBUF_CACHELINE_SIZE=64 rattle_opt/harness/bench_layout.c src/ringbuf.c -o padded
./compact
./padded
```

Each producer reserves 32 bytes at a time. The consumer counts released bytes. The benchmark measures metadata traffic and does not copy an entire message or verify its contents. For correctness use the repository's t_ringbuf and t_stress tests.
