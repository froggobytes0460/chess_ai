#include <gtest/gtest.h>

#include <chess_ai/board/position.hpp>
#include <chess_ai/core/move_list.hpp>
#include <chess_ai/movegen/movegen.hpp>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <string_view>

namespace {
struct LegalGenCase {
  std::string_view name;
  std::string_view fen;
  size_t expected;
};

// NOLINTNEXTLINE(readability-identifier-naming) Google GTest uses this name
[[maybe_unused]] void PrintTo(const LegalGenCase& param, std::ostream* out) {
  *out << param.name << " [" << param.fen << ']';
}

class LegalGenTest : public ::testing::TestWithParam<LegalGenCase> {};
}  // namespace

TEST_P(LegalGenTest, CountMatchesPerftDepthOne) {
  Position pos{GetParam().fen};
  const std::string fen_before = pos.toFEN();
  const uint64_t key_before{pos.zobristKey()};

  MoveList moves;
  generateLegalMoves(pos, moves);

  EXPECT_EQ(moves.size(), GetParam().expected);
  EXPECT_EQ(pos.toFEN(), fen_before);
  EXPECT_EQ(pos.zobristKey(), key_before);
}

INSTANTIATE_TEST_SUITE_P(
    Legal, LegalGenTest,
    ::testing::Values(
        LegalGenCase{
            .name = "StartPosition",
            .fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
            .expected = 20,
        },
        LegalGenCase{
            .name = "Kiwipete",
            .fen = "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w "
                   "KQkq - 0 1",
            .expected = 48,
        },
        LegalGenCase{
            .name = "PerftPosition3",
            .fen = "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
            .expected = 14,
        },
        LegalGenCase{
            .name = "PerftPosition4",
            .fen = "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq "
                   "- 0 1",
            .expected = 6,
        },
        LegalGenCase{
            .name = "PerftPosition5",
            .fen = "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8",
            .expected = 44,
        },
        LegalGenCase{
            .name = "Checkmate",
            .fen =
                "rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/RNBQKBNR w KQkq - 1 3",
            .expected = 0,
        },
        LegalGenCase{
            .name = "Stalemate",
            .fen = "7k/5Q2/6K1/8/8/8/8/8 b - - 0 1",
            .expected = 0,
        }),
    [](const ::testing::TestParamInfo<LegalGenCase>& info) -> std::string {
      return std::string(info.param.name);
    });
