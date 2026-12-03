#ifndef CHESS_AI_NNUE_SHUFFLE_HPP
#define CHESS_AI_NNUE_SHUFFLE_HPP

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>

[[nodiscard]] auto shuffleRecords(std::span<const std::filesystem::path> inputs,
                                  const std::filesystem::path& output,
                                  size_t bucket_records, uint64_t seed)
    -> size_t;

#endif  // !CHESS_AI_NNUE_SHUFFLE_HPP
