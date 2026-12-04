#include <torch/torch.h>

#include <algorithm>
#include <argparse/argparse.hpp>
#include <chess_ai/nnue/data_loader.hpp>
#include <chess_ai/nnue/features.hpp>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <filesystem>
#include <format>
#include <iostream>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <thread>

namespace {

constexpr double LR_DROP_FACTOR{0.1};
constexpr int64_t PROGRESS_BATCHES{100};
constexpr size_t PREFETCH_DEPTH{2};  // batches ready on device ahead of use

// Checkpoint archive keys, shared by save and load.
constexpr const char* MODEL_KEY{"model"};
constexpr const char* OPTIMIZER_KEY{"optimizer"};
constexpr const char* EPOCH_KEY{"epoch"};

struct Config {
  std::filesystem::path data;
  std::filesystem::path val;  // empty = no validation
  std::filesystem::path out;
  std::filesystem::path resume;  // empty = fresh start
  size_t epochs{10};
  size_t lr_drop{0};  // epochs after this one use lr * LR_DROP_FACTOR; 0 = off
  size_t batch{16384};
  size_t buffer{1'048'576};  // 2^20 = 32 MB
  double lr{1e-3};
  double lambda{0.75};  // target = lambda * eval WDL + (1 - lambda) * result
  double scale{400.0};  // cp per sigmoid unit; engine eval = output * scale
  uint64_t seed{123};
};

struct NnueImpl : torch::nn::Module {
  torch::nn::EmbeddingBag ft{nullptr};
  torch::nn::Linear l1{nullptr};
  torch::Tensor ft_bias;

  NnueImpl();
  // features: [2B, 32] indices, rows 0..B-1 stm, rows B..2B-1 nstm.
  auto forward(const torch::Tensor& features) -> torch::Tensor;
};
TORCH_MODULE(Nnue);

NnueImpl::NnueImpl()
    : ft(register_module(
          "ft", torch::nn::EmbeddingBag(torch::nn::EmbeddingBagOptions(
                                            NUM_FEATURES + 1, HIDDEN_SIZE)
                                            .mode(torch::kSum)
                                            .padding_idx(FEATURE_PADDING)))),
      l1(register_module("l1", torch::nn::Linear(2 * HIDDEN_SIZE, 1))),
      ft_bias(register_parameter("ft_bias", torch::zeros({HIDDEN_SIZE}))) {
  torch::NoGradGuard no_grad;
  ft->weight.normal_(0.0, 0.05);
  ft->weight[FEATURE_PADDING].zero_();
}

auto NnueImpl::forward(const torch::Tensor& features) -> torch::Tensor {
  // One lookup for both perspectives; halves become [stm | nstm] columns.
  const auto acc = (ft(features) + ft_bias).clamp(0, 1).square();
  const auto halves = acc.chunk(2, 0);
  return l1(torch::cat({halves[0], halves[1]}, 1));
}

// A batch ready for the model: indices as forward() expects, blended target.
struct DeviceBatch {
  torch::Tensor features;  // [2B, 32] int32
  torch::Tensor target;    // [B, 1] float
  size_t size{0};
};

// Packs batch into fresh host tensors (pinned when device is CUDA), computes
// the target, and copies to device. The copy blocks the calling thread only,
// and fresh tensors per batch mean no buffer is reused while still in use.
auto toDevice(const Batch& batch, const torch::Device& device,
              const Config& cfg) -> DeviceBatch {
  const auto b = static_cast<int64_t>(batch.size);
  const auto host = torch::TensorOptions().pinned_memory(device.is_cuda());
  auto features =
      torch::empty({2 * b, MAX_ACTIVE_FEATURES}, host.dtype(torch::kInt32));
  auto target = torch::empty({b, 1}, host.dtype(torch::kFloat32));

  const size_t n{batch.size * MAX_ACTIVE_FEATURES};
  const std::span<int32_t> f{features.mutable_data_ptr<int32_t>(), 2 * n};
  std::copy_n(batch.stm_features.begin(), n, f.begin());
  std::copy_n(batch.nstm_features.begin(), n,
              f.begin() + static_cast<ptrdiff_t>(n));

  const std::span<float> t{target.mutable_data_ptr<float>(), batch.size};
  for (size_t i{0}; i < batch.size; ++i) {
    const double eval_wdl{1.0 / (1.0 + std::exp(-batch.score[i] / cfg.scale))};
    t[i] = static_cast<float>((cfg.lambda * eval_wdl) +
                              ((1 - cfg.lambda) * batch.result[i]));
  }
  return {
      .features = features.to(device, true),
      .target = target.to(device, true),
      .size = batch.size,
  };
}

// Runs one pass of loader on a background thread, keeping up to
// PREFETCH_DEPTH batches decoded and on the device while the current one
// trains. One Prefetcher per pass; destroying it early stops the thread.
class Prefetcher {
 public:
  Prefetcher(DataLoader& loader, const torch::Device& device, const Config& cfg)
      : loader_{loader},
        device_{device},
        cfg_{cfg},
        batch_{cfg.batch},
        thread_{
            [this](const std::stop_token& stop) -> void { produce(stop); }} {}

