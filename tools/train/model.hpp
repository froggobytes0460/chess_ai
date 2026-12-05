#ifndef TOOLS_TRAIN_MODEL_HPP
#define TOOLS_TRAIN_MODEL_HPP

#include <torch/torch.h>

#include <chess_ai/nnue/data_loader.hpp>
#include <chess_ai/nnue/features.hpp>

// Checkpoint archive keys, shared by save and load.
constexpr const char* MODEL_KEY{"model"};
constexpr const char* OPTIMIZER_KEY{"optimizer"};
constexpr const char* EPOCH_KEY{"epoch"};

struct NnueImpl : torch::nn::Module {
  torch::nn::EmbeddingBag ft{nullptr};
  torch::nn::Linear l1{nullptr};
  torch::Tensor ft_bias;

  NnueImpl();
  // features: [2B, 32] indices, rows 0..B-1 stm, rows B..2B-1 nstm.
  auto forward(const torch::Tensor& features) -> torch::Tensor;
};
TORCH_MODULE(Nnue);

inline NnueImpl::NnueImpl()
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

inline auto NnueImpl::forward(const torch::Tensor& features) -> torch::Tensor {
  // One lookup for both perspectives; halves become [stm | nstm] columns.
  const auto acc = (ft(features) + ft_bias).clamp(0, 1).square();
  const auto halves = acc.chunk(2, 0);
  return l1(torch::cat({halves[0], halves[1]}, 1));
}

#endif  // !TOOLS_TRAIN_MODEL_HPP
