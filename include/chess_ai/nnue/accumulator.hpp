#ifndef CHESS_AI_NNUE_ACCUMULATOR_HPP
#define CHESS_AI_NNUE_ACCUMULATOR_HPP

#include <array>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/nnue/features.hpp>
#include <chess_ai/nnue/network.hpp>
#include <cstdint>

struct Accumulator {
  alignas(64) std::array<FtRow, 2> values{};  // indexed by Color (perspective)
};

void refresh(const Network& net, const Position& pos, Accumulator& acc);
[[nodiscard]] auto forward(const Network& net, const Accumulator& acc,
                           Color stm) -> int32_t;  // cp, stm perspective

// Sets `child` to `parent` updated for `move`, so it equals `refresh` of
// `pos_after` (the position after `move`). `captured` = `MoveState::captured`.
void update(const Network& net, const Accumulator& parent, Accumulator& child,
            const Position& pos_after, Move move, Piece captured);

#endif  // !CHESS_AI_NNUE_ACCUMULATOR_HPP
