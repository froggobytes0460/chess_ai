#include <gtest/gtest.h>

#include <chess_ai/board/position.hpp>
#include <chess_ai/core/bitops.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/movegen/movegen.hpp>
#include <initializer_list>
#include <ostream>
#include <string_view>

namespace {
struct AttackersToCase {
  std::string_view name;
  std::string_view fen;
  Square sq;
  BitBoard removed;  // squares cleared from the occupancy passed in
  BitBoard expected;
};

// NOLINTNEXTLINE(readability-identifier-naming) GoogleTest looks up this name.
[[maybe_unused]] auto PrintTo(const AttackersToCase& param, std::ostream* out)
    -> void {
  *out << param.name << " [" << param.fen << ']';
}

auto squares(std::initializer_list<Square> list) -> BitBoard {
  BitBoard bb{0};
  for (const Square sq : list) {
    bb |= squareBitboard(sq);
  }
  return bb;
}

// Pawn c3, knight f3 (white) and pawn e5, rook d8 (black) hit d4. Bishop a1 is
// blocked by c3, queen g7 by e5.
constexpr std::string_view MIXED_FEN{"3r3k/6q1/8/4p3/8/2P2N2/8/B3K3 w - - 0 1"};
}  // namespace

class AttackersToTest : public testing::TestWithParam<AttackersToCase> {};

TEST_P(AttackersToTest, ReturnsBothColorsAttackers) {
  const AttackersToCase& param = GetParam();
  const Position pos(param.fen);
  EXPECT_EQ(attackersTo(pos, param.sq, pos.occupiedAll() & ~param.removed),
            param.expected);
}

using enum Square;

INSTANTIATE_TEST_SUITE_P(
    Positions, AttackersToTest,
    testing::Values(
        AttackersToCase{
            .name = "Mixed",
            .fen = MIXED_FEN,
            .sq = D4,
            .removed = 0,
            .expected = squares({C3, F3, E5, D8}),
        },
        AttackersToCase{
            // Sliders see through removed squares; removed pieces stay in.
            .name = "XrayThroughRemovedBlockers",
            .fen = MIXED_FEN,
            .sq = D4,
            .removed = squares({C3, E5}),
            .expected = squares({A1, C3, F3, E5, G7, D8}),
        },
        AttackersToCase{
            .name = "Kings",
            .fen = "8/8/8/8/8/8/3k4/4K3 w - - 0 1",
            .sq = D1,
            .removed = 0,
            .expected = squares({E1, D2}),
        }));
