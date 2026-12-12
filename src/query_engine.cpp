#include "wavescope/query_engine.hpp"

#include <algorithm>
#include <limits>

namespace wavescope {
namespace {

uint64_t mul_div_u64(uint64_t a, uint64_t b, uint64_t den) noexcept {
#if defined(__SIZEOF_INT128__)
  __extension__ unsigned __int128 prod =
      static_cast<unsigned __int128>(a) * static_cast<unsigned __int128>(b);
  return static_cast<uint64_t>(prod / den);
#else
  // Fallback for 32-bit or non-int128 toolchains
  long double res = (static_cast<long double>(a) * static_cast<long double>(b)) /
                    static_cast<long double>(den);
  return static_cast<uint64_t>(res);
#endif
}

uint8_t value_state_mask(const SignalValue& v) noexcept {
  if (v.kind == SignalKind::Scalar) {
    return static_cast<uint8_t>(1u << static_cast<uint8_t>(v.scalar));
  }
  if (v.kind == SignalKind::Vector) {
    uint8_t m = 0;
    for (char c : v.vector_bits) {
      m |= static_cast<uint8_t>(1u << static_cast<uint8_t>(char_to_logic(c)));
    }
    return m;
  }
  return 0;
}

} // namespace

std::optional<SignalValue> QueryEngine::value_at(SignalId sig, uint64_t time) const {
  if (sig >= store_.signal_count()) return std::nullopt;
  StorageId sid = store_.vars()[sig].storage_id;
  const auto& ts = store_.storages()[sid].timestamps;
  if (ts.empty() || time < ts[0]) {
    return std::nullopt;
  }
  auto it = std::upper_bound(ts.begin(), ts.end(), time);
  size_t idx = static_cast<size_t>(it - ts.begin()) - 1;
  return store_.decode_value(sid, idx);
}

std::vector<Transition> QueryEngine::transitions_in_range(
    SignalId sig, uint64_t t1, uint64_t t2) const {
  std::vector<Transition> res;
  if (sig >= store_.signal_count() || t1 > t2) return res;

  StorageId sid = store_.vars()[sig].storage_id;
  const auto& ts = store_.storages()[sid].timestamps;
  if (ts.empty()) return res;

  auto it1 = std::lower_bound(ts.begin(), ts.end(), t1);
  auto it2 = std::upper_bound(ts.begin(), ts.end(), t2);
  size_t start = static_cast<size_t>(it1 - ts.begin());
  size_t end = static_cast<size_t>(it2 - ts.begin());

  res.reserve(end - start);
  for (size_t i = start; i < end; ++i) {
    res.push_back(Transition{ts[i], store_.decode_value(sid, i)});
  }
  return res;
}

std::optional<Transition> QueryEngine::next_transition(SignalId sig, uint64_t time) const {
  if (sig >= store_.signal_count()) return std::nullopt;
  StorageId sid = store_.vars()[sig].storage_id;
  const auto& ts = store_.storages()[sid].timestamps;

  auto it = std::upper_bound(ts.begin(), ts.end(), time);
  if (it == ts.end()) return std::nullopt;

  size_t idx = static_cast<size_t>(it - ts.begin());
  return Transition{ts[idx], store_.decode_value(sid, idx)};
}

std::optional<Transition> QueryEngine::prev_transition(SignalId sig, uint64_t time) const {
  if (sig >= store_.signal_count()) return std::nullopt;
  StorageId sid = store_.vars()[sig].storage_id;
  const auto& ts = store_.storages()[sid].timestamps;

  auto it = std::lower_bound(ts.begin(), ts.end(), time);
  if (it == ts.begin()) return std::nullopt;

  size_t idx = static_cast<size_t>(it - ts.begin()) - 1;
  return Transition{ts[idx], store_.decode_value(sid, idx)};
}

std::optional<uint64_t> QueryEngine::next_rising_edge(SignalId sig, uint64_t time) const {
  if (sig >= store_.signal_count()) return std::nullopt;
  StorageId sid = store_.vars()[sig].storage_id;
  const SignalStorage& st = store_.storages()[sid];
  if (st.kind != SignalKind::Scalar || st.timestamps.size() < 2) {
    return std::nullopt;
  }

  auto it = std::upper_bound(st.timestamps.begin(), st.timestamps.end(), time);
  size_t idx = static_cast<size_t>(it - st.timestamps.begin());
  if (idx == 0) idx = 1; // index 0 is initial value, not an edge

  for (size_t i = idx; i < st.timestamps.size(); ++i) {
    if (st.scalar_at(i - 1) != LogicState::One && st.scalar_at(i) == LogicState::One) {
      return st.timestamps[i];
    }
  }
  return std::nullopt;
}

std::optional<uint64_t> QueryEngine::next_falling_edge(SignalId sig, uint64_t time) const {
  if (sig >= store_.signal_count()) return std::nullopt;
  StorageId sid = store_.vars()[sig].storage_id;
  const SignalStorage& st = store_.storages()[sid];
  if (st.kind != SignalKind::Scalar || st.timestamps.size() < 2) {
    return std::nullopt;
  }

  auto it = std::upper_bound(st.timestamps.begin(), st.timestamps.end(), time);
  size_t idx = static_cast<size_t>(it - st.timestamps.begin());
  if (idx == 0) idx = 1;

  for (size_t i = idx; i < st.timestamps.size(); ++i) {
    if (st.scalar_at(i - 1) != LogicState::Zero && st.scalar_at(i) == LogicState::Zero) {
      return st.timestamps[i];
    }
  }
  return std::nullopt;
}

std::optional<uint64_t> QueryEngine::prev_rising_edge(SignalId sig, uint64_t time) const {
  if (sig >= store_.signal_count()) return std::nullopt;
  StorageId sid = store_.vars()[sig].storage_id;
  const SignalStorage& st = store_.storages()[sid];
  if (st.kind != SignalKind::Scalar || st.timestamps.size() < 2) {
    return std::nullopt;
  }

  auto it = std::lower_bound(st.timestamps.begin(), st.timestamps.end(), time);
  size_t idx = static_cast<size_t>(it - st.timestamps.begin());
  for (size_t i = idx; i > 1; --i) {
    size_t cur = i - 1;
    if (st.scalar_at(cur - 1) != LogicState::One && st.scalar_at(cur) == LogicState::One) {
      return st.timestamps[cur];
    }
  }
  return std::nullopt;
}

std::optional<uint64_t> QueryEngine::prev_falling_edge(SignalId sig, uint64_t time) const {
  if (sig >= store_.signal_count()) return std::nullopt;
  StorageId sid = store_.vars()[sig].storage_id;
  const SignalStorage& st = store_.storages()[sid];
  if (st.kind != SignalKind::Scalar || st.timestamps.size() < 2) {
    return std::nullopt;
  }

  auto it = std::lower_bound(st.timestamps.begin(), st.timestamps.end(), time);
  size_t idx = static_cast<size_t>(it - st.timestamps.begin());
  for (size_t i = idx; i > 1; --i) {
    size_t cur = i - 1;
    if (st.scalar_at(cur - 1) != LogicState::Zero && st.scalar_at(cur) == LogicState::Zero) {
      return st.timestamps[cur];
    }
  }
  return std::nullopt;
}

bool QueryEngine::glob_match(std::string_view pattern, std::string_view text) noexcept {
  size_t p = 0;
  size_t t = 0;
  size_t star_p = std::string_view::npos;
  size_t star_t = 0;

  while (t < text.size()) {
    if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
      ++p;
      ++t;
    } else if (p < pattern.size() && pattern[p] == '*') {
      star_p = p++;
      star_t = t;
    } else if (star_p != std::string_view::npos) {
      p = star_p + 1;
      t = ++star_t;
    } else {
      return false;
    }
  }

