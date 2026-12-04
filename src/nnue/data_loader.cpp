#include <algorithm>
#include <chess_ai/core/types.hpp>
#include <chess_ai/nnue/data_loader.hpp>
#include <chess_ai/nnue/training_data.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <stdexcept>

void writeFeatures(const PackedRecord& rec, Color perspective,
                   std::span<int32_t, MAX_ACTIVE_FEATURES> out) {
  size_t n{};
  rec.forEachPiece([&](Piece p, Square sq) -> void {
    out[n++] = featureIndex(perspective, p, sq);
  });
  std::ranges::fill(out.subspan(n), FEATURE_PADDING);
}

DataLoader::DataLoader(const std::filesystem::path& file, size_t buffer_records,
                       uint64_t seed)
    : in_{file, std::ios::binary}, buffer_(buffer_records), rng_{seed} {
  if (buffer_records == 0) {
    throw std::invalid_argument{"No buffer records given."};
  }
  if (!in_) {
    throw std::runtime_error{"cannot open: " + file.string()};
  }
}

void DataLoader::refill() {
  count_ = readRecords(in_, buffer_);
  pos_ = 0;
  std::shuffle(buffer_.begin(),
               buffer_.begin() + static_cast<ptrdiff_t>(count_), rng_);
}

auto DataLoader::nextBatch(Batch& batch) -> bool {
  const size_t capacity{batch.score.size()};
  batch.size = 0;
  while (batch.size < capacity) {
    if (pos_ == count_) {
      refill();
      if (count_ == 0) {
        // Hit EOF
        break;
      }
    }

    const PackedRecord& record{buffer_[pos_++]};
    const Color stm{record.sideToMove()};
    const size_t idx{batch.size++};

    writeFeatures(record, stm,
                  std::span{batch.stm_features}
                      .subspan(idx * MAX_ACTIVE_FEATURES)
                      .first<MAX_ACTIVE_FEATURES>());
    writeFeatures(record, opposite(stm),
                  std::span{batch.nstm_features}
                      .subspan(idx * MAX_ACTIVE_FEATURES)
                      .first<MAX_ACTIVE_FEATURES>());

    const float white_score{static_cast<float>(record.whiteScore())};
    batch.score[idx] = stm == Color::WHITE ? white_score : -white_score;

    float r{};
    switch (record.result()) {
      case GameResult::WHITE_WIN:
        r = 1.0F;
        break;
      case GameResult::DRAW:
        r = 0.5F;
        break;
      case GameResult::BLACK_WIN:
        r = 0.0F;
        break;
      case GameResult::NONE:
        throw std::runtime_error{"record without result"};
    }
    batch.result[idx] = stm == Color::WHITE ? r : 1.0F - r;
  }
  return batch.size > 0;
}

void DataLoader::rewind() {
  in_.clear();
  in_.seekg(0);
  count_ = 0;
  pos_ = 0;
}
