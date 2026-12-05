#ifndef CHESS_AI_NNUE_NETWORK_HPP
#define CHESS_AI_NNUE_NETWORK_HPP

#include <array>
#include <bit>
#include <chess_ai/nnue/features.hpp>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <type_traits>

// Net file layout (little-endian, no padding), written by tools/train
// export_net:
//   header           uint32[4]  NET_MAGIC, NET_VERSION, NUM_FEATURES,
//                               HIDDEN_SIZE
//   FT weights       int16[NUM_FEATURES][HIDDEN_SIZE]  scale QA
//   FT bias          int16[HIDDEN_SIZE]                scale QA
//   output weights   int16[2 * HIDDEN_SIZE]            scale QB, stm half
//                                                      first; |w| <=
//                                                      MAX_OUTPUT_WEIGHT
//   output bias      int32                             scale QA * QB
constexpr uint32_t NET_MAGIC{0x4E4E4143};  // "CANN" in file byte order
constexpr uint32_t NET_VERSION{1};

// Quantization: FT weights/bias scaled by QA (SCReLU clamp [0, 1] -> [0, QA]),
// output weights by QB, output bias by QA * QB.
constexpr int32_t QA{255};
constexpr int32_t QB{64};

// Max |quantized output weight|: c * w (c <= QA) must fit int16 for SIMD
// mullo/madd. Trainer clamps float output weights to MAX_OUTPUT_WEIGHT / QB.
constexpr int32_t MAX_OUTPUT_WEIGHT{std::numeric_limits<int16_t>::max() / QA};

// Centipawns per sigmoid unit: trainer target WDL = sigmoid(score /
// EVAL_SCALE), engine eval in cp = net output * EVAL_SCALE.
constexpr int32_t EVAL_SCALE{400};

// Output layer input: concat(stm accumulator, nstm accumulator).
constexpr size_t OUTPUT_INPUTS{2 * static_cast<size_t>(HIDDEN_SIZE)};

using FtRow = std::array<int16_t, HIDDEN_SIZE>;

struct Network {
  alignas(64) std::array<FtRow, NUM_FEATURES> ft_weights;
  alignas(64) FtRow ft_bias;
  alignas(64) std::array<int16_t, OUTPUT_INPUTS> out_weights;  // stm half first
  int32_t out_bias;
};

static_assert(std::endian::native == std::endian::little);
static_assert(HIDDEN_SIZE % 16 == 0);
static_assert(std::is_trivially_copyable_v<Network>);
static_assert(sizeof(Network::ft_weights) ==
              static_cast<size_t>(NUM_FEATURES * HIDDEN_SIZE) *
                  sizeof(int16_t));

constexpr size_t NET_HEADER_BYTES{4 * sizeof(uint32_t)};
constexpr size_t NET_FILE_BYTES{
    NET_HEADER_BYTES +
        (sizeof(int16_t) *
         ((NUM_FEATURES * HIDDEN_SIZE) + HIDDEN_SIZE + OUTPUT_INPUTS)) +
        sizeof(int32_t),
};

// Parses a net file image (layout above) into `net`. Throws
// std::runtime_error on wrong size, header mismatch (magic, version, dims), or
// FT weights that could overflow the int16 accumulator.
void loadNetwork(std::span<const std::byte> bytes, Network& net);

#endif  // !CHESS_AI_NNUE_NETWORK_HPP
