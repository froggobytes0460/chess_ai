#include <torch/torch.h>

#include <chess_ai/nnue/training_data.hpp>
#include <iostream>

auto main() -> int {
  const torch::Device device{torch::cuda::is_available() ? torch::kCUDA
                                                         : torch::kCPU};

  const auto t{torch::ones({2, 2}, device)};
  std::cout << "device " << device << ", sum " << t.sum().item<float>()
            << ", record " << sizeof(PackedRecord) << " B\n";
  return 0;
}
