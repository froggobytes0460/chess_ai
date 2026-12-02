#include "zobrist_key.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <random>

namespace {
constexpr uint64_t RANDOM_SEED{0X00EF306E22F98FD4};

struct ZobristKeys {
  std::array<std::array<std::array<uint64_t, 64>, 6>, 2> piece{};
  std::array<uint64_t, 16> castling_rights{};
  std::array<uint64_t, 8> en_passant{};
  uint64_t side_to_move{};
};

auto makeKeys() -> ZobristKeys {
  // NOLINTNEXTLINE(bugprone-random-generator-seed)
  std::mt19937_64 prng(RANDOM_SEED);
  const auto next = [&prng]() -> uint64_t { return prng(); };

  // Draw order fixes key values: side to move, pieces, castling, en passant.
  ZobristKeys keys;
  keys.side_to_move = prng();
  for (auto& by_type : keys.piece) {
    for (auto& by_square : by_type) {
      std::ranges::generate(by_square, next);
    }
  }
  std::ranges::generate(keys.castling_rights, next);
  std::ranges::generate(keys.en_passant, next);
  return keys;
}

// Built on first use (thread-safe static init); after that each access costs
// only the guard check.
auto keys() -> const ZobristKeys& {
  static const ZobristKeys instance{makeKeys()};
  return instance;
}
}  // namespace

auto getZobristKeysForPieces()
    -> const std::array<std::array<std::array<uint64_t, 64>, 6>, 2>& {
  return keys().piece;
}

auto getZobristKeysForCastlingRights() -> const std::array<uint64_t, 16>& {
  return keys().castling_rights;
}

auto getZobristKeysForEnPassant() -> const std::array<uint64_t, 8>& {
  return keys().en_passant;
}

auto getZobristKeyForSideToMove() -> const uint64_t& {
  return keys().side_to_move;
}
