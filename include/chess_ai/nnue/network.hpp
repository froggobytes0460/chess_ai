#ifndef CHESS_AI_NNUE_NETWORK_HPP
#define CHESS_AI_NNUE_NETWORK_HPP

#include <cstdint>

constexpr uint32_t NET_MAGIC{0x4E4E4143};  // "CANN" in file byte order
constexpr uint32_t NET_VERSION{1};

// Quantization: FT weights/bias scaled by QA (SCReLU clamp [0, 1] -> [0, QA]),
// output weights by QB, output bias by QA * QB.
constexpr int32_t QA{255};
constexpr int32_t QB{64};

#endif  // !CHESS_AI_NNUE_NETWORK_HPP
