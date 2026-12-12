#include <gtest/gtest.h>

#include "wavescope/query_engine.hpp"
#include "wavescope/signal_store.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using namespace wavescope;

namespace {

// Brute-force linear-scan oracle over raw Transition vectors
struct OracleSignal {
  SignalKind kind;
  uint32_t width;
  std::vector<Transition> transitions;
};

std::optional<SignalValue> oracle_value_at(const OracleSignal& sig, uint64_t t) {
  std::optional<SignalValue> out;
  for (const auto& tr : sig.transitions) {
    if (tr.time <= t) {
      out = tr.value;
    } else {
      break;
    }
  }
  return out;
}

std::vector<Transition> oracle_range(const OracleSignal& sig, uint64_t t1, uint64_t t2) {
  std::vector<Transition> out;
  if (t1 > t2) return out;
  for (const auto& tr : sig.transitions) {
    if (tr.time >= t1 && tr.time <= t2) {
      out.push_back(tr);
    }
  }
  return out;
}

std::optional<Transition> oracle_next(const OracleSignal& sig, uint64_t t) {
  for (const auto& tr : sig.transitions) {
    if (tr.time > t) return tr;
  }
  return std::nullopt;
}

std::optional<Transition> oracle_prev(const OracleSignal& sig, uint64_t t) {
  std::optional<Transition> out;
  for (const auto& tr : sig.transitions) {
    if (tr.time < t) {
      out = tr;
    } else {
      break;
    }
  }
  return out;
}

std::optional<uint64_t> oracle_next_edge(const OracleSignal& sig, uint64_t t, bool rising) {
  if (sig.kind != SignalKind::Scalar) return std::nullopt;
  for (size_t i = 1; i < sig.transitions.size(); ++i) {
    if (sig.transitions[i].time <= t) continue;
    LogicState prev = sig.transitions[i - 1].value.scalar;
    LogicState curr = sig.transitions[i].value.scalar;
    if (rising && prev != LogicState::One && curr == LogicState::One) {
      return sig.transitions[i].time;
    }
    if (!rising && prev != LogicState::Zero && curr == LogicState::Zero) {
      return sig.transitions[i].time;
    }
  }
  return std::nullopt;
}

} // namespace

