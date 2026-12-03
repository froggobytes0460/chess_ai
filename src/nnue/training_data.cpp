#include <array>
#include <cassert>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/bitops.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/nnue/training_data.hpp>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <ostream>
#include <span>
#include <string>
#include <string_view>

namespace {
// FEN character per `Piece` value (index 0 = `Piece::NONE`, unused).
constexpr std::string_view PIECE_CHARS{" KQRBNPkqrbnp"};
}  // namespace

PackedRecord::PackedRecord(const Position& pos, int16_t stm_score)
    : occupancy_{pos.occupiedAll()},
      score_{
          pos.sideToMove() == Color::WHITE ? stm_score
                                           : static_cast<int16_t>(-stm_score),
      },
      stm_{pos.sideToMove()} {
  BitBoard occ{occupancy_};
  for (size_t i{0}; occ != 0; ++i) {
    const Square sq{popLSB(occ)};
    const auto code{static_cast<uint8_t>(pos.pieceAt(sq))};
    pieces_[i / 2] |= static_cast<uint8_t>(code << (4 * (i % 2)));
  }
}

void PackedRecord::setResult(GameResult result) { result_ = result; }

auto PackedRecord::sideToMove() const -> Color { return stm_; }

auto PackedRecord::whiteScore() const -> int16_t { return score_; }

auto PackedRecord::result() const -> GameResult { return result_; }

auto PackedRecord::toFEN() const -> std::string {
  std::array<Piece, 64> board{};
  forEachPiece([&board](Piece piece, Square sq) -> void {
    board[static_cast<size_t>(sq)] = piece;
  });

  std::string fen;
  fen.reserve(90);
  for (int rank{7}; rank >= 0; --rank) {
    int empty{0};
    for (int file{0}; file < 8; ++file) {
      const Piece piece{
          board[(static_cast<size_t>(rank) * 8) + static_cast<size_t>(file)],
      };
      if (piece == Piece::NONE) {
        ++empty;
        continue;
      }
      if (empty != 0) {
        fen += static_cast<char>('0' + empty);
        empty = 0;
      }
      fen += PIECE_CHARS[static_cast<size_t>(piece)];
    }
    if (empty != 0) {
      fen += static_cast<char>('0' + empty);
    }
    if (rank != 0) {
      fen += '/';
    }
  }
  fen += stm_ == Color::WHITE ? " w - - 0 1" : " b - - 0 1";
  return fen;
}

void writeRecords(std::ostream& out, std::span<const PackedRecord> records) {
  for ([[maybe_unused]] const PackedRecord& record : records) {
    assert(record.result() != GameResult::NONE);
  }
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): raw bytes
  out.write(reinterpret_cast<const char*>(records.data()),
            static_cast<std::streamsize>(records.size_bytes()));
}

auto readRecords(std::istream& in, std::span<PackedRecord> records) -> size_t {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): raw bytes
  in.read(reinterpret_cast<char*>(records.data()),
          static_cast<std::streamsize>(records.size_bytes()));
  return static_cast<size_t>(in.gcount()) / sizeof(PackedRecord);
}
