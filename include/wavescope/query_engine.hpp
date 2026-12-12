#pragma once

#include "wavescope/signal_store.hpp"
#include "wavescope/types.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace wavescope {

// Read-only query interface over an indexed SignalStore.
// All single-point and transition queries run in O(log n) via binary search.
class QueryEngine {
public:
  explicit QueryEngine(const SignalStore& store) noexcept : store_(store) {}

  // Value of `sig` active at `time`, or nullopt if before the first transition.
  std::optional<SignalValue> value_at(SignalId sig, uint64_t time) const;

  // All transitions of `sig` in closed interval [t1, t2].
  std::vector<Transition> transitions_in_range(SignalId sig, uint64_t t1, uint64_t t2) const;

  // First transition strictly after `time`.
  std::optional<Transition> next_transition(SignalId sig, uint64_t time) const;

  // Last transition strictly before `time`.
  std::optional<Transition> prev_transition(SignalId sig, uint64_t time) const;

  // Next rising edge (non-1 -> 1) strictly after `time` for 1-bit signals.
  std::optional<uint64_t> next_rising_edge(SignalId sig, uint64_t time) const;

  // Next falling edge (non-0 -> 0) strictly after `time` for 1-bit signals.
  std::optional<uint64_t> next_falling_edge(SignalId sig, uint64_t time) const;

  // Previous rising / falling edges strictly before `time` for 1-bit signals.
  std::optional<uint64_t> prev_rising_edge(SignalId sig, uint64_t time) const;
  std::optional<uint64_t> prev_falling_edge(SignalId sig, uint64_t time) const;

  // Match hierarchical signal names against a glob pattern (* and ?).
  std::vector<SignalId> find_signals(std::string_view pattern) const;

  // Level-of-detail query returning at most `num_buckets` summaries for [t_start, t_end).
  std::vector<DecimatedBucket> decimated_view(
      SignalId sig,
      uint64_t t_start,
      uint64_t t_end,
      uint32_t num_buckets) const;

  // Simple glob matcher exposed for unit testing as well.
  static bool glob_match(std::string_view pattern, std::string_view text) noexcept;

private:
  const SignalStore& store_;
};

} // namespace wavescope
