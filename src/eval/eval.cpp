#include <cassert>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/core/types.hpp>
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
#include <string_view>
#include <vector>

#ifndef NET_PATH
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage) set by CMake
#define NET_PATH ""
#endif  // !NET_PATH

namespace {
auto loadNet(const std::filesystem::path& path) -> std::unique_ptr<Network> {
  std::ifstream in{path, std::ios::binary};
  if (!in) {
    throw std::runtime_error{"cannot open " + path.string()};
  }
  const std::vector<char> chars{std::istreambuf_iterator<char>{in},
                                std::istreambuf_iterator<char>{}};
  std::vector<std::byte> bytes(chars.size());
  std::memcpy(bytes.data(), chars.data(), chars.size());
  auto net{std::make_unique<Network>()};
  loadNetwork(bytes, *net);
  return net;
}

// Default net loaded on first use (thread-safe static init); null if that
// fails, so a missing default does not block `loadEvalFile`.
auto netSlot() -> std::unique_ptr<Network>& {
  static std::unique_ptr<Network> net{
      []() -> std::unique_ptr<Network> {
        try {
          return loadNet(NET_PATH);
        } catch (const std::runtime_error&) {
          return nullptr;
        }
      }(),
  };
  return net;
}

auto network() -> const Network& {
  const std::unique_ptr<Network>& net{netSlot()};
  if (!net) {
    throw std::runtime_error{std::string{"no net loaded: cannot load "} +
                             NET_PATH + ", set EvalFile"};
  }
  return *net;
}
}  // namespace

auto defaultEvalFile() -> std::string_view { return NET_PATH; }

void loadEvalFile(const std::filesystem::path& path) {
  netSlot() = loadNet(path);  // throws before replacing on failure
}

auto evaluate(const Position& pos) -> int32_t {
  Accumulator acc;
  refresh(network(), pos, acc);
  return forward(network(), acc, pos.sideToMove());
}

EvalStack::EvalStack(size_t plies) : stack_(plies) {}

void EvalStack::reset(const Position& root) {
  refresh(network(), root, stack_[0]);
}

void EvalStack::push(int ply, const Position& pos_after, Move move,
                     Piece captured) {
  const auto i{static_cast<size_t>(ply)};
  update(network(), stack_[i - 1], stack_[i], pos_after, move, captured);
}

void EvalStack::pushNull(int ply) {
  const auto i{static_cast<size_t>(ply)};
  stack_[i] = stack_[i - 1];
}

auto EvalStack::evaluate(const Position& pos, int ply) const -> int32_t {
  const Accumulator& acc{stack_[static_cast<size_t>(ply)]};
#ifndef NDEBUG
  Accumulator expected;
  refresh(network(), pos, expected);
  assert(acc.values == expected.values && "incremental != refresh");
#endif
  return forward(network(), acc, pos.sideToMove());
}