  // Next batch; nullopt once the pass is done (do not call again after).
  // Rethrows an error from the loader thread.
  auto next() -> std::optional<DeviceBatch> {
    std::unique_lock lock{mutex_};
    cv_.wait(lock, [this]() -> bool { return !queue_.empty(); });
    auto item = std::move(queue_.front());
    queue_.pop_front();
    if (!item && error_) {
      std::rethrow_exception(error_);
    }
    lock.unlock();
    cv_.notify_all();
    return item;
  }

 private:
  void produce(const std::stop_token& stop) {
    try {
      bool more{true};
      while (more) {
        std::optional<DeviceBatch> item;
        if (loader_.nextBatch(batch_)) {
          item = toDevice(batch_, device_, cfg_);
        }
        more = item.has_value();
        std::unique_lock lock{mutex_};
        if (!cv_.wait(lock, stop, [this]() -> bool {
              return queue_.size() < PREFETCH_DEPTH;
            })) {
          return;  // stop requested: consumer is gone
        }
        queue_.push_back(std::move(item));
        lock.unlock();
        cv_.notify_all();
      }
    } catch (...) {
      {
        const std::scoped_lock lock{mutex_};
        error_ = std::current_exception();
        queue_.emplace_back(std::nullopt);
      }
      cv_.notify_all();
    }
  }

