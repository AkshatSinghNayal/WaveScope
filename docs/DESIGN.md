# WaveScope Architecture & Design Notes

This document explains the core data structures, parsing strategy, and engineering tradeoffs behind WaveScope.

## 1. Error Handling Strategy

WaveScope uses a lightweight `Result<T>` type (`include/wavescope/result.hpp`) instead of C++ exceptions throughout the core library:
- Malformed VCD files, truncated sections, and I/O errors are expected failure modes when opening arbitrary simulator output, so explicit `Result<T>` return values keep error paths visible in function signatures and avoid exception unwind overhead in tight parsing loops.
- Every parse error carries a 1-based line number (`Error::line`) and a human-readable message (`Error::message`). In parallel mode, if a worker chunk fails, its local line offset is translated back to the exact global file line number.

## 2. Memory-Mapped Input & Zero-Copy Tokenizer

`MMapFile` (`include/wavescope/mmap_file.hpp`) wraps POSIX `open` / `fstat` / `mmap(PROT_READ, MAP_PRIVATE)` / `munmap` / `close` in a move-only RAII object:
- Empty files (0 bytes) are handled cleanly without calling `mmap(..., length=0)` (which fails with `EINVAL` on Linux).
- `madvise(..., MADV_SEQUENTIAL)` hints the kernel page cache to read ahead during the linear VCD scan.
- `VcdParser` scans `std::string_view` / `const char*` pointers directly over the mapped region with zero `std::ifstream`, zero `std::regex`, and zero per-token heap allocations.

## 3. Struct-of-Arrays (SoA) Signal Storage

For each unique VCD identifier code (`StorageId`), `SignalStorage` stores transitions in contiguous, monotonically sorted arrays rather than an array of `{timestamp, value}` structs (`AoS`):

- **1-bit scalar signals:**
  - `timestamps`: `std::vector<uint64_t>` = **8.00 bytes/transition**
  - `scalar_packed`: 4 logic states (`0`, `1`, `x`, `z`) packed at 2 bits each = **0.25 bytes/transition**
  - `scalar_block_masks`: 1-byte bitmask per 256 transitions = **0.004 bytes/transition**
  - **Total:** **~8.25 bytes/transition**
- **W-bit vector signals:**
  - `timestamps`: `std::vector<uint64_t>` = **8.00 bytes/transition**
  - `vec_offsets`: `std::vector<uint64_t>` indexing into `SignalStore::vector_pool_` = **8.00 bytes/transition**
  - `vector_pool_`: `ceil(W / 4)` bytes per transition (2 bits per bit, MSB-first) — e.g. **8.00 bytes/transition** for a 32-bit bus
  - `vec_block_masks`: **0.004 bytes/transition**
  - **Total (32-bit bus):** **~24.00 bytes/transition**
- **64-bit real signals:**
  - `timestamps`: **8.00 bytes/transition**
  - `real_values`: `std::vector<double>` = **8.00 bytes/transition**
  - `real_block_min` / `real_block_max`: **0.0625 bytes/transition**
  - **Total:** **~16.06 bytes/transition**

In our mixed 32-signal benchmark (2 clocks, 14 scalars, 15 32-bit vectors, 1 real), measured storage footprint is **15.02 bytes/transition** (716.1 MB for 50M transitions).

### Why SoA Sorted Arrays instead of an Interval Tree or B-Tree?

1. **Append-only monotonic timestamps:** Simulation dumps arrive in non-decreasing timestamp order. Appending to flat vectors avoids per-node pointer chasing and allocator overhead (an interval tree or `std::map` would easily consume 48–64+ bytes per transition).
2. **Cache locality during binary search:** `std::upper_bound` / `std::lower_bound` over `uint64_t` timestamps keeps value payloads out of the binary-search cache lines until the single target index is resolved.
3. **Aliased `$var` deduplication:** Multiple `$var` declarations sharing one VCD identifier code map to a single `StorageId`, eliminating duplicate storage while preserving separate hierarchical signal names.

## 4. String Interning

`StringPool` stores hierarchical signal names, leaf names, and VCD identifier codes in stable 64 KB heap blocks (`std::unique_ptr<char[]>`). Because blocks never move or reallocate, `std::string_view` keys in `SignalStore::name_index_` and `VcdHeader::code_map` stay valid without copying `std::string`s. Single-character ASCII VCD codes use a direct 128-entry lookup array (`O(1)`, zero hashing).

## 5. Parallel Parsing & Deterministic Merge

After parsing the VCD header serially up to `$enddefinitions $end`:
1. The remaining value-change body is divided into `N` roughly equal byte ranges, each snapped forward to the next `\n#<timestamp>` line boundary.
2. Each worker in `ThreadPool` parses its slice independently into a thread-local `VcdChunk` with zero locking or shared mutation.
3. Cross-chunk timestamp monotonicity is verified deterministically in chunk order.
4. `SignalStore::build_from_chunks` computes exact prefix-sum offsets into `vector_pool_` and merges per-signal arrays in parallel across `StorageId`s, yielding bit-for-bit identical output to single-threaded parsing.

**Tradeoff:** Splitting at `#timestamp` lines assumes body `$comment ... $end` blocks do not contain standalone `\n#<digits>` lines. Also, peak RSS during parallel merge temporarily holds both the per-chunk buffers and the merged `SignalStore` (~2.19 GB peak RSS for a 50M-transition / 863.6 MB file).

## 6. Query Time & Space Complexity

Let $n$ be the number of transitions for the queried signal, $k$ the number of returned transitions, $m$ the number of signals, and $B$ the requested pixel bucket count.

| Query | Time Complexity | Extra Space | Notes |
| :--- | :--- | :--- | :--- |
| `value_at(sig, t)` | $O(\log n)$ | $O(1)$ (or $O(W)$ vector string) | `upper_bound(t) - 1` |
| `transitions_in_range(sig, t1, t2)` | $O(\log n + k)$ | $O(k)$ | `[lower_bound(t1), upper_bound(t2))` |
| `next_transition(sig, t)` | $O(\log n)$ | $O(1)$ | `upper_bound(t)` |
| `prev_transition(sig, t)` | $O(\log n)$ | $O(1)$ | `lower_bound(t) - 1` |
| `next_rising_edge` / `next_falling_edge` | $O(\log n + s)$ | $O(1)$ | Binary search to `> t`, scan $s$ transitions until edge ($O(\log n)$ for toggling signals) |
| `find_signals(pattern)` | $O(m \cdot |pattern| \cdot |name|)$ | $O(\text{matches})$ | Iterative glob matcher (`*`, `?`), no regex |
| `decimated_view(sig, t0, t1, B)` | $O(B \log n + B \cdot \frac{n}{256})$ worst / $O(B \log n)$ typical | $O(B)$ | Uses 256-entry block summaries so zoomed-out views never scan millions of individual transitions |
