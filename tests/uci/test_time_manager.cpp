#include <gtest/gtest.h>

#include <chess_ai/core/types.hpp>
#include <chess_ai/uci/time_manager.hpp>
#include <cstdint>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>

namespace {
struct BudgetCase {
  std::string_view name;
  TimeControl tc;
  Color stm;
  std::optional<int64_t> expected;
};

// NOLINTNEXTLINE(readability-identifier-naming) Google GTest uses this name
[[maybe_unused]] void PrintTo(const BudgetCase& param, std::ostream* out) {
  *out << param.name;
}
}  // namespace

class TimeBudgetTest : public testing::TestWithParam<BudgetCase> {};

TEST_P(TimeBudgetTest, ReturnsExpectedBudget) {
  const BudgetCase& param{GetParam()};
  EXPECT_EQ(timeBudgetMs(param.tc, param.stm, MOVE_OVERHEAD_DEFAULT_MS),
            param.expected);
}

// 60 / 30 + 100000 / 2 capped to 60 - 20 (default overhead would give 10).
TEST(TimeBudgetOverheadTest, CapUsesGivenOverhead) {
  const TimeControl tc{
      .movetime = std::nullopt,
      .wtime = 60,
      .btime = 60,
      .winc = 100000,
      .binc = 100000,
      .movestogo = 0,
  };
  EXPECT_EQ(timeBudgetMs(tc, Color::WHITE, 20), 40);
}

INSTANTIATE_TEST_SUITE_P(
    Budgets, TimeBudgetTest,
    testing::Values(
        // 1000 / 30; black's clock would give 33333.
        BudgetCase{
            .name = "UsesWhiteClock",
            .tc =
                {
                    .movetime = std::nullopt,
                    .wtime = 1000,
                    .btime = 1000000,
                    .winc = 0,
                    .binc = 0,
                    .movestogo = 0,
                },
            .stm = Color::WHITE,
            .expected = 33,
        },
        // 1000 / 30; white's clock would give 33333.
        BudgetCase{
            .name = "UsesBlackClock",
            .tc =
                {
                    .movetime = std::nullopt,
                    .wtime = 1000000,
                    .btime = 1000,
                    .winc = 0,
                    .binc = 0,
                    .movestogo = 0,
                },
            .stm = Color::BLACK,
            .expected = 33,
        },
        BudgetCase{
            .name = "UsesWhiteIncrement",
            .tc =
                {
                    .movetime = std::nullopt,
                    .wtime = 3000,
                    .btime = 3000,
                    .winc = 200,
                    .binc = 0,
                    .movestogo = 0,
                },
            .stm = Color::WHITE,
            .expected = 200,
        },
        BudgetCase{
            .name = "UsesBlackIncrement",
            .tc =
                {
                    .movetime = std::nullopt,
                    .wtime = 3000,
                    .btime = 3000,
                    .winc = 0,
                    .binc = 200,
                    .movestogo = 0,
                },
            .stm = Color::BLACK,
            .expected = 200,
        },
        // time - overhead < 0: budget clamps to 1 ms.
        BudgetCase{
            .name = "NegativeClock",
            .tc =
                {
                    .movetime = std::nullopt,
                    .wtime = -100,
                    .btime = -100,
                    .winc = 0,
                    .binc = 0,
                    .movestogo = 0,
                },
            .stm = Color::WHITE,
            .expected = 1,
        },
        // 60 / 30 + 100000 / 2 capped to 60 - 50.
        BudgetCase{
            .name = "IncrementCappedByClock",
            .tc =
                {
                    .movetime = std::nullopt,
                    .wtime = 60,
                    .btime = 60,
                    .winc = 100000,
                    .binc = 100000,
                    .movestogo = 0,
                },
            .stm = Color::WHITE,
            .expected = 10,
        },
        // movetime wins over a clock that would give 33333.
        BudgetCase{
            .name = "MoveTimeOverridesClock",
            .tc =
                {
                    .movetime = 50,
                    .wtime = 1000000,
                    .btime = 1000000,
                    .winc = 0,
                    .binc = 0,
                    .movestogo = 0,
                },
            .stm = Color::WHITE,
            .expected = 50,
        },
        // 30000 / 300; default 30 moves would give 1000.
        BudgetCase{
            .name = "MovesToGo",
            .tc =
                {
                    .movetime = std::nullopt,
                    .wtime = 30000,
                    .btime = 30000,
                    .winc = 0,
                    .binc = 0,
                    .movestogo = 300,
                },
            .stm = Color::WHITE,
            .expected = 100,
        },
        // Only the opponent's clock given: no limit for the side to move.
        BudgetCase{
            .name = "NoClockForSideToMove",
            .tc =
                {
                    .movetime = std::nullopt,
                    .wtime = std::nullopt,
                    .btime = 1000,
                    .winc = 0,
                    .binc = 0,
                    .movestogo = 0,
                },
            .stm = Color::WHITE,
            .expected = std::nullopt,
        },
        BudgetCase{
            .name = "NoTimeArgs",
            .tc =
                {
                    .movetime = std::nullopt,
                    .wtime = std::nullopt,
                    .btime = std::nullopt,
                    .winc = 0,
                    .binc = 0,
                    .movestogo = 0,
                },
            .stm = Color::WHITE,
            .expected = std::nullopt,
        }),
    [](const testing::TestParamInfo<BudgetCase>& info) -> std::string {
      return std::string(info.param.name);
    });
