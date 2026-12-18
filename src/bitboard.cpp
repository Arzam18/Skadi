#include "skadi/bitboard.hpp"

#include <algorithm>
#include <stdexcept>
#include <vector>

namespace skadi::bb {
namespace {
constexpr int DIR_FILE[8] = {1, -1, 0, 0, 1, 1, -1, -1};
constexpr int DIR_RANK[8] = {0, 0, 1, -1, 1, -1, 1, -1};

bool on_board(int f, int r) { return f >= 0 && f < 8 && r >= 0 && r < 8; }

// Slider attacks found by walking along the rays. Only used to build the tables.
Bitboard walk(int sq, Bitboard occupied, int first_dir, int last_dir) {
    Bitboard result = 0;
    for (int d = first_dir; d <= last_dir; ++d) {
        int f = (sq & 7) + DIR_FILE[d], r = (sq >> 3) + DIR_RANK[d];
        while (on_board(f, r)) {
            const int target = r * 8 + f;
            result |= square_mask(target);
            if (occupied & square_mask(target)) break;
            f += DIR_FILE[d];
            r += DIR_RANK[d];
        }
    }
    return result;
}

// The squares where a piece can block: the rays without their last square, since nothing lies behind it.
Bitboard relevant_mask(int sq, int first_dir, int last_dir) {
    Bitboard result = 0;
    for (int d = first_dir; d <= last_dir; ++d) {
        int f = (sq & 7) + DIR_FILE[d], r = (sq >> 3) + DIR_RANK[d];
        while (on_board(f + DIR_FILE[d], r + DIR_RANK[d])) {
            result |= square_mask(r * 8 + f);
            f += DIR_FILE[d];
            r += DIR_RANK[d];
        }
    }
    return result;
}

struct Xorshift {
    std::uint64_t state;
    std::uint64_t next() {
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        return state * 2685821657736338717ULL;
    }
    std::uint64_t sparse() { return next() & next() & next(); }
};

// The k-th subset of a mask: bit j of k decides whether the j-th lowest square of the mask is occupied. Counting k from 0 to
// 2^bits - 1 gives every arrangement of blockers exactly once.
Bitboard nth_subset(std::uint64_t k, Bitboard mask) {
    Bitboard subset = 0;
    for (int j = 0; mask; ++j) {
        const Bitboard low = mask & (~mask + 1);
        if ((k >> j) & 1) subset |= low;
        mask ^= low;
    }
    return subset;
}

// Finds a multiplier for every square. First all arrangements of blockers are listed with their true attack sets. A multiplier
// is accepted when no two arrangements with different attack sets land in the same slot. Each one is tried in a scratch table.
// A slider always attacks at least one square, so 0 marks a free slot.
void build_magics(std::array<Magic, 64>& magics, Bitboard* table, std::size_t table_size,
                  int first_dir, int last_dir, std::uint64_t seed) {
    Xorshift rng{seed};
    std::size_t used = 0;
    std::vector<Bitboard> blockers, targets, scratch;
    std::vector<std::size_t> written;
    for (int sq = 0; sq < 64; ++sq) {
        Magic& m = magics[sq];
        m.mask = relevant_mask(sq, first_dir, last_dir);
        const int bits = std::popcount(m.mask);
        const std::size_t count = std::size_t{1} << bits;
        m.shift = static_cast<unsigned>(64 - bits);
        if (used + count > table_size) throw std::logic_error("magic table overflow");
        blockers.resize(count);
        targets.resize(count);
        for (std::size_t k = 0; k < count; ++k) {
            blockers[k] = nth_subset(k, m.mask);
            targets[k] = walk(sq, blockers[k], first_dir, last_dir);
            if (!targets[k]) throw std::logic_error("slider with no attacked square");
        }
        scratch.assign(count, 0);
        for (bool found = false; !found;) {
            m.magic = rng.sparse();
            found = true;
            written.clear();
            for (std::size_t k = 0; k < count; ++k) {
                const std::size_t slot = m.index(blockers[k]);
                if (scratch[slot] == 0) {
                    scratch[slot] = targets[k];
                    written.push_back(slot);
                } else if (scratch[slot] != targets[k]) {
                    found = false;
                    break;
                }
            }
            if (!found)
                for (const std::size_t slot : written) scratch[slot] = 0;
        }
        Bitboard* attacks = table + used;
        std::copy(scratch.begin(), scratch.end(), attacks);
        m.attacks = attacks;
        used += count;
    }
}
} // namespace

Tables::Tables() {
    for (int sq = 0; sq < 64; ++sq) {
        const int f = sq & 7, r = sq >> 3;
        constexpr int jumps[8][2] = {{1, 2}, {2, 1}, {-1, 2}, {-2, 1},
                                     {1, -2}, {2, -1}, {-1, -2}, {-2, -1}};
        for (const auto& j : jumps)
            if (on_board(f + j[0], r + j[1])) knight[sq] |= square_mask((r + j[1]) * 8 + f + j[0]);
        for (int d = 0; d < 8; ++d)
            if (on_board(f + DIR_FILE[d], r + DIR_RANK[d]))
                king[sq] |= square_mask((r + DIR_RANK[d]) * 8 + f + DIR_FILE[d]);
        for (int df : {-1, 1}) {
            if (!on_board(f + df, 0)) continue;
            if (r < 7) pawn[WHITE][sq] |= square_mask(sq + 8 + df);
            if (r > 0) pawn[BLACK][sq] |= square_mask(sq - 8 + df);
        }
        for (int d = 0; d < 8; ++d) ray[d][sq] = walk(sq, 0, d, d);
    }
    for (int a = 0; a < 64; ++a)
        for (int d = 0; d < 8; ++d) {
            Bitboard walked = 0;
            int f = (a & 7) + DIR_FILE[d], r = (a >> 3) + DIR_RANK[d];
            while (on_board(f, r)) {
                const int b = r * 8 + f;
                between[a][b] = walked;
                walked |= square_mask(b);
                f += DIR_FILE[d];
                r += DIR_RANK[d];
            }
        }
    // Whole lines: two opposite rays from a, plus a itself.
    constexpr int OPPOSITE[8] = {WEST, EAST, SOUTH, NORTH, SOUTH_WEST, NORTH_WEST, SOUTH_EAST, NORTH_EAST};
    for (int a = 0; a < 64; ++a)
        for (int d = 0; d < 8; ++d) {
            const Bitboard full = ray[d][a] | ray[OPPOSITE[d]][a] | square_mask(a);
            Bitboard targets = ray[d][a];
            while (targets) line[a][take_lowest(targets)] = full;
        }
    build_magics(rook_magic, rook_table.data(), rook_table.size(), EAST, SOUTH,
                 0x436C617564655231ULL);
    build_magics(bishop_magic, bishop_table.data(), bishop_table.size(), NORTH_EAST, SOUTH_WEST,
                 0x436C617564654231ULL);
}

#if defined(__GNUC__)
__attribute__((init_priority(101))) const Tables g_tables;
#else
const Tables& tables() {
    static const Tables instance;
    return instance;
}
#endif

Bitboard piece_attacks(int type, int sq, Bitboard occupied) {
    switch (type) {
    case KNIGHT: return knight_attacks(sq);
    case BISHOP: return bishop_attacks(sq, occupied);
    case ROOK: return rook_attacks(sq, occupied);
    case QUEEN: return queen_attacks(sq, occupied);
    case KING: return king_attacks(sq);
    default: return 0;
    }
}

} // namespace skadi::bb
