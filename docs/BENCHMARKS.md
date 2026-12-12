# WaveScope Benchmarks

All numbers below were measured directly on this machine using Release builds (`-O3 -DNDEBUG`, C++17).

## Environment

- **CPU:** Intel(R) Core(TM) i5-7200U CPU @ 2.50GHz (4 logical threads)
- **RAM:** 15Gi
- **OS:** Linux 6.8.0-138-generic x86_64
- **Compiler:** c++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0
- **Dataset mix:** 32 signals (2 clocks, 14 1-bit random scalars, 15 32-bit vectors, 1 64-bit real), PRNG seed 42

## Parse Throughput & Memory Scaling

| Transitions | File Size | Threads | Parse Time | Throughput | Rate | Store Memory | Bytes / Transition | Peak RSS |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1000000 | 17.1 MB | 1 | 0.307 s | 55.7 MB/s | 3.26 M/s | 14.3 MB | 15.02 B | 47.7 MB |
| 1000000 | 17.1 MB | 2 | 0.159 s | 107.2 MB/s | 6.28 M/s | 14.3 MB | 15.02 B | 48.6 MB |
| 1000000 | 17.1 MB | 4 | 0.185 s | 92.5 MB/s | 5.42 M/s | 14.3 MB | 15.02 B | 48.6 MB |
| 1000000 | 17.1 MB | 8 | 0.178 s | 96.0 MB/s | 5.62 M/s | 14.3 MB | 15.02 B | 49.2 MB |
| 10000000 | 171.9 MB | 1 | 2.486 s | 69.1 MB/s | 4.02 M/s | 143.2 MB | 15.02 B | 476.6 MB |
| 10000000 | 171.9 MB | 2 | 1.676 s | 102.5 MB/s | 5.97 M/s | 143.2 MB | 15.02 B | 484.3 MB |
| 10000000 | 171.9 MB | 4 | 1.476 s | 116.4 MB/s | 6.77 M/s | 143.2 MB | 15.02 B | 491.5 MB |
| 10000000 | 171.9 MB | 8 | 1.326 s | 129.6 MB/s | 7.54 M/s | 143.2 MB | 15.02 B | 491.5 MB |
| 50000000 | 863.6 MB | 1 | 11.357 s | 76.0 MB/s | 4.40 M/s | 716.1 MB | 15.02 B | 2020.9 MB |
| 50000000 | 863.6 MB | 2 | 8.533 s | 101.2 MB/s | 5.86 M/s | 716.1 MB | 15.02 B | 2169.4 MB |
| 50000000 | 863.6 MB | 4 | 5.512 s | 156.7 MB/s | 9.07 M/s | 716.1 MB | 15.02 B | 2189.5 MB |
| 50000000 | 863.6 MB | 8 | 6.556 s | 131.7 MB/s | 7.63 M/s | 716.1 MB | 15.02 B | 2160.3 MB |

## Query Latency

| Query | Transitions | Mean Latency |
| :--- | ---: | ---: |
| value_at (1-bit) | 1000000 | 187.8 ns |
| value_at (vector) | 1000000 | 325.4 ns |
| next_transition | 1000000 | 178.3 ns |
| next_rising_edge | 1000000 | 159.2 ns |
| transitions_in_range (100u) | 1000000 | 639.2 ns |
| decimated_view (1920 buckets) | 1000000 | 742982.4 ns |
| value_at (1-bit) | 10000000 | 350.4 ns |
| value_at (vector) | 10000000 | 530.1 ns |
| next_transition | 10000000 | 344.1 ns |
| next_rising_edge | 10000000 | 360.1 ns |
| transitions_in_range (100u) | 10000000 | 748.1 ns |
| decimated_view (1920 buckets) | 10000000 | 2244584.6 ns |
| value_at (1-bit) | 50000000 | 507.3 ns |
| value_at (vector) | 50000000 | 715.1 ns |
| next_transition | 50000000 | 492.6 ns |
| next_rising_edge | 50000000 | 495.6 ns |
| transitions_in_range (100u) | 50000000 | 1041.5 ns |
| decimated_view (1920 buckets) | 50000000 | 2591853.4 ns |
