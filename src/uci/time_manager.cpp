#include <algorithm>
#include <chess_ai/core/types.hpp>
#include <chess_ai/uci/time_manager.hpp>
#include <cstdint>
#include <optional>

namespace {
constexpr int64_t MOVE_OVERHEAD_MS{50};
constexpr int64_t DEFAULT_MOVES_TO_GO{30};
}  // namespace

auto timeBudgetMs(const TimeControl& tc, Color stm) -> std::optional<int64_t> {
  if (tc.movetime.has_value()) {
    return tc.movetime;
  }
  const bool is_white{stm == Color::WHITE};
  const std::optional<int64_t> time{is_white ? tc.wtime : tc.btime};
  if (!time.has_value()) {
    return std::nullopt;
  }
  const int64_t inc{is_white ? tc.winc : tc.binc};
  const int64_t mtg{tc.movestogo > 0 ? tc.movestogo : DEFAULT_MOVES_TO_GO};
  int64_t budget{(*time / mtg) + (inc / 2)};
  budget = std::min(budget, *time - MOVE_OVERHEAD_MS);
  return std::max<int64_t>(budget, 1);
}
