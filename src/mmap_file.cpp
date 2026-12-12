#include "wavescope/mmap_file.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace wavescope {

MMapFile::~MMapFile() {
  close_mapping();
}

MMapFile::MMapFile(MMapFile&& other) noexcept
    : data_(other.data_), size_(other.size_), fd_(other.fd_) {
  other.data_ = nullptr;
  other.size_ = 0;
  other.fd_ = -1;
}

MMapFile& MMapFile::operator=(MMapFile&& other) noexcept {
  if (this != &other) {
    close_mapping();
    data_ = other.data_;
    size_ = other.size_;
    fd_ = other.fd_;
    other.data_ = nullptr;
    other.size_ = 0;
    other.fd_ = -1;
  }
  return *this;
}

void MMapFile::close_mapping() noexcept {
  if (data_ != nullptr && size_ > 0) {
    ::munmap(const_cast<char*>(data_), size_);
  }
  if (fd_ >= 0) {
    ::close(fd_);
  }
  data_ = nullptr;
  size_ = 0;
  fd_ = -1;
}

Result<MMapFile> MMapFile::open(const std::string& path) {
  int fd = ::open(path.c_str(), O_RDONLY);
  if (fd < 0) {
    return Result<MMapFile>::Err(0, "failed to open '" + path + "': " + std::strerror(errno));
  }

  struct stat st {};
  if (::fstat(fd, &st) != 0) {
    int err = errno;
    ::close(fd);
    return Result<MMapFile>::Err(0, "fstat failed on '" + path + "': " + std::strerror(err));
  }

  if (!S_ISREG(st.st_mode)) {
    ::close(fd);
    return Result<MMapFile>::Err(0, "'" + path + "' is not a regular file");
  }

  MMapFile file;
  file.fd_ = fd;
  file.size_ = static_cast<size_t>(st.st_size);

  // mmap(..., length=0) fails with EINVAL on Linux, so leave data_ = nullptr for empty files.
  if (file.size_ == 0) {
    return Result<MMapFile>::Ok(std::move(file));
  }

  void* mapped = ::mmap(nullptr, file.size_, PROT_READ, MAP_PRIVATE, fd, 0);
  if (mapped == MAP_FAILED) {
    int err = errno;
    ::close(fd);
    file.fd_ = -1;
    file.size_ = 0;
    return Result<MMapFile>::Err(0, "mmap failed on '" + path + "': " + std::strerror(err));
  }

  // Hint sequential access to the kernel page cache for large VCDs.
#ifdef MADV_SEQUENTIAL
  ::madvise(mapped, file.size_, MADV_SEQUENTIAL);
#endif

  file.data_ = static_cast<const char*>(mapped);
  return Result<MMapFile>::Ok(std::move(file));
}

} // namespace wavescope
