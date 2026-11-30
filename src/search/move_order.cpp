#include "move_order.hpp"

#include <algorithm>
#include <array>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/core/move_list.hpp>
#include <chess_ai/core/types.hpp>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace {
constexpr std::array<int32_t, 6> ORDER_VALUE{10, 9, 5, 3, 3, 1};
constexpr int32_t PV_SCORE{1'000'000};
constexpr int32_t PROMO_BONUS{10'000};
constexpr int32_t CAPTURE_BASE{100'000};
constexpr int32_t KILLER_1_SCORE{90'000};
constexpr int32_t KILLER_2_SCORE{80'000};
constexpr int32_t MAX_HISTORY{16'384};

constexpr auto orderValue(PieceType type) -> int32_t {
  return ORDER_VALUE[static_cast<size_t>(type)];
}
auto scoreMove(const Position& pos, const OrderTables& tables, Move move,
               int ply) -> int32_t {
  int32_t score{};
  if (move.isCapture()) {
    const PieceType victim = move.flag() == MoveFlag::EN_PASSANT
                                 ? PieceType::PAWN
                                 : typeOf(pos.pieceAt(move.to()));
    const PieceType attacker = typeOf(pos.pieceAt(move.from()));
    score += CAPTURE_BASE + (orderValue(victim) * 10) - orderValue(attacker);
  }
  if (move.isPromotion()) {
    score += PROMO_BONUS + orderValue(move.promotionType());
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
  // NOLINTBEGIN(readability-qualified-auto) Pointer arithmetic typing issues
  const auto first = score_list.begin() + static_cast<ptrdiff_t>(i);
  const auto last =
      score_list.begin() + static_cast<ptrdiff_t>(move_list.size());
  // NOLINTEND(readability-qualified-auto)
  const auto j =
      static_cast<size_t>(std::max_element(first, last) - score_list.begin());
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
