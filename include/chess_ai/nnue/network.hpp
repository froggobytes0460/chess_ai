#ifndef CHESS_AI_NNUE_NETWORK_HPP
#define CHESS_AI_NNUE_NETWORK_HPP

#include <cstdint>
#include <limits>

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

#endif  // !CHESS_AI_NNUE_NETWORK_HPP
