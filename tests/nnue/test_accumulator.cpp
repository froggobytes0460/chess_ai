#include <gtest/gtest.h>

#include <cctype>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/core/move_list.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/movegen/movegen.hpp>
#include <chess_ai/nnue/accumulator.hpp>
#include <chess_ai/nnue/network.hpp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <ostream>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Set by tests/CMakeLists.txt. Fallback only for tools without that define
// (clang-tidy reads build/trainer/compile_commands.json, which has no tests).
#ifndef NET_PATH
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage)
#define NET_PATH ""
#endif

namespace {
// Network is ~400 KB, so heap, not stack. Path set by tests/CMakeLists.txt.
auto loadTestNet() -> std::unique_ptr<Network> {
  std::ifstream in{std::filesystem::path{NET_PATH}, std::ios::binary};
  if (!in) {
    throw std::runtime_error{std::string{"cannot open "} + NET_PATH};
  }
  const std::vector<char> chars{std::istreambuf_iterator<char>{in},
                                std::istreambuf_iterator<char>{}};
  std::vector<std::byte> bytes(chars.size());
  std::memcpy(bytes.data(), chars.data(), chars.size());
  auto net{std::make_unique<Network>()};
  loadNetwork(bytes, *net);
  return net;
}

// Loaded once per test binary.
auto testNet() -> const Network& {
  static const std::unique_ptr<Network> net{loadTestNet()};
  return *net;
}

auto evalFen(std::string_view fen) -> int32_t {
  const Position pos{fen};
  Accumulator acc;
  refresh(testNet(), pos, acc);
  return forward(testNet(), acc, pos.sideToMove());
}

auto swapCase(char c) -> char {
  const auto u{static_cast<unsigned char>(c)};
  return static_cast<char>(std::isupper(u) != 0 ? std::tolower(u)
                                                : std::toupper(u));
}

// Color-flipped FEN: ranks reversed, piece colors swapped, side to move
// swapped. Castling and EP dropped (no effect on eval).
auto mirrorFen(std::string_view fen) -> std::string {
  std::istringstream fields{std::string{fen}};
  std::string board;
  std::string stm;
  fields >> board >> stm;

  std::vector<std::string> ranks;
  for (const auto rank : std::views::split(board, '/')) {
    ranks.emplace_back(rank.begin(), rank.end());
  }
  std::string mirrored;
  for (const auto& rank : std::views::reverse(ranks)) {
    if (!mirrored.empty()) {
      mirrored += '/';
    }
    for (const char c : rank) {
      mirrored += swapCase(c);
    }
  }
  return mirrored + (stm == "w" ? " b" : " w") + " - - 0 1";
}

struct EvalCase {
  const char* name;
  const char* fen;
  // Trainer float forward (tools/train model, nets/run2_e5.pt) with every
  // weight rounded to its export grid (ft * QA, l1.weight * QB, l1.bias *
  // QA * QB, as export_net does), times EVAL_SCALE. Isolates inference from
  // export rounding, which alone moves these evals by up to ~25 cp.
  double trainer_cp;
};

// Integer truncation in forward (/ QA, / (QA * QB)) costs < 1 cp.
constexpr double TOLERANCE_CP{2.0};

auto nameEvalCase(const ::testing::TestParamInfo<EvalCase>& info)
    -> std::string {
  return info.param.name;
}

class AccumulatorTest : public ::testing::TestWithParam<EvalCase> {};
}  // namespace

// Engine integer inference matches trainer float eval of the exported net.
TEST_P(AccumulatorTest, MatchesTrainer) {
  const EvalCase& c{GetParam()};
  EXPECT_NEAR(evalFen(c.fen), c.trainer_cp, TOLERANCE_CP);
}

// Color flip swaps the two perspective accumulators exactly and leaves the
// stm-relative eval unchanged.
TEST_P(AccumulatorTest, ColorFlipIsSymmetric) {
  const Position pos{GetParam().fen};
  const Position flipped{mirrorFen(GetParam().fen)};
  Accumulator acc;
  Accumulator flipped_acc;
  refresh(testNet(), pos, acc);
  refresh(testNet(), flipped, flipped_acc);

  constexpr auto WHITE{static_cast<size_t>(Color::WHITE)};
  constexpr auto BLACK{static_cast<size_t>(Color::BLACK)};
  EXPECT_EQ(acc.values[WHITE], flipped_acc.values[BLACK]);
  EXPECT_EQ(acc.values[BLACK], flipped_acc.values[WHITE]);
  EXPECT_EQ(forward(testNet(), acc, pos.sideToMove()),
            forward(testNet(), flipped_acc, flipped.sideToMove()));
}

