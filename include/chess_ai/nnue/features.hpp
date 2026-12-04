#ifndef CHESS_AI_NNUE_FEATURES_HPP
#define CHESS_AI_NNUE_FEATURES_HPP

#include <chess_ai/core/types.hpp>

constexpr int NUM_FEATURES{768};
constexpr int HIDDEN_SIZE{256};

[[nodiscard]] constexpr auto featureIndex(Color perspective, Piece piece,
                                          Square sq) -> int {
  const int side{colorOf(piece) == perspective ? 0 : 384};
  const int type{static_cast<int>(typeOf(piece)) * 64};
  const int raw_sq{static_cast<int>(sq)};
  const int square{perspective == Color::WHITE ? raw_sq : raw_sq ^ 56};
  return side + type + square;
}

#endif  // !CHESS_AI_NNUE_FEATURES_HPP
