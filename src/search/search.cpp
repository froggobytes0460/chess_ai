#include <algorithm>
#include <atomic>
#include <chess_ai/board/position.hpp>
#include <chess_ai/core/bitops.hpp>
#include <chess_ai/core/move.hpp>
#include <chess_ai/core/move_list.hpp>
#include <chess_ai/core/types.hpp>
#include <chess_ai/eval/eval.hpp>
#include <chess_ai/movegen/movegen.hpp>
#include <chess_ai/search/search.hpp>
#include <chess_ai/search/tt.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>

#include "move_order.hpp"

namespace {
constexpr int32_t INF{32000};
constexpr int32_t MATE_BOUND{MATE - MAX_PLY};
// Aspiration windows: initial half-width (centipawns) and first depth used.
constexpr int32_t ASPIRATION_DELTA{25};
constexpr int ASPIRATION_MIN_DEPTH{4};
// Reverse futility pruning: max depth and margin per ply (centipawns).
constexpr int RFP_MAX_DEPTH{7};
constexpr int32_t RFP_MARGIN{100};
// Futility pruning: max depth and margin per ply (centipawns).
constexpr int FP_MAX_DEPTH{3};
constexpr int32_t FP_MARGIN{150};

// Mate scores are root-relative in search, node-relative in the TT.
constexpr auto toTT(int32_t score, int ply) -> int32_t {
  if (score >= MATE_BOUND) {
    return score + ply;
  }
  if (score <= -MATE_BOUND) {
    return score - ply;
  }
  return score;
}
constexpr auto fromTT(int32_t score, int ply) -> int32_t {
  if (score >= MATE_BOUND) {
    return score - ply;
  }
  if (score <= -MATE_BOUND) {
    return score + ply;
  }
  return score;
}

struct SearchContext {
  SearchLimits limits;
  TranspositionTable* tt{};
  std::atomic<bool>* stop{};
  EvalStack* eval{};
  uint64_t nodes{};
  bool can_stop{false};
  OrderTables order{};  // NOLINT(readability-redundant-member-init): GCC
                        // -Wmissing-field-initializers on designated init
};

auto isStopped(const SearchContext& ctx) -> bool {
  return ctx.can_stop && ctx.stop->load(std::memory_order_relaxed);
}

auto shouldStop(SearchContext& ctx) -> bool {
  if ((ctx.nodes & 2047) == 0 &&
      (ctx.nodes >= ctx.limits.nodes ||
       std::chrono::steady_clock::now() >= ctx.limits.deadline)) {
    ctx.stop->store(true, std::memory_order_relaxed);
  }
  return isStopped(ctx);
}

auto quiescence(Position& pos, int32_t alpha, int32_t beta, int ply,
                SearchContext& ctx) -> int32_t {
  if (shouldStop(ctx)) {
    return 0;
  }
  ++ctx.nodes;
  if (ply >= MAX_PLY) {
    return ctx.eval->evaluate(pos, ply);
  }
  const int32_t stand_pat = ctx.eval->evaluate(pos, ply);
  if (stand_pat >= beta) {
    return stand_pat;
  }
  alpha = std::max(stand_pat, alpha);
  int32_t best = stand_pat;

  MoveList capture_moves;
  generateCaptureMoves(pos, capture_moves);
  ScoreList scores;
  scoreMoves(pos, capture_moves, scores, Move{}, ctx.order, ply);

  BitBoard pinned{0};
  bool in_check = false;
  if (capture_moves.size() != 0) {
    pinned = pinnedPieces(pos, pos.sideToMove());
    in_check = inCheck(pos, pos.sideToMove());
  }

  for (size_t i = 0; i < capture_moves.size(); ++i) {
    pickNext(capture_moves, scores, i);
    // Best-first order: once a SEE-losing capture comes up, the rest are too.
    if (isLosingCaptureScore(scores[i])) {
      break;
    }
    const Move move = capture_moves[i];
    const bool check_legal = needsLegalityCheck(pos, move, pinned, in_check);
    const MoveState state = pos.makeMove(move);
    if (check_legal && inCheck(pos, opposite(pos.sideToMove()))) {
      pos.undoMove(move, state);
      if (isStopped(ctx)) {
        return 0;
      }
      continue;
    }
    ctx.eval->push(ply + 1, pos, move, state.captured);
    const int32_t score = -quiescence(pos, -beta, -alpha, ply + 1, ctx);
    pos.undoMove(move, state);
    if (isStopped(ctx)) {
      return 0;
    }

    best = std::max(score, best);
    alpha = std::max(score, alpha);
    if (score >= beta) {
      break;
    }
  }

  return best;
}

auto negamax(Position& pos, int depth, int32_t alpha, int32_t beta, int ply,
             SearchContext& ctx, bool allow_null) -> int32_t {
  if (shouldStop(ctx)) {
    return 0;
  }
  ++ctx.nodes;
  if (ply >= MAX_PLY) {
    return ctx.eval->evaluate(pos, ply);
  }
  if (pos.isRepetition() || pos.isInsufficientMaterial() ||
      pos.halfMoveClock() >= 100) {
    return 0;
  }
  const bool in_check = inCheck(pos, pos.sideToMove());
  if (in_check) {
    ++depth;
  }
  if (depth <= 0) {
    return quiescence(pos, alpha, beta, ply, ctx);
  }

  const uint64_t key{pos.zobristKey()};
  const auto tt_entry{ctx.tt->probe(key)};
  Move tt_move{};
  if (tt_entry.has_value()) {
    tt_move = tt_entry->move;
    const int32_t tt_score = fromTT(tt_entry->score, ply);
    if (tt_entry->depth >= depth &&
        (tt_entry->bound == Bound::EXACT ||
         (tt_entry->bound == Bound::LOWER && tt_score >= beta) ||
         (tt_entry->bound == Bound::UPPER && tt_score <= alpha))) {
      return tt_score;
    }
  }

  const bool pv_node = beta - alpha > 1;
  // Static eval is meaningless in check; -INF disables eval-based pruning.
  const int32_t static_eval = in_check ? -INF : ctx.eval->evaluate(pos, ply);

  // Reverse futility pruning: eval so far above beta that opponent cannot
  // recover within remaining depth.
  if (!pv_node && !in_check && depth <= RFP_MAX_DEPTH &&
      std::abs(beta) < MATE_BOUND &&
      static_eval - (RFP_MARGIN * depth) >= beta) {
    return static_eval;
  }

  const Color us = pos.sideToMove();
  const bool has_pieces = (pos.occupied(us) ^ pos.pieces(us, PieceType::PAWN) ^
                           pos.pieces(us, PieceType::KING)) != 0;
  if (allow_null && !in_check && depth >= 3 && has_pieces &&
      static_eval >= beta) {
    constexpr int R = 3;
    const MoveState state = pos.makeNullMove();
    ctx.eval->pushNull(ply + 1);
    const int32_t score =
        -negamax(pos, depth - 1 - R, -beta, -beta + 1, ply + 1, ctx, false);
    pos.undoNullMove(state);
    if (shouldStop(ctx)) {
      return 0;
    }
    if (score >= beta) {
      return score >= MATE_BOUND ? beta : score;
    }
  }

  // Futility pruning: quiet moves cannot lift a hopeless static eval above
  // alpha within remaining depth.
  const bool futile = !pv_node && !in_check && depth <= FP_MAX_DEPTH &&
                      std::abs(alpha) < MATE_BOUND &&
                      static_eval + (FP_MARGIN * depth) <= alpha;

  const int32_t alpha_orig = alpha;
  int32_t best = -INF;
  Move best_move{};
  int moves_searched{};
  bool legal_moves_left = false;
  MoveList moves;
  generatePseudoLegalMoves(pos, moves);
  ScoreList scores;
  scoreMoves(pos, moves, scores, tt_move, ctx.order, ply);
  const BitBoard pinned{pinnedPieces(pos, us)};

  for (size_t i = 0; i < moves.size(); ++i) {
    pickNext(moves, scores, i);
    const Move move = moves[i];
    const bool check_legal = needsLegalityCheck(pos, move, pinned, in_check);
    const MoveState state = pos.makeMove(move);
    ctx.tt->prefetch(pos.zobristKey());
    if (check_legal && inCheck(pos, opposite(pos.sideToMove()))) {
      pos.undoMove(move, state);
      if (isStopped(ctx)) {
        return 0;
      }
      continue;
    }
    legal_moves_left = true;
    const bool quiet = !move.isCapture() && !move.isPromotion();
    const bool gives_check = inCheck(pos, pos.sideToMove());
    // Keep first move so best stays a real searched score.
    if (futile && quiet && !gives_check && moves_searched > 0) {
      pos.undoMove(move, state);
      continue;
    }
    ctx.eval->push(ply + 1, pos, move, state.captured);
    int32_t score{};
    if (moves_searched == 0) {
      // PV move: full window, full depth.
      score = -negamax(pos, depth - 1, -beta, -alpha, ply + 1, ctx, true);
    } else {
      int r = 0;
      if (depth >= 3 && moves_searched >= 4 && !in_check && !gives_check &&
          quiet) {
        r = 1;
      }
      // Null window, maybe reduced.
      score =
          -negamax(pos, depth - 1 - r, -alpha - 1, -alpha, ply + 1, ctx, true);
      // Reduced search beat alpha: verify at full depth, null window.
      if (score > alpha && r > 0) {
        score =
            -negamax(pos, depth - 1, -alpha - 1, -alpha, ply + 1, ctx, true);
      }
      // Full depth beat alpha inside window: real PV candidate, full window.
      if (score > alpha && score < beta) {
        score = -negamax(pos, depth - 1, -beta, -alpha, ply + 1, ctx, true);
      }
    }
    ++moves_searched;
    pos.undoMove(move, state);
    if (isStopped(ctx)) {
      return 0;
    }

    if (score > best) {
      best = score;
      best_move = move;
    }
    alpha = std::max(score, alpha);
    if (score >= beta) {
      if (!move.isCapture() && !move.isPromotion()) {
        storeQuietCutoff(ctx.order, pos.sideToMove(), move, depth, ply);
      }
      break;
    }
  }
  if (!legal_moves_left) {
    best = in_check ? -MATE + ply : 0;
    ctx.tt->store(key, Move{}, toTT(best, ply), depth, Bound::EXACT);
    return best;
  }
  Bound bound{Bound::EXACT};
  if (best >= beta) {
    bound = Bound::LOWER;
  } else if (best <= alpha_orig) {
    bound = Bound::UPPER;
  }
  ctx.tt->store(key, bound == Bound::UPPER ? Move{} : best_move,
                toTT(best, ply), depth, bound);
  return best;
}

auto rootSearch(Position& pos, int depth, int32_t alpha, int32_t beta,
                Move pv_move, SearchContext& ctx) -> SearchResult {
  SearchResult result{.score = -INF, .depth = static_cast<int16_t>(depth)};

  MoveList moves;
  bool legal_moves_left = false;
  generatePseudoLegalMoves(pos, moves);
  ScoreList scores;
  scoreMoves(pos, moves, scores, pv_move, ctx.order, 0);
  const BitBoard pinned{pinnedPieces(pos, pos.sideToMove())};
  const bool in_check = inCheck(pos, pos.sideToMove());

  int moves_searched{};
  for (size_t i = 0; i < moves.size(); ++i) {
    pickNext(moves, scores, i);
    const Move move = moves[i];
    const bool check_legal = needsLegalityCheck(pos, move, pinned, in_check);
    const MoveState state = pos.makeMove(move);
    ctx.tt->prefetch(pos.zobristKey());
    if (check_legal && inCheck(pos, opposite(pos.sideToMove()))) {
      pos.undoMove(move, state);
      if (isStopped(ctx)) {
        return result;
      }
      continue;
    }
    legal_moves_left = true;
    ctx.eval->push(1, pos, move, state.captured);
    int32_t score{};
    if (moves_searched == 0) {
      score = -negamax(pos, depth - 1, -beta, -alpha, 1, ctx, true);
    } else {
      score = -negamax(pos, depth - 1, -alpha - 1, -alpha, 1, ctx, true);
      if (score > alpha && score < beta) {
        score = -negamax(pos, depth - 1, -beta, -alpha, 1, ctx, true);
      }
    }
    ++moves_searched;
    pos.undoMove(move, state);
    if (isStopped(ctx)) {
      return result;
    }
    if (score > result.score) {
      result.score = score;
      result.best_move = move;
    }
    alpha = std::max(alpha, score);
    if (alpha >= beta) {
      break;
    }
  }
  if (!legal_moves_left) {
    result.score = in_check ? -MATE : 0;
  }
  return result;
}
}  // namespace

