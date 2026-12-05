#ifndef CHESS_AI_UCI_TIME_MANAGER_HPP
#define CHESS_AI_UCI_TIME_MANAGER_HPP

#include <chess_ai/core/types.hpp>
#include <cstdint>
#include <optional>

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
// minus move overhead, at least 1 ms.
[[nodiscard]] auto timeBudgetMs(const TimeControl& tc, Color stm)
    -> std::optional<int64_t>;

#endif  // !CHESS_AI_UCI_TIME_MANAGER_HPP
