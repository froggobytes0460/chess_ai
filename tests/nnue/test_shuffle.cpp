#include <gtest/gtest.h>

#include <algorithm>
#include <chess_ai/board/position.hpp>
#include <chess_ai/nnue/shuffle.hpp>
#include <chess_ai/nnue/training_data.hpp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace {
constexpr std::string_view FEN{"8/8/4k3/8/8/4K3/8/8 w - - 0 1"};

// Per-test directory under TempDir (ctest may run cases in parallel), removed
// on scope exit.
class ScratchDir {
 public:
  ScratchDir() : path_{uniquePath()} {
    fs::remove_all(path_);
    fs::create_directories(path_);
  }
  ScratchDir(const ScratchDir&) = delete;
  auto operator=(const ScratchDir&) -> ScratchDir& = delete;
  ScratchDir(ScratchDir&&) = delete;
  auto operator=(ScratchDir&&) -> ScratchDir& = delete;
  ~ScratchDir() {
    std::error_code ec;
    fs::remove_all(path_, ec);
  }

  [[nodiscard]] auto operator/(std::string_view file) const -> fs::path {
    return path_ / file;
  }

 private:
  static auto uniquePath() -> fs::path {
    const auto* info{::testing::UnitTest::GetInstance()->current_test_info()};
    std::string name{
        std::string{info->test_suite_name()} + "_" + info->name(),
    };
    std::ranges::replace(name, '/', '_');
    return fs::path{::testing::TempDir()} / ("shuffle_" + name);
  }

  fs::path path_;
};

// Records differ only in score (first_score, first_score + 1, ...), so the
// score identifies a record; results cycle through all three outcomes.
auto makeRecords(size_t count, int first_score) -> std::vector<PackedRecord> {
  const Position pos{FEN};
  std::vector<PackedRecord> records;
  records.reserve(count);
  for (size_t i{0}; i < count; ++i) {
    PackedRecord& record{
        records.emplace_back(
            pos, static_cast<int16_t>(first_score + static_cast<int>(i))),
    };
    record.setResult(static_cast<GameResult>(i % 3));
  }
  return records;
}

void writeFile(const fs::path& path, const std::vector<PackedRecord>& records) {
  std::ofstream out{path, std::ios::binary};
  writeRecords(out, records);
}

auto readFile(const fs::path& path) -> std::vector<PackedRecord> {
  std::vector<PackedRecord> records(fs::file_size(path) / sizeof(PackedRecord));
  std::ifstream in{path, std::ios::binary};
  EXPECT_EQ(readRecords(in, records), records.size());
  return records;
}

auto scoresOf(const std::vector<PackedRecord>& records)
    -> std::vector<int16_t> {
  std::vector<int16_t> scores;
  scores.reserve(records.size());
  for (const PackedRecord& record : records) {
    scores.push_back(record.whiteScore());
  }
  return scores;
}

auto sortedByScore(std::vector<PackedRecord> records)
    -> std::vector<PackedRecord> {
  std::ranges::sort(records, {}, &PackedRecord::whiteScore);
  return records;
}

auto sameBytes(const PackedRecord& a, const PackedRecord& b) -> bool {
  return std::memcmp(&a, &b, sizeof(PackedRecord)) == 0;
}

auto withSuffix(const fs::path& path, const char* suffix) -> fs::path {
  return fs::path{path.string() + suffix};
}

struct BucketCase {
  const char* name;
  size_t bucket_records;
};

auto nameBucketCase(const ::testing::TestParamInfo<BucketCase>& info)
    -> std::string {
  return info.param.name;
}

constexpr size_t TOTAL{1000};
}  // namespace

class ShuffleBucketTest : public ::testing::TestWithParam<BucketCase> {};

TEST_P(ShuffleBucketTest, OutputIsPermutationOfAllInputs) {
  const ScratchDir dir;
  const std::vector<PackedRecord> first{makeRecords(600, 0)};
  const std::vector<PackedRecord> second{makeRecords(TOTAL - 600, 600)};
  writeFile(dir / "a.bin", first);
  writeFile(dir / "b.bin", second);
  const std::vector<fs::path> inputs{dir / "a.bin", dir / "b.bin"};
  const fs::path out{dir / "out.bin"};

  ASSERT_EQ(shuffleRecords(inputs, out, GetParam().bucket_records, 1), TOTAL);

  std::vector<PackedRecord> expected{first};
  expected.insert(expected.end(), second.begin(), second.end());
  const std::vector<PackedRecord> shuffled{sortedByScore(readFile(out))};
  ASSERT_EQ(shuffled.size(), TOTAL);
  for (size_t i{0}; i < TOTAL; ++i) {
    EXPECT_TRUE(sameBytes(shuffled[i], expected[i])) << "record " << i;
  }
}

TEST_P(ShuffleBucketTest, OrderChanges) {
  const ScratchDir dir;
  const std::vector<PackedRecord> records{makeRecords(TOTAL, 0)};
  writeFile(dir / "in.bin", records);
  const std::vector<fs::path> inputs{dir / "in.bin"};
  const fs::path out{dir / "out.bin"};

  ASSERT_EQ(shuffleRecords(inputs, out, GetParam().bucket_records, 1), TOTAL);
  EXPECT_NE(scoresOf(readFile(out)), scoresOf(records));
}

