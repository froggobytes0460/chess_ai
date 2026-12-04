add_executable(magic_gen ./magic_gen.cpp)
target_link_libraries(magic_gen PRIVATE chess_engine compiler_flags)

add_executable(perft_bench ./perft_bench.cpp)
target_link_libraries(perft_bench PRIVATE chess_engine compiler_flags)

add_executable(datagen ./datagen.cpp)
target_link_libraries(datagen PRIVATE chess_engine compiler_flags
                                      argparse::argparse Threads::Threads)

add_executable(data_stats ./data_stats.cpp)
target_link_libraries(data_stats PRIVATE chess_engine compiler_flags
                                         argparse::argparse)

add_executable(shuffle_data ./shuffle_data.cpp)
target_link_libraries(shuffle_data PRIVATE chess_engine compiler_flags
                                           argparse::argparse)