INSTANTIATE_TEST_SUITE_P(
    Positions, AccumulatorTest,
    ::testing::Values(
        EvalCase{
            .name = "Startpos",
            .fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
            .trainer_cp = 42.04,
        },
        EvalCase{
            .name = "AfterE4",
            .fen =
                "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1",
            .trainer_cp = -9.84,
        },
        EvalCase{
            .name = "KiwipeteWhite",
            .fen = "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R "
                   "w KQkq - 0 1",
            .trainer_cp = -74.87,
        },
        EvalCase{
            .name = "KiwipeteBlack",
            .fen = "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R "
                   "b KQkq - 0 1",
            .trainer_cp = 125.25,
        },
        EvalCase{
            .name = "BlackQueenDownBlackToMove",
            .fen = "rnb1kbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR b KQkq - 0 1",
            .trainer_cp = -1158.10,
        },
        EvalCase{
            .name = "WhiteQueenDownWhiteToMove",
            .fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNB1KBNR w KQkq - 0 1",
            .trainer_cp = -1158.10,
        },
        EvalCase{
            .name = "Pos3Endgame",
            .fen = "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
            .trainer_cp = 81.54,
        },
        EvalCase{
            .name = "KRvK",
            .fen = "8/8/8/4k3/8/8/8/4K2R w - - 0 1",
            .trainer_cp = 636.76,
        },
        EvalCase{
            .name = "KPvKBlackToMove",
            .fen = "8/8/8/8/4k3/8/4P3/4K3 b - - 0 1",
            .trainer_cp = -217.83,
        }),
    nameEvalCase);

namespace {
struct TreeCase {
  const char* name;
  const char* fen;
  int depth;
};

// NOLINTNEXTLINE(readability-identifier-naming) GoogleTest looks up this name.
[[maybe_unused]] void PrintTo(const TreeCase& c, std::ostream* os) {
  *os << c.name << " depth " << c.depth;
}

auto nameTreeCase(const ::testing::TestParamInfo<TreeCase>& info)
    -> std::string {
  return info.param.name;
}

// Walks every legal line to `depth`, updating `acc` incrementally; counts
// nodes whose incremental accumulator differs from a full refresh and keeps
// the first such position + move for the failure message.
void checkTree(Position& pos, const Accumulator& acc, int depth,
               size_t& mismatches, std::string& first) {
  if (depth == 0) {
    return;
  }
  MoveList moves;
  generateLegalMoves(pos, moves);
  for (const Move move : moves) {
    const std::string before{pos.toFEN()};
    const MoveState state{pos.makeMove(move)};
    Accumulator child;
    update(testNet(), acc, child, pos, move, state.captured);
    Accumulator expected;
    refresh(testNet(), pos, expected);
    if (child.values != expected.values) {
      if (mismatches++ == 0) {
        first = before + " move raw " + std::to_string(move.raw());
      }
    }
    checkTree(pos, child, depth - 1, mismatches, first);
    pos.undoMove(move, state);
  }
}

class IncrementalTest : public ::testing::TestWithParam<TreeCase> {};
}  // namespace

// Incremental update after every legal move equals a full refresh, along
// whole move trees (quiet, captures, en passant, promotions, castling).
TEST_P(IncrementalTest, UpdateMatchesRefresh) {
  const TreeCase& c{GetParam()};
  Position pos{c.fen};
  Accumulator root;
  refresh(testNet(), pos, root);
  size_t mismatches{0};
  std::string first;
  checkTree(pos, root, c.depth, mismatches, first);
  EXPECT_EQ(mismatches, 0) << "first mismatch after: " << first;
}

INSTANTIATE_TEST_SUITE_P(
    Trees, IncrementalTest,
    ::testing::Values(
        TreeCase{
            .name = "Startpos",
            .fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
            .depth = 3,
        },
        // Castling both sides both colors, en passant.
        TreeCase{
            .name = "Kiwipete",
            .fen = "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R "
                   "w KQkq - 0 1",
            .depth = 2,
        },
        // En passant (incl. discovered-check pins).
        TreeCase{
            .name = "Pos3",
            .fen = "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
            .depth = 3,
        },
        // Promotions + capture promotions for both colors.
        TreeCase{
            .name = "Pos4",
            .fen = "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 "
                   "w kq - 0 1",
            .depth = 2,
        },
        // Black en passant capture available immediately.
        TreeCase{
            .name = "BlackEnPassant",
            .fen = "rnbqkbnr/ppp1pppp/8/8/3pP3/8/PPPP1PPP/RNBQKBNR "
                   "b KQkq e3 0 3",
            .depth = 2,
        }),
    nameTreeCase);
