#pragma once

#include <cstdint>
#include <string>

namespace wavescope {

using SignalId = uint32_t;
using StorageId = uint32_t;
using ScopeId = uint32_t;

constexpr uint32_t kInvalidId = 0xFFFFFFFFu;

// 4-state IEEE 1364 logic values packed into 2 bits.
enum class LogicState : uint8_t {
  Zero = 0,
  One = 1,
  X = 2,
  Z = 3,
};

inline char logic_to_char(LogicState s) noexcept {
  switch (s) {
    case LogicState::Zero: return '0';
    case LogicState::One:  return '1';
    case LogicState::X:    return 'x';
    case LogicState::Z:    return 'z';
  }
  return 'x';
}

inline LogicState char_to_logic(char c, bool* valid = nullptr) noexcept {
  switch (c) {
    case '0': if (valid) *valid = true; return LogicState::Zero;
    case '1': if (valid) *valid = true; return LogicState::One;
    case 'x':
    case 'X': if (valid) *valid = true; return LogicState::X;
    case 'z':
    case 'Z': if (valid) *valid = true; return LogicState::Z;
    default:  if (valid) *valid = false; return LogicState::X;
  }
}

enum class SignalKind : uint8_t {
  Scalar = 0,
  Vector = 1,
  Real = 2,
};

// Decoded signal value returned by queries.
struct SignalValue {
  SignalKind kind = SignalKind::Scalar;
  uint32_t width = 1;
  LogicState scalar = LogicState::X;
  std::string vector_bits; // MSB-first string of '0','1','x','z' (empty for Scalar/Real)
  double real_val = 0.0;

  // Format for CLI/debug printing.
  std::string to_string() const;

  // Format vector as hex if all 4-state bits are 0/1, else binary with 'b' prefix.
  std::string to_hex_or_bin() const;

  bool operator==(const SignalValue& other) const noexcept {
    if (kind != other.kind || width != other.width) return false;
    switch (kind) {
      case SignalKind::Scalar: return scalar == other.scalar;
      case SignalKind::Vector: return vector_bits == other.vector_bits;
      case SignalKind::Real:   return real_val == other.real_val;
    }
    return false;
  }

  bool operator!=(const SignalValue& other) const noexcept {
    return !(*this == other);
  }
};

struct Transition {
  uint64_t time = 0;
  SignalValue value;

  bool operator==(const Transition& o) const noexcept {
    return time == o.time && value == o.value;
  }
};

// Summary for one horizontal pixel bucket in decimated_view().
struct DecimatedBucket {
  uint64_t t_start = 0;
  uint64_t t_end = 0;
  uint32_t transition_count = 0;
  bool has_value = false;       // false only if entire bucket is before first transition
  bool is_dense = false;        // true when >1 transition falls inside [t_start, t_end)
  uint8_t state_mask = 0;       // bit0=0, bit1=1, bit2=x, bit3=z seen inside bucket
  SignalValue first_value;      // value active at t_start
  SignalValue last_value;       // value active at the end of the bucket
  double min_real = 0.0;
  double max_real = 0.0;
};

struct SignalInfo {
  SignalId id = kInvalidId;
  StorageId storage_id = kInvalidId;
  ScopeId scope_id = kInvalidId;
  SignalKind kind = SignalKind::Scalar;
  uint32_t width = 1;
  std::string full_name;
  std::string short_name;
  std::string vcd_code;
};

} // namespace wavescope
