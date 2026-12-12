#include "wavescope/signal_store.hpp"
#include "wavescope/mmap_file.hpp"

#include <algorithm>
#include <cstring>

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
    // Fast path: byte-aligned, straight memcpy
    size_t dst_byte = dst_count >> 2;
    size_t src_bytes = static_cast<size_t>((src_count + 3u) >> 2);
    std::memcpy(dst.data() + dst_byte, src.data(), src_bytes);
    dst_count += static_cast<size_t>(src_count);
    return;
  }

  // Unaligned tail: shift bits across byte boundaries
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

} // namespace

Result<SignalStore> SignalStore::from_file(const std::string& path) {
  auto mm = MMapFile::open(path);
  if (!mm.ok()) {
    return Result<SignalStore>::Err(mm.error());
  }
  return from_memory(mm.value().view());
}

Result<SignalStore> SignalStore::from_memory(std::string_view vcd_data) {
  auto hdr_res = VcdParser::parse_header(vcd_data);
  if (!hdr_res.ok()) {
    return Result<SignalStore>::Err(hdr_res.error());
  }
  VcdHeader hdr = std::move(hdr_res.value());
  std::string_view body = vcd_data.substr(hdr.body_offset);
  auto chunk_res = VcdParser::parse_body_chunk(hdr, body, 0, hdr.body_start_line);
  if (!chunk_res.ok()) {
    return Result<SignalStore>::Err(chunk_res.error());
  }

  std::vector<VcdChunk> chunks;
  chunks.push_back(std::move(chunk_res.value()));

  SignalStore store;
  store.build_from_chunks(std::move(hdr), std::move(chunks));
  return Result<SignalStore>::Ok(std::move(store));
}

void SignalStore::build_from_chunks(VcdHeader&& header, std::vector<VcdChunk>&& chunks) {
  timescale_ = std::move(header.timescale);
  names_ = std::move(header.names);
  codes_ = std::move(header.codes);
  scopes_ = std::move(header.scopes);
  vars_ = std::move(header.vars);

  name_index_.clear();
  name_index_.reserve(vars_.size());
  for (const auto& v : vars_) {
    // First declaration wins if duplicate hierarchical names somehow exist
    name_index_.emplace(names_.get(v.full_name_id), v.signal_id);
  }

  const size_t num_storages = header.storages.size();
  storages_.resize(num_storages);
  vector_pool_.clear();

  // Compute total vector pool size first so we do a single allocation
  size_t total_pool_bytes = 0;
  for (const auto& ch : chunks) {
    for (size_t s = 0; s < num_storages; ++s) {
      total_pool_bytes += ch.signals[s].vector_bytes.size();
    }
  }
  vector_pool_.reserve(total_pool_bytes);

  total_transitions_ = 0;
  has_time_bounds_ = false;
  min_time_ = 0;
  max_time_ = 0;

  for (size_t s = 0; s < num_storages; ++s) {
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
      for (const auto& ch : chunks) {
        const auto& sc = ch.signals[s];
        st.timestamps.insert(st.timestamps.end(), sc.timestamps.begin(), sc.timestamps.end());
        size_t base = vector_pool_.size();
        vector_pool_.insert(vector_pool_.end(), sc.vector_bytes.begin(), sc.vector_bytes.end());
        size_t count = sc.timestamps.size();
        for (size_t i = 0; i < count; ++i) {
          st.vec_offsets.push_back(base + i * st.bytes_per_vec);
        }
      }
    } else {
      st.real_values.reserve(total_n);
      for (const auto& ch : chunks) {
        const auto& sc = ch.signals[s];
        st.timestamps.insert(st.timestamps.end(), sc.timestamps.begin(), sc.timestamps.end());
        st.real_values.insert(st.real_values.end(), sc.real_values.begin(), sc.real_values.end());
      }
    }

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

    build_block_summaries(st);
  }

  // Also include timestamp markers from chunks in case a file has #time with no transitions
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
