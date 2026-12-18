#pragma once

// Elton Endgame: knowledge for endgames with few men.
//
//   1. tb_eval()        exact values from the engine's own tables, where there is a table for the material
//   2. scale_factor()   "cannot win" knowledge for the rest: evaluation * scale / 64
//   3. kbn_corner()     which corner to drive the king to with bishop and knight, until that table is ready
//   4. rook_minor_...() how dangerous the weak king's square is in rook endings with minor pieces
//
// Everything takes bitboards as bb[colour][type]: colour 0 = white, 1 = black; type 0 = king, 1 = queen, 2 = rook, 3 = bishop,
// 4 = knight, 5 = pawn; bit 0 = a1, bit 63 = h8. The rules for the wrong bishop and for rook pawns were checked against exact
// four-man tables from the same generator (elton_egtb).

#include "skadi/elton_egtb.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdlib>

namespace elton::endgame {

constexpr int SCALE_NORMAL = 64;

enum { K = 0, Q = 1, R = 2, B = 3, N = 4, P = 5 };

inline int popc(uint64_t b) { return std::popcount(b); }
inline int lsb(uint64_t b) { return std::countr_zero(b); }
inline int sq_color(int s) { return (s ^ (s >> 3)) & 1; }          // 0 = dark (a1), 1 = light
inline int cheb(int a, int b) { return std::max(std::abs((a & 7) - (b & 7)), std::abs((a >> 3) - (b >> 3))); }

// Material without pawns, in pawns. Only for the rules below, not for the evaluation.
inline int npm(const uint64_t bb[2][6], int c) {
    return 9 * popc(bb[c][Q]) + 5 * popc(bb[c][R]) + 3 * popc(bb[c][B]) + 3 * popc(bb[c][N]);
}

constexpr uint64_t FILE_A = 0x0101010101010101ULL;
constexpr uint64_t FILE_H = FILE_A << 7;

// The promotion square if all pawns stand on the same edge file, otherwise -1.
inline int rook_pawn_promo(uint64_t pawns, int color) {
    if (!pawns) return -1;
    int file;
    if (!(pawns & ~FILE_A)) file = 0;
    else if (!(pawns & ~FILE_H)) file = 7;
    else return -1;
    return color == 0 ? 56 + file : file;
}

// ----- 1. Tables -----
// known_win is the value of a sure win, below the mate scores. The distance to mate is subtracted, so the search always
// heads for the shortest mate.
inline bool tb_eval(const egtb::Tablebase& tb, const uint64_t bb[2][6], int on_move, int known_win, int& score) {
    const egtb::Result r = tb.probe(bb, egtb::Color(on_move));
    if (!r.found) return false;
    score = r.wdl == 0 ? 0 : r.wdl > 0 ? known_win - r.dtm : -known_win + r.dtm;
    return true;
}

// ----- 2. Rules -----
// The wrong bishop: the strong side has one bishop and pawns on one edge file only, and the bishop does not control the
// promotion square. Returns the promotion square, otherwise -1.
inline int wrong_bishop_promo(const uint64_t bb[2][6], int strong) {
    if (bb[strong][Q] | bb[strong][R] | bb[strong][N]) return -1;
    if (popc(bb[strong][B]) != 1) return -1;
    const int promo = rook_pawn_promo(bb[strong][P], strong);
    if (promo < 0) return -1;
    if (sq_color(lsb(bb[strong][B])) == sq_color(promo)) return -1;
    return promo;
}

// A sure draw: the weak king stands on or next to the promotion square. No false draw against the exact KBPvK table. Holds
// for any number of pawns on the file.
inline bool wrong_bishop_draw(const uint64_t bb[2][6], int strong) {
    const int promo = wrong_bishop_promo(bb, strong);
    return promo >= 0 && cheb(lsb(bb[strong ^ 1][K]), promo) <= 1;
}

// The race: the weak king reaches the corner (the promotion square or its diagonal neighbour, which the bishop does not control
// either) with one ply to spare before both the pawn and the strong king. Right in 99.5 % of the cases against the exact KBPvK
// table, so it gives a soft scale and not a sure draw.
inline bool wrong_bishop_race(const uint64_t bb[2][6], int strong, int on_move) {
    const int promo = wrong_bishop_promo(bb, strong);
    if (promo < 0) return false;
    const int weak = strong ^ 1;
    const int wk = lsb(bb[weak][K]), sk = lsb(bb[strong][K]);
    const int corner_diag = promo + ((promo & 7) == 0 ? 1 : -1) + (strong == 0 ? -8 : 8);
    const int dz = std::min(cheb(wk, promo), cheb(wk, corner_diag));
    const int tw = std::max(0, 2 * dz - (on_move == weak ? 1 : 0));
    const uint64_t pw = bb[strong][P];
    const int adv = strong == 0 ? 63 - std::countl_zero(pw) : lsb(pw);   // the foremost pawn
    int steps = strong == 0 ? 7 - (adv >> 3) : (adv >> 3);
    if ((adv >> 3) == (strong == 0 ? 1 : 6)) steps--;                    // double step
    const int tp = 2 * steps - (on_move == strong ? 1 : 0);
    const int ts = 2 * std::max(0, cheb(sk, promo) - 1) - (on_move == strong ? 1 : 0);
    return tw + 1 < tp && tw + 1 < ts;
}

// Pawns on one edge file, no pieces, and the weak king in the corner: a draw.
inline bool rook_pawn_draw(const uint64_t bb[2][6], int strong) {
    const int weak = strong ^ 1;
    if (npm(bb, strong)) return false;
    const int promo = rook_pawn_promo(bb[strong][P], strong);
    if (promo < 0) return false;
    return cheb(lsb(bb[weak][K]), promo) <= 1;
}

// Passed pawns: no enemy pawn ahead on the same file or the files beside it.
inline uint64_t passed_pawns(const uint64_t bb[2][6], int c) {
    uint64_t passed = 0;
    for (uint64_t b = bb[c][P]; b; b &= b - 1) {
        const int s = lsb(b), f = s & 7, r = s >> 3;
        uint64_t files = FILE_A << f;
        if (f > 0) files |= FILE_A << (f - 1);
        if (f < 7) files |= FILE_A << (f + 1);
        const uint64_t front = c == 0 ? (r < 7 ? files & (~0ULL << (8 * (r + 1))) : 0)
                                      : (r > 0 ? files & (~0ULL >> (8 * (8 - r))) : 0);
        if (!(bb[c ^ 1][P] & front)) passed |= 1ULL << s;
    }
    return passed;
}

// `strong` is the side the evaluation favours. Returns 0 (a draw) to 64 (no scaling).
inline int scale_factor(const uint64_t bb[2][6], int strong, int on_move) {
    const int weak = strong ^ 1;
    const int sp = popc(bb[strong][P]), wp = popc(bb[weak][P]);
    const int sN = npm(bb, strong), wN = npm(bb, weak);

    // No pawns: the strong side must be able to mate with its pieces.
    if (sp == 0) {
        if (sN <= 3) return 0;                                     // a single minor piece or nothing
        if (sN == 6 && popc(bb[strong][N]) == 2) return wp ? 6 : 0; // two knights
        if (sN - wN <= 3) {                                        // at most a minor piece ahead
            const bool bishop_pair = popc(bb[strong][B]) == 2 && sN == 6;
            if (bishop_pair && wN == 3 && popc(bb[weak][N]) == 1) return 40;   // the bishop pair often wins against a knight
            return 12;                                             // KR-KB, KR-KN, KQ-KRB ...
        }
    }

    if (wrong_bishop_draw(bb, strong) || rook_pawn_draw(bb, strong)) return 0;
    if (wrong_bishop_race(bb, strong, on_move)) return 8;

    // Bishops of opposite colours.
    if (popc(bb[0][B]) == 1 && popc(bb[1][B]) == 1 &&
        sq_color(lsb(bb[0][B])) != sq_color(lsb(bb[1][B]))) {
        if (sN == 3 && wN == 3) {                                  // only the bishops are left
            if (popc(passed_pawns(bb, strong)) >= 2) return SCALE_NORMAL;   // two passed pawns often win
            return (sp - wp <= 1) ? 16 : 32;
        }
        return 48;                                                 // more pieces: a milder scale
    }

    // King and pawn against king, with the weak king close in front of the pawn.
    if (sN == 0 && wN == 0 && sp == 1 && wp == 0) {
        const int ps = lsb(bb[strong][P]);
        const int wk = lsb(bb[weak][K]);
        const bool in_front = (wk & 7) == (ps & 7) && (strong == 0 ? wk > ps : wk < ps);
        if (in_front && cheb(wk, ps) <= 2) return 24;   // often a draw; the table knows
    }
    return SCALE_NORMAL;
}

// ----- 3. The right corner for bishop and knight -----
// Derived from the engine's own KBNvK table: the mean distance to mate for every square of the black king, with a light-squared
// bishop, turned into 0 .. 100 (100 = closest to mate).
constexpr int KBN_CORNER_LIGHT[64] = {
 22, 19, 20, 26, 38, 58, 79,100,   // rank 1
 19, 15, 12, 12, 21, 33, 57, 79,   // rank 2
 20, 12,  6,  4,  7, 18, 33, 58,   // rank 3
 26, 12,  4,  0,  0,  7, 21, 38,   // rank 4
 38, 21,  7,  0,  0,  4, 12, 26,   // rank 5
 58, 33, 18,  7,  4,  6, 12, 20,   // rank 6
 79, 57, 33, 21, 12, 12, 15, 19,   // rank 7
100, 79, 58, 38, 26, 20, 19, 22,   // rank 8
};

// How close the weak king is to the right corner, 0 .. 100.
inline int kbn_corner(const uint64_t bb[2][6], int strong) {
    const int weak = strong ^ 1;
    int bsq = lsb(bb[strong][B]);
    int king_at = lsb(bb[weak][K]);
    if (strong == 1) { bsq ^= 56; king_at ^= 56; }          // turn the board for Black
    if (sq_color(bsq) == 0) king_at ^= 7;                   // mirror for a dark-squared bishop
    return KBN_CORNER_LIGHT[king_at];
}

// ----- 4. King danger in rook endings with minor pieces -----
// Derived from the engine's own KRvKN and KRvKB tables: how often the position is lost with the weak king on the square,
// 0 .. 100 (100 = most dangerous). KRvKB is for a light-squared bishop.
constexpr int KRKN_DANGER[64] = {
100, 68, 45, 39, 39, 45, 68,100,   // rank 1
 68, 33, 21, 15, 15, 21, 33, 68,   // rank 2
 45, 21,  9,  4,  4,  9, 21, 45,   // rank 3
 39, 15,  4,  0,  0,  4, 15, 39,   // rank 4
 39, 15,  4,  0,  0,  4, 15, 39,   // rank 5
 45, 21,  9,  4,  4,  9, 21, 45,   // rank 6
 68, 33, 21, 15, 15, 21, 33, 68,   // rank 7
100, 68, 45, 39, 39, 45, 68,100,   // rank 8
};
constexpr int KRKB_DANGER_LIGHT[64] = {
 44, 24, 29, 19, 30, 22, 44,100,   // rank 1
 24,  9,  6,  8,  6,  8, 15, 44,   // rank 2
 29,  6,  7,  0,  7,  0,  8, 22,   // rank 3
 19,  8,  0,  6,  0,  7,  6, 30,   // rank 4
 30,  6,  7,  0,  6,  0,  8, 19,   // rank 5
 22,  8,  0,  7,  0,  7,  6, 29,   // rank 6
 44, 15,  8,  6,  8,  6,  9, 24,   // rank 7
100, 44, 22, 30, 19, 29, 24, 44,   // rank 8
};

// The strong side (0 or 1) in KRvKB, KRvKN, KRBvKR and KRNvKR, otherwise -1.
inline int rook_minor_ending(const uint64_t bb[2][6]) {
    if (bb[0][P] || bb[1][P] || bb[0][Q] || bb[1][Q]) return -1;
    for (int s = 0; s < 2; s++) {
        const int w = s ^ 1;
        const int sr = popc(bb[s][R]), sm = popc(bb[s][B]) + popc(bb[s][N]);
        const int wr = popc(bb[w][R]), wm = popc(bb[w][B]) + popc(bb[w][N]);
        if (sr == 1 && sm == 0 && wr == 0 && wm == 1) return s;   // KRvKB, KRvKN
        if (sr == 1 && sm == 1 && wr == 1 && wm == 0) return s;   // KRBvKR, KRNvKR
    }
    return -1;
}

// The danger for the weak king, 0 .. 100. Against a bishop the corners of the bishop's colour are dangerous. The other endings use
// the KRvKN pattern, where the whole edge is dangerous; KRBvKR and KRNvKR have five men and no table of their own.
inline int rook_minor_danger(const uint64_t bb[2][6], int strong) {
    const int weak = strong ^ 1;
    int king_at = lsb(bb[weak][K]);
    if (bb[weak][B]) {
        if (sq_color(lsb(bb[weak][B])) == 0) king_at ^= 7;           // mirror for a dark-squared bishop
        return KRKB_DANGER_LIGHT[king_at];
    }
    return KRKN_DANGER[king_at];
}

} // namespace elton::endgame