auto search(Position& pos, const SearchLimits& limits, TranspositionTable& tt,
            std::atomic<bool>& stop) -> SearchResult {
  SearchResult result{};
  // Slots 0..MAX_PLY: evaluate runs at ply == MAX_PLY. Heap (~1 KB per ply).
  EvalStack eval{static_cast<size_t>(MAX_PLY) + 1};
  eval.reset(pos);
  SearchContext ctx{.limits = limits, .tt = &tt, .stop = &stop, .eval = &eval};
  for (int d = 1; d <= limits.depth; ++d) {
    int32_t delta{ASPIRATION_DELTA};
    int32_t alpha{-INF};
    int32_t beta{INF};
    if (d >= ASPIRATION_MIN_DEPTH && std::abs(result.score) < MATE_BOUND) {
      alpha = std::max(result.score - delta, -INF);
      beta = std::min(result.score + delta, INF);
    }
    Move pv_move = result.best_move;
    SearchResult iter{};
    // Re-search with a wider window until the score lands inside it.
    while (true) {
      iter = rootSearch(pos, d, alpha, beta, pv_move, ctx);
      if (isStopped(ctx)) {
        break;
      }
      if (iter.score <= alpha) {
        beta = (alpha + beta) / 2;
        alpha = std::max(iter.score - delta, -INF);
      } else if (iter.score >= beta) {
        beta = std::min(iter.score + delta, INF);
        pv_move = iter.best_move;
      } else {
        break;
      }
      delta += delta / 2;
    }
    if (isStopped(ctx)) {
      break;
    }
    result = iter;
    ctx.can_stop = true;
  }
  result.nodes = ctx.nodes;
  return result;
}
