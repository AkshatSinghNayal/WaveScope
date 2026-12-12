#include <gtest/gtest.h>

#include "wavescope/query_engine.hpp"
#include "wavescope/signal_store.hpp"

#include <string>

using namespace wavescope;

TEST(ParserTest, ParsesExampleCounter) {
  std::string path = std::string(WAVESCOPE_EXAMPLES_DIR) + "/counter.vcd";
  auto res = SignalStore::from_file(path);
  ASSERT_TRUE(res.ok()) << res.error().message;

  const SignalStore& store = res.value();
  EXPECT_EQ(store.timescale(), "1ns");
  EXPECT_EQ(store.signal_count(), 3u);
  EXPECT_NE(store.find_signal("top.clk"), kInvalidId);
  EXPECT_NE(store.find_signal("top.rst_n"), kInvalidId);
  EXPECT_NE(store.find_signal("top.count"), kInvalidId);
  EXPECT_EQ(store.max_time(), 50u);
}

TEST(ParserTest, ParsesNestedScopesVectorsRealsAndXZ) {
  const char* vcd = R"(
$date today $end
$version v0.1 $end
$comment ignore me $end
$custom_vendor
  some random metadata
$end
$timescale 100 ps $end
$scope module top $end
  $scope module cpu $end
    $var wire 1 ! clk $end
    $var reg 4 " bus [3:0] $end
    $var real 64 # temp $end
    $var wire 1 ! clk_alias $end
  $upscope $end
$upscope $end
$enddefinitions $end
$dumpvars
x!
bx1 "
r-1.25e2 #
$end
#10
1!
bz0 "
r3.14159 #
#20
z!
b101010 "
)";

  auto res = SignalStore::from_memory(vcd);
  ASSERT_TRUE(res.ok()) << "line " << res.error().line << ": " << res.error().message;
  const auto& store = res.value();
  QueryEngine q(store);

  EXPECT_EQ(store.timescale(), "100ps");
  EXPECT_EQ(store.signal_count(), 4u);
  EXPECT_EQ(store.unique_storage_count(), 3u); // clk_alias shares storage with clk

  SignalId clk = store.find_signal("top.cpu.clk");
  SignalId clk_alias = store.find_signal("top.cpu.clk_alias");
  SignalId bus = store.find_signal("top.cpu.bus");
  SignalId temp = store.find_signal("top.cpu.temp");
  ASSERT_NE(clk, kInvalidId);
  ASSERT_NE(clk_alias, kInvalidId);
  ASSERT_NE(bus, kInvalidId);
  ASSERT_NE(temp, kInvalidId);

  auto v0 = q.value_at(clk, 0);
  ASSERT_TRUE(v0.has_value());
  EXPECT_EQ(v0->scalar, LogicState::X);

  // Alias must reflect identical waveform
  auto v10_alias = q.value_at(clk_alias, 15);
  ASSERT_TRUE(v10_alias.has_value());
  EXPECT_EQ(v10_alias->scalar, LogicState::One);

  // Check IEEE left-extension: bx1 -> xxx1, bz0 -> zzz0, and truncation b101010 -> 1010
  auto b0 = q.value_at(bus, 0);
  ASSERT_TRUE(b0.has_value());
  EXPECT_EQ(b0->vector_bits, "xxx1");

  auto b10 = q.value_at(bus, 10);
  ASSERT_TRUE(b10.has_value());
  EXPECT_EQ(b10->vector_bits, "zzz0");

  auto b20 = q.value_at(bus, 20);
  ASSERT_TRUE(b20.has_value());
  EXPECT_EQ(b20->vector_bits, "1010");

  auto r0 = q.value_at(temp, 5);
  ASSERT_TRUE(r0.has_value());
  EXPECT_DOUBLE_EQ(r0->real_val, -125.0);

  auto r10 = q.value_at(temp, 10);
  ASSERT_TRUE(r10.has_value());
  EXPECT_DOUBLE_EQ(r10->real_val, 3.14159);
}

TEST(ParserTest, RejectsEmptyFile) {
  auto res = SignalStore::from_memory("");
  EXPECT_FALSE(res.ok());
  EXPECT_GE(res.error().line, 1);
}

TEST(ParserTest, RejectsMissingEndDefinitions) {
  const char* vcd = "$timescale 1ns $end\n$scope module top $end\n$var wire 1 ! a $end\n";
  auto res = SignalStore::from_memory(vcd);
  EXPECT_FALSE(res.ok());
  EXPECT_NE(res.error().message.find("$enddefinitions"), std::string::npos);
}

TEST(ParserTest, RejectsUpscopeUnderflow) {
  const char* vcd = "$timescale 1ns $end\n$upscope $end\n$enddefinitions $end\n";
  auto res = SignalStore::from_memory(vcd);
  EXPECT_FALSE(res.ok());
  EXPECT_EQ(res.error().line, 2);
}

TEST(ParserTest, RejectsTruncatedVectorAndUnknownId) {
  const char* trunc_vcd =
      "$timescale 1ns $end\n$var reg 4 ! d $end\n$enddefinitions $end\n#5\nb1010\n";
  auto r1 = SignalStore::from_memory(trunc_vcd);
  EXPECT_FALSE(r1.ok());
  EXPECT_EQ(r1.error().line, 5);

  const char* bad_id =
      "$timescale 1ns $end\n$var wire 1 ! a $end\n$enddefinitions $end\n#5\n1?\n";
  auto r2 = SignalStore::from_memory(bad_id);
  EXPECT_FALSE(r2.ok());
  EXPECT_EQ(r2.error().line, 5);
}

TEST(ParserTest, RejectsNonMonotonicTimestampsAndBadTokens) {
  const char* non_mono =
      "$timescale 1ns $end\n$var wire 1 ! a $end\n$enddefinitions $end\n#10\n1!\n#5\n0!\n";
  auto r1 = SignalStore::from_memory(non_mono);
  EXPECT_FALSE(r1.ok());
  EXPECT_EQ(r1.error().line, 6);

  const char* bad_vec =
      "$timescale 1ns $end\n$var reg 4 ! a $end\n$enddefinitions $end\n#1\nb1020 !\n";
  auto r2 = SignalStore::from_memory(bad_vec);
  EXPECT_FALSE(r2.ok());
  EXPECT_EQ(r2.error().line, 5);
}
