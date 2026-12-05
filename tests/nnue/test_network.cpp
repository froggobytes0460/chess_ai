#include <gtest/gtest.h>

#include <chess_ai/nnue/features.hpp>
#include <chess_ai/nnue/network.hpp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// Set by tests/CMakeLists.txt. Fallback only for tools without that define
// (clang-tidy reads build/trainer/compile_commands.json, which has no tests).
#ifndef NET_PATH
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage)
#define NET_PATH "nets/run2_e5.nnue"
#endif

namespace {
// Byte offsets into the net file (layout in network.hpp).
constexpr size_t FT_WEIGHTS_OFFSET{NET_HEADER_BYTES};
constexpr size_t FT_BIAS_OFFSET{
    FT_WEIGHTS_OFFSET +
        (sizeof(int16_t) * static_cast<size_t>(NUM_FEATURES * HIDDEN_SIZE)),
};
constexpr size_t OUT_BIAS_OFFSET{NET_FILE_BYTES - sizeof(int32_t)};

// Path set by tests/CMakeLists.txt, independent of the working directory.
auto readNetFile() -> std::vector<std::byte> {
  std::ifstream in{std::filesystem::path{NET_PATH}, std::ios::binary};
  if (!in) {
    throw std::runtime_error{std::string{"cannot open "} + NET_PATH};
  }
  std::vector<char> chars{std::istreambuf_iterator<char>{in},
                          std::istreambuf_iterator<char>{}};
  std::vector<std::byte> bytes(chars.size());
  std::memcpy(bytes.data(), chars.data(), chars.size());
  return bytes;
}

template <typename T>
auto valueAt(const std::vector<std::byte>& bytes, size_t offset) -> T {
  T value{};
  std::memcpy(&value, &bytes[offset], sizeof(T));
  return value;
}

template <typename T>
void writeAt(std::vector<std::byte>& bytes, size_t offset, T value) {
  std::memcpy(&bytes[offset], &value, sizeof(T));
}

struct CorruptCase {
  const char* name;
  void (*corrupt)(std::vector<std::byte>&);
};

auto nameCorruptCase(const ::testing::TestParamInfo<CorruptCase>& info)
    -> std::string {
  return info.param.name;
}
}  // namespace

TEST(NetworkTest, LoadsExportedNet) {
  const std::vector<std::byte> bytes{readNetFile()};
  auto net{std::make_unique<Network>()};
  ASSERT_NO_THROW(loadNetwork(bytes, *net));

  // Spot-check that each field landed at its file offset.
  EXPECT_EQ(net->ft_weights[0][0], valueAt<int16_t>(bytes, FT_WEIGHTS_OFFSET));
  EXPECT_EQ(net->ft_weights[NUM_FEATURES - 1][HIDDEN_SIZE - 1],
            valueAt<int16_t>(bytes, FT_BIAS_OFFSET - sizeof(int16_t)));
  EXPECT_EQ(net->ft_bias[0], valueAt<int16_t>(bytes, FT_BIAS_OFFSET));
  EXPECT_EQ(net->out_weights[OUTPUT_INPUTS - 1],
            valueAt<int16_t>(bytes, OUT_BIAS_OFFSET - sizeof(int16_t)));
  EXPECT_EQ(net->out_bias, valueAt<int32_t>(bytes, OUT_BIAS_OFFSET));
}

class NetworkCorruptTest : public ::testing::TestWithParam<CorruptCase> {};

TEST_P(NetworkCorruptTest, Throws) {
  std::vector<std::byte> bytes{readNetFile()};
  GetParam().corrupt(bytes);
  auto net{std::make_unique<Network>()};
  EXPECT_THROW(loadNetwork(bytes, *net), std::runtime_error);
}

INSTANTIATE_TEST_SUITE_P(
    Corruptions, NetworkCorruptTest,
    ::testing::Values(
        CorruptCase{
            .name = "BadMagic",
            .corrupt = [](std::vector<std::byte>& b) -> void {
              writeAt(b, 0, NET_MAGIC + 1);
            },
        },
        CorruptCase{
            .name = "BadVersion",
            .corrupt = [](std::vector<std::byte>& b) -> void {
              writeAt(b, sizeof(uint32_t), NET_VERSION + 1);
            },
        },
        CorruptCase{
            .name = "BadFeatureCount",
            .corrupt = [](std::vector<std::byte>& b) -> void {
              writeAt(b, 2 * sizeof(uint32_t),
                      static_cast<uint32_t>(NUM_FEATURES + 1));
            },
        },
        CorruptCase{
            .name = "BadHiddenSize",
            .corrupt = [](std::vector<std::byte>& b) -> void {
              writeAt(b, 3 * sizeof(uint32_t),
                      static_cast<uint32_t>(HIDDEN_SIZE + 1));
            },
        },
        CorruptCase{
            .name = "Truncated",
            .corrupt = [](std::vector<std::byte>& b) -> void { b.pop_back(); },
        },
        CorruptCase{
            .name = "TrailingByte",
            .corrupt = [](std::vector<std::byte>& b) -> void {
              b.push_back(std::byte{0});
            },
        },
        CorruptCase{
            // Bias at int16 max plus any nonzero weight in its column.
            .name = "AccumulatorOverflow",
            .corrupt = [](std::vector<std::byte>& b) -> void {
              writeAt(b, FT_BIAS_OFFSET, int16_t{32767});
              writeAt(b, FT_WEIGHTS_OFFSET, int16_t{1});
            },
        }),
    nameCorruptCase);
