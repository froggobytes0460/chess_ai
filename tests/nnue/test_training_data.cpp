#include <gtest/gtest.h>

#include <array>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/bitops.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/nnue/training_data.hpp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace {
struct RecordCase {
  const char* name;
  const char* fen;
  int16_t stm_score;
};

auto nameRecordCase(const ::testing::TestParamInfo<RecordCase>& info)
    -> std::string {
  return info.param.name;
}

// First two FEN fields (placement, side to move) + the fields a record drops.
auto expectedRecordFen(const std::string& fen) -> std::string {
  const size_t placement_end{fen.find(' ')};
  return fen.substr(0, placement_end + 2) + " - - 0 1";
}

auto sameBytes(const PackedRecord& a, const PackedRecord& b) -> bool {
  return std::memcmp(&a, &b, sizeof(PackedRecord)) == 0;
}
}  // namespace

class PackedRecordTest : public ::testing::TestWithParam<RecordCase> {};

TEST_P(PackedRecordTest, ToFenKeepsPlacementAndSideToMove) {
  const Position pos{GetParam().fen};
  const PackedRecord record{pos, GetParam().stm_score};
  EXPECT_EQ(record.toFEN(), expectedRecordFen(GetParam().fen));
}

TEST_P(PackedRecordTest, ForEachPieceMatchesPosition) {
  const Position pos{GetParam().fen};
  const PackedRecord record{pos, GetParam().stm_score};

  std::array<Piece, 64> board{};
  int count{0};
  record.forEachPiece([&board, &count](Piece piece, Square sq) -> void {
    board[static_cast<size_t>(sq)] = piece;
    ++count;
  });

  EXPECT_EQ(count, popCount(pos.occupiedAll()));
  for (size_t sq{0}; sq < 64; ++sq) {
    EXPECT_EQ(board[sq], pos.pieceAt(static_cast<Square>(sq)))
        << "square " << sq;
  }
}

TEST_P(PackedRecordTest, ScoreStoredWhiteRelative) {
  const Position pos{GetParam().fen};
  const PackedRecord record{pos, GetParam().stm_score};
  const int16_t expected{
      pos.sideToMove() == Color::WHITE
          ? GetParam().stm_score
          : static_cast<int16_t>(-GetParam().stm_score),
  };
  EXPECT_EQ(record.sideToMove(), pos.sideToMove());
  EXPECT_EQ(record.whiteScore(), expected);
}

TEST_P(PackedRecordTest, ResultIsNoneUntilSet) {
  const Position pos{GetParam().fen};
  PackedRecord record{pos, GetParam().stm_score};
  EXPECT_EQ(record.result(), GameResult::NONE);
  record.setResult(GameResult::WHITE_WIN);
  EXPECT_EQ(record.result(), GameResult::WHITE_WIN);
}

INSTANTIATE_TEST_SUITE_P(
    TrainingData, PackedRecordTest,
    ::testing::Values(
        RecordCase{
            .name = "StartPos",
            .fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
            .stm_score = 25,
        },
        RecordCase{
            .name = "Kiwipete",
            .fen = "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R "
                   "w KQkq - 0 1",
            .stm_score = -140,
        },
        RecordCase{
            .name = "BlackToMove",
            .fen = "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 "
                   "1",
            .stm_score = -30,
        },
        RecordCase{
            .name = "KingsOnly",
            .fen = "8/8/4k3/8/8/4K3/8/8 b - - 0 1",
            .stm_score = 0,
        },
        RecordCase{
            .name = "PromotedPieces",
            .fen = "QQQ1k3/8/8/8/8/8/8/4K1qq w - - 0 1",
            .stm_score = 900,
        }),
    nameRecordCase);

TEST(RecordIo, WriteThenReadGivesIdenticalBytes) {
  std::vector<PackedRecord> written{
      PackedRecord{
          Position{"rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"},
          10,
      },
      PackedRecord{Position{"8/8/4k3/8/8/4K3/8/8 b - - 0 1"}, -5},
      PackedRecord{Position{"QQQ1k3/8/8/8/8/8/8/4K1qq w - - 0 1"}, 300},
  };
  written[0].setResult(GameResult::WHITE_WIN);
  written[1].setResult(GameResult::DRAW);
  written[2].setResult(GameResult::BLACK_WIN);

  std::stringstream stream;
  writeRecords(stream, written);
  EXPECT_EQ(stream.str().size(), written.size() * sizeof(PackedRecord));

  std::vector<PackedRecord> read(written.size());
  ASSERT_EQ(readRecords(stream, read), written.size());
  for (size_t i{0}; i < written.size(); ++i) {
    EXPECT_TRUE(sameBytes(read[i], written[i])) << "record " << i;
  }
}

TEST(RecordIo, ReadReturnsPartialCountThenZeroAtEof) {
  std::vector<PackedRecord> written{
      PackedRecord{Position{"8/8/4k3/8/8/4K3/8/8 w - - 0 1"}, 0},
      PackedRecord{Position{"8/8/4k3/8/8/4K3/8/8 b - - 0 1"}, 0},
  };
  for (PackedRecord& record : written) {
    record.setResult(GameResult::DRAW);
  }

  std::stringstream stream;
  writeRecords(stream, written);

  std::vector<PackedRecord> read(5);
  EXPECT_EQ(readRecords(stream, read), written.size());
  EXPECT_EQ(readRecords(stream, read), 0);
}
