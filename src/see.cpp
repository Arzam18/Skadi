#include "skadi/see.hpp"
#include "skadi/bitboard.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>

namespace skadi {
namespace {
constexpr int values[7] = {0, 100, 320, 330, 500, 900, 20000};
int file(int sq) { return sq & 7; }
int rank(int sq) { return sq >> 3; }
bool on_board(int f, int r) { return f >= 0 && f < 8 && r >= 0 && r < 8; }

// The square of the cheapest piece of one side (sign 1 = white, -1 = black) that attacks `target`, or -1.
int least_attacker(const std::array<int, 64>& board, int target, int sign) {
    const int f = file(target), r = rank(target);
    int candidates[6] = {-1, -1, -1, -1, -1, -1};
    const int pawn_rank = r - sign;
    for (int df : {-1, 1}) {
        if (on_board(f + df, pawn_rank)) {
            const int from = pawn_rank * 8 + f + df;
            if (board[from] == sign * PAWN) candidates[PAWN - 1] = from;
        }
    }
    constexpr std::array<std::array<int, 2>, 8> knight = {{{1, 2}, {2, 1},
        {-1, 2}, {-2, 1}, {1, -2}, {2, -1}, {-1, -2}, {-2, -1}}};
    for (const auto& offset : knight) {
        const int nf = f + offset[0], nr = r + offset[1];
        if (on_board(nf, nr) && board[nr * 8 + nf] == sign * KNIGHT)
            candidates[KNIGHT - 1] = nr * 8 + nf;
    }
    constexpr std::array<std::array<int, 2>, 8> directions = {{{1, 0}, {-1, 0},
        {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}}};
    for (int d = 0; d < 8; ++d) {
        int nf = f + directions[d][0], nr = r + directions[d][1];
        int distance = 1;
        while (on_board(nf, nr)) {
            const int sq = nr * 8 + nf, piece = board[sq];
            if (piece != 0) {
                if (piece * sign > 0) {
                    const int type = std::abs(piece);
                    if (type == QUEEN || (d < 4 && type == ROOK) ||
                        (d >= 4 && type == BISHOP) || (distance == 1 && type == KING))
                        candidates[type - 1] = sq;
                }
                break;
            }
            nf += directions[d][0];
            nr += directions[d][1];
            ++distance;
        }
    }
    for (int sq : candidates) if (sq >= 0) return sq;
    return -1;
}
} // namespace

int static_exchange_eval(const Position& p, Move move) {
    std::array<int, 64> board{};
    for (int sq = 0; sq < 64; ++sq) board[sq] = p.piece_at(sq);
    const int mover = board[move.from];
    if (!mover) return 0;
    const int sign = mover > 0 ? 1 : -1;
    const int captured = (move.flags & EN_PASSANT) ? -sign * PAWN : board[move.to];
    const int promotion_gain = move.promotion ? values[move.promotion] - values[PAWN] : 0;
    const int initial_gain = values[std::abs(captured)] + promotion_gain;
    if (!captured && !move.promotion) return 0;

    board[move.from] = 0;
    if (move.flags & EN_PASSANT) board[move.to - sign * 8] = 0;
    int occupant = sign * (move.promotion ? move.promotion : std::abs(mover));
    board[move.to] = occupant;
    int target_value = values[std::abs(occupant)];
    std::array<int, 32> gain{};
    gain[0] = initial_gain;
    int count = 0;
    int turn = -sign;
    while (count + 1 < static_cast<int>(gain.size())) {
        const int from = least_attacker(board, move.to, turn);
        if (from < 0) break;
        ++count;
        gain[count] = target_value - gain[count - 1];
        occupant = board[from];
        board[from] = 0;
        // A pawn that captures on the last rank becomes a queen.
        if (std::abs(occupant) == PAWN && rank(move.to) == (turn > 0 ? 7 : 0)) {
            occupant = turn * QUEEN;
            gain[count] += values[QUEEN] - values[PAWN];
        }
        board[move.to] = occupant;
        target_value = values[std::abs(occupant)];
        turn = -turn;
    }
    while (count > 0) {
        gain[count - 1] = -std::max(-gain[count - 1], gain[count]);
        --count;
    }
    return gain[0];
}

int see_piece_value(int piece_type) { return values[piece_type]; }

// The same exchange on bitboards. It is first written down as a list of captures, where sliders behind a capturing piece join
// in as they are uncovered. The list is then resolved from the end, and each side stops when going on would cost it material.
// A promotion by the move itself counts, later ones do not. A king that makes the first move counts 0, since the search tests
// elsewhere that the move is legal. A king that recaptures counts as a king
// and does not uncover anything.
namespace {
Bitboard bishop_sliders(const Position& p) {
    return p.pieces(WHITE, BISHOP) | p.pieces(BLACK, BISHOP) | p.pieces(WHITE, QUEEN) | p.pieces(BLACK, QUEEN);
}
Bitboard rook_sliders(const Position& p) {
    return p.pieces(WHITE, ROOK) | p.pieces(BLACK, ROOK) | p.pieces(WHITE, QUEEN) | p.pieces(BLACK, QUEEN);
}
// Cheapest piece type of `side` among `attackers`, or 0 if it has none.
int cheapest(const Position& p, Color side, Bitboard attackers) {
    for (int type = PAWN; type <= KING; ++type)
        if (attackers & p.pieces(side, static_cast<PieceType>(type))) return type;
    return 0;
}
} // namespace

bool see_at_least(const Position& p, Move move, int threshold) {
    if (move.flags & CASTLE) return threshold <= 0;
    const int to = move.to;
    const int mover = std::abs(p.piece_at(move.from));

    std::array<int, 34> gain;      // gain[i]: what the side making capture i has won if the exchange stops right after it
    std::array<int, 34> standing;  // standing[i]: the value of the piece on the target square after capture i
    const int victim = (move.flags & EN_PASSANT) ? values[PAWN] : values[std::abs(p.piece_at(to))];
    const int promo = move.promotion ? values[move.promotion] - values[PAWN] : 0;
    gain[0] = victim + promo;
    standing[0] = mover == KING ? 0 : values[move.promotion ? move.promotion : mover];
    // Two bounds settle most calls without the list: the exchange can never give more than the first capture, and never less
    // than the first capture minus the moving piece.
    if (gain[0] < threshold) return false;
    if (gain[0] - standing[0] >= threshold) return true;

    Bitboard occupied = (p.all_occupied() & ~bb::square_mask(move.from)) | bb::square_mask(to);
    if (move.flags & EN_PASSANT)
        occupied &= ~bb::square_mask(to + (p.side_to_move() == WHITE ? -8 : 8));
    const Bitboard diagonal = bishop_sliders(p), straight = rook_sliders(p);
    Bitboard attackers = p.attackers_of(to, occupied);

    // 1. Write the exchange down.
    int n = 1;
    Color side = p.side_to_move();
    while (n < static_cast<int>(gain.size())) {
        side = side == WHITE ? BLACK : WHITE;
        attackers &= occupied;
        const int type = cheapest(p, side, attackers);
        if (!type) break;
        const Bitboard used = attackers & p.pieces(side, static_cast<PieceType>(type));
        occupied &= ~(used & (~used + 1));                   // the lowest such piece captures
        if (type == PAWN || type == BISHOP || type == QUEEN)
            attackers |= bb::bishop_attacks(to, occupied) & diagonal;
        if (type == ROOK || type == QUEEN)
            attackers |= bb::rook_attacks(to, occupied) & straight;
        gain[n] = standing[n - 1] - gain[n - 1];
        standing[n] = values[type];
        ++n;
    }

    // 2. Resolve from the end: the side to capture next takes only if it pays.
    for (int i = n - 1; i > 0; --i)
        gain[i - 1] = std::min(gain[i - 1], -gain[i]);
    return gain[0] >= threshold;
}
} // namespace skadi
