# LibTorch NNUE trainer. Torch is found only in this directory: its imported
# targets are directory-scoped, so no other target can link it. Point CMake at
# LibTorch with -DCMAKE_PREFIX_PATH=<libtorch or torch.utils.cmake_prefix_path>.
find_package(Torch REQUIRED)

# Engine libraries use the cxx11 libstdc++ ABI; pre-cxx11 LibTorch builds would
# fail to link against them (std::string in signatures).
if(TORCH_CXX_FLAGS MATCHES "_GLIBCXX_USE_CXX11_ABI=0")
  message(
    FATAL_ERROR
      "LibTorch uses pre-cxx11 ABI (_GLIBCXX_USE_CXX11_ABI=0); use a cxx11 ABI "
      "build (torch >= 2.7 wheels, or libtorch cxx11-abi download).")
endif()

add_executable(train ./train.cpp)
target_link_libraries(train PRIVATE chess_nnue compiler_flags torch
                                    argparse::argparse)

add_executable(export_net ./export_net.cpp)
target_link_libraries(export_net PRIVATE chess_nnue compiler_flags torch
                                         argparse::argparse)
