#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace {

// Buffered FILE writer so generating 50M+ transitions stays I/O-bound, not syscall-bound.
class FastWriter {
public:
  explicit FastWriter(FILE* f) : file_(f), buf_(4 * 1024 * 1024) {}
  ~FastWriter() { flush(); }

  void write(const char* data, size_t len) {
    if (pos_ + len > buf_.size()) {
      flush();
      if (len >= buf_.size()) {
        std::fwrite(data, 1, len, file_);
        return;
      }
    }
    std::memcpy(buf_.data() + pos_, data, len);
    pos_ += len;
  }

  void write_str(const std::string& s) { write(s.data(), s.size()); }

  void write_char(char c) {
    if (pos_ == buf_.size()) flush();
    buf_[pos_++] = c;
  }

  void write_u64(uint64_t v) {
    char tmp[32];
    int n = 0;
    do {
      tmp[n++] = static_cast<char>('0' + (v % 10));
      v /= 10;
    } while (v > 0);
    if (pos_ + static_cast<size_t>(n) > buf_.size()) flush();
    while (n > 0) {
      buf_[pos_++] = tmp[--n];
    }
  }

  void flush() {
    if (pos_ > 0) {
      std::fwrite(buf_.data(), 1, pos_, file_);
      pos_ = 0;
    }
  }

private:
  FILE* file_;
  std::vector<char> buf_;
  size_t pos_ = 0;
};

// Encode integer id into printable ASCII VCD identifier code ('!'..'~').
std::string make_vcd_code(uint32_t idx) {
  std::string s;
  do {
    s.push_back(static_cast<char>(33 + (idx % 94)));
    idx /= 94;
  } while (idx > 0);
  return s;
}

void print_usage() {
  std::cerr
      << "Usage: vcdgen [options]\n"
      << "  --out <path>          Output VCD file (default: synth.vcd)\n"
      << "  --transitions <N>     Approximate total value changes (default: 1000000)\n"
      << "  --signals <N>         Total signal count (default: 32)\n"
      << "  --width <W>           Vector bus width in bits (default: 32)\n"
      << "  --clocks <N>          Number of clock signals (default: 2)\n"
      << "  --reals <N>           Number of real signals (default: 1)\n"
      << "  --seed <S>            PRNG seed (default: 42)\n";
}

} // namespace

