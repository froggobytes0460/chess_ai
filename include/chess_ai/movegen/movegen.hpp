#ifndef CHESS_AI_MOVEGEN_MOVEGEN_HPP
#define CHESS_AI_MOVEGEN_MOVEGEN_HPP

#include <chess_ai/board/position.hpp>
#include <chess_ai/core/bitops.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/core/move_list.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/movegen/attacks.hpp>

// Generates all pseudo-legal moves (pawn, knight, bishop, rook, queen, king)
// for the side to move, appending them to `out`.
void generatePseudoLegalMoves(const Position& position, MoveList& out);

// Generates capture (and promotion) moves for the side to move, appending them
// to `out`.
void generateCaptureMoves(const Position& position, MoveList& out);

// Generates all legal moves for the side to move, appending them to `out`.
// Empty result means checkmate (side to move in check) or stalemate.
// `position` is made/undone during the legality test and restored on return.
void generateLegalMoves(Position& position, MoveList& out);

// Returns pieces of both colors attacking `sq`, with sliders seeing through
// everything not in `occ`. Pieces outside `occ` are not masked out.
[[nodiscard]] auto attackersTo(const Position& position, Square sq,
                               BitBoard occ) -> BitBoard;

// Checks if a position is attacked by a color at a certain square.
auto isSquareAttacked(const Position& position, Square sq, Color by) -> bool;

// Checks if a color is in check.
auto inCheck(const Position& position, Color color) -> bool;

// Returns pieces of `color` pinned to its own king by enemy sliders.
[[nodiscard]] auto pinnedPieces(const Position& position, Color color)
    -> BitBoard;

// True if pseudo-legal `move` (side to move) can leave own king in check, so
// make + `inCheck` test is needed: king move, side in check, en passant, or
// pinned mover. False means `move` is legal. `pinned` from `pinnedPieces`.
[[nodiscard]] auto needsLegalityCheck(const Position& position, Move move,
                                      BitBoard pinned, bool in_check) -> bool;

#endif  // !CHESS_AI_MOVEGEN_MOVEGEN_HPP
