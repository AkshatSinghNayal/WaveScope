#include "wavescope/signal_store.hpp"
#include "wavescope/mmap_file.hpp"
#include "wavescope/thread_pool.hpp"

#include <algorithm>
#include <cstring>
#include <future>

namespace wavescope {
namespace {

// Append `src_count` 2-bit packed states into `dst`, handling non-byte-aligned bit offsets.
void append_packed_scalars(std::vector<uint8_t>& dst, size_t& dst_count,
                           const std::vector<uint8_t>& src, uint64_t src_count) {
  if (src_count == 0) return;

  uint32_t bit_off = static_cast<uint32_t>(dst_count & 3u);
  size_t needed_bytes = static_cast<size_t>((dst_count + src_count + 3u) >> 2);
  if (dst.size() < needed_bytes) {
    dst.resize(needed_bytes, 0);
  }

  if (bit_off == 0) {
    size_t dst_byte = dst_count >> 2;
    size_t src_bytes = static_cast<size_t>((src_count + 3u) >> 2);
    std::memcpy(dst.data() + dst_byte, src.data(), src_bytes);
    dst_count += static_cast<size_t>(src_count);
    return;
  }

  uint32_t shift_lo = bit_off * 2u;
  uint32_t shift_hi = 8u - shift_lo;
  size_t dst_byte = dst_count >> 2;
  size_t full_src_bytes = static_cast<size_t>(src_count >> 2);

  for (size_t i = 0; i < full_src_bytes; ++i) {
    uint8_t b = src[i];
    dst[dst_byte + i] |= static_cast<uint8_t>(b << shift_lo);
    dst[dst_byte + i + 1] |= static_cast<uint8_t>(b >> shift_hi);
  }

  uint64_t rem = src_count & 3u;
  for (uint64_t r = 0; r < rem; ++r) {
    uint64_t sidx = (full_src_bytes << 2) + r;
    uint8_t st = static_cast<uint8_t>((src[sidx >> 2] >> ((sidx & 3u) * 2u)) & 0x03u);
    uint64_t didx = dst_count + (full_src_bytes << 2) + r;
    dst[didx >> 2] |= static_cast<uint8_t>(st << ((didx & 3u) * 2u));
  }

  dst_count += static_cast<size_t>(src_count);
}

inline uint8_t state_to_mask(LogicState st) noexcept {
  return static_cast<uint8_t>(1u << static_cast<uint8_t>(st));
}

inline bool is_ws_char(char c) noexcept {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// Find next "#<digits><ws|EOF>" starting at a line boundary at or after `from`.
size_t find_next_timestamp_boundary(std::string_view body, size_t from) noexcept {
  const size_t n = body.size();
  size_t i = from;
  while (i < n) {
    if (body[i] == '#' && (i == 0 || body[i - 1] == '\n')) {
      size_t j = i + 1;
      if (j < n && body[j] >= '0' && body[j] <= '9') {
        while (j < n && body[j] >= '0' && body[j] <= '9') {
          ++j;
        }
        if (j == n || is_ws_char(body[j])) {
          return i;
        }
      }
    }
    ++i;
  }
  return n;
}

int count_newlines(std::string_view s) noexcept {
  int cnt = 0;
  for (char c : s) {
    if (c == '\n') ++cnt;
  }
  return cnt;
}

std::vector<size_t> compute_chunk_offsets(std::string_view body, unsigned int threads) {
  std::vector<size_t> offsets;
  offsets.push_back(0);
  if (threads <= 1 || body.size() < 64 * 1024) {
    offsets.push_back(body.size());
    return offsets;
  }

  for (unsigned int t = 1; t < threads; ++t) {
    size_t target = (body.size() * t) / threads;
    if (target <= offsets.back()) continue;
    size_t split = find_next_timestamp_boundary(body, target);
    if (split > offsets.back() && split < body.size()) {
      offsets.push_back(split);
    }
  }
  offsets.push_back(body.size());
  return offsets;
}

} // namespace

Result<SignalStore> SignalStore::from_file(const std::string& path, unsigned int threads) {
  auto mm = MMapFile::open(path);
  if (!mm.ok()) {
    return Result<SignalStore>::Err(mm.error());
  }
  return from_memory(mm.value().view(), threads);
}

Result<SignalStore> SignalStore::from_memory(std::string_view vcd_data, unsigned int threads) {
  auto hdr_res = VcdParser::parse_header(vcd_data);
  if (!hdr_res.ok()) {
    return Result<SignalStore>::Err(hdr_res.error());
  }
  VcdHeader hdr = std::move(hdr_res.value());
  std::string_view body = vcd_data.substr(hdr.body_offset);

  unsigned int nthreads = std::max(1u, threads);
  std::vector<size_t> offsets = compute_chunk_offsets(body, nthreads);
  const size_t num_chunks = offsets.size() - 1;

  std::vector<VcdChunk> chunks;
  if (num_chunks <= 1) {
    auto chunk_res = VcdParser::parse_body_chunk(hdr, body, 0, hdr.body_start_line);
    if (!chunk_res.ok()) {
      return Result<SignalStore>::Err(chunk_res.error());
    }
    chunks.push_back(std::move(chunk_res.value()));
  } else {
    ThreadPool pool(std::min<size_t>(nthreads, num_chunks));
    std::vector<std::future<Result<VcdChunk>>> futs;
    futs.reserve(num_chunks);

    for (size_t c = 0; c < num_chunks; ++c) {
      std::string_view slice = body.substr(offsets[c], offsets[c + 1] - offsets[c]);
      futs.push_back(pool.enqueue([&hdr, slice]() {
        return VcdParser::parse_body_chunk(hdr, slice, 0, 1);
      }));
    }

    chunks.resize(num_chunks);
    for (size_t c = 0; c < num_chunks; ++c) {
      auto res = futs[c].get();
      if (!res.ok()) {
        int abs_line = hdr.body_start_line +
                       count_newlines(body.substr(0, offsets[c])) +
                       (res.error().line - 1);
        return Result<SignalStore>::Err(abs_line, res.error().message);
      }
      chunks[c] = std::move(res.value());
    }

    // Check cross-chunk timestamp monotonicity deterministically
    bool seen_ts = false;
    uint64_t prev_max = 0;
    for (size_t c = 0; c < num_chunks; ++c) {
      if (chunks[c].has_timestamps) {
        if (seen_ts && chunks[c].min_timestamp < prev_max) {
          int abs_line = hdr.body_start_line + count_newlines(body.substr(0, offsets[c]));
          return Result<SignalStore>::Err(abs_line,
              "non-monotonic timestamp #" + std::to_string(chunks[c].min_timestamp) +
              " across chunk boundary (previous was #" + std::to_string(prev_max) + ")");
        }
        prev_max = chunks[c].max_timestamp;
        seen_ts = true;
      }
    }
  }

  SignalStore store;
  store.build_from_chunks(std::move(hdr), std::move(chunks), nthreads);
  return Result<SignalStore>::Ok(std::move(store));
}

void SignalStore::build_from_chunks(VcdHeader&& header, std::vector<VcdChunk>&& chunks,
                                    unsigned int threads) {
  timescale_ = std::move(header.timescale);
  names_ = std::move(header.names);
  codes_ = std::move(header.codes);
  scopes_ = std::move(header.scopes);
  vars_ = std::move(header.vars);

  name_index_.clear();
  name_index_.reserve(vars_.size());
  for (const auto& v : vars_) {
    name_index_.emplace(names_.get(v.full_name_id), v.signal_id);
  }

  const size_t num_storages = header.storages.size();
  storages_.resize(num_storages);
  vector_pool_.clear();

  // Compute disjoint vector_pool_ slices per StorageId so parallel merge needs no locks
  std::vector<size_t> vec_pool_base(num_storages, 0);
  size_t total_pool_bytes = 0;
  for (size_t s = 0; s < num_storages; ++s) {
    vec_pool_base[s] = total_pool_bytes;
    for (const auto& ch : chunks) {
      total_pool_bytes += ch.signals[s].vector_bytes.size();
    }
  }
  vector_pool_.resize(total_pool_bytes);

  auto merge_one = [&](size_t s) {
    SignalStorage& st = storages_[s];
    st.kind = header.storages[s].kind;
    st.width = header.storages[s].width;
    st.bytes_per_vec = header.storages[s].bytes_per_vec;

    size_t total_n = 0;
    for (const auto& ch : chunks) {
      total_n += ch.signals[s].timestamps.size();
    }
    st.timestamps.reserve(total_n);

    if (st.kind == SignalKind::Scalar) {
      st.scalar_packed.reserve((total_n + 3u) >> 2);
      size_t packed_count = 0;
      for (const auto& ch : chunks) {
        const auto& sc = ch.signals[s];
        st.timestamps.insert(st.timestamps.end(), sc.timestamps.begin(), sc.timestamps.end());
        append_packed_scalars(st.scalar_packed, packed_count, sc.scalar_packed, sc.scalar_count);
      }
    } else if (st.kind == SignalKind::Vector) {
      st.vec_offsets.reserve(total_n);
      size_t pool_cursor = vec_pool_base[s];
      for (const auto& ch : chunks) {
        const auto& sc = ch.signals[s];
        st.timestamps.insert(st.timestamps.end(), sc.timestamps.begin(), sc.timestamps.end());
        if (!sc.vector_bytes.empty()) {
          std::memcpy(vector_pool_.data() + pool_cursor,
                      sc.vector_bytes.data(),
                      sc.vector_bytes.size());
        }
        size_t count = sc.timestamps.size();
        for (size_t i = 0; i < count; ++i) {
          st.vec_offsets.push_back(pool_cursor + i * st.bytes_per_vec);
        }
        pool_cursor += sc.vector_bytes.size();
      }
    } else {
      st.real_values.reserve(total_n);
      for (const auto& ch : chunks) {
        const auto& sc = ch.signals[s];
        st.timestamps.insert(st.timestamps.end(), sc.timestamps.begin(), sc.timestamps.end());
        st.real_values.insert(st.real_values.end(), sc.real_values.begin(), sc.real_values.end());
      }
    }

    build_block_summaries(st);
  };

  if (threads > 1 && num_storages >= 4) {
    size_t workers = std::min<size_t>(threads, num_storages);
    ThreadPool pool(workers);
    std::vector<std::future<void>> futs;
    futs.reserve(workers);
    for (size_t w = 0; w < workers; ++w) {
      futs.push_back(pool.enqueue([&, w, workers]() {
        for (size_t s = w; s < num_storages; s += workers) {
          merge_one(s);
        }
      }));
    }
    for (auto& f : futs) {
      f.get();
    }
  } else {
    for (size_t s = 0; s < num_storages; ++s) {
      merge_one(s);
    }
  }

  total_transitions_ = 0;
  has_time_bounds_ = false;
  min_time_ = 0;
  max_time_ = 0;

  for (const auto& st : storages_) {
    total_transitions_ += st.timestamps.size();
    if (!st.timestamps.empty()) {
      if (!has_time_bounds_) {
        min_time_ = st.timestamps.front();
        max_time_ = st.timestamps.back();
        has_time_bounds_ = true;
      } else {
        min_time_ = std::min(min_time_, st.timestamps.front());
        max_time_ = std::max(max_time_, st.timestamps.back());
      }
    }
  }

  for (const auto& ch : chunks) {
    if (ch.has_timestamps) {
      if (!has_time_bounds_) {
        min_time_ = ch.min_timestamp;
        max_time_ = ch.max_timestamp;
        has_time_bounds_ = true;
      } else {
        min_time_ = std::min(min_time_, ch.min_timestamp);
        max_time_ = std::max(max_time_, ch.max_timestamp);
      }
    }
  }
}

void SignalStore::build_block_summaries(SignalStorage& st) {
  const size_t n = st.timestamps.size();
  if (n == 0) return;

  const size_t num_blocks = (n + SignalStorage::kBlockSize - 1) / SignalStorage::kBlockSize;
  if (st.kind == SignalKind::Scalar) {
    st.scalar_block_masks.assign(num_blocks, 0);
    for (size_t b = 0; b < num_blocks; ++b) {
      size_t start = b * SignalStorage::kBlockSize;
      size_t end = std::min(n, start + SignalStorage::kBlockSize);
      uint8_t mask = 0;
      for (size_t i = start; i < end; ++i) {
        mask |= state_to_mask(st.scalar_at(i));
      }
      st.scalar_block_masks[b] = mask;
    }
  } else if (st.kind == SignalKind::Vector) {
    st.vec_block_masks.assign(num_blocks, 0);
    for (size_t b = 0; b < num_blocks; ++b) {
      size_t start = b * SignalStorage::kBlockSize;
      size_t end = std::min(n, start + SignalStorage::kBlockSize);
      uint8_t mask = 0;
      for (size_t i = start; i < end; ++i) {
        uint64_t off = st.vec_offsets[i];
        for (uint32_t bit = 0; bit < st.width; ++bit) {
          uint8_t byte = vector_pool_[off + (bit >> 2)];
          uint8_t s = static_cast<uint8_t>((byte >> ((bit & 3u) * 2u)) & 0x03u);
          mask |= static_cast<uint8_t>(1u << s);
        }
      }
      st.vec_block_masks[b] = mask;
    }
  } else {
    st.real_block_min.resize(num_blocks);
    st.real_block_max.resize(num_blocks);
    for (size_t b = 0; b < num_blocks; ++b) {
      size_t start = b * SignalStorage::kBlockSize;
      size_t end = std::min(n, start + SignalStorage::kBlockSize);
      double mn = st.real_values[start];
      double mx = st.real_values[start];
      for (size_t i = start + 1; i < end; ++i) {
        double v = st.real_values[i];
        if (v < mn) mn = v;
        if (v > mx) mx = v;
      }
      st.real_block_min[b] = mn;
      st.real_block_max[b] = mx;
    }
  }
}

SignalId SignalStore::find_signal(std::string_view full_name) const noexcept {
  auto it = name_index_.find(full_name);
  return (it != name_index_.end()) ? it->second : kInvalidId;
}

SignalInfo SignalStore::signal_info(SignalId id) const {
  if (id >= vars_.size()) {
    return SignalInfo{};
  }
  const VarDecl& v = vars_[id];
  SignalInfo info;
  info.id = v.signal_id;
  info.storage_id = v.storage_id;
  info.scope_id = v.scope_id;
  info.kind = v.kind;
  info.width = v.width;
  info.full_name = std::string(names_.get(v.full_name_id));
  info.short_name = std::string(names_.get(v.short_name_id));
  info.vcd_code = std::string(codes_.get(v.code_id));
  return info;
}

std::string_view SignalStore::signal_name(SignalId id) const noexcept {
  if (id >= vars_.size()) return {};
  return names_.get(vars_[id].full_name_id);
}

std::string_view SignalStore::signal_short_name(SignalId id) const noexcept {
  if (id >= vars_.size()) return {};
  return names_.get(vars_[id].short_name_id);
}

std::string_view SignalStore::signal_code(SignalId id) const noexcept {
  if (id >= vars_.size()) return {};
  return codes_.get(vars_[id].code_id);
}

SignalValue SignalStore::decode_value(StorageId st_id, size_t idx) const {
  const SignalStorage& st = storages_[st_id];
  SignalValue val;
  val.kind = st.kind;
  val.width = st.width;

  if (st.kind == SignalKind::Scalar) {
    val.scalar = st.scalar_at(idx);
  } else if (st.kind == SignalKind::Vector) {
    val.vector_bits.resize(st.width);
    uint64_t off = st.vec_offsets[idx];
    for (uint32_t b = 0; b < st.width; ++b) {
      uint8_t byte = vector_pool_[off + (b >> 2)];
      LogicState ls = static_cast<LogicState>((byte >> ((b & 3u) * 2u)) & 0x03u);
      val.vector_bits[b] = logic_to_char(ls);
    }
  } else {
    val.real_val = st.real_values[idx];
  }
  return val;
}

MemoryStats SignalStore::memory_stats() const noexcept {
  MemoryStats m;
  m.values_bytes += vector_pool_.size();
  m.metadata_bytes += names_.bytes_used() + codes_.bytes_used();
  m.metadata_bytes += vars_.size() * sizeof(VarDecl);
  m.metadata_bytes += scopes_.size() * sizeof(ScopeNode);

  for (const auto& st : storages_) {
    m.timestamps_bytes += st.timestamps.size() * sizeof(uint64_t);
    m.values_bytes += st.scalar_packed.size();
    m.values_bytes += st.vec_offsets.size() * sizeof(uint64_t);
    m.values_bytes += st.real_values.size() * sizeof(double);

    m.summary_bytes += st.scalar_block_masks.size();
    m.summary_bytes += st.vec_block_masks.size();
    m.summary_bytes += (st.real_block_min.size() + st.real_block_max.size()) * sizeof(double);
  }

  m.total_bytes = m.timestamps_bytes + m.values_bytes + m.summary_bytes + m.metadata_bytes;
  if (total_transitions_ > 0) {
    m.bytes_per_transition =
        static_cast<double>(m.total_bytes) / static_cast<double>(total_transitions_);
  }
  return m;
}

} // namespace wavescope
