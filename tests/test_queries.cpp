#include <gtest/gtest.h>

#include "wavescope/query_engine.hpp"
#include "wavescope/signal_store.hpp"

using namespace wavescope;

namespace {

SignalStore load_sample() {
  const char* vcd = R"(
$timescale 1ns $end
$scope module top $end
  $var wire 1 ! clk $end
  $var reg 8 " data [7:0] $end
  $var real 64 # val $end
$upscope $end
$enddefinitions $end
#10
0!
b00001111 "
r1.0 #
#20
1!
#25
0!
b10101010 "
#30
x!
#40
1!
#50
0!
r5.5 #
)";
  auto res = SignalStore::from_memory(vcd);
  EXPECT_TRUE(res.ok()) << res.error().message;
  return std::move(res.value());
}

} // namespace

TEST(QueryTest, ValueAtBoundaries) {
  auto store = load_sample();
  QueryEngine q(store);
  SignalId clk = store.find_signal("top.clk");
  ASSERT_NE(clk, kInvalidId);

  // Before first transition (#10)
  EXPECT_FALSE(q.value_at(clk, 0).has_value());
  EXPECT_FALSE(q.value_at(clk, 9).has_value());

  // Exactly on transition and between transitions
  EXPECT_EQ(q.value_at(clk, 10)->scalar, LogicState::Zero);
  EXPECT_EQ(q.value_at(clk, 15)->scalar, LogicState::Zero);
  EXPECT_EQ(q.value_at(clk, 20)->scalar, LogicState::One);
  EXPECT_EQ(q.value_at(clk, 30)->scalar, LogicState::X);
  EXPECT_EQ(q.value_at(clk, 1000)->scalar, LogicState::Zero);

  // Invalid signal
  EXPECT_FALSE(q.value_at(999, 10).has_value());
}

TEST(QueryTest, TransitionsInRangeAndNextPrev) {
  auto store = load_sample();
  QueryEngine q(store);
  SignalId clk = store.find_signal("top.clk");

  auto all = q.transitions_in_range(clk, 10, 50);
  EXPECT_EQ(all.size(), 6u);

  auto sub = q.transitions_in_range(clk, 20, 30);
  ASSERT_EQ(sub.size(), 3u);
  EXPECT_EQ(sub[0].time, 20u);
  EXPECT_EQ(sub[1].time, 25u);
  EXPECT_EQ(sub[2].time, 30u);

  EXPECT_TRUE(q.transitions_in_range(clk, 30, 20).empty());

  auto nt0 = q.next_transition(clk, 0);
  ASSERT_TRUE(nt0.has_value());
  EXPECT_EQ(nt0->time, 10u);

  auto nt20 = q.next_transition(clk, 20);
  ASSERT_TRUE(nt20.has_value());
  EXPECT_EQ(nt20->time, 25u);
  EXPECT_FALSE(q.next_transition(clk, 50).has_value());

  EXPECT_FALSE(q.prev_transition(clk, 10).has_value());
  auto pt25 = q.prev_transition(clk, 25);
  ASSERT_TRUE(pt25.has_value());
  EXPECT_EQ(pt25->time, 20u);
  EXPECT_EQ(pt25->value.scalar, LogicState::One);
}

TEST(QueryTest, RisingAndFallingEdges) {
  auto store = load_sample();
  QueryEngine q(store);
  SignalId clk = store.find_signal("top.clk");
  SignalId data = store.find_signal("top.data");

  // Rising edges at 20 (0->1) and 40 (x->1)
  EXPECT_EQ(q.next_rising_edge(clk, 0), 20u);
  EXPECT_EQ(q.next_rising_edge(clk, 20), 40u);
  EXPECT_FALSE(q.next_rising_edge(clk, 40).has_value());

  // Falling edges at 25 (1->0) and 50 (1->0)
  EXPECT_EQ(q.next_falling_edge(clk, 10), 25u);
  EXPECT_EQ(q.next_falling_edge(clk, 25), 50u);
  EXPECT_FALSE(q.next_falling_edge(clk, 50).has_value());

  // Prev edges
  EXPECT_EQ(q.prev_rising_edge(clk, 50), 40u);
  EXPECT_EQ(q.prev_falling_edge(clk, 50), 25u);

  // Non-scalar signal has no 1-bit edge
  EXPECT_FALSE(q.next_rising_edge(data, 0).has_value());
}

TEST(QueryTest, GlobMatching) {
  EXPECT_TRUE(QueryEngine::glob_match("top.*", "top.cpu.clk"));
  EXPECT_TRUE(QueryEngine::glob_match("*.clk", "top.cpu.clk"));
  EXPECT_TRUE(QueryEngine::glob_match("top.?.clk", "top.a.clk"));
  EXPECT_FALSE(QueryEngine::glob_match("top.?.clk", "top.cpu.clk"));
  EXPECT_TRUE(QueryEngine::glob_match("***", "anything"));
  EXPECT_TRUE(QueryEngine::glob_match("", ""));
  EXPECT_FALSE(QueryEngine::glob_match("", "a"));

  auto store = load_sample();
  QueryEngine q(store);
  EXPECT_EQ(q.find_signals("top.*").size(), 3u);
  EXPECT_EQ(q.find_signals("*clk").size(), 1u);
  EXPECT_EQ(q.find_signals("*none*").size(), 0u);
}

TEST(QueryTest, DecimatedViewLargeAndDense) {
  // Build a VCD with 1000 scalar toggles to trigger block summaries (>256)
  std::string vcd = "$timescale 1ns $end\n$var wire 1 ! clk $end\n$var real 64 \" r $end\n"
                    "$enddefinitions $end\n";
  for (int i = 0; i < 1000; ++i) {
    vcd += "#" + std::to_string(i * 10) + "\n";
    vcd += (i % 2 == 0) ? "0!\n" : "1!\n";
    vcd += "r" + std::to_string(static_cast<double>(i)) + " \"\n";
  }
  auto res = SignalStore::from_memory(vcd);
  ASSERT_TRUE(res.ok()) << res.error().message;

  QueryEngine q(res.value());
  SignalId clk = res.value().find_signal("clk");
  SignalId real_sig = res.value().find_signal("r");

  auto buckets = q.decimated_view(clk, 0, 10000, 10);
  ASSERT_EQ(buckets.size(), 10u);
  for (const auto& b : buckets) {
    EXPECT_TRUE(b.has_value);
    EXPECT_TRUE(b.is_dense);
    EXPECT_EQ(b.transition_count, 100u);
    EXPECT_EQ(b.state_mask & 0x03u, 0x03u); // saw both 0 and 1
  }

  // Single big bucket across all 1000 transitions exercises block summaries
  auto one_bucket = q.decimated_view(real_sig, 0, 10000, 1);
  ASSERT_EQ(one_bucket.size(), 1u);
  EXPECT_EQ(one_bucket[0].transition_count, 1000u);
  EXPECT_DOUBLE_EQ(one_bucket[0].min_real, 0.0);
  EXPECT_DOUBLE_EQ(one_bucket[0].max_real, 999.0);
}
