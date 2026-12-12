# WaveScope

[![CI](https://github.com/AkshatSinghNayal/WaveScope-/actions/workflows/ci.yml/badge.svg)](https://github.com/AkshatSinghNayal/WaveScope-/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

WaveScope is a high-performance C++17 VCD (Value Change Dump) waveform indexing engine and Qt 6 waveform viewer designed for logic-simulation debugging. It memory-maps large VCD dumps (`mmap`), parses value changes in parallel across timestamp-aligned chunks with zero per-token heap allocations, and stores transitions in compact struct-of-arrays buffers enabling sub-microsecond $O(\log n)$ point/edge queries and smooth level-of-detail rendering over 50M+ transitions.

## Features

- **Zero-copy `mmap` VCD parser:** Hand-written pointer tokenizer over `std::string_view` supporting `$timescale`, nested `$scope`/`$upscope`, `$var` (`wire`/`reg`/`integer`/`real`), `$dumpvars`/`$dumpon`/`$dumpoff`/`$dumpall`, 4-state (`0/1/x/z`) scalars/vectors, reals, aliased identifier codes, and clear line-numbered error reporting.
- **Compact Struct-of-Arrays (SoA) storage:** Sorted `uint64_t` timestamps + 2-bit-packed 4-state scalar/vector payloads (~8.25 bytes/transition for 1-bit scalars, 15.02 bytes/transition on mixed 32-signal traces) with string-interned signal names and VCD codes.
- **$O(\log n)$ Query Engine:** `value_at`, `transitions_in_range`, `next_transition`, `prev_transition`, `next_rising_edge` / `next_falling_edge`, glob `find_signals`, and block-summarized `decimated_view` for pixel-bounded level-of-detail rendering.
- **Deterministic Parallel Parsing:** Splits the value-change body at `#timestamp` boundaries across a `std::thread` pool and merges per-signal arrays deterministically, producing output identical to single-threaded parsing.
- **CLI & Synthetic Generator:** `wavescope-cli` (`info`, `value`, `range`, `edge`, `bench`) and `vcdgen` for reproducible multi-million-transition stress tests.
- **Qt 6 Waveform Viewer (`wavescope-gui`):** Optional Qt 6 Widgets viewer with hierarchical signal browser, search, worker-thread file loading, custom `QPainter` waveforms (`0/1/x/z`, hex bus buckets, analog real traces), cursor readout, zoom/pan, and edge jumping.

## Architecture

```
  VCD File ──▶ MMapFile (RAII mmap)
                    │
                    ▼
           VcdParser::parse_header ──▶ VcdHeader (StringPool + O(1) code table)
                    │
        Split at \n#<timestamp> boundaries
        ┌───────────┼───────────┐
        ▼           ▼           ▼
    Worker 0    Worker 1    Worker N     (ThreadPool, zero shared locks)
        │           │           │
        └───────────┼───────────┘
                    ▼  Deterministic per-StorageId merge
               SignalStore (SoA: sorted timestamps + 2-bit packed values + 256-entry block summaries)
                    │
                    ▼
               QueryEngine (O(log n) queries + decimated_view LOD)
                 ├──▶ wavescope-cli
                 └──▶ wavescope-gui (Qt 6 Widgets, QThread loader, QPainter canvas)
```

## Build Instructions

### Core Library, CLI, and Tests (no Qt required)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

### Sanitizer Build (ASan + UBSan)

```bash
cmake -S . -B build-san -DWAVESCOPE_SANITIZE=ON
cmake --build build-san -j
ctest --test-dir build-san --output-on-failure
```

### With Qt 6 GUI Viewer

```bash
cmake -S . -B build-gui -DCMAKE_BUILD_TYPE=Release -DWAVESCOPE_BUILD_GUI=ON
cmake --build build-gui -j
```

## Usage Examples

### CLI (`wavescope-cli` & `vcdgen`)

```bash
# Inspect header, hierarchy, and memory usage
./build/wavescope-cli info examples/cpu_bus.vcd

# Point query, range dump, and next rising edge
./build/wavescope-cli value examples/counter.vcd top.count 25
./build/wavescope-cli range examples/counter.vcd top.clk 10 35
./build/wavescope-cli edge examples/counter.vcd top.clk 15 rising

# Generate a 10M-transition VCD and benchmark 4-thread parsing
./build/vcdgen --out synth_10m.vcd --transitions 10000000 --signals 32 --width 32 --seed 42
./build/wavescope-cli bench synth_10m.vcd --threads 4
```

### Qt 6 GUI

```bash
./build-gui/gui/wavescope-gui examples/cpu_bus.vcd
```

![WaveScope Qt 6 Viewer](docs/images/wavescope_gui.png)

## Benchmarks (Measured)

Measured on **Intel Core i5-7200U @ 2.50 GHz (2 cores / 4 threads), 15 GiB RAM, Ubuntu 24.04, GCC 13.3.0 (`-O3 -DNDEBUG`)**. Workload: 32 signals (2 clocks, 14 1-bit scalars, 15 32-bit vectors, 1 real). See [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) and `bench/run_benchmarks.sh` for full tables.

| Transitions | File Size | 1 Thread | 4 Threads | Speedup (4T) | Store Memory | Bytes / Transition |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1,000,000 | 17.1 MB | 0.307 s (55.7 MB/s) | 0.185 s (92.5 MB/s) | 1.66x | 14.3 MB | 15.02 B |
| 10,000,000 | 171.9 MB | 2.486 s (69.1 MB/s) | 1.476 s (116.4 MB/s) | 1.68x | 143.2 MB | 15.02 B |
| 50,000,000 | 863.6 MB | 11.357 s (76.0 MB/s) | 5.512 s (156.7 MB/s) | **2.06x** | 716.1 MB | 15.02 B |

At **50M transitions**: `value_at (1-bit)` takes **507.3 ns**, `next_rising_edge` takes **495.6 ns**, and `decimated_view (1920 buckets)` takes **2.59 ms**.

## Supported VCD Subset & Known Limitations

- **Supported:** IEEE 1364 four-state VCD (`$timescale`, `$scope`/`$upscope`, `$var` `wire`/`reg`/`integer`/`real`/etc., `$enddefinitions`, `$dumpvars`/`$dumpon`/`$dumpoff`/`$dumpall`, `#timestamps`, scalars `0/1/x/z`, vectors `b...`, reals `r...`, aliased codes, arbitrary unknown `$section ... $end` blocks).
- **Limitations:**
  - Monotonic timestamps are required (non-decreasing `#t`).
  - Parallel chunk splitting scans for `\n#<digits>`; standalone `#<digits>` at line start inside a post-header `$comment` block would confuse chunk boundaries.
  - `mmap` is POSIX-only (Linux/macOS); Windows would need `CreateFileMapping` / `MapViewOfFile`.
  - Uncompressed plain `.vcd` only (no `.vcd.gz` / FST yet).

## Design Decisions & Tradeoffs

See [`docs/DESIGN.md`](docs/DESIGN.md) for the full writeup covering `Result<T>` vs exceptions, `MMapFile` RAII, SoA vs interval trees, string interning, parallel chunk merging, and `decimated_view` 256-entry block summaries.

## Future Work

- Delta/varint timestamp compression and run-length/dictionary compression for `vector_pool_`
- Sidecar on-disk `.wsi` binary index for instant cold-start reloads without re-parsing text VCD
- FST / LXT2 / GHW waveform format readers behind a common storage builder interface
- Multi-bit bus radix formatting (signed decimal, ASCII, custom enum decoders) and protocol overlays
