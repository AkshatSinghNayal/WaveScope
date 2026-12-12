#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build-bench"
DATA_DIR="${ROOT_DIR}/bench_data"
OUT_MD="${ROOT_DIR}/docs/BENCHMARKS.md"

CMAKE_BIN="${CMAKE:-$(command -v cmake || echo "$HOME/.local/bin/cmake")}"

echo "[1/4] Configuring & building Release benchmark binaries..."
"${CMAKE_BIN}" -S "${ROOT_DIR}" -B "${BUILD_DIR}" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DWAVESCOPE_BUILD_TESTS=OFF \
  -DWAVESCOPE_BUILD_BENCH=ON
"${CMAKE_BIN}" --build "${BUILD_DIR}" --target vcdgen bench_wavescope

mkdir -p "${DATA_DIR}"
trap 'rm -rf "${DATA_DIR}"' EXIT

echo "[2/4] Generating synthetic VCD datasets (1M, 10M, 50M transitions)..."
"${BUILD_DIR}/vcdgen" --out "${DATA_DIR}/synth_1m.vcd" --transitions 1000000 --signals 32 --width 32 --seed 42
"${BUILD_DIR}/vcdgen" --out "${DATA_DIR}/synth_10m.vcd" --transitions 10000000 --signals 32 --width 32 --seed 42
"${BUILD_DIR}/vcdgen" --out "${DATA_DIR}/synth_50m.vcd" --transitions 50000000 --signals 32 --width 32 --seed 42

CPU_MODEL="$(lscpu | awk -F: '/Model name/{gsub(/^[ \t]+/,"",$2); print $2; exit}')"
CPU_THREADS="$(nproc)"
RAM_TOTAL="$(free -h | awk '/^Mem:/{print $2}')"
CXX_VER="$(c++ --version | head -n1)"

cat > "${OUT_MD}" <<EOF
# WaveScope Benchmarks

All numbers below were measured directly on this machine using Release builds (\`-O3 -DNDEBUG\`, C++17).

## Environment

- **CPU:** ${CPU_MODEL} (${CPU_THREADS} logical threads)
- **RAM:** ${RAM_TOTAL}
- **OS:** $(uname -srm)
- **Compiler:** ${CXX_VER}
- **Dataset mix:** 32 signals (2 clocks, 14 1-bit random scalars, 15 32-bit vectors, 1 64-bit real), PRNG seed 42

## Parse Throughput & Memory Scaling

| Transitions | File Size | Threads | Parse Time | Throughput | Rate | Store Memory | Bytes / Transition | Peak RSS |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
EOF

echo "[3/4] Running parse benchmarks across 1M, 10M, 50M and 1/2/4/8 threads..."
for ds in synth_1m.vcd synth_10m.vcd synth_50m.vcd; do
  for th in 1 2 4 8; do
    "${BUILD_DIR}/bench/bench_wavescope" --file "${DATA_DIR}/${ds}" --threads "${th}" --markdown >> "${OUT_MD}"
  done
done

cat >> "${OUT_MD}" <<EOF

## Query Latency

| Query | Transitions | Mean Latency |
| :--- | ---: | ---: |
EOF

echo "[4/4] Running query latency benchmarks..."
for ds in synth_1m.vcd synth_10m.vcd synth_50m.vcd; do
  "${BUILD_DIR}/bench/bench_wavescope" --file "${DATA_DIR}/${ds}" --threads 4 --queries --markdown \
    | grep -E '^\| (value_at|next_|transitions_|decimated_)' >> "${OUT_MD}"
done

echo "Wrote benchmark report to ${OUT_MD}"
