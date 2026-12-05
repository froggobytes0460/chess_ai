#include <algorithm>
#include <array>
#include <cassert>
#include <chess_ai/nnue/data_loader.hpp>
#include <chess_ai/nnue/features.hpp>
#include <chess_ai/nnue/network.hpp>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <functional>
#include <limits>
#include <numeric>
#include <span>
#include <stdexcept>

namespace {
template <typename T>
void read(std::span<const std::byte> bytes, size_t& offset, T& out) {
  std::memcpy(&out, bytes.subspan(offset, sizeof(T)).data(), sizeof(T));
  offset += sizeof(T);
}
}  // namespace

void loadNetwork(std::span<const std::byte> bytes, Network& net) {
  if (bytes.size_bytes() != NET_FILE_BYTES) {
    throw std::runtime_error{
        std::format("net size {} != {}", bytes.size(), NET_FILE_BYTES)};
  }
  size_t offset{};
  std::array<uint32_t, 4> header{};
  read(bytes, offset, header);
  if (header[0] != NET_MAGIC || header[1] != NET_VERSION ||
      header[2] != NUM_FEATURES || header[3] != HIDDEN_SIZE) {
    throw std::runtime_error{"invalid NNUE network"};
  }
  read(bytes, offset, net.ft_weights);
  read(bytes, offset, net.ft_bias);
  read(bytes, offset, net.out_weights);
  read(bytes, offset, net.out_bias);
  assert(offset == bytes.size());

  std::array<int32_t, NUM_FEATURES> column{};
  for (size_t i{}; i < HIDDEN_SIZE; ++i) {
    for (size_t f{}; f < NUM_FEATURES; ++f) {
      column[f] = std::abs(int32_t{net.ft_weights[f][i]});
    }
    // Largest MAX_ACTIVE_FEATURES first (unordered among themselves).
    std::ranges::nth_element(column, column.begin() + MAX_ACTIVE_FEATURES - 1,
                             std::greater{});
    const int32_t worst{
        std::abs(int32_t{net.ft_bias[i]}) +
            std::accumulate(column.begin(),
                            column.begin() + MAX_ACTIVE_FEATURES, int32_t{}),
    };
    if (worst > std::numeric_limits<int16_t>::max()) {
      throw std::runtime_error{
          std::format("accumulator unit {} may overflow int16: {}", i, worst)};
    }
  }
}
