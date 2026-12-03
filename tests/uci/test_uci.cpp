#include <gtest/gtest.h>

#include <chess_ai/board/position.hpp>
#include <chess_ai/uci/move_conv.hpp>
#include <chess_ai/uci/uci.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>

namespace {
constexpr std::string_view STARTPOS{
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
};
constexpr std::string_view AFTER_E4{
    "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1",
};
constexpr std::string_view AFTER_E4_E5{
    "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2",
};

// Feeds `script` to the UCI loop and returns everything it printed.
auto run(std::string_view script) -> std::string {
  std::istringstream in{std::string{script}};
  std::ostringstream out;
  uciLoop(in, out);
  return out.str();
}

// Returns the move after the last "bestmove ", or "" if none was printed.
auto bestMove(const std::string& output) -> std::string {
  constexpr std::string_view KEY{"bestmove "};
  const size_t pos{output.rfind(KEY)};
  if (pos == std::string::npos) {
    return "";
  }
  const size_t begin{pos + KEY.size()};
  return output.substr(begin, output.find('\n', begin) - begin);
}

struct ResponseCase {
  std::string_view name;
  std::string_view script;
  std::string_view expected;
  bool present{};
};

// NOLINTNEXTLINE(readability-identifier-naming) Google GTest uses this name
[[maybe_unused]] void PrintTo(const ResponseCase& param, std::ostream* out) {
  *out << param.name << " '" << param.script << '\'';
}

struct BestMoveCase {
  std::string_view name;
  std::string_view script;
  std::string_view best_move;
};

// NOLINTNEXTLINE(readability-identifier-naming) Google GTest uses this name
[[maybe_unused]] void PrintTo(const BestMoveCase& param, std::ostream* out) {
  *out << param.name << " '" << param.script << '\'';
}

// `fen` is the position the engine should be searching after `script`.
struct LegalCase {
  std::string_view name;
  std::string_view script;
  std::string_view fen;
};

// NOLINTNEXTLINE(readability-identifier-naming) Google GTest uses this name
[[maybe_unused]] void PrintTo(const LegalCase& param, std::ostream* out) {
  *out << param.name << " '" << param.script << '\'';
}

// Each case gets a budget far below `MAX_ELAPSED_MS`; picking the wrong
// clock (or none) instead gives a budget far above it.
constexpr int64_t MAX_ELAPSED_MS{500};
// Appended to every `go` so a broken time limit fails fast instead of
// searching forever (~5 s in debug).
constexpr std::string_view NODE_GUARD{" nodes 4000000\n"};

// `go` is the go line without trailing newline; NODE_GUARD is appended.
struct TimeCase {
  std::string_view name;
  std::string_view position;
  std::string_view go;
};

// NOLINTNEXTLINE(readability-identifier-naming) Google GTest uses this name
[[maybe_unused]] void PrintTo(const TimeCase& param, std::ostream* out) {
  *out << param.name << " '" << param.position << "' '" << param.go << '\'';
}

// `bestmoves` is how many "bestmove " lines `script` must print.
struct BestMoveCountCase {
  std::string_view name;
  std::string_view script;
  size_t bestmoves{};
};

// NOLINTNEXTLINE(readability-identifier-naming) Google GTest uses this name
[[maybe_unused]] void PrintTo(const BestMoveCountCase& param,
                              std::ostream* out) {
  *out << param.name << " '" << param.script << '\'';
}

auto countOf(const std::string& output, std::string_view key) -> size_t {
  size_t count{0};
  for (size_t pos{output.find(key)}; pos != std::string::npos;
       pos = output.find(key, pos + key.size())) {
    ++count;
  }
  return count;
}
}  // namespace

class UciResponseTest : public testing::TestWithParam<ResponseCase> {};

TEST_P(UciResponseTest, OutputContainsExpected) {
  const ResponseCase& param = GetParam();
  const std::string output{run(param.script)};
  EXPECT_EQ(output.find(param.expected) != std::string::npos, param.present)
      << "output:\n"
      << output;
}

