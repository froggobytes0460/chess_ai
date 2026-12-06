#include "move_order.hpp"

#include <algorithm>
#include <array>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/core/move_list.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/search/see.hpp>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace {
constexpr int32_t PV_SCORE{1'000'000};
constexpr int32_t PROMO_BONUS{10'000};
// Winning/equal captures (SEE >= 0) sort above killers. MVV-LVA term spans
// +-20'000, so losing captures stay negative (see `isLosingCaptureScore`).
constexpr int32_t GOOD_CAPTURE_BASE{200'000};
constexpr int32_t BAD_CAPTURE_BASE{-200'000};
constexpr int32_t KILLER_1_SCORE{90'000};
constexpr int32_t KILLER_2_SCORE{80'000};
constexpr int32_t MAX_HISTORY{16'384};

auto scoreMove(const Position& pos, const OrderTables& tables, Move move,
               int ply) -> int32_t {
  int32_t score{};
  if (move.isCapture()) {
    const PieceType victim = typeOf(pos.pieceAt(pos.captureSquare(move)));
    const PieceType attacker = typeOf(pos.pieceAt(move.from()));
    // SEE ignores promotion gain, so promotion captures always count as good.
    const bool good = move.isPromotion() || seeGe(pos, move, 0);
    score += (good ? GOOD_CAPTURE_BASE : BAD_CAPTURE_BASE) +
             (seeValue(victim) * 10) - seeValue(attacker);
  }
  if (move.isPromotion()) {
    score += PROMO_BONUS + seeValue(move.promotionType());
  }
  if (move.isPromotion() || move.isCapture()) {
    return score;
  }

  const auto& killers = tables.killers[static_cast<size_t>(ply)];
  if (move == killers[0]) {
    return KILLER_1_SCORE;
  }
  if (move == killers[1]) {
    return KILLER_2_SCORE;
  }
  return tables.history[static_cast<size_t>(pos.sideToMove())]
                       [static_cast<size_t>(move.from())]
                       [static_cast<size_t>(move.to())];
}
}  // namespace

void scoreMoves(const Position& pos, const MoveList& move_list,
                ScoreList& score_list, Move pv_move, const OrderTables& tables,
                int ply) {
  std::ranges::transform(
      move_list, score_list.begin(), [&](Move move) -> int32_t {
        return move == pv_move ? PV_SCORE : scoreMove(pos, tables, move, ply);
      });
}

void pickNext(MoveList& move_list, ScoreList& score_list, size_t i) {
  // Branchless scan instead of `max_element`: both selects compile to cmov, so
  // no mispredicted compare per move. Strict `>` keeps the first maximum, same
  // order as `max_element`.
  size_t j{i};
  int32_t best{score_list[i]};
  for (size_t k{i + 1}; k < move_list.size(); ++k) {
    const int32_t s{score_list[k]};
    const bool better{s > best};
    j = better ? k : j;
    best = better ? s : best;
  }
  std::swap(score_list[i], score_list[j]);
  std::swap(move_list[i], move_list[j]);
}

void storeQuietCutoff(OrderTables& tables, Color side, Move move, int depth,
                      int ply) {
  auto& killers = tables.killers[static_cast<size_t>(ply)];
  if (killers[0] != move) {
    killers[1] = killers[0];
    killers[0] = move;
  }
  int32_t& h = tables.history[static_cast<size_t>(side)][static_cast<size_t>(
      move.from())][static_cast<size_t>(move.to())];
  const int32_t bonus = std::min(depth * depth, MAX_HISTORY);
  h += bonus - (h * bonus / MAX_HISTORY);
}
