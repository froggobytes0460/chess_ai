#include <algorithm>
#include <chess_ai/core/bitops.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/nnue/accumulator.hpp>
#include <cstddef>
#include <cstdint>

namespace {
// Feature row of `piece` on `sq` seen from perspective `p`.
auto featureRow(const Network& net, Color p, Piece piece, Square sq)
    -> const FtRow& {
  return net.ft_weights[static_cast<size_t>(featureIndex(p, piece, sq))];
}
}  // namespace

void refresh(const Network& net, const Position& pos, Accumulator& acc) {
  for (const Color p : {Color::WHITE, Color::BLACK}) {
    auto& value_for_p = acc.values[static_cast<size_t>(p)];
    value_for_p = net.ft_bias;
    BitBoard occ{pos.occupiedAll()};
    while (occ != 0) {
      const Square sq{popLSB(occ)};
      const FtRow& row{featureRow(net, p, pos.pieceAt(sq), sq)};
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

void update(const Network& net, const Accumulator& parent, Accumulator& child,
            const Position& pos_after, Move move, Piece captured) {
  const Square from{move.from()};
  const Square to{move.to()};
  const Color us{opposite(pos_after.sideToMove())};  // side that moved
  const bool promotion{move.isPromotion()};
  const Piece moved_before{
      promotion ? makePiece(us, PieceType::PAWN) : pos_after.pieceAt(to),
  };
  const Piece moved{
      promotion ? makePiece(us, move.promotionType()) : moved_before,
  };
  // En passant: captured pawn sits behind `to` (rank 5 <-> 6, 4 <-> 3).
  const Square capture_sq{
      move.flag() == MoveFlag::EN_PASSANT
          ? static_cast<Square>(static_cast<int>(to) ^ 8)
          : to,
  };

  // One pass per perspective: child = parent - subs + adds.
  for (const Color p : {Color::WHITE, Color::BLACK}) {
    const auto pi{static_cast<size_t>(p)};
    const FtRow& in{parent.values[pi]};
    FtRow& out{child.values[pi]};
    const FtRow& sub0{featureRow(net, p, moved_before, from)};
    const FtRow& add0{featureRow(net, p, moved, to)};

    if (move.isCastle()) {
      const auto [rook_from, rook_to] = castlingRookMove(move);
      const Piece rook{makePiece(us, PieceType::ROOK)};
      const FtRow& sub1{featureRow(net, p, rook, rook_from)};
      const FtRow& add1{featureRow(net, p, rook, rook_to)};
      for (size_t i{0}; i < out.size(); ++i) {
        out[i] =
            static_cast<int16_t>(in[i] - sub0[i] + add0[i] - sub1[i] + add1[i]);
      }
    } else if (move.isCapture()) {
      const FtRow& sub1{featureRow(net, p, captured, capture_sq)};
      for (size_t i{0}; i < out.size(); ++i) {
        out[i] = static_cast<int16_t>(in[i] - sub0[i] + add0[i] - sub1[i]);
      }
    } else {
      for (size_t i{0}; i < out.size(); ++i) {
        out[i] = static_cast<int16_t>(in[i] - sub0[i] + add0[i]);
      }
    }
  }
}
