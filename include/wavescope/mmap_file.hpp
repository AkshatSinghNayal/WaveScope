#pragma once

#include "wavescope/result.hpp"

#include <cstddef>
#include <string>
#include <string_view>

namespace wavescope {

// RAII wrapper for a read-only memory-mapped file (POSIX mmap).
class MMapFile {
public:
  MMapFile() = default;
  ~MMapFile();

  MMapFile(const MMapFile&) = delete;
  MMapFile& operator=(const MMapFile&) = delete;

  MMapFile(MMapFile&& other) noexcept;
  MMapFile& operator=(MMapFile&& other) noexcept;

  // Open and mmap the file at `path`. Empty files succeed with size() == 0.
  static Result<MMapFile> open(const std::string& path);

  const char* data() const noexcept { return data_; }
  size_t size() const noexcept { return size_; }
  bool empty() const noexcept { return size_ == 0; }

  std::string_view view() const noexcept {
    return data_ ? std::string_view(data_, size_) : std::string_view{};
  }

private:
  void close_mapping() noexcept;

  const char* data_ = nullptr;
  size_t size_ = 0;
  int fd_ = -1;
};

} // namespace wavescope
