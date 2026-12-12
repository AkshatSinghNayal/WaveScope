#include "wavescope/string_pool.hpp"

#include <algorithm>
#include <cstring>

namespace wavescope {

std::string_view StringPool::alloc_copy(std::string_view str) {
  const size_t len = str.size();
  if (len == 0) {
    return std::string_view("", 0);
  }

  // Need a new block if empty or current block can't fit `len`.
  if (blocks_.empty() || (blocks_.back().capacity - blocks_.back().used) < len) {
    size_t cap = std::max(kDefaultBlockSize, len);
    Block b;
    b.buf = std::make_unique<char[]>(cap);
    b.capacity = cap;
    b.used = 0;
    blocks_.push_back(std::move(b));
  }

  Block& cur = blocks_.back();
  char* dst = cur.buf.get() + cur.used;
  std::memcpy(dst, str.data(), len);
  cur.used += len;
  total_bytes_ += len;
  return std::string_view(dst, len);
}

uint32_t StringPool::intern(std::string_view str) {
  auto it = index_.find(str);
  if (it != index_.end()) {
    return it->second;
  }

  std::string_view stable = alloc_copy(str);
  uint32_t id = static_cast<uint32_t>(views_.size());
  views_.push_back(stable);
  index_.emplace(stable, id);
  return id;
}

uint32_t StringPool::find(std::string_view str) const {
  auto it = index_.find(str);
  if (it == index_.end()) {
    return 0xFFFFFFFFu;
  }
  return it->second;
}

std::string_view StringPool::get(uint32_t id) const {
  if (id >= views_.size()) {
    return {};
  }
  return views_[id];
}

} // namespace wavescope
