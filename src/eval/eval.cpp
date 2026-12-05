#include <chess_ai/eval/eval.hpp>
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
#include <stdexcept>
#include <string>
#include <vector>

#ifndef NET_PATH
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage) set by CMake
#define NET_PATH ""
#endif  // !NET_PATH

namespace {
auto loadNet() -> std::unique_ptr<Network> {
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

auto network() -> const Network& {
  static const std::unique_ptr<Network> net{loadNet()};
  return *net;
}
}  // namespace

auto evaluate(const Position& pos) -> int32_t {
  Accumulator acc;
  refresh(network(), pos, acc);
  return forward(network(), acc, pos.sideToMove());
}
