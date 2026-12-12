#include "wavescope/mmap_file.hpp"
#include "wavescope/query_engine.hpp"
#include "wavescope/signal_store.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#if defined(__linux__) || defined(__APPLE__)
#include <sys/resource.h>
#endif

namespace {

uint64_t get_peak_rss_kb() {
#if defined(__linux__)
  struct rusage ru {};
  if (::getrusage(RUSAGE_SELF, &ru) == 0) {
    return static_cast<uint64_t>(ru.ru_maxrss); // KiB on Linux
  }
#elif defined(__APPLE__)
  struct rusage ru {};
  if (::getrusage(RUSAGE_SELF, &ru) == 0) {
    return static_cast<uint64_t>(ru.ru_maxrss) / 1024ULL; // bytes on macOS
  }
#endif
  return 0;
}

bool parse_u64_arg(const char* s, uint64_t& out) {
  if (!s || *s == '\0') return false;
  char* end = nullptr;
  unsigned long long v = std::strtoull(s, &end, 10);
  if (*end != '\0') return false;
  out = static_cast<uint64_t>(v);
  return true;
}

void print_usage() {
  std::cerr
      << "Usage:\n"
      << "  wavescope-cli info <file> [--threads N]\n"
      << "  wavescope-cli value <file> <signal> <time> [--threads N]\n"
      << "  wavescope-cli range <file> <signal> <t1> <t2> [--threads N]\n"
      << "  wavescope-cli edge <file> <signal> <time> rising|falling [--threads N]\n"
      << "  wavescope-cli bench <file> [--threads N]\n";
}

wavescope::SignalId resolve_signal(const wavescope::SignalStore& store,
                                   const wavescope::QueryEngine& qe,
                                   const std::string& name) {
  auto id = store.find_signal(name);
  if (id != wavescope::kInvalidId) return id;

  auto matches = qe.find_signals(name);
  if (matches.size() == 1) return matches[0];
  if (matches.size() > 1) {
    std::cerr << "Ambiguous signal '" << name << "' (" << matches.size() << " matches)\n";
    return wavescope::kInvalidId;
  }
  std::cerr << "Signal not found: " << name << "\n";
  return wavescope::kInvalidId;
}

} // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    print_usage();
    return 1;
  }

  std::vector<std::string> args;
  unsigned int threads = 1;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--threads" && i + 1 < argc) {
      uint64_t t = 1;
      if (!parse_u64_arg(argv[++i], t) || t == 0) {
        std::cerr << "Invalid --threads value\n";
        return 1;
      }
      threads = static_cast<unsigned int>(t);
    } else if (a == "-h" || a == "--help") {
      print_usage();
      return 0;
    } else {
      args.push_back(std::move(a));
    }
  }
  if (args.size() < 2) {
    print_usage();
    return 1;
  }

  const std::string& cmd = args[0];
  const std::string& file = args[1];

  if (cmd == "bench") {
    auto mm_check = wavescope::MMapFile::open(file);
    if (!mm_check.ok()) {
      std::cerr << "Error: " << mm_check.error().message << "\n";
      return 1;
    }
    const size_t file_bytes = mm_check.value().size();
    mm_check = wavescope::Result<wavescope::MMapFile>::Ok(wavescope::MMapFile{});

    auto t0 = std::chrono::steady_clock::now();
    auto res = wavescope::SignalStore::from_file(file, threads);
    auto t1 = std::chrono::steady_clock::now();
    if (!res.ok()) {
      std::cerr << "Parse error (line " << res.error().line << "): "
                << res.error().message << "\n";
      return 1;
    }

    double secs = std::chrono::duration<double>(t1 - t0).count();
    double mb = static_cast<double>(file_bytes) / (1024.0 * 1024.0);
    double mb_s = (secs > 0.0) ? (mb / secs) : 0.0;
    const auto& store = res.value();
    auto mem = store.memory_stats();
    uint64_t rss_kb = get_peak_rss_kb();

    std::printf("File:          %s (%.2f MB)\n", file.c_str(), mb);
    std::printf("Threads:       %u\n", threads);
    std::printf("Signals:       %zu (%zu unique)\n",
                store.signal_count(), store.unique_storage_count());
    std::printf("Transitions:   %llu\n",
                static_cast<unsigned long long>(store.total_transitions()));
    std::printf("Parse time:    %.4f s (%.1f MB/s)\n", secs, mb_s);
    std::printf("Store memory:  %.2f MB (%.2f bytes/transition)\n",
                static_cast<double>(mem.total_bytes) / (1024.0 * 1024.0),
                mem.bytes_per_transition);
    std::printf("Peak RSS:      %.2f MB\n", static_cast<double>(rss_kb) / 1024.0);
    return 0;
  }

  auto res = wavescope::SignalStore::from_file(file, threads);
  if (!res.ok()) {
    std::cerr << "Parse error (line " << res.error().line << "): "
              << res.error().message << "\n";
    return 1;
  }
  const auto& store = res.value();
  wavescope::QueryEngine qe(store);

  if (cmd == "info") {
    auto mem = store.memory_stats();
    std::cout << "File: " << file << "\n"
              << "Timescale: " << store.timescale() << "\n"
              << "Signals: " << store.signal_count()
              << " (" << store.unique_storage_count() << " unique)\n"
              << "Time range: [" << store.min_time() << ", " << store.max_time() << "]\n"
              << "Total transitions: " << store.total_transitions() << "\n"
              << "Memory: " << mem.total_bytes << " bytes ("
              << mem.bytes_per_transition << " bytes/transition)\n";
    for (wavescope::SignalId id = 0; id < store.signal_count(); ++id) {
      auto info = store.signal_info(id);
      std::cout << "  [" << info.id << "] " << info.full_name
                << " (width=" << info.width << ", code=" << info.vcd_code
                << ", transitions=" << store.storages()[info.storage_id].size() << ")\n";
    }
    return 0;
  }

  if (cmd == "value") {
    if (args.size() < 4) {
      print_usage();
      return 1;
    }
    uint64_t t = 0;
    if (!parse_u64_arg(args[3].c_str(), t)) {
      std::cerr << "Invalid timestamp: " << args[3] << "\n";
      return 1;
    }
    auto sid = resolve_signal(store, qe, args[2]);
    if (sid == wavescope::kInvalidId) return 1;

    auto val = qe.value_at(sid, t);
    if (!val.has_value()) {
      std::cout << "undefined (before first transition)\n";
    } else {
      std::cout << val->to_string() << "\n";
    }
    return 0;
  }

  if (cmd == "range") {
    if (args.size() < 5) {
      print_usage();
      return 1;
    }
    uint64_t t1 = 0, t2 = 0;
    if (!parse_u64_arg(args[3].c_str(), t1) || !parse_u64_arg(args[4].c_str(), t2)) {
      std::cerr << "Invalid timestamp range\n";
      return 1;
    }
    auto sid = resolve_signal(store, qe, args[2]);
    if (sid == wavescope::kInvalidId) return 1;

    auto trs = qe.transitions_in_range(sid, t1, t2);
    for (const auto& tr : trs) {
      std::cout << "#" << tr.time << " " << tr.value.to_string() << "\n";
    }
    return 0;
  }

  if (cmd == "edge") {
    if (args.size() < 5) {
      print_usage();
      return 1;
    }
    uint64_t t = 0;
    if (!parse_u64_arg(args[3].c_str(), t)) {
      std::cerr << "Invalid timestamp: " << args[3] << "\n";
      return 1;
    }
    const std::string& dir = args[4];
    if (dir != "rising" && dir != "falling") {
      std::cerr << "Edge direction must be 'rising' or 'falling'\n";
      return 1;
    }
    auto sid = resolve_signal(store, qe, args[2]);
    if (sid == wavescope::kInvalidId) return 1;

    auto edge = (dir == "rising") ? qe.next_rising_edge(sid, t)
                                  : qe.next_falling_edge(sid, t);
    if (!edge.has_value()) {
      std::cout << "none\n";
    } else {
      std::cout << *edge << "\n";
    }
    return 0;
  }

  print_usage();
  return 1;
}
