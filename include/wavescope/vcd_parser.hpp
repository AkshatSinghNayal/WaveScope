#pragma once

#include "wavescope/result.hpp"
#include "wavescope/string_pool.hpp"
#include "wavescope/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace wavescope {

struct ScopeNode {
  ScopeId id = kInvalidId;
  ScopeId parent = kInvalidId;
  std::string name;
  std::string full_path;
};

struct VarDecl {
  SignalId signal_id = kInvalidId;
  StorageId storage_id = kInvalidId;
  ScopeId scope_id = kInvalidId;
  SignalKind kind = SignalKind::Scalar;
  uint32_t width = 1;
  uint32_t full_name_id = kInvalidId;
  uint32_t short_name_id = kInvalidId;
  uint32_t code_id = kInvalidId;
};

struct StorageMeta {
  SignalKind kind = SignalKind::Scalar;
  uint32_t width = 1;
  uint32_t bytes_per_vec = 0; // ceil(width / 4) for Vector, 0 otherwise
};

// Parsed VCD header metadata + O(1)/hash lookup from identifier code to StorageId.
struct VcdHeader {
  std::string timescale = "1ns";
  StringPool names;
  StringPool codes;
  std::vector<ScopeNode> scopes;
  std::vector<VarDecl> vars;
  std::vector<StorageMeta> storages;

  // Byte offset in the input buffer right after "$enddefinitions $end".
  size_t body_offset = 0;
  int body_start_line = 1;

  // Fast path for single-char VCD codes (printable ASCII 33..126)
  std::array<StorageId, 128> fast_1char_codes{};
  std::unordered_map<std::string_view, StorageId> code_map;

  VcdHeader() { fast_1char_codes.fill(kInvalidId); }

  StorageId lookup_code(std::string_view code) const noexcept {
    if (code.size() == 1) {
      unsigned char ch = static_cast<unsigned char>(code[0]);
      if (ch < 128) {
        return fast_1char_codes[ch];
      }
    }
    auto it = code_map.find(code);
    return (it != code_map.end()) ? it->second : kInvalidId;
  }
};

// Per-signal transition arrays produced by parsing a body chunk.
struct SignalChunk {
  std::vector<uint64_t> timestamps;
  std::vector<uint8_t> scalar_packed; // 2 bits/transition, 4 per byte
  uint64_t scalar_count = 0;
  std::vector<uint8_t> vector_bytes;  // bytes_per_vec per transition
  std::vector<double> real_values;
};

struct VcdChunk {
  std::vector<SignalChunk> signals;
  uint64_t total_transitions = 0;
  uint64_t min_timestamp = 0;
  uint64_t max_timestamp = 0;
  bool has_timestamps = false;
};

// Zero-copy VCD parser operating over a contiguous memory buffer (typically mmap'd).
class VcdParser {
public:
  static Result<VcdHeader> parse_header(std::string_view data);

  static Result<VcdChunk> parse_body_chunk(
      const VcdHeader& header,
      std::string_view chunk,
      uint64_t initial_time = 0,
      int start_line = 1);
};

} // namespace wavescope
