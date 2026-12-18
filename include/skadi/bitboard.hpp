#pragma once

// Attack tables. Sliding pieces use "magic" multiplication, a published technique: the pieces that can block a slider are
// hashed without collisions into a table of attack sets. The multipliers are searched when the program starts, with a fixed
// random sequence (xorshift64*, Sebastiano Vigna), so no numbers are taken from anywhere else.

#include "skadi/chess.hpp"

#include <array>
#include <bit>
#include <cstdint>

namespace skadi::bb {

constexpr Bitboard FILE_A_BB = 0x0101010101010101ULL;
constexpr Bitboard FILE_H_BB = 0x8080808080808080ULL;

constexpr Bitboard square_mask(int sq) { return Bitboard{1} << sq; }
constexpr int lsb(Bitboard b) { return std::countr_zero(b); }
constexpr int msb(Bitboard b) { return 63 - std::countl_zero(b); }
constexpr int take_lowest(Bitboard& b) {
    const int sq = std::countr_zero(b);
    b &= b - 1;
    return sq;
}
constexpr bool has_several(Bitboard b) { return (b & (b - 1)) != 0; }

// Ray directions: first those of the rook, then those of the bishop. East, north, north-east and north-west go towards higher
// square numbers.
enum RayDir : int { EAST, WEST, NORTH, SOUTH, NORTH_EAST, SOUTH_EAST, NORTH_WEST, SOUTH_WEST };
constexpr bool ascending(int dir) {
    return dir == EAST || dir == NORTH || dir == NORTH_EAST || dir == NORTH_WEST;
}

struct Magic {
    Bitboard mask = 0;
    Bitboard magic = 0;
    const Bitboard* attacks = nullptr;
    unsigned shift = 0;
    std::size_t index(Bitboard occupied) const {
        return static_cast<std::size_t>(((occupied & mask) * magic) >> shift);
    }
};

struct Tables {
    std::array<Bitboard, 64> knight{};
    std::array<Bitboard, 64> king{};
    std::array<std::array<Bitboard, 64>, 2> pawn{};
    std::array<std::array<Bitboard, 64>, 8> ray{};
    std::array<std::array<Bitboard, 64>, 64> between{}; // the squares strictly between, 0 if not on a line
    std::array<std::array<Bitboard, 64>, 64> line{};    // the whole line from edge to edge, 0 if not on a line
    std::array<Magic, 64> rook_magic{};
    std::array<Magic, 64> bishop_magic{};
    std::array<Bitboard, 102400> rook_table{};
    std::array<Bitboard, 5248> bishop_table{};
    Tables();
};

// With GCC and Clang the tables are one global object that is built before all others, so a lookup is a plain memory access.
#if defined(__GNUC__)
extern const Tables g_tables;
inline const Tables& tables() { return g_tables; }
#else
const Tables& tables();
#endif

inline Bitboard knight_attacks(int sq) { return tables().knight[sq]; }
inline Bitboard king_attacks(int sq) { return tables().king[sq]; }
inline Bitboard pawn_attacks(Color c, int sq) { return tables().pawn[c][sq]; }
inline Bitboard rook_attacks(int sq, Bitboard occupied) {
    const Magic& m = tables().rook_magic[sq];
    return m.attacks[m.index(occupied)];
}
inline Bitboard bishop_attacks(int sq, Bitboard occupied) {
    const Magic& m = tables().bishop_magic[sq];
    return m.attacks[m.index(occupied)];
}
inline Bitboard queen_attacks(int sq, Bitboard occupied) {
    return rook_attacks(sq, occupied) | bishop_attacks(sq, occupied);
}
inline Bitboard ray(int dir, int sq) { return tables().ray[dir][sq]; }
inline Bitboard between(int a, int b) { return tables().between[a][b]; }
inline Bitboard line(int a, int b) { return tables().line[a][b]; }

// KNIGHT to KING.
Bitboard piece_attacks(int type, int sq, Bitboard occupied);

// Everything a set of pawns attacks.
constexpr Bitboard pawn_attack_map(Color c, Bitboard pawns) {
    return c == WHITE ? ((pawns << 7) & ~FILE_H_BB) | ((pawns << 9) & ~FILE_A_BB)
                      : ((pawns >> 7) & ~FILE_A_BB) | ((pawns >> 9) & ~FILE_H_BB);
}

} // namespace skadi::bb