INSTANTIATE_TEST_SUITE_P(Responses, UciResponseTest,
                         testing::Values(
                             ResponseCase{
                                 .name = "UciOk",
                                 .script = "uci\n",
                                 .expected = "uciok",
                                 .present = true,
                             },
                             ResponseCase{
                                 .name = "IdName",
                                 .script = "uci\n",
                                 .expected = "id name ",
                                 .present = true,
                             },
                             ResponseCase{
                                 .name = "HashOption",
                                 .script = "uci\n",
                                 .expected = "option name Hash type spin "
                                             "default 16 min 1 max 1024\n",
                                 .present = true,
                             },
                             ResponseCase{
                                 .name = "ReadyOk",
                                 .script = "isready\n",
                                 .expected = "readyok",
                                 .present = true,
                             },
                             ResponseCase{
                                 .name = "UnknownCommandIgnored",
                                 .script = "foo bar\nisready\n",
                                 .expected = "readyok",
                                 .present = true,
                             },
                             ResponseCase{
                                 .name = "QuitStopsLoop",
                                 .script = "quit\nisready\n",
                                 .expected = "readyok",
                                 .present = false,
                             },
                             ResponseCase{
                                 .name = "GoPrintsInfo",
                                 .script = "position startpos\ngo depth 1\n",
                                 .expected = "info depth 1 ",
                                 .present = true,
                             },
                             ResponseCase{
                                 .name = "QuietScoreInCentipawns",
                                 .script = "position startpos\ngo depth 2\n",
                                 .expected = "score cp ",
                                 .present = true,
                             },
                             // Ra8# next move.
                             ResponseCase{
                                 .name = "MateInOneScore",
                                 .script = "position fen 6k1/5ppp/8/8/8/8/8/"
                                           "R5K1 w - - 0 1\ngo depth 2\n",
                                 .expected = "score mate 1 ",
                                 .present = true,
                             },
                             ResponseCase{
                                 .name = "MateScoreNotCentipawns",
                                 .script = "position fen 6k1/5ppp/8/8/8/8/8/"
                                           "R5K1 w - - 0 1\ngo depth 2\n",
                                 .expected = "score cp ",
                                 .present = false,
                             },
                             // Only move a3a4, then Rh1#.
                             ResponseCase{
                                 .name = "MatedInOneScore",
                                 .script = "position fen 7r/8/8/8/8/P7/P1k5/"
                                           "K7 w - - 0 1\ngo depth 3\n",
                                 .expected = "score mate -1 ",
                                 .present = true,
                             },
                             ResponseCase{
                                 .name = "NoLegalMoveScoresZero",
                                 .script = "position fen 7k/5Q2/6K1/8/8/8/8/8 "
                                           "b - - 0 1\ngo depth 2\n",
                                 .expected = "score cp 0 ",
                                 .present = true,
                             }),
                         [](const testing::TestParamInfo<ResponseCase>& info)
                             -> std::string {
                           return std::string(info.param.name);
                         });

TEST(UciLoopTest, EmptyInputPrintsNothing) { EXPECT_EQ(run(""), ""); }

class UciBestMoveTest : public testing::TestWithParam<BestMoveCase> {};

TEST_P(UciBestMoveTest, PrintsExpectedMove) {
  const BestMoveCase& param = GetParam();
  EXPECT_EQ(bestMove(run(param.script)), param.best_move);
}

INSTANTIATE_TEST_SUITE_P(
    BestMoves, UciBestMoveTest,
    testing::Values(
        BestMoveCase{
            .name = "BackRankMateFromFen",
            .script = "position fen 6k1/5ppp/8/8/8/8/8/R5K1 w - - 0 1\n"
                      "go depth 2\n",
            .best_move = "a1a8",
        },
        BestMoveCase{
            .name = "FenWithMoves",
            .script = "position fen 6k1/5ppp/8/8/8/8/8/R5K1 w - - 0 1 "
                      "moves a1a2 g8h8\n"
                      "go depth 2\n",
            .best_move = "a2a8",
        },
        BestMoveCase{
            .name = "StartposWithMovesFoolsMate",
            .script = "position startpos moves f2f3 e7e5 g2g4\n"
                      "go depth 2\n",
            .best_move = "d8h4",
        },
        BestMoveCase{
            .name = "CheckmatedPrintsNullMove",
            .script = "position fen rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/"
                      "RNBQKBNR w KQkq - 1 3\n"
                      "go depth 2\n",
            .best_move = "0000",
        },
        BestMoveCase{
            .name = "StalematedPrintsNullMove",
            .script = "position fen 7k/5Q2/6K1/8/8/8/8/8 b - - 0 1\n"
                      "go depth 2\n",
            .best_move = "0000",
        }),
    [](const testing::TestParamInfo<BestMoveCase>& info) -> std::string {
      return std::string(info.param.name);
    });

class UciLegalMoveTest : public testing::TestWithParam<LegalCase> {};

