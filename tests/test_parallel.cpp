#include <gtest/gtest.h>

#include "wavescope/query_engine.hpp"
#include "wavescope/signal_store.hpp"

#include <random>
#include <sstream>
#include <string>
#include <vector>

using namespace wavescope;

namespace {

std::string generate_large_vcd(size_t steps, uint64_t seed) {
  std::mt19937_64 rng(seed);
  std::ostringstream oss;
  oss << "$timescale 1ns $end\n$scope module top $end\n"
      << "$var wire 1 ! clk $end\n"
      << "$var wire 1 \" valid $end\n"
      << "$var reg 12 # bus [11:0] $end\n"
      << "$var real 64 $ temp $end\n"
      << "$upscope $end\n$enddefinitions $end\n$dumpvars\n0!\nx\"\nb000000000000 #\nr0.0 $\n$end\n";

  const char states[4] = {'0', '1', 'x', 'z'};
  for (size_t i = 1; i <= steps; ++i) {
    oss << "#" << (i * 5) << "\n";
    oss << ((i % 2) ? '1' : '0') << "!\n";
    if (i % 3 == 0) {
      oss << states[rng() % 4] << "\"\n";
    }
    if (i % 2 == 0) {
      oss << "b";
      for (int b = 0; b < 12; ++b) oss << states[rng() % 4];
      oss << " #\n";
    }
    if (i % 7 == 0) {
      oss << "r" << static_cast<double>(rng() % 1000) / 10.0 << " $\n";
    }
  }
  return oss.str();
}

void assert_stores_equal(const SignalStore& a, const SignalStore& b) {
  ASSERT_EQ(a.timescale(), b.timescale());
  ASSERT_EQ(a.signal_count(), b.signal_count());
  ASSERT_EQ(a.unique_storage_count(), b.unique_storage_count());
  ASSERT_EQ(a.total_transitions(), b.total_transitions());
  ASSERT_EQ(a.min_time(), b.min_time());
  ASSERT_EQ(a.max_time(), b.max_time());
  ASSERT_EQ(a.vector_pool(), b.vector_pool());

  for (size_t s = 0; s < a.unique_storage_count(); ++s) {
    const auto& sa = a.storages()[s];
    const auto& sb = b.storages()[s];
    ASSERT_EQ(sa.kind, sb.kind);
    ASSERT_EQ(sa.width, sb.width);
    ASSERT_EQ(sa.timestamps, sb.timestamps);
    ASSERT_EQ(sa.scalar_packed, sb.scalar_packed);
    ASSERT_EQ(sa.scalar_block_masks, sb.scalar_block_masks);
    ASSERT_EQ(sa.vec_offsets, sb.vec_offsets);
    ASSERT_EQ(sa.vec_block_masks, sb.vec_block_masks);
    ASSERT_EQ(sa.real_values, sb.real_values);
    ASSERT_EQ(sa.real_block_min, sb.real_block_min);
    ASSERT_EQ(sa.real_block_max, sb.real_block_max);
  }
}

} // namespace

TEST(ParallelTest, IdenticalToSerialAcrossThreadCounts) {
  // > 256KB so chunk splitting triggers across 2, 4, and 8 threads
  std::string vcd = generate_large_vcd(15000, 998877ULL);
  ASSERT_GT(vcd.size(), 128u * 1024u);

  auto serial_res = SignalStore::from_memory(vcd, 1);
  ASSERT_TRUE(serial_res.ok()) << serial_res.error().message;
  const auto& serial = serial_res.value();

  for (unsigned int threads : {2u, 4u, 8u}) {
    auto par_res = SignalStore::from_memory(vcd, threads);
    ASSERT_TRUE(par_res.ok()) << "threads=" << threads << " err: " << par_res.error().message;
    assert_stores_equal(serial, par_res.value());
  }
}

TEST(ParallelTest, SmallFilesWithManyThreads) {
  std::string path = std::string(WAVESCOPE_EXAMPLES_DIR) + "/cpu_bus.vcd";
  auto s1 = SignalStore::from_file(path, 1);
  auto s8 = SignalStore::from_file(path, 8);
  ASSERT_TRUE(s1.ok());
  ASSERT_TRUE(s8.ok());
  assert_stores_equal(s1.value(), s8.value());
}

TEST(ParallelTest, ReportsExactErrorLineInLaterChunk) {
  std::string vcd = generate_large_vcd(6000, 1234ULL);
  int expected_err_line = 1;
  for (char c : vcd) {
    if (c == '\n') ++expected_err_line;
  }
  vcd += "#999999\n1?\n"; // unknown id code at the tail chunk

  auto s1 = SignalStore::from_memory(vcd, 1);
  auto s4 = SignalStore::from_memory(vcd, 4);
  ASSERT_FALSE(s1.ok());
  ASSERT_FALSE(s4.ok());
  EXPECT_EQ(s4.error().line, expected_err_line + 1);
  EXPECT_EQ(s4.error().line, s1.error().line);
}
