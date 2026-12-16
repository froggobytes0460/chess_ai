#ifndef CHESS_AI_UCI_TIME_MANAGER_HPP
#define CHESS_AI_UCI_TIME_MANAGER_HPP

#include <chess_ai/core/types.hpp>
#include <cstdint>
#include <optional>

// UCI `Move Overhead` option, in ms: time reserved per move for GUI/network
// lag.
constexpr int64_t MOVE_OVERHEAD_DEFAULT_MS{50};
constexpr int64_t MOVE_OVERHEAD_MIN_MS{0};
constexpr int64_t MOVE_OVERHEAD_MAX_MS{5000};

// Time-related `go` arguments, in ms; `movestogo` 0 = not given.
struct TimeControl {
  std::optional<int64_t> movetime;
  std::optional<int64_t> wtime;
  std::optional<int64_t> btime;
  int64_t winc{};
  int64_t binc{};
  int64_t movestogo{};
};

// Search budget in ms for side `stm`, or nullopt when no time limit applies.
// `movetime` wins; else clock / moves-to-go + increment / 2, capped at clock
// minus `overhead_ms`, at least 1 ms.
[[nodiscard]] auto timeBudgetMs(const TimeControl& tc, Color stm,
                                int64_t overhead_ms) -> std::optional<int64_t>;

#endif  // !CHESS_AI_UCI_TIME_MANAGER_HPP
