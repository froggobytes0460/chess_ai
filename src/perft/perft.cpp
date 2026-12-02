#include <chess_ai/core/move_list.hpp>
#include <chess_ai/movegen/movegen.hpp>
#include <chess_ai/perft/perft.hpp>
#include <cstdint>
#include <optional>

namespace {

// Node count below `move`, or nullopt if `move` leaves the mover in check.
auto legalSubtreeNodes(Position& position, Move move, int depth,
                       BitBoard pinned, bool in_check)
    -> std::optional<uint64_t> {
  const bool check_legal = needsLegalityCheck(position, move, pinned, in_check);
  const MoveState state = position.makeMove(move);
  std::optional<uint64_t> nodes;
  if (!check_legal || !inCheck(position, opposite(position.sideToMove()))) {
    nodes = perft(position, depth - 1);
  }
  position.undoMove(move, state);
  return nodes;
}

}  // namespace

auto perft(Position& position, int depth) -> uint64_t {
  if (depth <= 0) {
    return 1;
  }

  MoveList moves;
  generatePseudoLegalMoves(position, moves);
  const Color us = position.sideToMove();
  const BitBoard pinned{pinnedPieces(position, us)};
  const bool in_check = inCheck(position, us);

  uint64_t total{0};
  for (const Move move : moves) {
    total +=
        legalSubtreeNodes(position, move, depth, pinned, in_check).value_or(0);
  }
  return total;
}

auto divide(Position& position, int depth)
    -> std::vector<std::pair<Move, uint64_t>> {
  MoveList moves;
  generatePseudoLegalMoves(position, moves);
  const Color us = position.sideToMove();
  const BitBoard pinned{pinnedPieces(position, us)};
  const bool in_check = inCheck(position, us);

  std::vector<std::pair<Move, uint64_t>> result;
  for (const Move move : moves) {
    if (const auto nodes =
            legalSubtreeNodes(position, move, depth, pinned, in_check)) {
      result.emplace_back(move, *nodes);
    }
  }
  return result;
}
