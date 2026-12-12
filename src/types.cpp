#include "wavescope/types.hpp"

#include <cstdio>
#include <sstream>

namespace wavescope {

std::string SignalValue::to_string() const {
  switch (kind) {
    case SignalKind::Scalar:
      return std::string(1, logic_to_char(scalar));
    case SignalKind::Vector:
      return "b" + vector_bits;
    case SignalKind::Real: {
      char buf[64];
      std::snprintf(buf, sizeof(buf), "%.6g", real_val);
      return std::string(buf);
    }
  }
  return "?";
}

std::string SignalValue::to_hex_or_bin() const {
  if (kind == SignalKind::Scalar) {
    return std::string(1, logic_to_char(scalar));
  }
  if (kind == SignalKind::Real) {
    return to_string();
  }

  // If all bits are 0/1 we can display compact hex, otherwise fall back to binary
  for (char c : vector_bits) {
    if (c != '0' && c != '1') {
      return "b" + vector_bits;
    }
  }
  if (vector_bits.empty()) {
    return "0x0";
  }

  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string hex = "0x";
  size_t n = vector_bits.size();
  size_t rem = n % 4;
  size_t idx = 0;

  if (rem != 0) {
    uint32_t nibble = 0;
    for (size_t i = 0; i < rem; ++i) {
      nibble = (nibble << 1) | static_cast<uint32_t>(vector_bits[idx++] - '0');
    }
    hex.push_back(kHex[nibble]);
  }
  while (idx < n) {
    uint32_t nibble = 0;
    for (int i = 0; i < 4; ++i) {
      nibble = (nibble << 1) | static_cast<uint32_t>(vector_bits[idx++] - '0');
    }
    hex.push_back(kHex[nibble]);
  }
  return hex;
}

} // namespace wavescope