  while (p < pattern.size() && pattern[p] == '*') {
    ++p;
  }
  return p == pattern.size();
}

std::vector<SignalId> QueryEngine::find_signals(std::string_view pattern) const {
  std::vector<SignalId> matches;
  const size_t n = store_.signal_count();
  for (size_t i = 0; i < n; ++i) {
    SignalId id = static_cast<SignalId>(i);
    if (glob_match(pattern, store_.signal_name(id))) {
      matches.push_back(id);
    }
  }
  return matches;
}

std::vector<DecimatedBucket> QueryEngine::decimated_view(
    SignalId sig, uint64_t t_start, uint64_t t_end, uint32_t num_buckets) const {
  std::vector<DecimatedBucket> out;
  if (sig >= store_.signal_count() || num_buckets == 0 || t_start >= t_end) {
    return out;
  }

  StorageId sid = store_.vars()[sig].storage_id;
  const SignalStorage& st = store_.storages()[sid];
  const auto& ts = st.timestamps;

  out.resize(num_buckets);
  const uint64_t span = t_end - t_start;

  for (uint32_t b = 0; b < num_buckets; ++b) {
    uint64_t b0 = t_start + mul_div_u64(span, b, num_buckets);
    uint64_t b1 = t_start + mul_div_u64(span, b + 1, num_buckets);

    DecimatedBucket& bk = out[b];
    bk.t_start = b0;
    bk.t_end = b1;

    if (ts.empty()) {
      continue;
    }

    auto it_u0 = std::upper_bound(ts.begin(), ts.end(), b0);
    size_t u0 = static_cast<size_t>(it_u0 - ts.begin());
    if (u0 > 0) {
      bk.has_value = true;
      bk.first_value = store_.decode_value(sid, u0 - 1);
      bk.state_mask |= value_state_mask(bk.first_value);
      if (st.kind == SignalKind::Real) {
        bk.min_real = bk.first_value.real_val;
        bk.max_real = bk.first_value.real_val;
      }
    } else if (st.kind == SignalKind::Real) {
      bk.min_real = std::numeric_limits<double>::infinity();
      bk.max_real = -std::numeric_limits<double>::infinity();
    }

    if (b1 <= b0) {
      // Sub-unit zoom: bucket width collapsed to 0 integer time units
      bk.last_value = bk.first_value;
      continue;
    }

    auto it0 = std::lower_bound(ts.begin(), ts.end(), b0);
    auto it1 = std::lower_bound(it0, ts.end(), b1);
    size_t idx0 = static_cast<size_t>(it0 - ts.begin());
    size_t idx1 = static_cast<size_t>(it1 - ts.begin());

    bk.transition_count = static_cast<uint32_t>(idx1 - idx0);
    bk.is_dense = (bk.transition_count > 1);

    if (idx1 > 0) {
      bk.has_value = true;
      bk.last_value = store_.decode_value(sid, idx1 - 1);
    }

    if (idx0 == idx1) {
      continue;
    }

    // Summarize [idx0, idx1) using O(1) block summaries when the span is large
    constexpr size_t B = SignalStorage::kBlockSize;
    auto scan_range = [&](size_t s, size_t e) {
      for (size_t i = s; i < e; ++i) {
        if (st.kind == SignalKind::Scalar) {
          bk.state_mask |= static_cast<uint8_t>(1u << static_cast<uint8_t>(st.scalar_at(i)));
        } else if (st.kind == SignalKind::Vector) {
          uint64_t off = st.vec_offsets[i];
          for (uint32_t bit = 0; bit < st.width; ++bit) {
            uint8_t byte = store_.vector_pool()[off + (bit >> 2)];
            uint8_t lv = static_cast<uint8_t>((byte >> ((bit & 3u) * 2u)) & 0x03u);
            bk.state_mask |= static_cast<uint8_t>(1u << lv);
          }
        } else {
          double rv = st.real_values[i];
          if (rv < bk.min_real) bk.min_real = rv;
          if (rv > bk.max_real) bk.max_real = rv;
        }
      }
    };

    if (idx1 - idx0 <= B * 2) {
      scan_range(idx0, idx1);
    } else {
      size_t first_block = (idx0 + B - 1) / B;
      size_t last_block = idx1 / B;
      scan_range(idx0, first_block * B);
      for (size_t blk = first_block; blk < last_block; ++blk) {
        if (st.kind == SignalKind::Scalar) {
          bk.state_mask |= st.scalar_block_masks[blk];
        } else if (st.kind == SignalKind::Vector) {
          bk.state_mask |= st.vec_block_masks[blk];
        } else {
          if (st.real_block_min[blk] < bk.min_real) bk.min_real = st.real_block_min[blk];
          if (st.real_block_max[blk] > bk.max_real) bk.max_real = st.real_block_max[blk];
        }
      }
      scan_range(last_block * B, idx1);
    }
  }

  return out;
}

} // namespace wavescope
