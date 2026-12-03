#include <algorithm>
#include <array>
#include <charconv>
#include <chess_ai/nnue/training_data.hpp>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <iostream>
#include <memory>
#include <random>
#include <span>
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

enum class ParseResult : uint8_t { OK, HELP, ERROR };

constexpr std::string_view USAGE{
    "usage: data_stats [--samples N] [--seed N] FILE...\n"
    "  --samples  random records printed as FEN (default 5)\n"
    "  --seed     sampling seed (default 1)\n"
    "  FILE       PackedRecord files, e.g. data/data_*.bin\n"
    "Streams all files with fixed memory; prints record count, W/D/L,\n"
    "score mean/stddev, |score| >= 1000 and score/result disagreement\n"
    "fractions. Safe on files datagen is still writing (partial tail\n"
    "record skipped).\n"};

template <std::integral T>
auto parseNumber(std::string_view text, T& value) -> bool {
  const char* first = std::to_address(text.begin());
  const char* end = std::to_address(text.end());
  const auto [ptr, ec] = std::from_chars(first, end, value);
  return !text.empty() && ec == std::errc{} && ptr == end;
}

auto parseArgs(std::span<const char* const> args, Config& cfg) -> ParseResult {
  for (size_t i{1}; i < args.size(); ++i) {
    const std::string_view key{args[i]};
    if (key == "--help" || key == "-h") {
      return ParseResult::HELP;
    }
    if (!key.starts_with("--")) {
      const std::filesystem::path path{key};
      std::error_code ec;
      if (!std::filesystem::is_regular_file(path, ec)) {
        std::cerr << "not a regular file: " << path.string()
                  << (ec ? " (" + ec.message() + ")" : "") << '\n';
        return ParseResult::ERROR;
      }
      cfg.files.push_back(path);
      continue;
    }
    if (i + 1 >= args.size()) {
      std::cerr << "missing value for " << key << '\n';
      return ParseResult::ERROR;
    }
    const std::string_view val{args[++i]};
    bool ok{true};
    if (key == "--samples") {
      ok = parseNumber(val, cfg.samples);
    } else if (key == "--seed") {
      ok = parseNumber(val, cfg.seed);
    } else {
      std::cerr << "unknown option: " << key << '\n';
      return ParseResult::ERROR;
    }
    if (!ok) {
      std::cerr << "bad value for " << key << ": " << val << '\n';
      return ParseResult::ERROR;
    }
  }
  if (cfg.files.empty()) {
    std::cerr << "no input files\n";
    return ParseResult::ERROR;
  }
  return ParseResult::OK;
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

  std::vector<PackedRecord> buf(4096);
  Stats stats{cfg.samples, cfg.seed};
  bool ok{true};
  for (const auto& path : cfg.files) {
    ok = scanFile(path, stats, buf) && ok;
  }
  report(stats);
  return ok ? 0 : 1;
}