int main(int argc, char** argv) {
  std::string out_path = "synth.vcd";
  uint64_t target_transitions = 1000000;
  uint32_t num_signals = 32;
  uint32_t vec_width = 32;
  uint32_t num_clocks = 2;
  uint32_t num_reals = 1;
  uint64_t seed = 42;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next_val = [&](uint64_t& dst) -> bool {
      if (i + 1 >= argc) return false;
      char* end = nullptr;
      dst = std::strtoull(argv[++i], &end, 10);
      return *end == '\0';
    };
    uint64_t tmp = 0;
    if (a == "--out" && i + 1 < argc) {
      out_path = argv[++i];
    } else if (a == "--transitions" && next_val(tmp)) {
      target_transitions = tmp;
    } else if (a == "--signals" && next_val(tmp) && tmp > 0) {
      num_signals = static_cast<uint32_t>(tmp);
    } else if (a == "--width" && next_val(tmp) && tmp > 0) {
      vec_width = static_cast<uint32_t>(tmp);
    } else if (a == "--clocks" && next_val(tmp)) {
      num_clocks = static_cast<uint32_t>(tmp);
    } else if (a == "--reals" && next_val(tmp)) {
      num_reals = static_cast<uint32_t>(tmp);
    } else if (a == "--seed" && next_val(tmp)) {
      seed = tmp;
    } else if (a == "-h" || a == "--help") {
      print_usage();
      return 0;
    } else {
      std::cerr << "Unknown or invalid argument: " << a << "\n";
      print_usage();
      return 1;
    }
  }

  FILE* f = std::fopen(out_path.c_str(), "wb");
  if (!f) {
    std::perror("fopen");
    return 1;
  }

  struct SigDef {
    enum Kind { Clock, ScalarRand, Vector, Real } kind;
    uint32_t width;
    std::string name;
    std::string code;
    uint32_t clk_period;
    uint8_t cur_bit = 0;
  };

  std::vector<SigDef> sigs;
  sigs.reserve(num_signals);

  uint32_t clocks = std::min(num_clocks, num_signals);
  uint32_t reals = std::min(num_reals, num_signals - clocks);
  uint32_t rest = num_signals - clocks - reals;
  uint32_t scalars = rest / 2;
  uint32_t vectors = rest - scalars;

  uint32_t idx = 0;
  for (uint32_t c = 0; c < clocks; ++c) {
    sigs.push_back({SigDef::Clock, 1, "clk_" + std::to_string(c),
                    make_vcd_code(idx++), 5u * (c + 1), 0});
  }
  for (uint32_t s = 0; s < scalars; ++s) {
    sigs.push_back({SigDef::ScalarRand, 1, "sig_" + std::to_string(s),
                    make_vcd_code(idx++), 0, 0});
  }
  for (uint32_t v = 0; v < vectors; ++v) {
    sigs.push_back({SigDef::Vector, vec_width, "bus_" + std::to_string(v),
                    make_vcd_code(idx++), 0, 0});
  }
  for (uint32_t r = 0; r < reals; ++r) {
    sigs.push_back({SigDef::Real, 64, "analog_" + std::to_string(r),
                    make_vcd_code(idx++), 0, 0});
  }

  FastWriter w(f);
  w.write_str("$version WaveScope vcdgen $end\n$timescale 1ns $end\n$scope module top $end\n");
  for (const auto& s : sigs) {
    if (s.kind == SigDef::Clock || s.kind == SigDef::ScalarRand) {
      w.write_str("$var wire 1 " + s.code + " " + s.name + " $end\n");
    } else if (s.kind == SigDef::Vector) {
      w.write_str("$var reg " + std::to_string(s.width) + " " + s.code + " " + s.name + " $end\n");
    } else {
      w.write_str("$var real 64 " + s.code + " " + s.name + " $end\n");
    }
  }
  w.write_str("$upscope $end\n$enddefinitions $end\n$dumpvars\n");

  std::string zero_vec(vec_width, '0');
  for (const auto& s : sigs) {
    if (s.kind == SigDef::Clock || s.kind == SigDef::ScalarRand) {
      w.write_char('0');
      w.write_str(s.code);
      w.write_char('\n');
    } else if (s.kind == SigDef::Vector) {
      w.write_char('b');
      w.write_str(zero_vec);
      w.write_char(' ');
      w.write_str(s.code);
      w.write_char('\n');
    } else {
      w.write_str("r0.0 " + s.code + "\n");
    }
  }
  w.write_str("$end\n");

  std::mt19937_64 rng(seed);
  uint64_t emitted = sigs.size();
  uint64_t cur_time = 0;
  std::string vec_buf(vec_width, '0');
  const char states[4] = {'0', '1', 'x', 'z'};

  while (emitted < target_transitions) {
    cur_time += 5;
    w.write_char('#');
    w.write_u64(cur_time);
    w.write_char('\n');

    for (auto& s : sigs) {
      if (emitted >= target_transitions) break;

      if (s.kind == SigDef::Clock) {
        if (cur_time % s.clk_period == 0) {
          s.cur_bit ^= 1u;
          w.write_char(static_cast<char>('0' + s.cur_bit));
          w.write_str(s.code);
          w.write_char('\n');
          ++emitted;
        }
      } else if (s.kind == SigDef::ScalarRand) {
        if ((rng() & 3ULL) == 0) {
          uint64_t r = rng();
          // Mostly 0/1, occasional x/z
          char ch = (r % 32 == 0) ? states[2 + (r & 1ULL)] : static_cast<char>('0' + (r & 1ULL));
          w.write_char(ch);
          w.write_str(s.code);
          w.write_char('\n');
          ++emitted;
        }
      } else if (s.kind == SigDef::Vector) {
        if ((rng() & 3ULL) == 0) {
          uint64_t r = rng();
          for (uint32_t b = 0; b < s.width; ++b) {
            if ((b & 15u) == 0) r = rng();
            vec_buf[b] = static_cast<char>('0' + (r & 1ULL));
            r >>= 1;
          }
          w.write_char('b');
          w.write_str(vec_buf);
          w.write_char(' ');
          w.write_str(s.code);
          w.write_char('\n');
          ++emitted;
        }
      } else {
        if ((rng() & 7ULL) == 0) {
          char rbuf[32];
          double val = static_cast<double>(rng() % 5000) / 1000.0;
          int n = std::snprintf(rbuf, sizeof(rbuf), "r%.3f ", val);
          w.write(rbuf, static_cast<size_t>(n));
          w.write_str(s.code);
          w.write_char('\n');
          ++emitted;
        }
      }
    }
  }

  w.flush();
  std::fclose(f);
  std::cout << "Generated " << out_path << " with " << emitted << " transitions ("
            << sigs.size() << " signals, max_time=" << cur_time << ")\n";
  return 0;
}
