#include <gtest/gtest.h>

#include <chess_ai/uci/bench.hpp>
#include <chess_ai/uci/uci.hpp>
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>

namespace {
constexpr int SHALLOW_DEPTH{2};

// Parses the node count from bench output "<nodes> nodes <nps> nps".
auto nodesOf(const std::string& output) -> uint64_t {
  std::istringstream in{output};
  uint64_t nodes{};
  std::string word;
  in >> nodes >> word;
  EXPECT_EQ(word, "nodes") << "unexpected bench output: " << output;
  return nodes;
}

auto benchNodes(int depth) -> uint64_t {
  std::ostringstream out;
  runBench(out, depth);
  return nodesOf(out.str());
}

auto uciBenchNodes(std::string_view script) -> uint64_t {
  std::istringstream in{std::string{script}};
  std::ostringstream out;
  uciLoop(in, out);
  return nodesOf(out.str());
}
}  // namespace

TEST(BenchTest, NodeCountIsDeterministic) {
  const uint64_t first{benchNodes(SHALLOW_DEPTH)};
  EXPECT_GT(first, 0U);
  EXPECT_EQ(first, benchNodes(SHALLOW_DEPTH));
}

TEST(BenchTest, DeeperSearchVisitsMoreNodes) {
  EXPECT_GT(benchNodes(SHALLOW_DEPTH + 1), benchNodes(SHALLOW_DEPTH));
}

TEST(BenchTest, UciCommandMatchesDirectCall) {
  EXPECT_EQ(uciBenchNodes("bench depth 2\n"), benchNodes(SHALLOW_DEPTH));
}
