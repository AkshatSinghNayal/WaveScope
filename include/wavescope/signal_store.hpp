#pragma once

#include "wavescope/result.hpp"
#include "wavescope/string_pool.hpp"
#include "wavescope/types.hpp"
#include "wavescope/vcd_parser.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace wavescope {

// Struct-of-arrays storage for one unique signal (identified by StorageId).
// Multiple hierarchical $var aliases with the same VCD id share one SignalStorage.
struct SignalStorage {
  static constexpr size_t kBlockSize = 256;

  SignalKind kind = SignalKind::Scalar;
  uint32_t width = 1;
  uint32_t bytes_per_vec = 0;

  // Sorted timestamps (8 bytes/transition)
  std::vector<uint64_t> timestamps;

  // Scalar: 2 bits per transition (0.25 bytes/transition)
  std::vector<uint8_t> scalar_packed;
  // Precomputed 4-state bitmask per 256 scalar transitions for O(1) LOD range summary
  std::vector<uint8_t> scalar_block_masks;

  // Vector: 8-byte offsets into SignalStore::vector_pool_ + packed 2-bit/bit bytes
  std::vector<uint64_t> vec_offsets;
  std::vector<uint8_t> vec_block_masks;

  // Real: 8 bytes/transition + min/max per 256-transition block
  std::vector<double> real_values;
  std::vector<double> real_block_min;
  std::vector<double> real_block_max;

  size_t size() const noexcept { return timestamps.size(); }

  LogicState scalar_at(size_t idx) const noexcept {
    uint8_t byte = scalar_packed[idx >> 2];
    uint8_t shift = static_cast<uint8_t>((idx & 3u) * 2u);
    return static_cast<LogicState>((byte >> shift) & 0x03u);
  }
};

struct MemoryStats {
  size_t timestamps_bytes = 0;
  size_t values_bytes = 0;
  size_t summary_bytes = 0;
  size_t metadata_bytes = 0;
  size_t total_bytes = 0;
  double bytes_per_transition = 0.0;
};

// Owns all parsed waveform data in compact struct-of-arrays layout.
class SignalStore {
public:
  SignalStore() = default;

  static Result<SignalStore> from_file(const std::string& path, unsigned int threads = 1);
  static Result<SignalStore> from_memory(std::string_view vcd_data, unsigned int threads = 1);

  // Merge parsed header and ordered body chunks into this store.
  void build_from_chunks(VcdHeader&& header, std::vector<VcdChunk>&& chunks,
                         unsigned int threads = 1);

  const std::string& timescale() const noexcept { return timescale_; }
  const std::vector<ScopeNode>& scopes() const noexcept { return scopes_; }
  const std::vector<VarDecl>& vars() const noexcept { return vars_; }
  const std::vector<SignalStorage>& storages() const noexcept { return storages_; }
  const std::vector<uint8_t>& vector_pool() const noexcept { return vector_pool_; }

  size_t signal_count() const noexcept { return vars_.size(); }
  size_t unique_storage_count() const noexcept { return storages_.size(); }
  uint64_t total_transitions() const noexcept { return total_transitions_; }
  uint64_t min_time() const noexcept { return min_time_; }
  uint64_t max_time() const noexcept { return max_time_; }
  bool has_time_bounds() const noexcept { return has_time_bounds_; }

  SignalId find_signal(std::string_view full_name) const noexcept;
  SignalInfo signal_info(SignalId id) const;
  std::string_view signal_name(SignalId id) const noexcept;
  std::string_view signal_short_name(SignalId id) const noexcept;
  std::string_view signal_code(SignalId id) const noexcept;

  // Decode transition at index `idx` inside storage `st_id`.
  SignalValue decode_value(StorageId st_id, size_t idx) const;

  MemoryStats memory_stats() const noexcept;

private:
  void build_block_summaries(SignalStorage& st);

  std::string timescale_ = "1ns";
  StringPool names_;
  StringPool codes_;
  std::vector<ScopeNode> scopes_;
  std::vector<VarDecl> vars_;
  std::unordered_map<std::string_view, SignalId> name_index_;

  std::vector<SignalStorage> storages_;
  std::vector<uint8_t> vector_pool_;

  uint64_t total_transitions_ = 0;
  uint64_t min_time_ = 0;
  uint64_t max_time_ = 0;
  bool has_time_bounds_ = false;
};

} // namespace wavescope
