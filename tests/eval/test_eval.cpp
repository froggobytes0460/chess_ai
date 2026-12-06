#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <chess_ai/board/position.hpp>
#include <chess_ai/eval/eval.hpp>
#include <cstdint>
#include <limits>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
// Net scores are not hand-computable, so cases check a range, not a value.
struct EvalCase {
  std::string_view name;
  std::string_view fen;
  int32_t min{std::numeric_limits<int32_t>::min()};
  int32_t max{std::numeric_limits<int32_t>::max()};
};

struct SymmetryCase {
  std::string_view name;
  std::string_view fen;
};

// NOLINTNEXTLINE(readability-identifier-naming) GoogleTest looks up this name.
[[maybe_unused]] auto PrintTo(const EvalCase& param, std::ostream* out)
    -> void {
  *out << param.name << " [" << param.fen << ']';
}

// NOLINTNEXTLINE(readability-identifier-naming) GoogleTest looks up this name.
[[maybe_unused]] auto PrintTo(const SymmetryCase& param, std::ostream* out)
    -> void {
  *out << param.name << " [" << param.fen << ']';
}

auto swapCase(char c) -> char {
  const auto uc{static_cast<unsigned char>(c)};
  if (std::isupper(uc) != 0) {
    return static_cast<char>(std::tolower(uc));
  }
  return static_cast<char>(std::toupper(uc));
}

// Returns `fen` with colors swapped and the board flipped vertically, so the
// result is the same position seen from the other side.
auto mirrorFen(std::string_view fen) -> std::string {
  std::istringstream in{std::string(fen)};
  std::string board;
  std::string side;
  std::string castling;
  std::string en_passant;
  std::string clocks;
  in >> board >> side >> castling >> en_passant;
  std::getline(in, clocks);

  std::vector<std::string> ranks;
  std::istringstream board_in{board};
  for (std::string rank; std::getline(board_in, rank, '/');) {
    std::ranges::transform(rank, rank.begin(), swapCase);
    ranks.push_back(rank);
  }
  std::ranges::reverse(ranks);
  std::string mirrored;
  for (const std::string& rank : ranks) {
    if (!mirrored.empty()) {
      mirrored += '/';
    }
    mirrored += rank;
  }

  if (castling != "-") {
    std::ranges::transform(castling, castling.begin(), swapCase);
  }
  if (en_passant != "-") {
    en_passant[1] = en_passant[1] == '3' ? '6' : '3';
  }
  return mirrored + ' ' + (side == "w" ? "b" : "w") + ' ' + castling + ' ' +
         en_passant + clocks;
}
}  // namespace

class EvalTest : public testing::TestWithParam<EvalCase> {};

TEST_P(EvalTest, ScoresWithinRange) {
  const EvalCase& param = GetParam();
  const Position pos(param.fen);
  const int32_t score{evaluate(pos)};
  EXPECT_GE(score, param.min);
  EXPECT_LE(score, param.max);
}

INSTANTIATE_TEST_SUITE_P(
    Positions, EvalTest,
    testing::Values(
        EvalCase{
            .name = "StartPositionNearEqual",
            .fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
            .min = -100,
            .max = 100},
        EvalCase{.name = "QueenUpIsWinning",
                 .fen = "4k3/8/8/8/8/8/8/3QK3 w - - 0 1",
                 .min = 500},
        EvalCase{.name = "QueenUpSeenFromLosingSide",
                 .fen = "4k3/8/8/8/8/8/8/3QK3 b - - 0 1",
                 .max = -500},
        EvalCase{.name = "RookUpIsWinning",
                 .fen = "4k3/8/8/8/8/8/8/R3K3 w - - 0 1",
                 .min = 300},
        EvalCase{.name = "BlackQueenUpIsLosingForWhite",
                 .fen = "3qk3/8/8/8/8/8/8/4K3 w - - 0 1",
                 .max = -500}),
    [](const testing::TestParamInfo<EvalCase>& info) -> std::string {
      return std::string(info.param.name);
    });

// Failed load throws and keeps the current net.
TEST(EvalFileTest, MissingFileThrowsAndKeepsNet) {
  const Position pos{
      "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"};
  const int32_t before{evaluate(pos)};
  EXPECT_THROW(loadEvalFile("/nonexistent.nnue"), std::runtime_error);
  EXPECT_EQ(evaluate(pos), before);
}

class EvalSymmetryTest : public testing::TestWithParam<SymmetryCase> {};

// Exact: features are side-to-move relative with ranks flipped for black, so a
// color-flipped position gives identical inputs. No `eval(pos) ==
// -eval(side flipped)` check: the net learns a tempo bonus.
TEST_P(EvalSymmetryTest, MirroredPositionScoresSame) {
  const SymmetryCase& param = GetParam();
  const Position pos(param.fen);
  const Position mirrored(mirrorFen(param.fen));
  EXPECT_EQ(evaluate(pos), evaluate(mirrored));
}

INSTANTIATE_TEST_SUITE_P(
    Positions, EvalSymmetryTest,
    testing::Values(
        SymmetryCase{.name = "Kiwipete",
                     .fen = "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/"
                            "R3K2R w KQkq - 0 1"},
        SymmetryCase{.name = "Position3",
                     .fen = "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1"},
        SymmetryCase{.name = "Position4",
                     .fen = "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/"
                            "R2Q1RK1 w kq - 0 1"},
        SymmetryCase{.name = "Position5",
                     .fen = "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/"
                            "RNBQK2R w KQ - 1 8"},
        SymmetryCase{.name = "EnPassantSquare",
                     .fen = "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 2"}),
    [](const testing::TestParamInfo<SymmetryCase>& info) -> std::string {
      return std::string(info.param.name);
    });
