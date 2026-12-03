#include <algorithm>
#include <chess_ai/nnue/shuffle.hpp>
#include <chess_ai/nnue/training_data.hpp>
#include <cstddef>
#include <format>
#include <fstream>
#include <random>
#include <span>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace {
constexpr size_t CHUNK_RECORDS{65536};  // input read chunk, 2 MB
constexpr size_t FLUSH_RECORDS{4096};   // per-bucket write buffer, 128 KB

auto bucketPath(const std::filesystem::path& tmp_dir, size_t i)
    -> std::filesystem::path {
  return tmp_dir / std::format("bucket_{}.bin", i);
}

// Per file, so a partial tail is dropped exactly like readRecords does.
auto countRecords(std::span<const std::filesystem::path> inputs) -> size_t {
  size_t total{0};
  for (const std::filesystem::path& path : inputs) {
    total += std::filesystem::file_size(path) /
             sizeof(PackedRecord);  // throws if missing
  }
  return total;
}

void scatter(std::span<const std::filesystem::path> inputs,
             const std::filesystem::path& tmp_dir, size_t k,
             std::mt19937_64& rng) {
  std::vector<std::ofstream> files;
  files.reserve(k);
  for (size_t i{0}; i < k; ++i) {
    auto& file{files.emplace_back(bucketPath(tmp_dir, i), std::ios::binary)};
    file.exceptions(std::ios::failbit |
                    std::ios::badbit);  // throws now if open failed
  }

  std::vector<std::vector<PackedRecord>> pending(k);
  for (auto& buf : pending) {
    buf.reserve(FLUSH_RECORDS);
  }
  std::vector<PackedRecord> chunk(CHUNK_RECORDS);
  std::uniform_int_distribution<size_t> pick{0, k - 1};

  for (const std::filesystem::path& path : inputs) {
    std::ifstream in{path, std::ios::binary};
    if (!in) {
      throw std::runtime_error{"cannot open " + path.string()};
    }
    for (size_t n{readRecords(in, chunk)}; n != 0; n = readRecords(in, chunk)) {
      for (const PackedRecord& rec : std::span{chunk}.first(n)) {
        const size_t b{pick(rng)};
        pending[b].push_back(rec);
        if (pending[b].size() == FLUSH_RECORDS) {
          writeRecords(files[b], pending[b]);
          pending[b].clear();
        }
      }
    }
  }

  for (size_t i{0}; i < k; ++i) {
    writeRecords(files[i], pending[i]);  // empty span is fine
    files[i].close();                    // throws on flush failure
  }
}

auto gather(const std::filesystem::path& tmp_dir, size_t k,
            const std::filesystem::path& partial, std::mt19937_64& rng)
    -> size_t {
  std::ofstream out{partial, std::ios::binary};
  out.exceptions(std::ios::failbit | std::ios::badbit);

  std::vector<PackedRecord> bucket;
  size_t written{0};
  for (size_t i{0}; i < k; ++i) {
    const std::filesystem::path path{bucketPath(tmp_dir, i)};
    bucket.resize(std::filesystem::file_size(path) / sizeof(PackedRecord));
    {
      std::ifstream in{path, std::ios::binary};
      if (!in || readRecords(in, bucket) != bucket.size()) {
        throw std::runtime_error{"short read " + path.string()};
      }
    }  // closed before remove
    std::shuffle(bucket.begin(), bucket.end(), rng);
    writeRecords(out, bucket);
    written += bucket.size();
    std::filesystem::remove(path);
  }
  out.close();
  return written;
}
}  // namespace

auto shuffleRecords(std::span<const std::filesystem::path> inputs,
                    const std::filesystem::path& output, size_t bucket_records,
                    uint64_t seed) -> size_t {
  if (bucket_records == 0) {
    throw std::invalid_argument{"bucket_records == 0"};
  }
  if (std::filesystem::exists(output)) {
    throw std::runtime_error{"output exists"};
  }

  const std::filesystem::path tmp_dir{output.string() + ".tmp"};
  const std::filesystem::path partial{output.string() + ".partial"};
  if (!std::filesystem::create_directory(tmp_dir)) {
    throw std::runtime_error{"temp dir exists: " + tmp_dir.string()};
  }

  try {
    const size_t total{countRecords(inputs)};  // Σ file_size / 32
    const size_t k{
        std::max<size_t>(1, (total + bucket_records - 1) / bucket_records),
    };
    std::mt19937_64 rng{seed};
    scatter(inputs, tmp_dir, k, rng);
    const size_t written{gather(tmp_dir, k, partial, rng)};
    std::filesystem::rename(partial, output);
    std::filesystem::remove_all(tmp_dir);
    return written;
  } catch (...) {
    std::error_code ec;  // no throw in cleanup
    std::filesystem::remove_all(tmp_dir, ec);
    std::filesystem::remove(partial, ec);
    throw;
  }
}
