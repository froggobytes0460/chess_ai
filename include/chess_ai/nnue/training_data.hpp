#ifndef CHESS_AI_NNUE_TRAINING_DATA_HPP
#define CHESS_AI_NNUE_TRAINING_DATA_HPP

#include <array>
#include <bit>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/bitops.hpp>
#include <chess_ai/core/types.hpp>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <span>
#include <string>
#include <type_traits>

enum class GameResult : uint8_t { BLACK_WIN, DRAW, WHITE_WIN, NONE };

class PackedRecord {
 public:
  PackedRecord() = default;
  // score: side-to-move relative (as search returns); stored white-relative.
  PackedRecord(const Position& pos, int16_t stm_score);

  void setResult(GameResult result);  // backfilled at game end

  [[nodiscard]] auto sideToMove() const -> Color;
  [[nodiscard]] auto whiteScore() const -> int16_t;
  [[nodiscard]] auto result() const -> GameResult;

  template <std::invocable<Piece, Square> FuncType>
  void forEachPiece(FuncType func) const {
    BitBoard occ{occupancy_};
    for (size_t i{0}; occ != 0; ++i) {
      const Square sq{popLSB(occ)};
      const auto code{(pieces_[i / 2] >> (4 * (i % 2))) & 0xF};
      func(static_cast<Piece>(code), sq);
    }
  }

  // always ends in "- - 0 1" (castling/EP/clocks not stored).
  [[nodiscard]] auto toFEN() const -> std::string;

 private:
  uint64_t occupancy_{};
  std::array<uint8_t, 16> pieces_{};
  int16_t score_{};
  GameResult result_{GameResult::NONE};
  Color stm_{Color::WHITE};
  std::array<uint8_t, 4> zero_padding_{};
};
static_assert(sizeof(PackedRecord) == 32);
static_assert(std::has_unique_object_representations_v<PackedRecord>);
static_assert(std::is_trivially_copyable_v<PackedRecord>);
static_assert(std::endian::native == std::endian::little);

void writeRecords(std::ostream& out, std::span<const PackedRecord> records);

// Fills up to records.size(); returns count read (0 at EOF).
[[nodiscard]] auto readRecords(std::istream& in,
                               std::span<PackedRecord> records) -> size_t;

#endif  // !CHESS_AI_NNUE_TRAINING_DATA_HPP
