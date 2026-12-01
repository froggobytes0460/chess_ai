#ifndef CHESS_AI_SEARCH_MOVE_ORDER_HPP
#define CHESS_AI_SEARCH_MOVE_ORDER_HPP

#include <array>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/core/move_list.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/search/search.hpp>
#include <cstddef>
#include <cstdint>

// Quiet-move ordering state, updated on beta cutoffs.
struct OrderTables {
  std::array<std::array<Move, 2>, MAX_PLY> killers{};
  std::array<std::array<std::array<int32_t, 64>, 64>, 2> history{};
};

using ScoreList = std::array<int32_t, MoveList::CAPACITY>;

// Order: PV move, SEE-winning captures/promotions (MVV-LVA), killers, history,
// SEE-losing captures.
void scoreMoves(const Position& pos, const MoveList& move_list,
                ScoreList& score_list, Move pv_move, const OrderTables& tables,
                int ply);

// True if `score` (from `scoreMoves`, not the PV move) marks a SEE-losing
// capture. Only those score below zero: history scores are never negative.
[[nodiscard]] constexpr auto isLosingCaptureScore(int32_t score) -> bool {
  return score < 0;
}

// Selection sort step: swap best-scored move of [i, size) into slot i.
void pickNext(MoveList& move_list, ScoreList& score_list, size_t i);

// Record quiet move that caused beta cutoff in killers and history.
void storeQuietCutoff(OrderTables& tables, Color side, Move move, int depth,
                      int ply);

#endif  // !CHESS_AI_SEARCH_MOVE_ORDER_HPP
