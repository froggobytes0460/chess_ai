#include <argparse/argparse.hpp>
#include <chess_ai/uci/bench.hpp>
#include <chess_ai/uci/uci.hpp>
#include <exception>
#include <iostream>
#include <optional>
#include <span>

namespace {
// Bench depth if the `bench` command was given, nullopt for the UCI loop.
// Throws on bad arguments; --help prints usage and exits.
auto parseArgs(std::span<const char* const> args) -> std::optional<int> {
  argparse::ArgumentParser program{"main", "",
                                   argparse::default_arguments::help};
  program.add_description("UCI chess engine; with no command, runs UCI loop.");

  argparse::ArgumentParser bench{"bench", "",
                                 argparse::default_arguments::help};
  bench.add_description("Searches fixed positions; prints nodes and nps.");
  bench.add_argument("depth")
      .help("search depth")
      .default_value(DEFAULT_BENCH_DEPTH)
      .scan<'i', int>();
  program.add_subparser(bench);

  program.parse_args(static_cast<int>(args.size()), args.data());
  if (program.is_subcommand_used(bench)) {
    return bench.get<int>("depth");
  }
  return std::nullopt;
}
}  // namespace

auto main(int argc, const char* argv[]) -> int {
  std::optional<int> bench_depth;
  try {
    bench_depth = parseArgs({argv, static_cast<size_t>(argc)});
  } catch (const std::exception& e) {
    std::cerr << "main: " << e.what() << "\nrun 'main --help' for usage\n";
    return 1;
  }

  if (bench_depth) {
    runBench(std::cout, *bench_depth);
    return 0;
  }
  uciLoop(std::cin, std::cout);
  return 0;
}
