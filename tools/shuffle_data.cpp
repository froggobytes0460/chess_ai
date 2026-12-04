#include <argparse/argparse.hpp>
#include <chess_ai/nnue/shuffle.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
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
    argparse::ArgumentParser program{"shuffle_data", "",
                                     argparse::default_arguments::help};
    program.add_description(
        "Two-pass external shuffle: scatters records into random bucket files\n"
        "in OUT.tmp/, then shuffles each bucket into the output.");
    program.add_epilog(
        "Needs free disk ~2x input size. Partial tail records are dropped.");
    program.add_argument("--out")
        .metavar("FILE")
        .help("output file; must not exist")
        .required()
        .store_into(cfg.out);
    program.add_argument("--bucket")
        .metavar("N")
        .help("records per bucket, peak RAM = 32 B * N")
        .default_value(cfg.bucket_records)
        .store_into(cfg.bucket_records);
    program.add_argument("--seed")
        .metavar("N")
        .help("shuffle seed")
        .default_value(cfg.seed)
        .store_into(cfg.seed);
    program.add_argument("files")
        .help("PackedRecord files, e.g. data/data_*.bin")
        .nargs(argparse::nargs_pattern::at_least_one);
    program.parse_args(static_cast<int>(args.size()), args.data());

    if (cfg.out.empty()) {
      throw std::runtime_error{"--out must not be empty"};
    }
    if (cfg.bucket_records == 0) {
      throw std::runtime_error{"--bucket must be > 0"};
    }
    cfg.files = inputFiles(program);
    return true;
  } catch (const std::exception& e) {
    std::cerr << std::format(
        "shuffle_data: {}\nrun 'shuffle_data --help' for usage\n", e.what());
    return false;
  }
}
}  // namespace

auto main(int argc, const char* argv[]) -> int {
  Config cfg;
  if (!parseArgs({argv, static_cast<size_t>(argc)}, cfg)) {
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
