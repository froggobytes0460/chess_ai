// NOLINTBEGIN(performance-avoid-endl)
#include <algorithm>
#include <atomic>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/search/search.hpp>
#include <chess_ai/search/tt.hpp>
#include <chess_ai/uci/bench.hpp>
#include <chess_ai/uci/move_conv.hpp>
#include <chess_ai/uci/uci.hpp>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <istream>
#include <optional>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <syncstream>
#include <thread>

namespace {
constexpr std::string_view START_POS{
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"};
constexpr int64_t MOVE_OVERHEAD_MS{50};
constexpr int64_t DEFAULT_MOVES_TO_GO{30};
constexpr int64_t HASH_DEFAULT_MB{16};
constexpr int64_t HASH_MIN_MB{1};
constexpr int64_t HASH_MAX_MB{1024};

struct Engine {
  Position pos{START_POS};
  TranspositionTable tt{HASH_DEFAULT_MB};
  std::atomic<bool> stop{false};
  std::jthread worker;
  bool infinite{false};
};

template <typename T>
auto readOpt(std::istream& is) -> std::optional<T> {
  T val{};
  if (is >> val) {
    return val;
  }
  if (!is.eof()) {
    is.clear();
    std::string bad_token;
    is >> bad_token;
  }
  return std::nullopt;
}

template <typename T>
auto readOrDefault(std::istream& is, T fallback) -> T {
  return readOpt<T>(is).value_or(fallback);
}

template <std::integral T>
auto readClamped(std::istream& is, T min_val, T max_val, T fallback) -> T {
  if (const auto val{readOpt<T>(is)}) {
    return std::clamp(*val, min_val, max_val);
  }
  return fallback;
}

void stopEngine(Engine& eng) {
  eng.stop = true;
  eng.stop.notify_all();
  if (eng.worker.joinable()) {
    eng.worker.join();
  }
}

auto formatScore(int32_t score) -> std::string {
  if (std::abs(score) < MATE - MAX_PLY) {
    return std::format("cp {}", score);
  }
  const int32_t moves{score > 0 ? (MATE - score + 1) / 2 : -(MATE + score) / 2};
  return std::format("mate {}", moves);
}

void handlePosition(Engine& eng, std::istringstream& args) {
  std::string token;
  args >> token;

  std::string fen;
  if (token == "startpos") {
    fen = START_POS;
    args >> token;
  } else if (token == "fen") {
    while (args >> token && token != "moves") {
      if (!fen.empty()) {
        fen += ' ';
      }
      fen += token;
    }
  } else {
    return;
  }

  eng.pos = Position{fen};

  if (token != "moves") {
    return;
  }
  while (args >> token) {
    const std::optional<Move> move{uciToMove(eng.pos, token)};
    if (!move) {
      break;
    }
    static_cast<void>(eng.pos.makeMove(*move));
  }
}

// `setoption name <id> [value <x>]`; unknown options and bad values ignored.
void handleSetOption(Engine& eng, std::istringstream& args) {
  std::string token;
  std::string name;
  args >> token >> name;
  if (token != "name" || name != "Hash") {
    return;
  }
  if (!(args >> token) || token != "value") {
    return;
  }
  const auto mb{readOpt<int64_t>(args)};
  if (!mb) {
    return;
  }
  stopEngine(eng);
  eng.tt.resize(static_cast<size_t>(std::clamp(*mb, HASH_MIN_MB, HASH_MAX_MB)));
}

void handleBench(Engine& eng, std::istringstream& args, std::ostream& out) {
  int depth{DEFAULT_BENCH_DEPTH};
  std::string token;

  while (args >> token) {
    if (token == "depth") {
      depth = readOrDefault(args, DEFAULT_BENCH_DEPTH);
    }
  }

  stopEngine(eng);
  runBench(out, depth);
}

void handleGo(Engine& eng, std::istringstream& args, std::ostream& out) {
  SearchLimits limits{};
  std::optional<int64_t> wtime;
  std::optional<int64_t> btime;
  std::optional<int64_t> movetime;
  int64_t winc{0};
  int64_t binc{0};
  int64_t movestogo{0};
  std::string token;

  eng.infinite = false;

  while (args >> token) {
    if (token == "depth") {
      limits.depth = readClamped<int>(args, 1, MAX_DEPTH, limits.depth);
    } else if (token == "nodes") {
      limits.nodes = readOrDefault(args, limits.nodes);
    } else if (token == "movetime") {
      movetime = readOpt<int64_t>(args);
    } else if (token == "wtime") {
      wtime = readOpt<int64_t>(args);
    } else if (token == "btime") {
      btime = readOpt<int64_t>(args);
    } else if (token == "winc") {
      winc = readOrDefault<int64_t>(args, 0);
    } else if (token == "binc") {
      binc = readOrDefault<int64_t>(args, 0);
    } else if (token == "movestogo") {
      movestogo = readOrDefault<int64_t>(args, 0);
    } else if (token == "infinite") {
      eng.infinite = true;
    }
  }

  const bool is_white{eng.pos.sideToMove() == Color::WHITE};
  const std::optional<int64_t> time{is_white ? wtime : btime};
  const int64_t inc{is_white ? winc : binc};

  const auto start{std::chrono::steady_clock::now()};
  if (movetime.has_value()) {
    limits.deadline = start + std::chrono::milliseconds(*movetime);
  } else if (time.has_value()) {
    const int64_t mtg{movestogo > 0 ? movestogo : DEFAULT_MOVES_TO_GO};
    int64_t budget{(*time / mtg) + (inc / 2)};
    budget = std::min(budget, *time - MOVE_OVERHEAD_MS);
    budget = std::max<int64_t>(budget, 1);
    limits.deadline = start + std::chrono::milliseconds(budget);
  }

  stopEngine(eng);
  eng.stop = false;
  eng.worker = std::jthread([&eng, &out, copy = eng.pos, limits,
                             infinite = eng.infinite]() mutable -> void {
    const SearchResult res{search(copy, limits, eng.tt, eng.stop)};
    if (infinite) {
      eng.stop.wait(false);
    }
    std::osyncstream sync{out};
    sync << std::format(
                "info depth {} score {} nodes {}\n", res.depth,
                res.best_move == Move{} ? "cp 0" : formatScore(res.score),
                res.nodes)
         << std::format("bestmove {}", res.best_move == Move{}
                                           ? "0000"
                                           : moveToUci(res.best_move))
         << std::endl;
  });
}
}  // namespace

void uciLoop(std::istream& in_stream, std::ostream& out_stream) {
  Engine eng;
  std::string line;

  while (std::getline(in_stream, line)) {
    std::istringstream args{line};
    std::string cmd;
    args >> cmd;

    if (cmd == "uci") {
      std::osyncstream{out_stream}
          << "id name chess_ai\n"
          << "id author Yasir Atiq Mohammed\n"
          << std::format(
                 "option name Hash type spin default "
                 "{} min {} max {}\n",
                 HASH_DEFAULT_MB, HASH_MIN_MB, HASH_MAX_MB)
          << "uciok" << std::endl;
    } else if (cmd == "isready") {
      std::osyncstream{out_stream} << "readyok" << std::endl;
    } else if (cmd == "ucinewgame") {
      stopEngine(eng);
      eng.tt.clear();
      eng.pos = Position{START_POS};
    } else if (cmd == "setoption") {
      handleSetOption(eng, args);
    } else if (cmd == "position") {
      handlePosition(eng, args);
    } else if (cmd == "go") {
      handleGo(eng, args, out_stream);
    } else if (cmd == "bench") {
      handleBench(eng, args, out_stream);
    } else if (cmd == "stop") {
      stopEngine(eng);
    } else if (cmd == "quit") {
      stopEngine(eng);
      break;
    }
  }
  if (eng.infinite) {
    stopEngine(eng);
  }
}
// NOLINTEND(performance-avoid-endl)