TEST(OracleTest, RandomizedEquivalenceAgainstBruteForce) {
  std::mt19937_64 rng(20261212ULL);

  struct SigSpec {
    std::string name;
    std::string code;
    SignalKind kind;
    uint32_t width;
  };
  std::vector<SigSpec> specs = {
      {"top.s0", "!", SignalKind::Scalar, 1},
      {"top.s1", "\"", SignalKind::Scalar, 1},
      {"top.v5", "#", SignalKind::Vector, 5},
      {"top.v19", "$", SignalKind::Vector, 19},
      {"top.r0", "%", SignalKind::Real, 64},
  };

  std::vector<OracleSignal> oracle(specs.size());
  for (size_t i = 0; i < specs.size(); ++i) {
    oracle[i].kind = specs[i].kind;
    oracle[i].width = specs[i].width;
  }

  std::ostringstream vcd;
  vcd << "$timescale 1ns $end\n$scope module top $end\n";
  for (const auto& sp : specs) {
    if (sp.kind == SignalKind::Scalar) {
      vcd << "$var wire 1 " << sp.code << " " << sp.name.substr(4) << " $end\n";
    } else if (sp.kind == SignalKind::Vector) {
      vcd << "$var reg " << sp.width << " " << sp.code << " " << sp.name.substr(4) << " $end\n";
    } else {
      vcd << "$var real 64 " << sp.code << " " << sp.name.substr(4) << " $end\n";
    }
  }
  vcd << "$upscope $end\n$enddefinitions $end\n";

  const char states[4] = {'0', '1', 'x', 'z'};
  uint64_t cur_t = 5;
  // Generate ~800 timestamps (ensures >256 transitions to exercise block summaries too)
  for (int step = 0; step < 800; ++step) {
    // Occasionally keep timestamp identical (step % 15 == 0) to test duplicate timestamps
    if (step > 0 && (step % 15 != 0)) {
      cur_t += (rng() % 20) + 1;
    }
    vcd << "#" << cur_t << "\n";

    // Update s0 every step, others randomly
    for (size_t i = 0; i < specs.size(); ++i) {
      if (i != 0 && (rng() % 3 != 0)) continue;

      SignalValue sv;
      sv.kind = specs[i].kind;
      sv.width = specs[i].width;
      if (specs[i].kind == SignalKind::Scalar) {
        char c = states[rng() % 4];
        sv.scalar = char_to_logic(c);
        vcd << c << specs[i].code << "\n";
      } else if (specs[i].kind == SignalKind::Vector) {
        sv.vector_bits.resize(specs[i].width);
        for (uint32_t b = 0; b < specs[i].width; ++b) {
          sv.vector_bits[b] = states[rng() % 4];
        }
        vcd << "b" << sv.vector_bits << " " << specs[i].code << "\n";
      } else {
        double rv = static_cast<double>(static_cast<int64_t>(rng() % 20000) - 10000) / 100.0;
        sv.real_val = rv;
        vcd << "r" << rv << " " << specs[i].code << "\n";
      }
      oracle[i].transitions.push_back(Transition{cur_t, sv});
    }
  }

  auto store_res = SignalStore::from_memory(vcd.str());
  ASSERT_TRUE(store_res.ok()) << store_res.error().message;
  const SignalStore& store = store_res.value();
  QueryEngine q(store);

  std::vector<SignalId> ids;
  for (const auto& sp : specs) {
    SignalId id = store.find_signal(sp.name);
    ASSERT_NE(id, kInvalidId);
    ids.push_back(id);
  }

  // Run 500 random point, range, and edge queries per signal
  for (int iter = 0; iter < 500; ++iter) {
    uint64_t t = rng() % (cur_t + 25);
    uint64_t t1 = rng() % (cur_t + 25);
    uint64_t t2 = rng() % (cur_t + 25);

    for (size_t s = 0; s < ids.size(); ++s) {
      EXPECT_EQ(q.value_at(ids[s], t), oracle_value_at(oracle[s], t));
      EXPECT_EQ(q.transitions_in_range(ids[s], t1, t2), oracle_range(oracle[s], t1, t2));
      EXPECT_EQ(q.next_transition(ids[s], t), oracle_next(oracle[s], t));
      EXPECT_EQ(q.prev_transition(ids[s], t), oracle_prev(oracle[s], t));
      EXPECT_EQ(q.next_rising_edge(ids[s], t), oracle_next_edge(oracle[s], t, true));
      EXPECT_EQ(q.next_falling_edge(ids[s], t), oracle_next_edge(oracle[s], t, false));
    }
  }

  // Also check decimated_view bucket counts & real min/max against brute force
  for (size_t s = 0; s < ids.size(); ++s) {
    auto buckets = q.decimated_view(ids[s], 0, cur_t + 10, 32);
    ASSERT_EQ(buckets.size(), 32u);
    uint64_t sum_transitions = 0;
    for (const auto& bk : buckets) {
      sum_transitions += bk.transition_count;
      auto exact_in_bk = oracle_range(oracle[s], bk.t_start, bk.t_end > 0 ? bk.t_end - 1 : 0);
      if (bk.t_end > bk.t_start) {
        EXPECT_EQ(bk.transition_count, exact_in_bk.size());
      }
      if (specs[s].kind == SignalKind::Real && bk.transition_count > 0) {
        double mn = std::numeric_limits<double>::infinity();
        double mx = -std::numeric_limits<double>::infinity();
        if (auto init_v = oracle_value_at(oracle[s], bk.t_start)) {
          mn = std::min(mn, init_v->real_val);
          mx = std::max(mx, init_v->real_val);
        }
        for (const auto& tr : exact_in_bk) {
          mn = std::min(mn, tr.value.real_val);
          mx = std::max(mx, tr.value.real_val);
        }
        EXPECT_DOUBLE_EQ(bk.min_real, mn);
        EXPECT_DOUBLE_EQ(bk.max_real, mx);
      }
    }
    EXPECT_EQ(sum_transitions, oracle[s].transitions.size());
  }
}
