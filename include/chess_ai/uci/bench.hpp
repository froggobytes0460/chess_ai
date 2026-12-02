#ifndef CHESS_AI_UCI_BENCH_HPP
#define CHESS_AI_UCI_BENCH_HPP

#include <iosfwd>

constexpr int DEFAULT_BENCH_DEPTH{10};

void runBench(std::ostream& out, int depth);

#endif  // !CHESS_AI_UCI_BENCH_HPP
