#include <array>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/bitops.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/movegen/attacks.hpp>
#include <chess_ai/movegen/movegen.hpp>
#include <chess_ai/search/see.hpp>
#include <cstdint>

namespace {
// Attacker types tried in order, least valuable first.
constexpr std::array<PieceType, 6> LEAST_VALUABLE_FIRST{
    PieceType::PAWN, PieceType::KNIGHT, PieceType::BISHOP,
    PieceType::ROOK, PieceType::QUEEN,  PieceType::KING,
};

auto bothColors(const Position& pos, PieceType type) -> BitBoard {
  return pos.pieces(Color::WHITE, type) | pos.pieces(Color::BLACK, type);
}
}  // namespace

auto seeGe(const Position& pos, Move move, int32_t threshold) -> bool {
  if (move.isCastle()) {
    return threshold <= 0;
  }

  const Square from = move.from();
  const Square to = move.to();
  const Square capture_sq = pos.captureSquare(move);
  const Piece captured = pos.pieceAt(capture_sq);

  // `swap` is the margin the side that just captured must keep; the side to
  // reply wins if its gain beats it.
  int32_t swap{(captured == Piece::NONE ? 0 : seeValue(typeOf(captured))) -
               threshold};
  if (swap < 0) {
    return false;
  }
  swap = seeValue(typeOf(pos.pieceAt(from))) - swap;
  if (swap <= 0) {
    return true;
  }

  const BitBoard queens{bothColors(pos, PieceType::QUEEN)};
  const BitBoard diagonal{bothColors(pos, PieceType::BISHOP) | queens};
  const BitBoard orthogonal{bothColors(pos, PieceType::ROOK) | queens};

  BitBoard occ{pos.occupiedAll() & ~squareBitboard(from) &
               ~squareBitboard(capture_sq)};
  BitBoard attackers{attackersTo(pos, to, occ)};
  Color stm = pos.sideToMove();
  bool result{true};  // whether the original mover wins so far

  while (true) {
    stm = opposite(stm);
    attackers &= occ;
    const BitBoard stm_attackers{attackers & pos.occupied(stm)};
    if (stm_attackers == 0) {
      break;
    }
    result = !result;

    PieceType type{PieceType::KING};
    BitBoard candidates{0};
    for (const PieceType t : LEAST_VALUABLE_FIRST) {
      candidates = stm_attackers & pos.pieces(stm, t);
      if (candidates != 0) {
        type = t;
        break;
      }
    }

    if (type == PieceType::KING) {
      // King may capture only if the opponent has no attacker left.
      return (attackers & ~pos.occupied(stm)) != 0 ? !result : result;
    }

    swap = seeValue(type) - swap;
    if (swap < static_cast<int32_t>(result)) {
      break;
    }

    occ &= ~squareBitboard(getLSB(candidates));
    if (type == PieceType::PAWN || type == PieceType::BISHOP ||
        type == PieceType::QUEEN) {
      attackers |= bishopAttacks(to, occ) & diagonal;
    }
    if (type == PieceType::ROOK || type == PieceType::QUEEN) {
      attackers |= rookAttacks(to, occ) & orthogonal;
    }
  }
  return result;
}
