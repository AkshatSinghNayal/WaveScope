#pragma once

#include <string>
#include <utility>

namespace wavescope {

// Simple error with optional 1-based line number from the VCD file.
struct Error {
  int line = 0;
  std::string message;
};

// Lightweight expected-style Result<T> so we don't rely on exceptions in the core.
template <typename T>
class Result {
public:
  static Result Ok(T val) {
    return Result(std::move(val));
  }

  static Result Err(int line, std::string msg) {
    return Result(Error{line, std::move(msg)});
  }

  static Result Err(Error err) {
    return Result(std::move(err));
  }

  bool ok() const noexcept { return ok_; }
  explicit operator bool() const noexcept { return ok_; }

  const T& value() const & { return val_; }
  T& value() & { return val_; }
  T&& value() && { return std::move(val_); }

  const Error& error() const & { return err_; }

private:
  explicit Result(T v) : ok_(true), val_(std::move(v)) {}
  explicit Result(Error e) : ok_(false), err_(std::move(e)) {}

  bool ok_ = false;
  T val_{};
  Error err_{};
};

// Specialization for void functions that only report success/failure.
template <>
class Result<void> {
public:
  static Result Ok() { return Result(true, Error{}); }
  static Result Err(int line, std::string msg) {
    return Result(false, Error{line, std::move(msg)});
  }
  static Result Err(Error err) { return Result(false, std::move(err)); }

  bool ok() const noexcept { return ok_; }
  explicit operator bool() const noexcept { return ok_; }

  const Error& error() const & { return err_; }

private:
  Result(bool ok, Error e) : ok_(ok), err_(std::move(e)) {}

  bool ok_ = false;
  Error err_{};
};

} // namespace wavescope
