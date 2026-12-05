#include <torch/torch.h>

#include <argparse/argparse.hpp>
#include <array>
#include <bit>
#include <chess_ai/nnue/data_loader.hpp>
#include <chess_ai/nnue/features.hpp>
#include <chess_ai/nnue/network.hpp>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>

#include "model.hpp"

namespace {

static_assert(std::endian::native == std::endian::little,
              "net file is little-endian, written as raw bytes");

constexpr auto QA_D{static_cast<double>(QA)};
constexpr auto QB_D{static_cast<double>(QB)};
constexpr auto INT16_LIMIT{
    static_cast<double>(std::numeric_limits<int16_t>::max()),
};
constexpr auto INT32_LIMIT{
    static_cast<double>(std::numeric_limits<int32_t>::max()),
};
// Output weights: c * w_q (c <= QA) must fit int16 for the mullo/madd trick.
constexpr double OUTPUT_WEIGHT_LIMIT{INT16_LIMIT / QA_D};

struct Config {
  std::filesystem::path checkpoint;
  std::filesystem::path out;
  bool info{false};
};

// One exported tensor: float source, quantization scale, range limit of the
// quantized values, stored integer type.
struct Layer {
  std::string name;
  torch::Tensor weights;
  double scale;
  double limit;
  torch::ScalarType dtype;
};

auto loadModel(const std::filesystem::path& path) -> Nnue {
  Nnue model;
  torch::serialize::InputArchive archive;
  torch::serialize::InputArchive model_archive;
  archive.load_from(path.string(), torch::kCPU);
  archive.read(MODEL_KEY, model_archive);
  model->load(model_archive);
  return model;
}

// File order. FT weights drop the EmbeddingBag padding row; l1.weight is
// [stm 256 | nstm 256].
auto layers(Nnue& model) -> std::array<Layer, 4> {
  return {
      {
          {
              .name = "ft.weight",
              .weights = model->ft->weight.narrow(0, 0, NUM_FEATURES),
              .scale = QA_D,
              .limit = INT16_LIMIT,
              .dtype = torch::kInt16,
          },
          {
              .name = "ft_bias",
              .weights = model->ft_bias,
              .scale = QA_D,
              .limit = INT16_LIMIT,
              .dtype = torch::kInt16,
          },
          {
              .name = "l1.weight",
              .weights = model->l1->weight,
              .scale = QB_D,
              .limit = OUTPUT_WEIGHT_LIMIT,
              .dtype = torch::kInt16,
          },
          {
              .name = "l1.bias",
              .weights = model->l1->bias,
              .scale = QA_D * QB_D,
              .limit = INT32_LIMIT,
              .dtype = torch::kInt32,
          },
      },
  };
}

auto printInfo(Nnue& model) -> bool {
  bool ok{true};
  for (const Layer& layer : layers(model)) {
    const double max{layer.weights.abs().max().item<double>()};
    const double mean{layer.weights.abs().mean().item<double>()};
    const double quantized{max * layer.scale};
    const bool fits{quantized <= layer.limit};
    ok &= fits;
    std::cout << std::format(
        "{:<10} max {:>9.5f}  mean {:>8.5f}  quantized max {:>12.1f}  "
        "limit {:>12.1f}  {}\n",
        layer.name, max, mean, quantized, layer.limit,
        fits ? "ok" : "OVERFLOW");
  }
  const double padding{
      model->ft->weight[FEATURE_PADDING].abs().max().item<double>(),
  };
  std::cout << std::format("padding row max |w| {} (expect 0)\n", padding);
  return ok;
}

void writeBytes(std::ofstream& out, const void* data, size_t bytes) {
  out.write(static_cast<const char*>(data),
            static_cast<std::streamsize>(bytes));
}

// Layout in network.hpp. Written to OUT.tmp then renamed.
void exportNet(Nnue& model, const std::filesystem::path& path) {
  std::filesystem::path tmp{path};
  tmp += ".tmp";
  {
    std::ofstream out{tmp, std::ios::binary};
    if (!out) {
      throw std::runtime_error{"cannot open " + tmp.string()};
    }
    const std::array<uint32_t, 4> header{
        NET_MAGIC,
        NET_VERSION,
        NUM_FEATURES,
        HIDDEN_SIZE,
    };
    writeBytes(out, header.data(), sizeof(header));
    for (const Layer& layer : layers(model)) {
      const auto rounded = (layer.weights * layer.scale).round();
      const double max{rounded.abs().max().item<double>()};
      if (max > layer.limit) {
        throw std::runtime_error{
            std::format("{} quantized max {} exceeds limit {}", layer.name, max,
                        layer.limit)};
      }
      const auto q = rounded.to(layer.dtype).contiguous();
      writeBytes(out, q.const_data_ptr(), q.nbytes());
    }
    out.close();
    if (!out) {
      throw std::runtime_error{"write failed: " + tmp.string()};
    }
  }
  std::filesystem::rename(tmp, path);
}

auto parseArgs(std::span<const char* const> args, Config& cfg) -> bool {
  try {
    argparse::ArgumentParser program{"export_net", "",
                                     argparse::default_arguments::help};
    program.add_description(
        "Exports a trainer checkpoint as a quantized net file (QA 255, QB 64;\n"
        "int16 FT weights/bias and output weights, int32 output bias).");
    program.add_argument("checkpoint")
        .metavar("FILE")
        .help("trainer checkpoint, e.g. nets/run2_e5.pt")
        .store_into(cfg.checkpoint);
    program.add_argument("--out")
        .metavar("FILE")
        .help("net file to write; refuses to overwrite")
        .store_into(cfg.out);
    program.add_argument("--info")
        .help("print per-layer weight ranges vs quantization limits, no export")
        .store_into(cfg.info);
    program.parse_args(static_cast<int>(args.size()), args.data());

    std::error_code ec;
    if (!std::filesystem::is_regular_file(cfg.checkpoint, ec)) {
      throw std::runtime_error{"not a regular file: " +
                               cfg.checkpoint.string()};
    }
    if (cfg.info == !cfg.out.empty()) {
      throw std::runtime_error{"give exactly one of --out and --info"};
    }
    if (!cfg.out.empty() && std::filesystem::exists(cfg.out, ec)) {
      throw std::runtime_error{cfg.out.string() +
                               " exists; refusing to overwrite"};
    }
    return true;
  } catch (const std::exception& e) {
    std::cerr << std::format(
        "export_net: {}\nrun 'export_net --help' for usage\n", e.what());
    return false;
  }
}

auto run(const Config& cfg) -> bool {
  Nnue model{loadModel(cfg.checkpoint)};
  const torch::NoGradGuard no_grad;
  if (cfg.info) {
    return printInfo(model);
  }
  exportNet(model, cfg.out);
  std::cerr << std::format("export_net: wrote {}\n", cfg.out.string());
  return true;
}

}  // namespace

auto main(int argc, const char* argv[]) -> int {
  Config cfg;
  if (!parseArgs({argv, static_cast<size_t>(argc)}, cfg)) {
    return 1;
  }
  try {
    return run(cfg) ? 0 : 2;
  } catch (const std::exception& e) {
    std::cerr << "export_net: error: " << e.what() << '\n';
    return 1;
  }
}
