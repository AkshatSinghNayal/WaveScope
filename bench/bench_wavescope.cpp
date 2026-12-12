#include "wavescope/mmap_file.hpp"
#include "wavescope/query_engine.hpp"
#include "wavescope/signal_store.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#if defined(__linux__) || defined(__APPLE__)
#include <sys/resource.h>
#endif

namespace {

uint64_t get_peak_rss_kb() {
#if defined(__linux__)
  struct rusage ru {};
  if (::getrusage(RUSAGE_SELF, &ru) == 0) {
    return static_cast<uint64_t>(ru.ru_maxrss);
  }
#elif defined(__APPLE__)
  struct rusage ru {};
  if (::getrusage(RUSAGE_SELF, &ru) == 0) {
    return static_cast<uint64_t>(ru.ru_maxrss) / 1024ULL;
  }
#endif
  return 0;
}

template <typename T>
inline void do_not_optimize(const T& val) {
  asm volatile("" : : "g"(val) : "memory");
}

} // namespace

int main(int argc, char** argv) {
  std::string file;
  unsigned int threads = 1;
  bool run_queries = false;
  bool markdown_row = false;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--file" && i + 1 < argc) {
      file = argv[++i];
    } else if (a == "--threads" && i + 1 < argc) {
      threads = static_cast<unsigned int>(std::strtoul(argv[++i], nullptr, 10));
      if (threads == 0) threads = 1;
    } else if (a == "--queries") {
      run_queries = true;
    } else if (a == "--markdown") {
      markdown_row = true;
    }
  }

  if (file.empty()) {
    std::cerr << "Usage: bench_wavescope --file <vcd> [--threads N] [--queries] [--markdown]\n";
    return 1;
  }

  auto mm = wavescope::MMapFile::open(file);
  if (!mm.ok()) {
    std::cerr << "Error opening file: " << mm.error().message << "\n";
    return 1;
  }
  const size_t file_bytes = mm.value().size();
  // Drop temporary mapping before timing SignalStore::from_file
  mm = wavescope::Result<wavescope::MMapFile>::Ok(wavescope::MMapFile{});

  auto t0 = std::chrono::steady_clock::now();
  auto res = wavescope::SignalStore::from_file(file, threads);
  auto t1 = std::chrono::steady_clock::now();
  if (!res.ok()) {
    std::cerr << "Parse error (line " << res.error().line << "): " << res.error().message << "\n";
    return 1;
  }

  const auto& store = res.value();
  const double parse_s = std::chrono::duration<double>(t1 - t0).count();
  const double file_mb = static_cast<double>(file_bytes) / (1024.0 * 1024.0);
  const double mb_per_s = (parse_s > 0.0) ? (file_mb / parse_s) : 0.0;
  const double mtrans_per_s =
      (parse_s > 0.0) ? (static_cast<double>(store.total_transitions()) / 1e6 / parse_s) : 0.0;
  const auto mem = store.memory_stats();
  const double store_mb = static_cast<double>(mem.total_bytes) / (1024.0 * 1024.0);
  const double rss_mb = static_cast<double>(get_peak_rss_kb()) / 1024.0;

  if (markdown_row) {
    std::printf("| %llu | %.1f MB | %u | %.3f s | %.1f MB/s | %.2f M/s | %.1f MB | %.2f B | %.1f MB |\n",
                static_cast<unsigned long long>(store.total_transitions()),
                file_mb, threads, parse_s, mb_per_s, mtrans_per_s,
                store_mb, mem.bytes_per_transition, rss_mb);
  } else {
    std::printf("transitions=%llu file_mb=%.2f threads=%u parse_s=%.4f throughput_mbs=%.1f "
                "rate_mtrans_s=%.2f store_mb=%.2f bytes_per_tr=%.2f rss_mb=%.2f\n",
                static_cast<unsigned long long>(store.total_transitions()),
                file_mb, threads, parse_s, mb_per_s, mtrans_per_s,
                store_mb, mem.bytes_per_transition, rss_mb);
  }

  if (run_queries && store.signal_count() > 0) {
    wavescope::QueryEngine qe(store);
    wavescope::SignalId clk_sig = 0;
    wavescope::SignalId vec_sig = 0;
    for (wavescope::SignalId id = 0; id < store.signal_count(); ++id) {
      if (store.signal_info(id).kind == wavescope::SignalKind::Vector) {
        vec_sig = id;
        break;
      }
    }

    const uint64_t span = std::max<uint64_t>(1, store.max_time() - store.min_time());
    std::mt19937_64 rng(12345ULL);
    constexpr int N = 50000;
    std::vector<uint64_t> times(N);
    for (int i = 0; i < N; ++i) {
      times[static_cast<size_t>(i)] = store.min_time() + (rng() % span);
    }

    auto bench_ns = [&](const char* name, int iters, auto&& fn) {
      // Warmup
      for (int i = 0; i < std::min(iters, 100); ++i) fn(i);
      auto q0 = std::chrono::steady_clock::now();
      for (int i = 0; i < iters; ++i) fn(i);
      auto q1 = std::chrono::steady_clock::now();
      double ns = std::chrono::duration<double, std::nano>(q1 - q0).count() / iters;
      if (markdown_row) {
        std::printf("| %s | %llu | %.1f ns |\n",
                    name, static_cast<unsigned long long>(store.total_transitions()), ns);
      } else {
        std::printf("query=%s transitions=%llu latency_ns=%.1f\n",
                    name, static_cast<unsigned long long>(store.total_transitions()), ns);
      }
    };

    bench_ns("value_at (1-bit)", N, [&](int i) {
      auto v = qe.value_at(clk_sig, times[static_cast<size_t>(i)]);
      do_not_optimize(v);
    });
    bench_ns("value_at (vector)", N, [&](int i) {
      auto v = qe.value_at(vec_sig, times[static_cast<size_t>(i)]);
      do_not_optimize(v);
    });
    bench_ns("next_transition", N, [&](int i) {
      auto v = qe.next_transition(clk_sig, times[static_cast<size_t>(i)]);
      do_not_optimize(v);
    });
    bench_ns("next_rising_edge", N, [&](int i) {
      auto v = qe.next_rising_edge(clk_sig, times[static_cast<size_t>(i)]);
      do_not_optimize(v);
    });
    bench_ns("transitions_in_range (100u)", N / 5, [&](int i) {
      uint64_t t = times[static_cast<size_t>(i)];
      auto v = qe.transitions_in_range(clk_sig, t, t + 100);
      do_not_optimize(v.size());
    });
    bench_ns("decimated_view (1920 buckets)", 200, [&](int) {
      auto v = qe.decimated_view(clk_sig, store.min_time(), store.max_time() + 1, 1920);
      do_not_optimize(v.size());
    });
  }

  return 0;
}
