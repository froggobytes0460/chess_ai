#ifndef CHESS_AI_EVAL_EVAL_HPP
#define CHESS_AI_EVAL_EVAL_HPP

#include <chess_ai/board/position.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/nnue/accumulator.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <vector>

// Full evaluation from scratch (refresh + forward), side-to-move perspective.
[[nodiscard]] auto evaluate(const Position& pos) -> int32_t;

// Per-ply NNUE accumulators for incremental evaluation during search. Slot
// `ply` holds the accumulator of the position at that ply; slot 0 is set by
// `reset`, deeper slots by `push`/`pushNull` from slot `ply - 1`. Undoing a
// move needs nothing: the parent slot is untouched.
class EvalStack {
 public:
  explicit EvalStack(size_t plies);

  // Sets slot 0 to `root` (full refresh).
  void reset(const Position& root);
  // Sets slot `ply` from slot `ply - 1` for `move`; `pos_after` is the
  // position after `move`, `captured` its `MoveState::captured`.
  void push(int ply, const Position& pos_after, Move move, Piece captured);
  // Sets slot `ply` to slot `ply - 1` (null move: no piece changes).
  void pushNull(int ply);
  // Same result as `evaluate(pos)` when slot `ply` matches `pos`.
  [[nodiscard]] auto evaluate(const Position& pos, int ply) const -> int32_t;

 private:
  std::vector<Accumulator> stack_;
};

// Compile-time default net path, loaded on first `evaluate` unless
// `loadEvalFile` ran first.
[[nodiscard]] auto defaultEvalFile() -> std::string_view;

// Replaces the engine net with the one at `path`. Throws `std::runtime_error`
// if the file cannot be read or is not a valid net; the current net stays.
// Not thread-safe: no evaluation may run concurrently.
void loadEvalFile(const std::filesystem::path& path);

#endif  // !CHESS_AI_EVAL_EVAL_HPP