  DataLoader& loader_;
  torch::Device device_;
  const Config& cfg_;
  Batch batch_;
  std::mutex mutex_;
  std::condition_variable_any cv_;
  std::deque<std::optional<DeviceBatch>> queue_;  // nullopt = end of pass
  std::exception_ptr error_;
  std::jthread thread_;  // last: starts after, and joins before, the rest
};

// One pass over loader; returns mean loss per position. With opt, trains
// (one optimizer step per batch, progress to stderr); without, evaluates with
// gradients off.
auto runPass(Nnue& model, DataLoader& loader, const torch::Device& device,
             const Config& cfg, torch::optim::AdamW* opt) -> double {
  std::optional<torch::NoGradGuard> no_grad;
  if (opt == nullptr) {
    no_grad.emplace();
  }
  // Loss sum stays on the device: reading it forces a sync, so only progress
  // lines and the end of the pass do.
  auto sum = torch::zeros(
      {}, torch::TensorOptions().dtype(torch::kFloat64).device(device));
  size_t positions{0};
  int64_t batches{0};
  {
    Prefetcher prefetcher{loader, device, cfg};
    while (std::optional<DeviceBatch> batch = prefetcher.next()) {
      const auto loss = torch::mse_loss(torch::sigmoid(model(batch->features)),
                                        batch->target);
      if (opt != nullptr) {
        opt->zero_grad();
        loss.backward();
        opt->step();
      }
      sum += loss.detach() * static_cast<double>(batch->size);
      positions += batch->size;
      if (opt != nullptr && ++batches % PROGRESS_BATCHES == 0) {
        std::cerr << std::format(
            "  batch {} loss {:.6f}\n", batches,
            sum.item<double>() / static_cast<double>(positions));
      }
    }
  }
  loader.rewind();
  if (positions == 0) {
    throw std::runtime_error{"data file has no records"};
  }
  return sum.item<double>() / static_cast<double>(positions);
}

// One file holds model, optimizer state and the last finished epoch. Written
// to PATH.tmp then renamed, so an interrupted save never leaves a torn file.
void saveCheckpoint(const std::filesystem::path& path, Nnue& model,
                    torch::optim::AdamW& opt, size_t epoch) {
  torch::serialize::OutputArchive model_archive;
  torch::serialize::OutputArchive opt_archive;
  torch::serialize::OutputArchive archive;
  model->save(model_archive);
  opt.save(opt_archive);
  archive.write(MODEL_KEY, model_archive);
  archive.write(OPTIMIZER_KEY, opt_archive);
  archive.write(EPOCH_KEY, torch::tensor(static_cast<int64_t>(epoch)));
  std::filesystem::path tmp{path};
  tmp += ".tmp";
  archive.save_to(tmp.string());
  std::filesystem::rename(tmp, path);
}

// Restores model and optimizer in place; returns the last finished epoch.
auto loadCheckpoint(const std::filesystem::path& path, Nnue& model,
                    torch::optim::AdamW& opt, const torch::Device& device)
    -> size_t {
  torch::serialize::InputArchive archive;
  torch::serialize::InputArchive model_archive;
  torch::serialize::InputArchive opt_archive;
  archive.load_from(path.string(), device);
  archive.read(MODEL_KEY, model_archive);
  archive.read(OPTIMIZER_KEY, opt_archive);
  model->load(model_archive);
  opt.load(opt_archive);
  torch::Tensor epoch;
  archive.read(EPOCH_KEY, epoch);
  return static_cast<size_t>(epoch.item<int64_t>());
}

auto checkpointPath(const Config& cfg, size_t epoch) -> std::filesystem::path {
  return cfg.out / std::format("epoch_{}.pt", epoch);
}

auto epochLr(const Config& cfg, size_t epoch) -> double {
  const bool dropped{cfg.lr_drop != 0 && epoch > cfg.lr_drop};
  return dropped ? cfg.lr * LR_DROP_FACTOR : cfg.lr;
}

// Fills cfg from the command line; members' initial values are the defaults.
// False = bad arguments, error already printed. --help prints usage and
// exits.
auto parseArgs(std::span<const char* const> args, Config& cfg) -> bool {
  try {
    argparse::ArgumentParser program{"train", "",
                                     argparse::default_arguments::help};
    program.add_description(
        "Trains the (768->HIDDEN)x2->1 SCReLU NNUE on a shuffled PackedRecord\n"
        "file. Writes OUT/epoch_<N>.pt (model + optimizer) after each epoch.");
    program.add_epilog(
        "Resume: --resume OUT/epoch_<N>.pt continues at epoch N+1 with the "
        "same flags.");
    // Every option stores straight into cfg; tunables show cfg's initial
    // value as the default in --help.
    const auto option = [&](const char* name, const char* metavar,
                            const char* help, auto& value) -> auto& {
      return program.add_argument(name).metavar(metavar).help(help).store_into(
          value);
    };
    const auto tunable = [&](const char* name, const char* metavar,
                             const char* help, auto& value) -> void {
      option(name, metavar, help, value).default_value(value);
    };
    option("--data", "FILE", "training data, shuffled (shuffle_data output)",
           cfg.data)
        .required();
    option("--out", "DIR", "checkpoint directory, created if missing", cfg.out)
        .required();
    option("--val", "FILE",
           "validation data, disjoint from --data; loss printed per epoch",
           cfg.val);
    option("--resume", "FILE", "checkpoint to continue from", cfg.resume);
    tunable("--epochs", "N", "total epochs, including resumed ones",
            cfg.epochs);
    tunable("--lr", "X", "AdamW learning rate", cfg.lr);
    tunable("--lr-drop", "N", "epochs after N use lr * 0.1; 0 = never",
            cfg.lr_drop);
    tunable("--batch", "N", "positions per batch", cfg.batch);
    tunable("--buffer", "N", "loader shuffle buffer in records, RAM = 32 B * N",
            cfg.buffer);
    tunable("--lambda", "X", "target weight of eval vs game result, in [0, 1]",
            cfg.lambda);
    tunable("--scale", "X", "eval scale in cp", cfg.scale);
    tunable("--seed", "N", "init and shuffle seed", cfg.seed);
    program.parse_args(static_cast<int>(args.size()), args.data());

    if (cfg.epochs == 0 || cfg.batch == 0 || cfg.buffer == 0) {
      throw std::runtime_error{"--epochs, --batch, --buffer must be > 0"};
    }
    if (cfg.lr <= 0 || cfg.scale <= 0) {
      throw std::runtime_error{"--lr and --scale must be > 0"};
    }
    if (cfg.lambda < 0 || cfg.lambda > 1) {
      throw std::runtime_error{"--lambda must be in [0, 1]"};
    }
    return true;
  } catch (const std::exception& e) {
    std::cerr << std::format("train: {}\nrun 'train --help' for usage\n",
                             e.what());
    return false;
  }
}

auto run(const Config& cfg) -> void {
  const torch::Device device{torch::cuda::is_available() ? torch::kCUDA
                                                         : torch::kCPU};
  torch::manual_seed(cfg.seed);
  std::filesystem::create_directories(cfg.out);

  Nnue model;
  model->to(device);
  torch::optim::AdamW opt{model->parameters(),
                          torch::optim::AdamWOptions(cfg.lr)};
  size_t done{0};
  if (!cfg.resume.empty()) {
    done = loadCheckpoint(cfg.resume, model, opt, device);
    std::cerr << std::format("train: resumed {} at epoch {}\n",
                             cfg.resume.string(), done);
  }

  // Seed differs per start epoch so a resumed run does not replay the
  // batch order of epoch 1.
  DataLoader loader{cfg.data, cfg.buffer, cfg.seed + done};
  std::optional<DataLoader> val_loader;
  if (!cfg.val.empty()) {
    val_loader.emplace(cfg.val, cfg.buffer, cfg.seed);
  }

  std::cerr << std::format(
      "train: device {}, data {}, epochs {}..{}, batch {}, lr {}, lambda {}, "
      "scale {}\n",
      device.str(), cfg.data.string(), done + 1, cfg.epochs, cfg.batch, cfg.lr,
      cfg.lambda, cfg.scale);

  for (size_t epoch{done + 1}; epoch <= cfg.epochs; ++epoch) {
    const double lr{epochLr(cfg, epoch)};
    for (auto& group : opt.param_groups()) {
      group.options().set_lr(lr);
    }

    const auto start{std::chrono::steady_clock::now()};
    const double train_loss{runPass(model, loader, device, cfg, &opt)};
    const std::chrono::duration<double> elapsed{
        std::chrono::steady_clock::now() - start,
    };

    std::string line{
        std::format("epoch {} lr {} train {:.6f}", epoch, lr, train_loss),
    };
    if (val_loader) {
      line += std::format(" val {:.6f}",
                          runPass(model, *val_loader, device, cfg, nullptr));
    }
    line += std::format(" ({:.1f} s)", elapsed.count());
    std::cout << line << '\n' << std::flush;  // visible in Colab logs

    saveCheckpoint(checkpointPath(cfg, epoch), model, opt, epoch);
  }
}
}  // namespace

auto main(int argc, const char* argv[]) -> int {
  Config cfg;
  if (!parseArgs({argv, static_cast<size_t>(argc)}, cfg)) {
    return 1;
  }
  try {
    run(cfg);
  } catch (const std::exception& e) {
    std::cerr << "train: error: " << e.what() << '\n';
    return 1;
  }
  return 0;
}