TEST_P(UciLegalMoveTest, BestMoveLegalInExpectedPosition) {
  const LegalCase& param = GetParam();
  const std::string output{run(param.script)};
  const std::string move{bestMove(output)};
  ASSERT_FALSE(move.empty()) << "no bestmove in output:\n" << output;
  const Position pos(param.fen);
  EXPECT_TRUE(uciToMove(pos, move).has_value())
      << "bestmove " << move << " illegal in " << param.fen;
}

INSTANTIATE_TEST_SUITE_P(
    LegalMoves, UciLegalMoveTest,
    testing::Values(
        LegalCase{
            .name = "DefaultPositionIsStartpos",
            .script = "go depth 1\n",
            .fen = STARTPOS,
        },
        LegalCase{
            .name = "StartposWithMoves",
            .script = "position startpos moves e2e4 e7e5\ngo depth 3\n",
            .fen = AFTER_E4_E5,
        },
        LegalCase{
            .name = "IllegalMoveStopsApplying",
            .script = "position startpos moves e2e4 e2e4 e7e5\ngo depth 1\n",
            .fen = AFTER_E4,
        },
        LegalCase{
            .name = "UciNewGameResets",
            .script = "position startpos moves e2e4\nucinewgame\n"
                      "go depth 1\n",
            .fen = STARTPOS,
        },
        LegalCase{
            .name = "SecondGoUsesSamePosition",
            .script = "position startpos moves e2e4\ngo depth 2\n"
                      "go depth 1\n",
            .fen = AFTER_E4,
        },
        LegalCase{
            .name = "SetHash",
            .script = "setoption name Hash value 1\ngo depth 3\n",
            .fen = STARTPOS,
        },
        LegalCase{
            .name = "SetHashClamped",
            .script = "setoption name Hash value 0\ngo depth 3\n",
            .fen = STARTPOS,
        },
        LegalCase{
            .name = "SetHashBadValueIgnored",
            .script = "setoption name Hash value x\ngo depth 3\n",
            .fen = STARTPOS,
        },
        LegalCase{
            .name = "UnknownOptionIgnored",
            .script = "setoption name Foo value 1\ngo depth 1\n",
            .fen = STARTPOS,
        },
        // Resize must wait for the running search, which reads the table.
        LegalCase{
            .name = "SetHashDuringSearch",
            .script = "go infinite\nsetoption name Hash value 2\n"
                      "go depth 2\n",
            .fen = STARTPOS,
        },
        LegalCase{
            .name = "DepthZeroClampedToOne",
            .script = "go depth 0\n",
            .fen = STARTPOS,
        },
        LegalCase{
            .name = "MoveTime",
            .script = "go movetime 200\n",
            .fen = STARTPOS,
        },
        LegalCase{
            .name = "ClockWithDepth",
            .script = "go wtime 1000 btime 1000 winc 0 binc 0 depth 1\n",
            .fen = STARTPOS,
        },
        LegalCase{
            .name = "BlackClock",
            .script = "position startpos moves e2e4\n"
                      "go wtime 1000 btime 1000\n",
            .fen = AFTER_E4,
        },
        LegalCase{
            .name = "NegativeClock",
            .script = "go wtime -100 btime -100\n",
            .fen = STARTPOS,
        },
        // Depth 1 always completes, so a stopped search still has a move.
        LegalCase{
            .name = "InfiniteThenStop",
            .script = "position startpos moves e2e4\ngo infinite\nstop\n",
            .fen = AFTER_E4,
        },
        LegalCase{
            .name = "InfiniteThenQuit",
            .script = "position startpos moves e2e4\ngo infinite\nquit\n",
            .fen = AFTER_E4,
        },
        // EOF during `go infinite` must stop the search, not hang.
        LegalCase{
            .name = "InfiniteThenEof",
            .script = "position startpos moves e2e4\ngo infinite\n",
            .fen = AFTER_E4,
        },
        // Without `stop`, depth 12 would take far too long in debug.
        LegalCase{
            .name = "StopCutsDepthSearch",
            .script = "position startpos moves e2e4\ngo depth 12\nstop\n",
            .fen = AFTER_E4,
        },
        LegalCase{
            .name = "GoStopsRunningSearch",
            .script = "go infinite\nposition startpos moves e2e4\n"
                      "go depth 1\n",
            .fen = AFTER_E4,
        }),
    [](const testing::TestParamInfo<LegalCase>& info) -> std::string {
      return std::string(info.param.name);
    });

