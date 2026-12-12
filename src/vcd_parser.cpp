#include "wavescope/vcd_parser.hpp"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace wavescope {
namespace {

inline bool is_ws(char c) noexcept {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline void skip_ws(const char*& cur, const char* end, int& line) noexcept {
  while (cur < end && is_ws(*cur)) {
    if (*cur == '\n') {
      ++line;
    }
    ++cur;
  }
}

inline std::string_view next_token(const char*& cur, const char* end, int& line) noexcept {
  skip_ws(cur, end, line);
  const char* start = cur;
  while (cur < end && !is_ws(*cur)) {
    ++cur;
  }
  return std::string_view(start, static_cast<size_t>(cur - start));
}

bool parse_u64(std::string_view tok, uint64_t& out) noexcept {
  if (tok.empty()) return false;
  uint64_t val = 0;
  for (char c : tok) {
    if (c < '0' || c > '9') return false;
    uint64_t d = static_cast<uint64_t>(c - '0');
    if (val > (std::numeric_limits<uint64_t>::max() - d) / 10) {
      return false;
    }
    val = val * 10 + d;
  }
  out = val;
  return true;
}

bool parse_double_tok(std::string_view tok, double& out) noexcept {
  if (tok.empty() || tok.size() >= 128) return false;
  char buf[128];
  std::memcpy(buf, tok.data(), tok.size());
  buf[tok.size()] = '\0';

  errno = 0;
  char* endptr = nullptr;
  double v = std::strtod(buf, &endptr);
  if (endptr != buf + tok.size() || errno == ERANGE) {
    // Allow subnormal underflow to 0.0, reject overflow to HUGE_VAL
    if (errno == ERANGE && (v == HUGE_VAL || v == -HUGE_VAL)) {
      return false;
    }
    if (endptr != buf + tok.size()) {
      return false;
    }
  }
  out = v;
  return true;
}

Result<void> skip_until_end(const char*& cur, const char* end, int& line, int start_line,
                            std::string_view section_name) {
  while (true) {
    std::string_view tok = next_token(cur, end, line);
    if (tok.empty()) {
      return Result<void>::Err(start_line,
          "unterminated $" + std::string(section_name) + " section (missing $end)");
    }
    if (tok == "$end") {
      return Result<void>::Ok();
    }
  }
}

inline void push_scalar_state(SignalChunk& sc, LogicState st) {
  uint64_t idx = sc.scalar_count++;
  size_t byte_idx = static_cast<size_t>(idx >> 2);
  uint8_t shift = static_cast<uint8_t>((idx & 3u) * 2u);
  if (byte_idx >= sc.scalar_packed.size()) {
    sc.scalar_packed.push_back(0);
  }
  sc.scalar_packed[byte_idx] |= static_cast<uint8_t>((static_cast<uint8_t>(st) & 0x03u) << shift);
}

bool pack_vector_bits(std::string_view bits, uint32_t width, uint32_t bytes_per_vec,
                      std::vector<uint8_t>& out_bytes) {
  if (bits.empty()) return false;

  // Validate all characters first
  for (char c : bits) {
    bool ok = false;
    (void)char_to_logic(c, &ok);
    if (!ok) return false;
  }

  // IEEE 1364 left-extension rule: pad with 0 for 0/1, x for x, z for z
  LogicState pad_state = LogicState::Zero;
  LogicState msb = char_to_logic(bits[0]);
  if (msb == LogicState::X) pad_state = LogicState::X;
  else if (msb == LogicState::Z) pad_state = LogicState::Z;

  size_t base = out_bytes.size();
  out_bytes.resize(base + bytes_per_vec, 0);

  size_t len = bits.size();
  for (uint32_t b = 0; b < width; ++b) {
    LogicState st = pad_state;
    if (len >= width) {
      // Truncate excess MSBs if input wider than declared width
      st = char_to_logic(bits[(len - width) + b]);
    } else {
      uint32_t pad_count = width - static_cast<uint32_t>(len);
      if (b >= pad_count) {
        st = char_to_logic(bits[b - pad_count]);
      }
    }
    size_t byte_off = base + static_cast<size_t>(b >> 2);
    uint8_t shift = static_cast<uint8_t>((b & 3u) * 2u);
    out_bytes[byte_off] |= static_cast<uint8_t>((static_cast<uint8_t>(st) & 0x03u) << shift);
  }
  return true;
}

} // namespace

Result<VcdHeader> VcdParser::parse_header(std::string_view data) {
  if (data.empty()) {
    return Result<VcdHeader>::Err(1, "empty VCD file (missing $enddefinitions)");
  }

  VcdHeader hdr;
  const char* cur = data.data();
  const char* end = cur + data.size();
  int line = 1;

  std::vector<ScopeId> scope_stack;
  bool found_enddefs = false;

  while (cur < end) {
    skip_ws(cur, end, line);
    if (cur >= end) break;
    int tok_line = line;
    std::string_view tok = next_token(cur, end, line);
    if (tok.empty()) break;

    if (tok[0] != '$') {
      return Result<VcdHeader>::Err(tok_line,
          "expected VCD header directive starting with '$', got '" + std::string(tok) + "'");
    }

    if (tok == "$enddefinitions") {
      std::string_view close = next_token(cur, end, line);
      if (close != "$end") {
        return Result<VcdHeader>::Err(line, "expected $end after $enddefinitions");
      }
      found_enddefs = true;
      break;
    } else if (tok == "$timescale") {
      std::string ts;
      bool closed = false;
      while (true) {
        std::string_view t = next_token(cur, end, line);
        if (t.empty()) break;
        if (t == "$end") {
          closed = true;
          break;
        }
        ts.append(t.data(), t.size());
      }
      if (!closed) {
        return Result<VcdHeader>::Err(tok_line, "unterminated $timescale section");
      }
      if (!ts.empty()) {
        hdr.timescale = std::move(ts);
      }
    } else if (tok == "$scope") {
      std::string_view scope_type = next_token(cur, end, line);
      std::string_view scope_name = next_token(cur, end, line);
      std::string_view close = next_token(cur, end, line);
      if (scope_type.empty() || scope_name.empty() || close != "$end") {
        return Result<VcdHeader>::Err(tok_line, "malformed $scope declaration");
      }
      ScopeNode node;
      node.id = static_cast<ScopeId>(hdr.scopes.size());
      node.parent = scope_stack.empty() ? kInvalidId : scope_stack.back();
      node.name = std::string(scope_name);
      if (node.parent == kInvalidId) {
        node.full_path = node.name;
      } else {
        node.full_path = hdr.scopes[node.parent].full_path + "." + node.name;
      }
      hdr.scopes.push_back(std::move(node));
      scope_stack.push_back(hdr.scopes.back().id);
    } else if (tok == "$upscope") {
      std::string_view close = next_token(cur, end, line);
      if (close != "$end") {
        return Result<VcdHeader>::Err(tok_line, "malformed $upscope declaration (expected $end)");
      }
      if (scope_stack.empty()) {
        return Result<VcdHeader>::Err(tok_line, "$upscope with empty scope stack");
      }
      scope_stack.pop_back();
    } else if (tok == "$var") {
      std::string_view var_type = next_token(cur, end, line);
      std::string_view size_tok = next_token(cur, end, line);
      std::string_view id_code = next_token(cur, end, line);
      std::string_view ref_name = next_token(cur, end, line);
      if (var_type.empty() || size_tok.empty() || id_code.empty() || ref_name.empty()) {
        return Result<VcdHeader>::Err(tok_line, "truncated $var declaration");
      }

      uint64_t width_u64 = 0;
      if (!parse_u64(size_tok, width_u64) || width_u64 == 0 ||
          width_u64 > std::numeric_limits<uint32_t>::max()) {
        return Result<VcdHeader>::Err(tok_line,
            "invalid bit width '" + std::string(size_tok) + "' in $var");
      }

      // Some VCD writers emit an optional "[msb:lsb]" token before "$end"
      std::string_view next = next_token(cur, end, line);
      std::string ref_full(ref_name);
      while (!next.empty() && next != "$end") {
        // Ignore separate bit-select token like [7:0]; if there's an extra name token, keep it
        if (next.front() != '[') {
          ref_full.push_back(' ');
          ref_full.append(next.data(), next.size());
        }
        next = next_token(cur, end, line);
      }
      if (next != "$end") {
        return Result<VcdHeader>::Err(tok_line, "unterminated $var declaration (missing $end)");
      }

      SignalKind kind = SignalKind::Scalar;
      uint32_t width = static_cast<uint32_t>(width_u64);
      if (var_type == "real" || var_type == "realtime") {
        kind = SignalKind::Real;
        width = 64;
      } else if (width > 1) {
        kind = SignalKind::Vector;
      }

      // Reuse storage if multiple $var aliases share the exact same identifier code
      StorageId st_id = hdr.lookup_code(id_code);
      if (st_id == kInvalidId) {
        st_id = static_cast<StorageId>(hdr.storages.size());
        StorageMeta sm;
        sm.kind = kind;
        sm.width = width;
        sm.bytes_per_vec = (kind == SignalKind::Vector) ? ((width + 3u) / 4u) : 0u;
        hdr.storages.push_back(sm);

        uint32_t code_id = hdr.codes.intern(id_code);
        std::string_view stable_code = hdr.codes.get(code_id);
        if (stable_code.size() == 1 && static_cast<unsigned char>(stable_code[0]) < 128) {
          hdr.fast_1char_codes[static_cast<unsigned char>(stable_code[0])] = st_id;
        }
        hdr.code_map.emplace(stable_code, st_id);
      } else {
        // Sanity check alias compatibility
        const StorageMeta& existing = hdr.storages[st_id];
        if (existing.kind != kind || existing.width != width) {
          return Result<VcdHeader>::Err(tok_line,
              "conflicting $var alias for identifier code '" + std::string(id_code) + "'");
        }
      }

      ScopeId cur_scope = scope_stack.empty() ? kInvalidId : scope_stack.back();
      std::string full_name;
      if (cur_scope == kInvalidId) {
        full_name = ref_full;
      } else {
        full_name = hdr.scopes[cur_scope].full_path + "." + ref_full;
      }

      VarDecl vd;
      vd.signal_id = static_cast<SignalId>(hdr.vars.size());
      vd.storage_id = st_id;
      vd.scope_id = cur_scope;
      vd.kind = kind;
      vd.width = width;
      vd.full_name_id = hdr.names.intern(full_name);
      vd.short_name_id = hdr.names.intern(ref_full);
      vd.code_id = hdr.codes.intern(id_code);
      hdr.vars.push_back(vd);
    } else {
      // Gracefully skip $date, $version, $comment, or any vendor-specific header blocks
      auto skip_res = skip_until_end(cur, end, line, tok_line, tok.substr(1));
      if (!skip_res.ok()) {
        return Result<VcdHeader>::Err(skip_res.error());
      }
    }
  }

  if (!found_enddefs) {
    return Result<VcdHeader>::Err(line, "unexpected EOF before $enddefinitions $end");
  }

  hdr.body_offset = static_cast<size_t>(cur - data.data());
  hdr.body_start_line = line;
  return Result<VcdHeader>::Ok(std::move(hdr));
}

Result<VcdChunk> VcdParser::parse_body_chunk(
    const VcdHeader& header,
    std::string_view chunk,
    uint64_t initial_time,
    int start_line) {
  VcdChunk out;
  out.signals.resize(header.storages.size());

  const char* cur = chunk.data();
  const char* end = cur + chunk.size();
  int line = start_line;
  uint64_t cur_time = initial_time;
  bool in_dump = false;

  while (cur < end) {
    skip_ws(cur, end, line);
    if (cur >= end) break;

    int tok_line = line;
    char ch = *cur;

    if (ch == '#') {
      if (in_dump) {
        return Result<VcdChunk>::Err(tok_line, "timestamp inside $dump* block before $end");
      }
      ++cur;
      const char* num_start = cur;
      while (cur < end && !is_ws(*cur)) {
        ++cur;
      }
      std::string_view ts_tok(num_start, static_cast<size_t>(cur - num_start));
      uint64_t ts = 0;
      if (!parse_u64(ts_tok, ts)) {
        return Result<VcdChunk>::Err(tok_line,
            "invalid timestamp '#" + std::string(ts_tok) + "'");
      }
      if (out.has_timestamps && ts < cur_time) {
        return Result<VcdChunk>::Err(tok_line,
            "non-monotonic timestamp #" + std::to_string(ts) +
            " (previous was #" + std::to_string(cur_time) + ")");
      }
      cur_time = ts;
      if (!out.has_timestamps) {
        out.min_timestamp = ts;
        out.has_timestamps = true;
      }
      out.max_timestamp = ts;
    } else if (ch == '0' || ch == '1' || ch == 'x' || ch == 'X' || ch == 'z' || ch == 'Z') {
      LogicState st = char_to_logic(ch);
      ++cur;
      const char* code_start = cur;
      while (cur < end && !is_ws(*cur)) {
        ++cur;
      }
      std::string_view code(code_start, static_cast<size_t>(cur - code_start));
      if (code.empty()) {
        return Result<VcdChunk>::Err(tok_line, "missing identifier code in scalar value change");
      }
      StorageId sid = header.lookup_code(code);
      if (sid == kInvalidId) {
        return Result<VcdChunk>::Err(tok_line,
            "unknown signal identifier code '" + std::string(code) + "'");
      }
      const StorageMeta& meta = header.storages[sid];
      if (meta.kind != SignalKind::Scalar) {
        return Result<VcdChunk>::Err(tok_line,
            "scalar value change applied to non-scalar signal '" + std::string(code) + "'");
      }
      SignalChunk& sc = out.signals[sid];
      sc.timestamps.push_back(cur_time);
      push_scalar_state(sc, st);
      ++out.total_transitions;
    } else if (ch == 'b' || ch == 'B') {
      ++cur;
      const char* bits_start = cur;
      while (cur < end && !is_ws(*cur)) {
        ++cur;
      }
      std::string_view bits(bits_start, static_cast<size_t>(cur - bits_start));
      std::string_view code = next_token(cur, end, line);
      if (bits.empty() || code.empty()) {
        return Result<VcdChunk>::Err(tok_line, "truncated vector value change");
      }
      StorageId sid = header.lookup_code(code);
      if (sid == kInvalidId) {
        return Result<VcdChunk>::Err(tok_line,
            "unknown signal identifier code '" + std::string(code) + "'");
      }
      const StorageMeta& meta = header.storages[sid];
      SignalChunk& sc = out.signals[sid];
      if (meta.kind == SignalKind::Scalar) {
        // Be lenient if a simulator emits b0/b1 for a 1-bit wire
        if (bits.size() != 1) {
          return Result<VcdChunk>::Err(tok_line,
              "multi-bit vector value applied to 1-bit signal '" + std::string(code) + "'");
        }
        bool ok = false;
        LogicState st = char_to_logic(bits[0], &ok);
        if (!ok) {
          return Result<VcdChunk>::Err(tok_line,
              "invalid bit value in 'b" + std::string(bits) + "'");
        }
        sc.timestamps.push_back(cur_time);
        push_scalar_state(sc, st);
        ++out.total_transitions;
      } else if (meta.kind == SignalKind::Vector) {
        if (!pack_vector_bits(bits, meta.width, meta.bytes_per_vec, sc.vector_bytes)) {
          return Result<VcdChunk>::Err(tok_line,
              "invalid vector literal 'b" + std::string(bits) + "'");
        }
        sc.timestamps.push_back(cur_time);
        ++out.total_transitions;
      } else {
        return Result<VcdChunk>::Err(tok_line,
            "vector value change applied to real signal '" + std::string(code) + "'");
      }
    } else if (ch == 'r' || ch == 'R') {
      ++cur;
      const char* num_start = cur;
      while (cur < end && !is_ws(*cur)) {
        ++cur;
      }
      std::string_view num_tok(num_start, static_cast<size_t>(cur - num_start));
      std::string_view code = next_token(cur, end, line);
      if (num_tok.empty() || code.empty()) {
        return Result<VcdChunk>::Err(tok_line, "truncated real value change");
      }
      double val = 0.0;
      if (!parse_double_tok(num_tok, val)) {
        return Result<VcdChunk>::Err(tok_line,
            "invalid real literal 'r" + std::string(num_tok) + "'");
      }
      StorageId sid = header.lookup_code(code);
      if (sid == kInvalidId) {
        return Result<VcdChunk>::Err(tok_line,
            "unknown signal identifier code '" + std::string(code) + "'");
      }
      if (header.storages[sid].kind != SignalKind::Real) {
        return Result<VcdChunk>::Err(tok_line,
            "real value change applied to non-real signal '" + std::string(code) + "'");
      }
      SignalChunk& sc = out.signals[sid];
      sc.timestamps.push_back(cur_time);
      sc.real_values.push_back(val);
      ++out.total_transitions;
    } else if (ch == '$') {
      std::string_view kw = next_token(cur, end, line);
      if (kw == "$dumpvars" || kw == "$dumpon" || kw == "$dumpoff" || kw == "$dumpall") {
        if (in_dump) {
          return Result<VcdChunk>::Err(tok_line, "nested " + std::string(kw) + " block");
        }
        in_dump = true;
      } else if (kw == "$end") {
        if (!in_dump) {
          return Result<VcdChunk>::Err(tok_line, "unexpected $end in value-change section");
        }
        in_dump = false;
      } else {
        auto skip_res = skip_until_end(cur, end, line, tok_line, kw.substr(1));
        if (!skip_res.ok()) {
          return Result<VcdChunk>::Err(skip_res.error());
        }
      }
    } else {
      std::string_view bad = next_token(cur, end, line);
      return Result<VcdChunk>::Err(tok_line,
          "unexpected token '" + std::string(bad) + "' in VCD body");
    }
  }

  if (in_dump) {
    return Result<VcdChunk>::Err(line, "unterminated $dump* block (missing $end)");
  }

  return Result<VcdChunk>::Ok(std::move(out));
}

} // namespace wavescope
