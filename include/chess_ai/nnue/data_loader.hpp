#ifndef CHESS_AI_NNUE_DATA_LOADER_HPP
#define CHESS_AI_NNUE_DATA_LOADER_HPP

#include <chess_ai/nnue/features.hpp>
#include <chess_ai/nnue/training_data.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <random>
#include <span>
#include <vector>

constexpr size_t MAX_ACTIVE_FEATURES{32};
constexpr int32_t FEATURE_PADDING{NUM_FEATURES};

struct Batch {
  explicit Batch(size_t capacity)
      : stm_features(capacity * MAX_ACTIVE_FEATURES),
        nstm_features(capacity * MAX_ACTIVE_FEATURES),
        score(capacity),
        result(capacity) {}
  std::vector<int32_t> stm_features;   // capacity * 32
  std::vector<int32_t> nstm_features;  // capacity * 32
  std::vector<float> score;            // stm-relative cp
  std::vector<float> result;           // stm-relative 1 / 0.5 / 0
  size_t size{0};
};

void writeFeatures(const PackedRecord& rec, Color perspective,
                   std::span<int32_t, MAX_ACTIVE_FEATURES> out);

class DataLoader {
 public:
  DataLoader(const std::filesystem::path& file, size_t buffer_records,
             uint64_t seed);
  [[nodiscard]] auto nextBatch(Batch& batch) -> bool;
  void rewind();

 private:
  void refill();
  std::ifstream in_;
  std::vector<PackedRecord> buffer_;
  size_t count_{0};
  size_t pos_{0};
  std::mt19937_64 rng_;
};

#endif  // !CHESS_AI_NNUE_DATA_LOADER_HPP