TEST_P(ShuffleBucketTest, NoTempFilesLeft) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", makeRecords(TOTAL, 0));
  const std::vector<fs::path> inputs{dir / "in.bin"};
  const fs::path out{dir / "out.bin"};

  ASSERT_EQ(shuffleRecords(inputs, out, GetParam().bucket_records, 1), TOTAL);
  EXPECT_FALSE(fs::exists(withSuffix(out, ".tmp")));
  EXPECT_FALSE(fs::exists(withSuffix(out, ".partial")));
}

INSTANTIATE_TEST_SUITE_P(
    Shuffle, ShuffleBucketTest,
    ::testing::Values(BucketCase{.name = "TinyBuckets", .bucket_records = 8},
                      BucketCase{.name = "SmallBuckets", .bucket_records = 64},
                      BucketCase{.name = "ExactFit", .bucket_records = TOTAL},
                      BucketCase{.name = "SingleLargeBucket",
                                 .bucket_records = 1'000'000}),
    nameBucketCase);

TEST(Shuffle, SameSeedSameOutputDifferentSeedDifferentOutput) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", makeRecords(TOTAL, 0));
  const std::vector<fs::path> inputs{dir / "in.bin"};

  ASSERT_EQ(shuffleRecords(inputs, dir / "seed7a.bin", 64, 7), TOTAL);
  ASSERT_EQ(shuffleRecords(inputs, dir / "seed7b.bin", 64, 7), TOTAL);
  ASSERT_EQ(shuffleRecords(inputs, dir / "seed8.bin", 64, 8), TOTAL);

  const std::vector<int16_t> seed7{scoresOf(readFile(dir / "seed7a.bin"))};
  EXPECT_EQ(scoresOf(readFile(dir / "seed7b.bin")), seed7);
  EXPECT_NE(scoresOf(readFile(dir / "seed8.bin")), seed7);
}

TEST(Shuffle, PartialTrailingRecordDropped) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", makeRecords(100, 0));
  {
    std::ofstream append{dir / "in.bin", std::ios::binary | std::ios::app};
    append.write("garbage", 7);
  }
  const std::vector<fs::path> inputs{dir / "in.bin"};
  const fs::path out{dir / "out.bin"};

  EXPECT_EQ(shuffleRecords(inputs, out, 64, 1), 100);
  EXPECT_EQ(fs::file_size(out), 100 * sizeof(PackedRecord));
}

TEST(Shuffle, EmptyInputGivesEmptyOutput) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", {});
  const std::vector<fs::path> inputs{dir / "in.bin"};
  const fs::path out{dir / "out.bin"};

  EXPECT_EQ(shuffleRecords(inputs, out, 64, 1), 0);
  ASSERT_TRUE(fs::exists(out));
  EXPECT_EQ(fs::file_size(out), 0);
}

TEST(Shuffle, ThrowsOnZeroBucketRecords) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", makeRecords(10, 0));
  const std::vector<fs::path> inputs{dir / "in.bin"};

  EXPECT_THROW(static_cast<void>(shuffleRecords(inputs, dir / "out.bin", 0, 1)),
               std::invalid_argument);
  EXPECT_FALSE(fs::exists(dir / "out.bin"));
}

TEST(Shuffle, ThrowsIfOutputExistsAndLeavesItUntouched) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", makeRecords(10, 0));
  const std::vector<fs::path> inputs{dir / "in.bin"};
  const fs::path out{dir / "out.bin"};
  {
    std::ofstream existing{out, std::ios::binary};
    existing.write("x", 1);
  }

  EXPECT_THROW(static_cast<void>(shuffleRecords(inputs, out, 64, 1)),
               std::runtime_error);
  EXPECT_EQ(fs::file_size(out), 1);
  EXPECT_FALSE(fs::exists(withSuffix(out, ".tmp")));
}

TEST(Shuffle, ThrowsIfTempDirExistsAndLeavesItUntouched) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", makeRecords(10, 0));
  const std::vector<fs::path> inputs{dir / "in.bin"};
  const fs::path out{dir / "out.bin"};
  const fs::path stale_tmp{withSuffix(out, ".tmp")};
  fs::create_directory(stale_tmp);
  writeFile(stale_tmp / "bucket_0.bin", makeRecords(5, 0));

  EXPECT_THROW(static_cast<void>(shuffleRecords(inputs, out, 64, 1)),
               std::runtime_error);
  EXPECT_TRUE(fs::exists(stale_tmp / "bucket_0.bin"));
  EXPECT_FALSE(fs::exists(out));
}

TEST(Shuffle, MissingInputThrowsAndCleansUp) {
  const ScratchDir dir;
  const std::vector<fs::path> inputs{dir / "missing.bin"};
  const fs::path out{dir / "out.bin"};

  EXPECT_THROW(static_cast<void>(shuffleRecords(inputs, out, 64, 1)),
               fs::filesystem_error);
  EXPECT_FALSE(fs::exists(out));
  EXPECT_FALSE(fs::exists(withSuffix(out, ".tmp")));
  EXPECT_FALSE(fs::exists(withSuffix(out, ".partial")));
}