class UciTimeTest : public testing::TestWithParam<TimeCase> {};

TEST_P(UciTimeTest, ReturnsWithinBudget) {
  const TimeCase& param = GetParam();
  const std::string script = std::string{param.position} + "\n" +
                             std::string(param.go) + std::string(NODE_GUARD);
  const auto start = std::chrono::steady_clock::now();
  const std::string output{run(script)};
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - start);
  EXPECT_FALSE(bestMove(output).empty()) << "output:\n" << output;
  EXPECT_LT(elapsed.count(), MAX_ELAPSED_MS) << "output:\n" << output;
}

INSTANTIATE_TEST_SUITE_P(
    TimeBudgets, UciTimeTest,
    testing::Values(
        // Budget 1000 / 30 ms; black's clock would give ~33 s.
        TimeCase{
            .name = "UsesWhiteClock",
            .position = "position startpos",
            .go = "go wtime 1000 btime 1000000",
        },
        // Budget 1000 / 30 ms; white's clock would give ~33 s.
        TimeCase{
            .name = "UsesBlackClock",
            .position = "position startpos moves e2e4",
            .go = "go wtime 1000000 btime 1000",
        },
        // time - overhead < 0: budget clamps to 1 ms.
        TimeCase{
            .name = "NegativeClock",
            .position = "position startpos",
            .go = "go wtime -100 btime -100",
        },
        // 60 / 30 + 100000 / 2 ms capped to 60 - 50 = 10 ms.
        TimeCase{
            .name = "IncrementCappedByClock",
            .position = "position startpos",
            .go = "go wtime 60 btime 60 winc 100000 binc 100000",
        },
        // movetime wins over clock that would give ~33 s.
        TimeCase{
            .name = "MoveTimeOverridesClock",
            .position = "position startpos",
            .go = "go movetime 50 wtime 1000000 btime 1000000",
        },
        // Budget 30000 / 300 ms; default 30 moves would give 1 s.
        TimeCase{
            .name = "MovesToGo",
            .position = "position startpos",
            .go = "go wtime 30000 btime 30000 movestogo 300",
        }),
    [](const testing::TestParamInfo<TimeCase>& info) -> std::string {
      return std::string(info.param.name);
    });

class UciBestMoveCountTest : public testing::TestWithParam<BestMoveCountCase> {
};

TEST_P(UciBestMoveCountTest, PrintsExpectedNumberOfBestMoves) {
  const BestMoveCountCase& param = GetParam();
  const std::string output{run(param.script)};
  EXPECT_EQ(countOf(output, "bestmove "), param.bestmoves) << "output:\n"
                                                           << output;
}

INSTANTIATE_TEST_SUITE_P(
    BestMoveCounts, UciBestMoveCountTest,
    testing::Values(
        BestMoveCountCase{
            .name = "InfiniteThenStop",
            .script = "go infinite\nstop\n",
            .bestmoves = 1,
        },
        BestMoveCountCase{
            .name = "InfiniteThenEof",
            .script = "go infinite\n",
            .bestmoves = 1,
        },
        // `stop` after a finished search must not print a second move.
        BestMoveCountCase{
            .name = "StopAfterFinishedSearch",
            .script = "go depth 1\nstop\n",
            .bestmoves = 1,
        },
        BestMoveCountCase{
            .name = "RepeatedStop",
            .script = "go infinite\nstop\nstop\n",
            .bestmoves = 1,
        },
        BestMoveCountCase{
            .name = "StopWithoutSearch",
            .script = "stop\n",
            .bestmoves = 0,
        },
        // A new `go` ends the running search, which still reports its move.
        BestMoveCountCase{
            .name = "GoWhileInfinite",
            .script = "go infinite\ngo depth 1\n",
            .bestmoves = 2,
        }),
    [](const testing::TestParamInfo<BestMoveCountCase>& info) -> std::string {
      return std::string(info.param.name);
    });

// UCI requires `readyok` at once while searching; during `go infinite` no
// `bestmove` may come before `stop`.
TEST(UciLoopTest, ReadyOkDuringInfiniteSearch) {
  const std::string output{run("go infinite\nisready\nstop\n")};
  const size_t ready{output.find("readyok")};
  const size_t best{output.find("bestmove ")};
  ASSERT_NE(ready, std::string::npos) << "output:\n" << output;
  ASSERT_NE(best, std::string::npos) << "output:\n" << output;
  EXPECT_LT(ready, best) << "output:\n" << output;
}
