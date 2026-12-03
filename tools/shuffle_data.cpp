#include <charconv>
#include <chess_ai/nnue/shuffle.hpp>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

constexpr size_t DEFAULT_BUCKET_RECORDS{4'194'304};  // 2^22 = 128 MB

struct Config {
  size_t bucket_records{DEFAULT_BUCKET_RECORDS};
  uint64_t seed{1};
  std::filesystem::path out;
  std::vector<std::filesystem::path> files;
};

enum class ParseResult : uint8_t { OK, HELP, ERROR };

constexpr std::string_view USAGE{
    "usage: shuffle_data --out FILE [--bucket N] [--seed N] FILE...\n"
    "  --out     output file; must not exist\n"
    "  --bucket  records per bucket, peak RAM = 32 B * N (default 4194304)\n"
    "  --seed    shuffle seed (default 1)\n"
    "  FILE      PackedRecord files, e.g. data/data_*.bin\n"
    "Two-pass external shuffle: scatters records into random bucket files\n"
    "in FILE.tmp/, then shuffles each bucket into the output. Needs free\n"
    "disk ~2x input size. Partial tail records are dropped.\n"};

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
    if (key == "--out") {
      ok = !val.empty();
      cfg.out = val;
    } else if (key == "--bucket") {
      ok = parseNumber(val, cfg.bucket_records) && cfg.bucket_records > 0;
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
  if (cfg.out.empty()) {
    std::cerr << "missing --out\n";
    return ParseResult::ERROR;
  }
  if (cfg.files.empty()) {
    std::cerr << "no input files\n";
    return ParseResult::ERROR;
  }
  return ParseResult::OK;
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

  std::cerr << std::format(
      "shuffle_data: {} files, {} records/bucket, seed {}, out {}\n",
      cfg.files.size(), cfg.bucket_records, cfg.seed, cfg.out.string());
  const auto start{std::chrono::steady_clock::now()};
  try {
    const size_t written{
        shuffleRecords(cfg.files, cfg.out, cfg.bucket_records, cfg.seed),
    };
    const std::chrono::duration<double> elapsed{
        std::chrono::steady_clock::now() - start,
    };
    std::cout << std::format("{}: {} records in {:.1f} s\n", cfg.out.string(),
                             written, elapsed.count());
  } catch (const std::exception& e) {
    std::cerr << "shuffle_data: error: " << e.what() << '\n';
    return 1;
  }
  return 0;
}
