#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace wavescope {

// Chunked string interning pool. Stored string_views remain valid for the pool's lifetime
// because blocks are never reallocated.
class StringPool {
public:
  StringPool() = default;

  uint32_t intern(std::string_view str);
  uint32_t find(std::string_view str) const;
  std::string_view get(uint32_t id) const;

  size_t count() const noexcept { return views_.size(); }
  size_t bytes_used() const noexcept { return total_bytes_; }

private:
  struct Block {
    std::unique_ptr<char[]> buf;
    size_t capacity = 0;
    size_t used = 0;
  };

  std::string_view alloc_copy(std::string_view str);

  static constexpr size_t kDefaultBlockSize = 64 * 1024;
  std::vector<Block> blocks_;
  std::vector<std::string_view> views_;
  std::unordered_map<std::string_view, uint32_t> index_;
  size_t total_bytes_ = 0;
};

} // namespace wavescope
