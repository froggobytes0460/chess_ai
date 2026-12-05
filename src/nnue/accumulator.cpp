#include <algorithm>
#include <chess_ai/core/bitops.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/nnue/accumulator.hpp>
#include <cstddef>
#include <cstdint>

void refresh(const Network& net, const Position& pos, Accumulator& acc) {
  for (const Color p : {Color::WHITE, Color::BLACK}) {
    auto& value_for_p = acc.values[static_cast<size_t>(p)];
    value_for_p = net.ft_bias;
    BitBoard occ{pos.occupiedAll()};
    while (occ != 0) {
      const Square sq{popLSB(occ)};
      const FtRow& row{
          net.ft_weights[static_cast<size_t>(
              featureIndex(p, pos.pieceAt(sq), sq))],
      };
      for (size_t i{0}; i < row.size(); ++i) {
        value_for_p[i] = static_cast<int16_t>(value_for_p[i] + row[i]);
      }
    }
  }
}

auto forward(const Network& net, const Accumulator& acc, Color stm) -> int32_t {
  const FtRow& us{acc.values[static_cast<size_t>(stm)]};
  const FtRow& them{acc.values[static_cast<size_t>(opposite(stm))]};

  // SCReLU: clamp(x, 0, QA)^2 * w per neuron, scale QA * QA * QB. Summed in
  // int32, same as the planned SIMD madd path.
  int32_t sum{0};
  for (size_t i{0}; i < us.size(); ++i) {
    const int32_t c_us{std::clamp<int32_t>(us[i], 0, QA)};
    const int32_t c_them{std::clamp<int32_t>(them[i], 0, QA)};
    sum += c_us * c_us * net.out_weights[i];
    sum += c_them * c_them * net.out_weights[us.size() + i];
  }

  // QA * QA * QB -> QA * QB, add bias (scale QA * QB), then to centipawns.
  sum = (sum / QA) + net.out_bias;
  return sum * EVAL_SCALE / (QA * QB);
}
