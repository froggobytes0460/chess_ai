#include <gtest/gtest.h>

#include <chess_ai/board/position.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/search/see.hpp>
#include <chess_ai/uci/move_conv.hpp>
#include <cstdint>
#include <optional>
#include <ostream>
#include <string_view>

namespace {
struct SeeCase {
  std::string_view name;
  std::string_view fen;
  std::string_view move;
  int32_t value;  // exact exchange result for the side to move
};

// NOLINTNEXTLINE(readability-identifier-naming) GoogleTest looks up this name.
[[maybe_unused]] auto PrintTo(const SeeCase& param, std::ostream* out) -> void {
  *out << param.name << " [" << param.fen << "] " << param.move;
}
}  // namespace

class SeeTest : public testing::TestWithParam<SeeCase> {};

// `seeGe` holds up to the exact exchange value and fails one centipawn above.
TEST_P(SeeTest, ThresholdMatchesExchangeValue) {
  const SeeCase& param = GetParam();
  const Position pos(param.fen);
  const std::optional<Move> parsed = uciToMove(pos, param.move);
  ASSERT_TRUE(parsed.has_value());
  const Move move = parsed.value_or(Move{});
  EXPECT_TRUE(seeGe(pos, move, param.value));
  EXPECT_FALSE(seeGe(pos, move, param.value + 1));
}

INSTANTIATE_TEST_SUITE_P(Exchanges, SeeTest,
                         testing::Values(
                             SeeCase{
                                 .name = "PawnTakesUndefendedKnight",
                                 .fen = "4k3/8/8/3n4/4P3/8/8/4K3 w - - 0 1",
                                 .move = "e4d5",
                                 .value = 320,
                             },
                             SeeCase{
                                 .name = "PawnTakesDefendedPawn",
                                 .fen = "4k3/8/2p5/3p4/4P3/8/8/4K3 w - - 0 1",
                                 .move = "e4d5",
                                 .value = 0,
                             },
                             SeeCase{
                                 .name = "QueenTakesDefendedPawn",
                                 .fen = "4k3/8/2p5/3p4/8/8/8/3QK3 w - - 0 1",
                                 .move = "d1d5",
                                 .value = -800,
                             },
                             SeeCase{
                                 .name = "RookBatteryXray",
                                 .fen = "3rk3/8/8/3p4/8/8/3R4/3RK3 w - - 0 1",
                                 .move = "d2d5",
                                 .value = 100,
                             },
                             SeeCase{
                                 .name = "EnPassant",
                                 .fen = "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1",
                                 .move = "e5d6",
                                 .value = 100,
                             },
                             SeeCase{
                                 .name = "KingTakesUndefendedPawn",
                                 .fen = "4k3/8/8/8/8/8/3p4/4K3 w - - 0 1",
                                 .move = "e1d2",
                                 .value = 100,
                             },
                             SeeCase{
                                 .name = "KingTakesDefendedPawn",
                                 .fen = "4k3/8/8/8/8/2b5/3p4/4K3 w - - 0 1",
                                 .move = "e1d2",
                                 .value = -19'900,
                             },
                             SeeCase{
                                 .name = "KingCannotRecaptureIntoDefence",
                                 .fen = "8/8/8/4k3/3p4/8/4N3/3RK3 w - - 0 1",
                                 .move = "e2d4",
                                 .value = 100,
                             },
                             SeeCase{
                                 .name = "QuietMoveOntoAttackedSquare",
                                 .fen = "4k3/8/2p5/8/8/8/8/3QK3 w - - 0 1",
                                 .move = "d1d5",
                                 .value = -900,
                             },
                             SeeCase{
                                 .name = "BlackPawnTakesDefendedRook",
                                 .fen = "4k3/8/8/4p3/3R4/2P5/8/4K3 b - - 0 1",
                                 .move = "e5d4",
                                 .value = 400,
                             }));
