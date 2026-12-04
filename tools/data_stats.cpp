#include <algorithm>
#include <argparse/argparse.hpp>
#include <array>
#include <chess_ai/nnue/training_data.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <iostream>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

struct Config {
  size_t samples{5};
  uint64_t seed{1};
  std::vector<std::filesystem::path> files;
};

struct Stats {
  Stats(size_t sample_count, uint64_t seed)
      : max_samples{sample_count}, rng{seed} {
    samples.reserve(max_samples);
  }

  uint64_t count{0};
  std::array<uint64_t, 3>
      results{};  // indexed by GameResult: BLACK_WIN, DRAW, WHITE_WIN
  uint64_t none_results{0};  // must stay 0
  uint64_t big_score{0};     // |score| >= 1000
  uint64_t disagree{0};      // |score| > 300, sign contradicts result
  double score_sum{0};
  double score_sq_sum{0};
  size_t max_samples{0};
  std::vector<PackedRecord> samples;  // uniform reservoir (Algorithm R)
  std::mt19937_64 rng;
};

// Positional input files; each must be a regular file.
auto inputFiles(const argparse::ArgumentParser& program)
    -> std::vector<std::filesystem::path> {
  std::vector<std::filesystem::path> files;
  for (const auto& name : program.get<std::vector<std::string>>("files")) {
    const std::filesystem::path path{name};
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
      throw std::runtime_error{"not a regular file: " + name +
                               (ec ? " (" + ec.message() + ")" : "")};
    }
    files.push_back(path);
  }
  return files;
}

// Fills cfg from the command line; members' initial values are the defaults.
// False = bad arguments, error already printed. --help prints usage and
// exits.
auto parseArgs(std::span<const char* const> args, Config& cfg) -> bool {
  try {
    argparse::ArgumentParser program{"data_stats", "",
                                     argparse::default_arguments::help};
    program.add_description(
        "Streams PackedRecord files with fixed memory; prints record count,\n"
        "W/D/L, score mean/stddev, |score| >= 1000 and score/result\n"
        "disagreement fractions.");
    program.add_epilog(
        "Safe on files datagen is still writing (partial tail record "
        "skipped).");
    program.add_argument("--samples")
        .metavar("N")
        .help("random records printed as FEN")
        .default_value(cfg.samples)
        .store_into(cfg.samples);
    program.add_argument("--seed")
        .metavar("N")
        .help("sampling seed")
        .default_value(cfg.seed)
        .store_into(cfg.seed);
    program.add_argument("files")
        .help("PackedRecord files, e.g. data/data_*.bin")
        .nargs(argparse::nargs_pattern::at_least_one);
    program.parse_args(static_cast<int>(args.size()), args.data());
    cfg.files = inputFiles(program);
    return true;
  } catch (const std::exception& e) {
    std::cerr << std::format(
        "data_stats: {}\nrun 'data_stats --help' for usage\n", e.what());
    return false;
  }
}

void accumulate(Stats& stats, const PackedRecord& record) {
  const GameResult result{record.result()};
  const int score{record.whiteScore()};
  if (result == GameResult::NONE) {
    ++stats.none_results;
  } else {
    ++stats.results[static_cast<size_t>(result)];
  }
  stats.score_sum += score;
  stats.score_sq_sum += static_cast<double>(score) * score;
  if (std::abs(score) >= 1000) {
    ++stats.big_score;
  }
  if ((score > 300 && result == GameResult::BLACK_WIN) ||
      (score < -300 && result == GameResult::WHITE_WIN)) {
    ++stats.disagree;
  }
  // Reservoir sampling: record `count` (0-based) replaces a random slot with
  // probability max_samples / (count + 1), so every record is equally likely.
  if (stats.samples.size() < stats.max_samples) {
    stats.samples.push_back(record);
  } else if (stats.max_samples > 0) {
    std::uniform_int_distribution<uint64_t> dist{0, stats.count};
    const uint64_t slot{dist(stats.rng)};
    if (slot < stats.max_samples) {
      stats.samples[slot] = record;
    }
  }
  ++stats.count;
}

auto resultString(GameResult result) -> std::string_view {
  switch (result) {
    case GameResult::WHITE_WIN:
      return "1-0";
    case GameResult::DRAW:
      return "1/2-1/2";
    case GameResult::BLACK_WIN:
      return "0-1";
    case GameResult::NONE:
      return "none";
  }
  return "?";
}

auto scanFile(const std::filesystem::path& path, Stats& stats,
              std::vector<PackedRecord>& buf) -> bool {
  std::ifstream in{path, std::ios::binary};
  if (!in) {
    std::cerr << "cannot open " << path.string() << '\n';
    return false;
  }
  std::error_code ec;
  const auto bytes{std::filesystem::file_size(path, ec)};
  const bool partial{!ec && bytes % sizeof(PackedRecord) != 0};

  const uint64_t before{stats.count};
  size_t n{};
  while ((n = readRecords(in, buf)) > 0) {
    for (const PackedRecord& record : std::span{buf}.first(n)) {
      accumulate(stats, record);
    }
  }
  std::cout << std::format("{}: {} records{}\n", path.string(),
                           stats.count - before,
                           partial ? " (partial tail record skipped)" : "");
  return true;
}

void report(const Stats& stats) {
  if (stats.count == 0) {
    std::cout << "no records\n";
    return;
  }
  const auto n{static_cast<double>(stats.count)};
  const auto pct = [n](uint64_t k) -> double {
    return 100.0 * static_cast<double>(k) / n;
  };
  const double mean{stats.score_sum / n};
  const double stddev{
      std::sqrt(std::max(0.0, (stats.score_sq_sum / n) - (mean * mean))),
  };
  std::cout << std::format(
      "total: {} records\n"
      "white/draw/black: {:.1f}% / {:.1f}% / {:.1f}%\n"
      "score (white cp): mean {:.1f}, stddev {:.1f}\n"
      "|score| >= 1000: {:.2f}%\n"
      "score/result disagree (|score| > 300): {:.2f}%\n"
      "missing result: {}\n",
      stats.count,
      pct(stats.results[static_cast<size_t>(GameResult::WHITE_WIN)]),
      pct(stats.results[static_cast<size_t>(GameResult::DRAW)]),
      pct(stats.results[static_cast<size_t>(GameResult::BLACK_WIN)]), mean,
      stddev, pct(stats.big_score), pct(stats.disagree), stats.none_results);
  for (const PackedRecord& record : stats.samples) {
    std::cout << std::format("{}  score {}  result {}\n", record.toFEN(),
                             record.whiteScore(),
                             resultString(record.result()));
  }
}
}  // namespace

auto main(int argc, const char* argv[]) -> int {
  Config cfg;
  if (!parseArgs({argv, static_cast<size_t>(argc)}, cfg)) {
    return 1;
  }

  std::vector<PackedRecord> buf(4096);
  Stats stats{cfg.samples, cfg.seed};
  bool ok{true};
  for (const auto& path : cfg.files) {
    ok = scanFile(path, stats, buf) && ok;
  }
  report(stats);
  return ok ? 0 : 1;
}
