#ifndef CHESS_AI_SEARCH_SEARCH_HPP
#define CHESS_AI_SEARCH_SEARCH_HPP

#include <atomic>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/search/tt.hpp>
#include <chrono>
#include <cstdint>
#include <limits>

constexpr int32_t MATE{31000};
constexpr int32_t MAX_PLY{128};
// Iterative deepening bound when no `go depth` given: time, node limit or
// `stop` ends real searches first. TT stores depth as int8_t; a node's depth,
// check extensions included, never exceeds the root depth.
constexpr int MAX_DEPTH{MAX_PLY - 1};
static_assert(MAX_DEPTH <=
              std::numeric_limits<decltype(TTEntry::depth)>::max());

struct SearchLimits {
  int depth{MAX_DEPTH};
  uint64_t nodes{std::numeric_limits<uint64_t>::max()};
  std::chrono::steady_clock::time_point deadline{
      std::chrono::steady_clock::time_point::max(),
  };
};

struct SearchResult {
  uint64_t nodes{};
  int32_t score{};
  Move best_move{};  // NOLINT(readability-redundant-member-init): GCC
                     // -Wmissing-field-initializers on designated init
  int16_t depth{};
};

auto search(Position& pos, const SearchLimits& limits, TranspositionTable& tt,
            std::atomic<bool>& stop) -> SearchResult;

#endif  // !CHESS_AI_SEARCH_SEARCH_HPP
