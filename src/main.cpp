#include <charconv>
#include <chess_ai/uci/bench.hpp>
#include <chess_ai/uci/uci.hpp>
#include <concepts>
#include <iostream>
#include <string_view>

namespace {
template <std::integral T>
auto parseInt(std::string_view str, T default_val) -> T {
  T val = 0;
  auto [ptr, ec] = std::from_chars(str.data(), str.data() + str.size(), val);
  if (ec != std::errc{}) {
    return default_val;
  }
  return val;
}
}  // namespace

auto main(int argc, const char* argv[]) -> int {
  if (argc >= 2 && std::string_view(argv[1]) == "bench") {
    const int depth{
        argc >= 3 ? parseInt(argv[2], DEFAULT_BENCH_DEPTH)
                  : DEFAULT_BENCH_DEPTH,
    };
    runBench(std::cout, depth);
    return 0;
  }
  uciLoop(std::cin, std::cout);
  return 0;
}
