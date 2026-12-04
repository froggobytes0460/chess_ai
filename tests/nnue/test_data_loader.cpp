#include <gtest/gtest.h>

#include <algorithm>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/bitops.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/nnue/data_loader.hpp>
#include <chess_ai/nnue/features.hpp>
#include <chess_ai/nnue/training_data.hpp>
#include <cstddef>
#include <cstdint>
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
    return fs::path{::testing::TempDir()} / ("loader_" + name);
  }

  fs::path path_;
};

// White to move, records differ only in score (0, 1, ...), so the
// stm-relative score the loader returns identifies a record.
auto makeRecords(size_t count) -> std::vector<PackedRecord> {
  const Position pos{FEN};
  std::vector<PackedRecord> records;
  records.reserve(count);
  for (size_t i{0}; i < count; ++i) {
    PackedRecord& record{
        records.emplace_back(pos, static_cast<int16_t>(i)),
    };
    record.setResult(static_cast<GameResult>(i % 3));
  }
  return records;
}

void writeFile(const fs::path& path, const std::vector<PackedRecord>& records) {
  std::ofstream out{path, std::ios::binary};
  writeRecords(out, records);
}

struct Epoch {
  std::vector<size_t> batch_sizes;
  std::vector<float> scores;  // in serving order
};

auto runEpoch(DataLoader& loader, size_t capacity) -> Epoch {
  Batch batch{capacity};
  Epoch epoch;
  while (loader.nextBatch(batch)) {
    epoch.batch_sizes.push_back(batch.size);
    epoch.scores.insert(
        epoch.scores.end(), batch.score.begin(),
        batch.score.begin() + static_cast<std::ptrdiff_t>(batch.size));
  }
  return epoch;
}

auto sorted(std::vector<float> values) -> std::vector<float> {
  std::ranges::sort(values);
  return values;
}

auto expectedScores(size_t count) -> std::vector<float> {
  std::vector<float> scores(count);
  for (size_t i{0}; i < count; ++i) {
    scores[i] = static_cast<float>(i);
  }
  return scores;
}

// Sorted feature indices of every piece on the board, plus padding up to
// MAX_ACTIVE_FEATURES.
auto expectedFeatures(const Position& pos, Color perspective)
    -> std::vector<int32_t> {
  std::vector<int32_t> features;
  for (int sq{0}; sq < 64; ++sq) {
    const Piece piece{pos.pieceAt(static_cast<Square>(sq))};
    if (piece != Piece::NONE) {
      features.push_back(
          featureIndex(perspective, piece, static_cast<Square>(sq)));
    }
  }
  std::ranges::sort(features);
  features.resize(MAX_ACTIVE_FEATURES, FEATURE_PADDING);
  return features;
}

// Active features sorted, padding kept at the end (padding > every index).
auto sortedSlot(const std::vector<int32_t>& features, size_t slot)
    -> std::vector<int32_t> {
  const auto begin{
      features.begin() +
          static_cast<std::ptrdiff_t>(slot * MAX_ACTIVE_FEATURES),
  };
  std::vector<int32_t> out{
      begin,
      begin + static_cast<std::ptrdiff_t>(MAX_ACTIVE_FEATURES),
  };
  std::ranges::sort(out);
  return out;
}

struct RecordCase {
  const char* name;
  const char* fen;
  int16_t stm_score;
  GameResult result;
  float expected_result;  // stm-relative
};

auto nameRecordCase(const ::testing::TestParamInfo<RecordCase>& info)
    -> std::string {
  return info.param.name;
}

constexpr const char* START_FEN{
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
};
constexpr const char* KIWIPETE_BLACK_FEN{
    "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R b KQkq - 0 1",
};
constexpr const char* KVK_BLACK_FEN{"8/8/4k3/8/8/4K3/8/8 b - - 0 1"};

constexpr size_t TOTAL{1000};
}  // namespace

class DataLoaderRecordTest : public ::testing::TestWithParam<RecordCase> {};

TEST_P(DataLoaderRecordTest, FeaturesScoreAndResultAreStmRelative) {
  const ScratchDir dir;
  const Position pos{GetParam().fen};
  PackedRecord record{pos, GetParam().stm_score};
  record.setResult(GetParam().result);
  writeFile(dir / "in.bin", {record});

  DataLoader loader{dir / "in.bin", 4, 1};
  Batch batch{4};
  ASSERT_TRUE(loader.nextBatch(batch));
  ASSERT_EQ(batch.size, 1);

  const Color stm{pos.sideToMove()};
  EXPECT_EQ(sortedSlot(batch.stm_features, 0), expectedFeatures(pos, stm));
  EXPECT_EQ(sortedSlot(batch.nstm_features, 0),
            expectedFeatures(pos, opposite(stm)));
  EXPECT_EQ(batch.score[0], static_cast<float>(GetParam().stm_score));
  EXPECT_EQ(batch.result[0], GetParam().expected_result);

  EXPECT_FALSE(loader.nextBatch(batch));
}

