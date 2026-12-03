#include <algorithm>
#include <atomic>
#include <charconv>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/move_list.hpp>
#include <chess_ai/movegen/movegen.hpp>
#include <chess_ai/nnue/training_data.hpp>
#include <chess_ai/search/search.hpp>
#include <chess_ai/search/tt.hpp>
#include <chrono>
#include <concepts>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <random>
#include <span>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

namespace {
constexpr int OPENING_PLIES{8};
constexpr int MAX_GAME_PLIES{400};
constexpr int32_t MAX_OPENING_SCORE{1000};
// Win adjudication: |score| >= WIN_ADJ_SCORE, same winner, for WIN_ADJ_PLIES
// consecutive plies. Threshold stays near KQ vs K eval (~1050): engine can
// not mate there within the node budget and would draw by 50-move rule.
constexpr int32_t WIN_ADJ_SCORE{1000};
constexpr int WIN_ADJ_PLIES{6};
constexpr std::string_view START_FEN{
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"};

constexpr size_t MAX_THREADS{256};
constexpr size_t MAX_HASH_MB{1024};
constexpr auto PROGRESS_INTERVAL{std::chrono::seconds{2}};
constexpr auto POLL_INTERVAL{std::chrono::milliseconds{100}};
constexpr int EXIT_INTERRUPTED{130};  // shell convention: 128 + SIGINT

constexpr std::string_view USAGE{
    "usage: datagen [--games N] [--threads N] [--nodes N] [--seed N]\n"
    "               [--hash MB] [--out DIR]\n"
    "  --games    games to play in total (default 100)\n"
    "  --threads  worker threads (default: hardware threads, max 256)\n"
    "  --nodes    search node limit per move (default 6144)\n"
    "  --seed     base seed; thread i uses seed + i (default 1)\n"
    "  --hash     TT size per thread in MB (default 4, max 1024)\n"
    "  --out      output directory, gets data_<i>.bin (default data)\n"
    "Refuses to overwrite existing data_<i>.bin files. Ctrl-C finishes\n"
    "current games and exits cleanly; a second Ctrl-C kills.\n"};

// Set from the signal handler; workers stop claiming games once it is set.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
std::atomic<bool> interrupted{false};
static_assert(std::atomic<bool>::is_always_lock_free,
              "signal handler needs lock-free atomic");

void onSignal(int sig) {
  interrupted.store(true, std::memory_order_relaxed);
  std::signal(sig, SIG_DFL);  // second signal terminates immediately
}

struct Progress {
  std::atomic<uint64_t> claimed{0};    // games handed out (enforces target)
  std::atomic<uint64_t> games{0};      // games finished + written
  std::atomic<uint64_t> positions{0};  // records written
  std::atomic<size_t> active{0};       // workers still running
  std::atomic<bool> failed{false};     // a worker hit an I/O or other error
};

struct DatagenConfig {
  uint64_t nodes{6144};
  uint64_t games{100};
  uint64_t seed{1};
  size_t tt_mb{4};
  size_t threads{std::max(1U, std::thread::hardware_concurrency())};
  std::filesystem::path out_dir{"data"};
};

template <std::integral T>
auto parseNumber(std::string_view text, T& value) -> bool {
  const char* first = std::to_address(text.begin());
  const char* end = std::to_address(text.end());
  const auto [ptr, ec] = std::from_chars(first, end, value);
  return !text.empty() && ec == std::errc{} && ptr == end;
}

auto playGame(Position& pos, TranspositionTable& tt, std::mt19937_64& rng,
              uint64_t nodes, std::vector<PackedRecord>& records) -> bool {
  pos = Position(START_FEN);
  tt.clear();
  records.clear();

  for (int ply{0}; ply < OPENING_PLIES; ++ply) {
    MoveList moves;
    generateLegalMoves(pos, moves);
    if (moves.size() == 0) {
      return false;
    }
    (void)pos.makeMove(moves[rng() % moves.size()]);
  }
  std::atomic<bool> stop{false};
  GameResult result{GameResult::DRAW};
  int win_streak{0};  // signed: > 0 white winning, < 0 black winning
  for (int ply{0}; ply < MAX_GAME_PLIES; ++ply) {
    const Color stm = pos.sideToMove();
    MoveList moves;
    generateLegalMoves(pos, moves);
    if (moves.size() == 0) {
      if (inCheck(pos, stm)) {
        result =
            stm == Color::WHITE ? GameResult::BLACK_WIN : GameResult::WHITE_WIN;
      }
      break;  // stalemate stays DRAW
    }
    if (pos.halfMoveClock() >= 100 || pos.isRepetition() ||
        pos.isInsufficientMaterial()) {
      break;
    }
    stop.store(false,
               std::memory_order_relaxed);  // search sets it on node limit
    const SearchResult sr = search(pos, {.nodes = nodes}, tt, stop);
    if (ply == 0 && std::abs(sr.score) > MAX_OPENING_SCORE) {
      return false;
    }
    if (!inCheck(pos, stm) && !sr.best_move.isCapture() &&
        !sr.best_move.isPromotion() && std::abs(sr.score) < MATE - MAX_PLY) {
      records.emplace_back(pos, static_cast<int16_t>(sr.score));
    }
    const int32_t white_score{stm == Color::WHITE ? sr.score : -sr.score};
    if (white_score >= WIN_ADJ_SCORE) {
      win_streak = win_streak > 0 ? win_streak + 1 : 1;
    } else if (white_score <= -WIN_ADJ_SCORE) {
      win_streak = win_streak < 0 ? win_streak - 1 : -1;
    } else {
      win_streak = 0;
    }
    if (std::abs(win_streak) >= WIN_ADJ_PLIES) {
      result = win_streak > 0 ? GameResult::WHITE_WIN : GameResult::BLACK_WIN;
      break;
    }
    (void)pos.makeMove(sr.best_move);
  }
  for (PackedRecord& r : records) {
    r.setResult(result);
  }
  return true;
}
// false = game discarded (bad opening); true = records filled + result set

void reportError(size_t id, std::string_view what) {
  std::cerr << std::format("worker {}: error: {}\n", id, what);
}

void runWorker(size_t id, const DatagenConfig& cfg, std::ofstream& out,
               Progress& progress) {
  try {
    Position pos;
    TranspositionTable tt{cfg.tt_mb};
    std::mt19937_64 rng{cfg.seed + id};
    std::vector<PackedRecord> records;
    records.reserve(MAX_GAME_PLIES);

    while (!interrupted.load(std::memory_order_relaxed) &&
           !progress.failed.load(std::memory_order_relaxed) &&
           progress.claimed.fetch_add(1, std::memory_order_relaxed) <
               cfg.games) {
      while (!playGame(pos, tt, rng, cfg.nodes, records)) {
      }  // bad opening: retry, slot stays claimed
      writeRecords(out, records);
      if (!out) {
        reportError(id, "write failed (disk full?)");
        progress.failed.store(true, std::memory_order_relaxed);
        break;
      }
      progress.positions.fetch_add(records.size(), std::memory_order_relaxed);
      progress.games.fetch_add(1, std::memory_order_relaxed);
    }
    out.flush();
    if (!out) {
      reportError(id, "flush failed");
      progress.failed.store(true, std::memory_order_relaxed);
    }
  } catch (const std::exception& e) {
    reportError(id, e.what());
    progress.failed.store(true, std::memory_order_relaxed);
  }
  progress.active.fetch_sub(1, std::memory_order_release);
}

enum class ParseResult : uint8_t { OK, HELP, ERROR };

auto parseArgs(std::span<const char* const> args, DatagenConfig& cfg)
    -> ParseResult {
  for (size_t i{1}; i < args.size(); i += 2) {
    const std::string_view key{args[i]};
    if (key == "--help" || key == "-h") {
      return ParseResult::HELP;
    }
    if (i + 1 >= args.size()) {
      std::cerr << "missing value for " << key << '\n';
      return ParseResult::ERROR;
    }
    const std::string_view val{args[i + 1]};
    bool ok{true};
    if (key == "--games") {
      ok = parseNumber(val, cfg.games) && cfg.games > 0;
    } else if (key == "--threads") {
      ok = parseNumber(val, cfg.threads) && cfg.threads > 0 &&
           cfg.threads <= MAX_THREADS;
    } else if (key == "--nodes") {
      ok = parseNumber(val, cfg.nodes) && cfg.nodes > 0;
    } else if (key == "--seed") {
      ok = parseNumber(val, cfg.seed);
    } else if (key == "--hash") {
      ok = parseNumber(val, cfg.tt_mb) && cfg.tt_mb > 0 &&
           cfg.tt_mb <= MAX_HASH_MB;
    } else if (key == "--out") {
      ok = !val.empty();
      cfg.out_dir = val;
    } else {
      std::cerr << "unknown option: " << key << '\n';
      return ParseResult::ERROR;
    }
    if (!ok) {
      std::cerr << "bad value for " << key << ": " << val << '\n';
      return ParseResult::ERROR;
    }
  }
  return ParseResult::OK;
}

auto outputPath(const DatagenConfig& cfg, size_t id) -> std::filesystem::path {
  return cfg.out_dir / std::format("data_{}.bin", id);
}

// Creates the output directory and opens one file per worker. Refuses to
// overwrite existing data, so a rerun cannot silently destroy earlier output.
auto openOutputs(const DatagenConfig& cfg, std::vector<std::ofstream>& files)
    -> bool {
  std::error_code ec;
  std::filesystem::create_directories(cfg.out_dir, ec);
  if (ec) {
    std::cerr << "cannot create " << cfg.out_dir << ": " << ec.message()
              << '\n';
    return false;
  }
  for (size_t id{0}; id < cfg.threads; ++id) {
    if (std::filesystem::exists(outputPath(cfg, id), ec)) {
      std::cerr << outputPath(cfg, id)
                << " exists; refusing to overwrite (use another --out)\n";
      return false;
    }
  }
  files.reserve(cfg.threads);
  for (size_t id{0}; id < cfg.threads; ++id) {
    files.emplace_back(outputPath(cfg, id), std::ios::binary);
    if (!files.back().is_open()) {
      std::cerr << "cannot open " << outputPath(cfg, id) << '\n';
      return false;
    }
  }
  return true;
}

void printProgress(const Progress& progress, const DatagenConfig& cfg,
                   std::chrono::steady_clock::time_point start) {
  const std::chrono::duration<double> elapsed{
      std::chrono::steady_clock::now() - start,
  };
  const uint64_t games{progress.games.load(std::memory_order_relaxed)};
  const uint64_t positions{progress.positions.load(std::memory_order_relaxed)};
  const double secs{std::max(elapsed.count(), 1e-9)};
  std::cerr << std::format(
      "{:>6.0f}s  games {}/{}  positions {}  {:.0f} pos/s  {:.2f} games/s\n",
      elapsed.count(), games, cfg.games, positions,
      static_cast<double>(positions) / secs, static_cast<double>(games) / secs);
}
}  // namespace

auto main(int argc, const char* argv[]) -> int {
  DatagenConfig cfg;
  switch (parseArgs({argv, static_cast<size_t>(argc)}, cfg)) {
    case ParseResult::OK:
      break;
    case ParseResult::HELP:
      std::cout << USAGE;
      return 0;
    case ParseResult::ERROR:
      std::cerr << USAGE;
      return 1;
  }

  std::vector<std::ofstream> files;
  if (!openOutputs(cfg, files)) {
    return 1;
  }
  std::signal(SIGINT, onSignal);
  std::signal(SIGTERM, onSignal);

  std::cerr << std::format(
      "datagen: {} games, {} threads, {} nodes/move, {} MB hash/thread, "
      "seeds {}..{}, out {}\n",
      cfg.games, cfg.threads, cfg.nodes, cfg.tt_mb, cfg.seed,
      cfg.seed + cfg.threads - 1, cfg.out_dir.string());

  Progress progress;
  progress.active.store(cfg.threads, std::memory_order_relaxed);
  const auto start = std::chrono::steady_clock::now();
  {
    std::vector<std::jthread> workers;
    workers.reserve(cfg.threads);
    for (size_t id{0}; id < cfg.threads; ++id) {
      workers.emplace_back(runWorker, id, std::cref(cfg), std::ref(files[id]),
                           std::ref(progress));
    }
    auto last_print = start;
    while (progress.active.load(std::memory_order_acquire) > 0) {
      std::this_thread::sleep_for(POLL_INTERVAL);
      if (std::chrono::steady_clock::now() - last_print >= PROGRESS_INTERVAL) {
        last_print = std::chrono::steady_clock::now();
        printProgress(progress, cfg, start);
      }
    }
  }  // jthreads join here; files close (and flush) when `files` goes out
  printProgress(progress, cfg, start);

  if (progress.failed.load(std::memory_order_relaxed)) {
    std::cerr << "datagen: failed; finished games are intact\n";
    return 1;
  }
  if (interrupted.load(std::memory_order_relaxed)) {
    std::cerr << "datagen: interrupted; finished games are intact\n";
    return EXIT_INTERRUPTED;
  }
  return 0;
}
