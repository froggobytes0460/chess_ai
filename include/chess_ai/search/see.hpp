#ifndef CHESS_AI_SEARCH_SEE_HPP
#define CHESS_AI_SEARCH_SEE_HPP

#include <array>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/core/types.hpp>
#include <cstddef>
#include <cstdint>

// Piece values for static exchange evaluation and capture ordering, indexed by
// `PieceType` (KING, QUEEN, ROOK, BISHOP, KNIGHT, PAWN). King value exceeds
// any material sum, so a king never wins an exchange by capturing into
// defence.
constexpr std::array<int32_t, 6> SEE_VALUE{20'000, 900, 500, 330, 320, 100};

[[nodiscard]] constexpr auto seeValue(PieceType type) -> int32_t {
  return SEE_VALUE[static_cast<size_t>(type)];
}

// Static exchange evaluation: true if playing `move` (by the side to move) and
// then the best capture sequence on `move.to()` nets at least `threshold`
// centipawns. Each side may stop capturing at any point; captures always use
// the least valuable attacker, with x-ray attackers revealed as pieces leave.
// Ignores pins, checks and promotion gains. Castling counts as 0.
[[nodiscard]] auto seeGe(const Position& pos, Move move, int32_t threshold)
    -> bool;

#endif  // !CHESS_AI_SEARCH_SEE_HPP