INSTANTIATE_TEST_SUITE_P(
    DataLoader, DataLoaderRecordTest,
    ::testing::Values(RecordCase{.name = "StartWhiteWin",
                                 .fen = START_FEN,
                                 .stm_score = 35,
                                 .result = GameResult::WHITE_WIN,
                                 .expected_result = 1.0F},
                      RecordCase{.name = "StartBlackWin",
                                 .fen = START_FEN,
                                 .stm_score = -200,
                                 .result = GameResult::BLACK_WIN,
                                 .expected_result = 0.0F},
                      RecordCase{.name = "KiwipeteBlackToMoveWhiteWin",
                                 .fen = KIWIPETE_BLACK_FEN,
                                 .stm_score = 100,
                                 .result = GameResult::WHITE_WIN,
                                 .expected_result = 0.0F},
                      RecordCase{.name = "KiwipeteBlackToMoveBlackWin",
                                 .fen = KIWIPETE_BLACK_FEN,
                                 .stm_score = -150,
                                 .result = GameResult::BLACK_WIN,
                                 .expected_result = 1.0F},
                      RecordCase{.name = "KvKBlackToMoveDraw",
                                 .fen = KVK_BLACK_FEN,
                                 .stm_score = -50,
                                 .result = GameResult::DRAW,
                                 .expected_result = 0.5F}),
    nameRecordCase);

TEST(DataLoader, OneEpochServesEveryRecordOnce) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", makeRecords(TOTAL));

  DataLoader loader{dir / "in.bin", 64, 1};
  const Epoch epoch{runEpoch(loader, 100)};

  EXPECT_EQ(epoch.batch_sizes, std::vector<size_t>(10, 100));
  EXPECT_EQ(sorted(epoch.scores), expectedScores(TOTAL));
}

TEST(DataLoader, LastBatchIsPartial) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", makeRecords(250));

  DataLoader loader{dir / "in.bin", 64, 1};
  const Epoch epoch{runEpoch(loader, 100)};

  EXPECT_EQ(epoch.batch_sizes, (std::vector<size_t>{100, 100, 50}));
  EXPECT_EQ(sorted(epoch.scores), expectedScores(250));
}

TEST(DataLoader, StaysExhaustedUntilRewind) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", makeRecords(10));

  DataLoader loader{dir / "in.bin", 4, 1};
  Batch batch{16};
  ASSERT_TRUE(loader.nextBatch(batch));
  EXPECT_EQ(batch.size, 10);
  EXPECT_FALSE(loader.nextBatch(batch));
  EXPECT_FALSE(loader.nextBatch(batch));
}

TEST(DataLoader, RewindStartsNewEpochInNewOrder) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", makeRecords(TOTAL));

  DataLoader loader{dir / "in.bin", 64, 1};
  const Epoch first{runEpoch(loader, 100)};
  loader.rewind();
  const Epoch second{runEpoch(loader, 100)};

  EXPECT_EQ(second.batch_sizes, first.batch_sizes);
  EXPECT_EQ(sorted(second.scores), expectedScores(TOTAL));
  EXPECT_NE(second.scores, first.scores);
}

TEST(DataLoader, SameSeedSameOrder) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", makeRecords(TOTAL));

  DataLoader a{dir / "in.bin", 64, 7};
  DataLoader b{dir / "in.bin", 64, 7};
  EXPECT_EQ(runEpoch(a, 100).scores, runEpoch(b, 100).scores);
}

TEST(DataLoader, PartialTrailingRecordDropped) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", makeRecords(100));
  {
    std::ofstream append{dir / "in.bin", std::ios::binary | std::ios::app};
    append.write("garbage", 7);
  }

  DataLoader loader{dir / "in.bin", 64, 1};
  EXPECT_EQ(sorted(runEpoch(loader, 32).scores), expectedScores(100));
}

TEST(DataLoader, EmptyFileYieldsNoBatch) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", {});

  DataLoader loader{dir / "in.bin", 64, 1};
  Batch batch{8};
  EXPECT_FALSE(loader.nextBatch(batch));
  EXPECT_EQ(batch.size, 0);
}

TEST(DataLoader, ThrowsOnMissingFile) {
  const ScratchDir dir;
  EXPECT_THROW(DataLoader(dir / "missing.bin", 64, 1), std::runtime_error);
}

TEST(DataLoader, ThrowsOnZeroBuffer) {
  const ScratchDir dir;
  writeFile(dir / "in.bin", makeRecords(10));
  EXPECT_THROW(DataLoader(dir / "in.bin", 0, 1), std::invalid_argument);
}

TEST(DataLoader, ThrowsOnRecordWithoutResult) {
  const ScratchDir dir;
  const PackedRecord record{Position{FEN}, 0};  // result stays NONE
  {
    // writeRecords asserts a result is set, so write the raw bytes.
    std::ofstream out{dir / "in.bin", std::ios::binary};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    out.write(reinterpret_cast<const char*>(&record), sizeof(record));
  }

  DataLoader loader{dir / "in.bin", 4, 1};
  Batch batch{4};
  EXPECT_THROW((void)loader.nextBatch(batch), std::runtime_error);
}
