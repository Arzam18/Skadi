// Retrograde analysis with counters.
//
//  1. Go through all positions and generate the moves of every legal one.
//     - Moves that stay in the table (no capture, no promotion) are counted.
//     - Moves that leave the table are looked up in the table they lead to.
//     - Mate is a loss in 0 plies. Stalemate is a draw.
//  2. Layer by layer, for the distances d = 1, 2, 3, ... plies:
//     - Every predecessor of a position that became LOST at d - 1 is WON at d.
//     - Every position that became WON at d - 1 lowers the counter of its predecessors. At 0 every move leads to a win for
//       the opponent, and the position is LOST.
//     Predecessors are found by moving the pieces backwards. No move inside a table captures anything, so the squares a piece
//     can come from follow the same geometry as the squares it can go to.
//  3. What is left is drawn.
//
// Symmetry: without pawns all eight symmetries of the board are used (white king in the triangle a1-d1-d4), with pawns only
// the mirror image a <-> h (white king on files a to d). Every position is stored in one canonical form, the lowest index
// over the symmetries allowed, with equal pieces sorted, so predecessors and successors match exactly.
#include "skadi/elton_egtb.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <map>
#include <vector>

namespace elton::egtb {

namespace {

constexpr uint8_t V_DRAW = 0;
constexpr uint8_t V_UNRESOLVED = 254;
constexpr uint8_t V_NONE = 255;      // not legal, or not the canonical form
constexpr int     MAX_PLIES = 252;   // stored value = plies + 1 (1..253)
constexpr int     MAX_MEN = 4;

inline int column_of(int s) { return s & 7; }
inline int row_of(int s) { return s >> 3; }
inline Color opp(Color c) { return c == WHITE ? BLACK : WHITE; }

// ----- Geometry -----
uint64_t KING_ATT[64], KNIGHT_ATT[64];
int TR[8][64];                 // the eight symmetries of the board
int TRI_INDEX[64], TRI_SQ[10]; // the triangle a1-d1-d4
int HALF_INDEX[64], HALF_SQ[32];
int TRI_T[64][8], TRI_TN[64];  // the symmetries that move the square into the triangle

const int DIRS[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};

bool init_geometry() {
    const int kn[8][2] = {{1, 2}, {2, 1}, {2, -1}, {1, -2}, {-1, -2}, {-2, -1}, {-2, 1}, {-1, 2}};
    for (int s = 0; s < 64; s++) {
        const int f = column_of(s), r = row_of(s);
        KING_ATT[s] = KNIGHT_ATT[s] = 0;
        for (auto& d : DIRS) {
            int nf = f + d[0], nr = r + d[1];
            if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8) KING_ATT[s] |= 1ULL << (nr * 8 + nf);
        }
        for (auto& d : kn) {
            int nf = f + d[0], nr = r + d[1];
            if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8) KNIGHT_ATT[s] |= 1ULL << (nr * 8 + nf);
        }
        for (int t = 0; t < 8; t++) {
            int x = f, y = r;
            if (t & 1) x = 7 - x;
            if (t & 2) y = 7 - y;
            if (t & 4) std::swap(x, y);
            TR[t][s] = y * 8 + x;
        }
    }
    int ti = 0;
    for (int s = 0; s < 64; s++) {
        const int f = column_of(s), r = row_of(s);
        TRI_INDEX[s] = -1;
        HALF_INDEX[s] = -1;
        if (f <= 3 && r <= 3 && r <= f) { TRI_INDEX[s] = ti; TRI_SQ[ti++] = s; }
        if (f <= 3) { HALF_INDEX[s] = r * 4 + f; HALF_SQ[r * 4 + f] = s; }
    }
    for (int s = 0; s < 64; s++) {
        TRI_TN[s] = 0;
        for (int t = 0; t < 8; t++)
            if (TRI_INDEX[TR[t][s]] >= 0) TRI_T[s][TRI_TN[s]++] = t;
    }
    return true;
}

uint64_t slide(int s, uint64_t occ, int d0, int d1) {
    uint64_t a = 0;
    for (int d = d0; d < d1; d++) {
        int f = column_of(s) + DIRS[d][0], r = row_of(s) + DIRS[d][1];
        while (f >= 0 && f < 8 && r >= 0 && r < 8) {
            const int t = r * 8 + f;
            a |= 1ULL << t;
            if ((occ >> t) & 1) break;
            f += DIRS[d][0];
            r += DIRS[d][1];
        }
    }
    return a;
}

uint64_t attacks(PieceType pt, Color c, int s, uint64_t occ) {
    switch (pt) {
    case KING:   return KING_ATT[s];
    case KNIGHT: return KNIGHT_ATT[s];
    case BISHOP: return slide(s, occ, 4, 8);
    case ROOK:   return slide(s, occ, 0, 4);
    case QUEEN:  return slide(s, occ, 0, 8);
    case PAWN: {
        const int t = s + (c == WHITE ? 8 : -8);
        if (t < 0 || t > 63) return 0;
        uint64_t a = 0;
        if (column_of(s) > 0) a |= 1ULL << (t - 1);
        if (column_of(s) < 7) a |= 1ULL << (t + 1);
        return a;
    }
    }
    return 0;
}

// ----- Tables -----
struct Table;

// The table that a capture or promotion leads to.
struct ChildRef {
    bool ready = false;
    const Table* t = nullptr;   // nullptr = only the kings are left (a draw)
    bool flip = false;
    int8_t src[MAX_MEN] = {-1, -1, -1, -1};  // piece c there is piece src[c] here
};

struct Table {
    int n = 0;
    PieceType type[MAX_MEN];
    Color color[MAX_MEN];
    bool pawns = false;
    int same_a = -1, same_b = -1;    // two equal pieces, such as two bishops
    uint32_t size = 0;
    std::vector<uint8_t> v;
    ChildRef child[MAX_MEN + 1][MAX_MEN + 1][4];   // [captured piece + 1][promoting piece + 1][Q, R, B, N]
};

const char* LETTERS = "KQRBNP";

int strength_cmp(const std::vector<PieceType>& a, const std::vector<PieceType>& b) {
    if (a.size() != b.size()) return a.size() > b.size() ? 1 : -1;
    for (size_t i = 0; i < a.size(); i++)
        if (a[i] != b[i]) return a[i] < b[i] ? 1 : -1;   // a lower number is a stronger piece
    return 0;
}

std::string make_key(const std::vector<PieceType>& w, const std::vector<PieceType>& b) {
    std::string k = "K";
    for (auto p : w) k += LETTERS[p];
    k += "vK";
    for (auto p : b) k += LETTERS[p];
    return k;
}

// White gets the pawns, if there are any, and otherwise the stronger side.
bool normalize(std::vector<PieceType> w, std::vector<PieceType> b, std::string& key, bool& flip) {
    std::sort(w.begin(), w.end());
    std::sort(b.begin(), b.end());
    const bool wp = std::count(w.begin(), w.end(), PAWN) > 0;
    const bool bp = std::count(b.begin(), b.end(), PAWN) > 0;
    if (wp && bp) return false;
    if (w.size() + b.size() + 2 > MAX_MEN) return false;
    flip = bp ? true : wp ? false : strength_cmp(b, w) > 0;
    key = flip ? make_key(b, w) : make_key(w, b);
    return true;
}

bool parse_key(const std::string& key, std::vector<PieceType>& w, std::vector<PieceType>& b) {
    const auto v = key.find('v');
    if (v == std::string::npos || key.size() < 4 || key[0] != 'K' || key[v + 1] != 'K') return false;
    auto parse = [](const std::string& s, std::vector<PieceType>& out) {
        for (char c : s) {
            const char* p = std::strchr(LETTERS + 1, c);
            if (!p || !c) return false;
            out.push_back(PieceType(p - LETTERS));
        }
        return true;
    };
    return parse(key.substr(1, v - 1), w) && parse(key.substr(v + 2), b);
}

// ----- Index -----
inline uint32_t encode(const Table& T, const int* sq, Color on_move) {
    uint32_t idx = T.pawns ? HALF_INDEX[sq[0]] : TRI_INDEX[sq[0]];
    for (int k = 1; k < T.n; k++) idx = idx * 64 + sq[k];
    return idx * 2 + on_move;
}

inline void decode(const Table& T, uint32_t idx, int* sq, Color& on_move) {
    on_move = Color(idx & 1);
    idx >>= 1;
    for (int k = T.n - 1; k >= 1; k--) { sq[k] = idx & 63; idx >>= 6; }
    sq[0] = T.pawns ? HALF_SQ[idx] : TRI_SQ[idx];
}

uint32_t canon(const Table& T, const int* sq, Color on_move) {
    int tmp[MAX_MEN] = {0, 0, 0, 0};
    uint32_t best = UINT32_MAX;
    auto consider = [&](int t) {
        for (int k = 0; k < T.n; k++) tmp[k] = TR[t][sq[k]];
        if (T.same_a >= 0 && tmp[T.same_a] > tmp[T.same_b]) std::swap(tmp[T.same_a], tmp[T.same_b]);
        best = std::min(best, encode(T, tmp, on_move));
    };
    if (T.pawns) consider(column_of(sq[0]) <= 3 ? 0 : 1);   // 0 = as it is, 1 = mirrored
    else for (int i = 0; i < TRI_TN[sq[0]]; i++) consider(TRI_T[sq[0]][i]);
    return best;
}

inline uint64_t occupancy(const Table& T, const int* sq) {
    uint64_t o = 0;
    for (int k = 0; k < T.n; k++) if (sq[k] >= 0) o |= 1ULL << sq[k];
    return o;
}

bool attacked(const Table& T, const int* sq, uint64_t occ, int target, Color by) {
    for (int k = 0; k < T.n; k++)
        if (sq[k] >= 0 && T.color[k] == by && ((attacks(T.type[k], by, sq[k], occ) >> target) & 1))
            return true;
    return false;
}

inline int king_slot(Color c) { return c == WHITE ? 0 : 1; }

bool valid_squares(const Table& T, const int* sq) {
    uint64_t seen = 0;
    for (int k = 0; k < T.n; k++) {
        if ((seen >> sq[k]) & 1) return false;
        seen |= 1ULL << sq[k];
        if (T.type[k] == PAWN && (row_of(sq[k]) == 0 || row_of(sq[k]) == 7)) return false;
    }
    return true;
}

inline Result decode_value(uint8_t v) {
    Result r;
    if (v == V_NONE || v == V_UNRESOLVED) return r;
    r.found = true;
    if (v == V_DRAW) return r;
    r.dtm = v - 1;
    r.wdl = (r.dtm & 1) ? 1 : -1;
    return r;
}

} // namespace

struct Tablebase::Impl {
    std::map<std::string, std::unique_ptr<Table>> tables;

    Table* get(const std::string& key) {
        auto it = tables.find(key);
        return it == tables.end() ? nullptr : it->second.get();
    }
    const Table* get(const std::string& key) const {
        auto it = tables.find(key);
        return it == tables.end() ? nullptr : it->second.get();
    }

    std::unique_ptr<Table> make_table(const std::string& key) {
        std::vector<PieceType> w, b;
        if (!parse_key(key, w, b)) return nullptr;
        std::string k2; bool flip;
        if (!normalize(w, b, k2, flip) || k2 != key) return nullptr;
        auto T = std::make_unique<Table>();
        T->type[0] = KING; T->color[0] = WHITE;
        T->type[1] = KING; T->color[1] = BLACK;
        int n = 2;
        for (auto p : w) { T->type[n] = p; T->color[n++] = WHITE; }
        for (auto p : b) { T->type[n] = p; T->color[n++] = BLACK; }
        T->n = n;
        for (int k = 0; k < n; k++) if (T->type[k] == PAWN) T->pawns = true;
        for (int i = 2; i < n; i++)
            for (int j = i + 1; j < n; j++)
                if (T->type[i] == T->type[j] && T->color[i] == T->color[j]) { T->same_a = i; T->same_b = j; }
        uint64_t size = T->pawns ? 32 : 10;
        for (int k = 1; k < n; k++) size *= 64;
        T->size = uint32_t(size * 2);
        return T;
    }

    // Links to the table after piece `cap` is captured and piece `ps` promotes to `pt` (-1 = none).
    bool make_child(Table& T, int cap, int ps, PieceType pt) {
        ChildRef& C = T.child[cap + 1][ps + 1][ps >= 0 ? pt - QUEEN : 0];
        if (C.ready) return true;
        struct Item { PieceType t; Color c; int k; bool used; };
        Item items[MAX_MEN]; int m = 0;
        std::vector<PieceType> w, b;
        for (int k = 0; k < T.n; k++) {
            if (k == cap) continue;
            const PieceType t = (k == ps) ? pt : T.type[k];
            items[m++] = {t, T.color[k], k, false};
            if (t != KING) (T.color[k] == WHITE ? w : b).push_back(t);
        }
        C.ready = true;
        if (m == 2) { C.t = nullptr; return true; }
        std::string key; bool flip;
        if (!normalize(w, b, key, flip)) return false;
        if (!build_table(key)) return false;
        const Table* ch = get(key);
        C.t = ch; C.flip = flip;
        for (int c = 0; c < ch->n; c++) {
            for (int i = 0; i < m; i++) {
                const Color ic = flip ? opp(items[i].c) : items[i].c;
                if (!items[i].used && items[i].t == ch->type[c] && ic == ch->color[c]) {
                    items[i].used = true; C.src[c] = int8_t(items[i].k); break;
                }
            }
        }
        return true;
    }

    // Looks up the position after such a move. sq = the squares after the move, mover = the side that made it.
    Result probe_child(const Table& T, int cap, int ps, PieceType pt, const int* sq, Color mover) const {
        const ChildRef& C = T.child[cap + 1][ps + 1][ps >= 0 ? pt - QUEEN : 0];
        Result r;
        if (!C.t) { r.found = true; return r; }        // KvK
        int cs[MAX_MEN];
        for (int c = 0; c < C.t->n; c++) {
            const int s = sq[C.src[c]];
            cs[c] = C.flip ? (s ^ 56) : s;
        }
        Color on_move = opp(mover);
        if (C.flip) on_move = opp(on_move);
        return decode_value(C.t->v[canon(*C.t, cs, on_move)]);
    }

    bool build_table(const std::string& key) {
        if (get(key)) return true;
        auto up = make_table(key);
        if (!up) return false;
        Table& T = *up;
        tables[key] = std::move(up);
        // The tables it can lead to come first.
        for (int cap = -1; cap < T.n; cap++) {
            if (cap >= 0 && cap < 2) continue;
            for (int ps = -1; ps < T.n; ps++) {
                if (ps >= 0 && (T.type[ps] != PAWN || ps == cap)) continue;
                for (int pt = QUEEN; pt <= (ps >= 0 ? KNIGHT : QUEEN); pt++)
                    if (!make_child(T, cap, ps, PieceType(pt))) { tables.erase(key); return false; }
            }
        }
        retrograde(T);
        return true;
    }

    void retrograde(Table& T) {
        const uint32_t N = T.size;
        T.v.assign(N, V_NONE);
        std::vector<uint8_t> cnt(N, 0), extmax(N, 0);
        std::vector<std::vector<uint32_t>> pend(MAX_PLIES + 2);
        std::vector<uint32_t> frontier;
        int maxPend = 0;

        int sq[MAX_MEN], ns[MAX_MEN];
        Color on_move;

        // Step 1: every legal position and its moves.
        for (uint32_t idx = 0; idx < N; idx++) {
            decode(T, idx, sq, on_move);
            if (!valid_squares(T, sq)) continue;
            if (canon(T, sq, on_move) != idx) continue;
            const uint64_t occ = occupancy(T, sq);
            if (attacked(T, sq, occ, sq[king_slot(opp(on_move))], on_move)) continue;

            uint32_t succ[128]; int nsucc = 0;
            int legal = 0, winCand = 1000, lossMax = 0;
            bool nonLosing = false;
            const Color rival = opp(on_move);
            uint64_t own = 0;
            for (int k = 0; k < T.n; k++) if (T.color[k] == on_move) own |= 1ULL << sq[k];

            for (int i = 0; i < T.n; i++) {
                if (T.color[i] != on_move) continue;
                uint64_t tg;
                if (T.type[i] == PAWN) {
                    tg = attacks(PAWN, on_move, sq[i], occ) & occ & ~own;            // captures
                    const int one = sq[i] + 8;
                    if (!((occ >> one) & 1)) {
                        tg |= 1ULL << one;
                        if (row_of(sq[i]) == 1 && !((occ >> (one + 8)) & 1)) tg |= 1ULL << (one + 8);
                    }
                } else {
                    tg = attacks(T.type[i], on_move, sq[i], occ) & ~own;
                }
                while (tg) {
                    const int t = std::countr_zero(tg); tg &= tg - 1;
                    int cap = -1;
                    for (int k = 0; k < T.n; k++) if (k != i && sq[k] == t) cap = k;
                    if (cap >= 0 && T.type[cap] == KING) continue;
                    std::memcpy(ns, sq, sizeof(int) * T.n);
                    ns[i] = t;
                    if (cap >= 0) ns[cap] = -1;
                    const uint64_t nocc = occupancy(T, ns);
                    if (attacked(T, ns, nocc, ns[king_slot(on_move)], rival)) continue;
                    const bool promo = T.type[i] == PAWN && row_of(t) == 7;
                    if (cap >= 0 || promo) {
                        for (int pt = QUEEN; pt <= (promo ? KNIGHT : QUEEN); pt++) {
                            legal++;
                            const Result r = probe_child(T, cap, promo ? i : -1, PieceType(pt), ns, on_move);
                            if (r.wdl < 0) winCand = std::min(winCand, r.dtm + 1);
                            if (r.wdl <= 0) nonLosing = true;
                            else lossMax = std::max(lossMax, r.dtm + 1);
                        }
                    } else {
                        legal++;
                        const uint32_t s = canon(T, ns, rival);
                        bool dup = false;
                        for (int j = 0; j < nsucc; j++) if (succ[j] == s) { dup = true; break; }
                        if (!dup) succ[nsucc++] = s;
                    }
                }
            }

            if (legal == 0) {
                if (attacked(T, sq, occ, sq[king_slot(on_move)], rival)) { T.v[idx] = 1; frontier.push_back(idx); }
                else T.v[idx] = V_DRAW;
                continue;
            }
            T.v[idx] = V_UNRESOLVED;
            cnt[idx] = uint8_t(nsucc | (nonLosing ? 0x80 : 0));
            extmax[idx] = uint8_t(lossMax);
            if (winCand <= MAX_PLIES) { pend[winCand].push_back(idx); maxPend = std::max(maxPend, winCand); }
            if (nsucc == 0 && !nonLosing) { pend[lossMax].push_back(idx); maxPend = std::max(maxPend, lossMax); }
        }

        // Step 2: layer by layer.
        for (int d = 1; d <= MAX_PLIES; d++) {
            if (frontier.empty() && d > maxPend) break;
            std::vector<uint32_t> next;
            const bool prevLoss = ((d - 1) % 2) == 0;
            for (uint32_t P : frontier) {
                decode(T, P, sq, on_move);
                const Color mover = opp(on_move);
                const uint64_t occ = occupancy(T, sq);
                uint32_t pred[160]; int np = 0;
                for (int i = 0; i < T.n; i++) {
                    if (T.color[i] != mover) continue;
                    uint64_t from;
                    if (T.type[i] == PAWN) {          // all pawns are white
                        from = 0;
                        const int r = row_of(sq[i]);
                        if (r >= 2 && !((occ >> (sq[i] - 8)) & 1)) {
                            from |= 1ULL << (sq[i] - 8);
                            if (r == 3 && !((occ >> (sq[i] - 16)) & 1)) from |= 1ULL << (sq[i] - 16);
                        }
                    } else {
                        from = attacks(T.type[i], mover, sq[i], occ) & ~occ;
                    }
                    while (from) {
                        const int f = std::countr_zero(from); from &= from - 1;
                        std::memcpy(ns, sq, sizeof(int) * T.n);
                        ns[i] = f;
                        const uint32_t q = canon(T, ns, mover);
                        if (T.v[q] != V_UNRESOLVED) continue;
                        bool dup = false;
                        for (int j = 0; j < np; j++) if (pred[j] == q) { dup = true; break; }
                        if (!dup) pred[np++] = q;
                    }
                }
                for (int j = 0; j < np; j++) {
                    const uint32_t Q = pred[j];
                    if (T.v[Q] != V_UNRESOLVED) continue;
                    if (prevLoss) {
                        T.v[Q] = uint8_t(d + 1);
                        next.push_back(Q);
                    } else {
                        cnt[Q]--;
                        if (cnt[Q] == 0) {             // no move left that does not lose
                            const int L = std::max(d, int(extmax[Q]));
                            if (L == d) { T.v[Q] = uint8_t(d + 1); next.push_back(Q); }
                            else { pend[L].push_back(Q); maxPend = std::max(maxPend, L); }
                        }
                    }
                }
            }
            for (uint32_t Q : pend[d]) {
                if (T.v[Q] != V_UNRESOLVED) continue;
                T.v[Q] = uint8_t(d + 1);
                next.push_back(Q);
            }
            std::vector<uint32_t>().swap(pend[d]);
            frontier.swap(next);
        }

        // Step 3: the rest is drawn.
        for (uint32_t idx = 0; idx < N; idx++)
            if (T.v[idx] == V_UNRESOLVED) T.v[idx] = V_DRAW;
    }

    Result probe(const PieceSq* pc, int n, Color on_move) const {
        Result r;
        if (n < 2 || n > MAX_MEN) return r;
        std::vector<PieceType> w, b;
        int kings = 0;
        for (int i = 0; i < n; i++) {
            if (pc[i].type == KING) kings++;
            else (pc[i].color == WHITE ? w : b).push_back(pc[i].type);
        }
        if (kings != 2) return r;
        if (n == 2) { r.found = true; return r; }
        std::string key; bool flip;
        if (!normalize(w, b, key, flip)) return r;
        const Table* T = get(key);
        if (!T) return r;
        int sq[MAX_MEN]; bool used[MAX_MEN] = {};
        for (int c = 0; c < T->n; c++) {
            sq[c] = -1;
            for (int i = 0; i < n; i++) {
                const Color ic = flip ? opp(pc[i].color) : pc[i].color;
                if (!used[i] && pc[i].type == T->type[c] && ic == T->color[c]) {
                    used[i] = true; sq[c] = flip ? (pc[i].sq ^ 56) : pc[i].sq; break;
                }
            }
            if (sq[c] < 0) return r;
        }
        if (!valid_squares(*T, sq)) return r;
        return decode_value(T->v[canon(*T, sq, flip ? opp(on_move) : on_move)]);
    }
};

Tablebase::Tablebase() : impl_(new Impl) {
    static const bool ready = init_geometry();
    (void)ready;
}
Tablebase::~Tablebase() = default;

bool Tablebase::generate(const std::string& material) {
    std::vector<PieceType> w, b;
    if (!parse_key(material, w, b)) return false;
    std::string key; bool flip;
    if (!normalize(w, b, key, flip)) return false;
    return impl_->build_table(key);
}

Result Tablebase::probe(const uint64_t bb[2][6], Color on_move) const {
    PieceSq pc[MAX_MEN + 1]; int n = 0;
    for (int c = 0; c < 2; c++)
        for (int t = 0; t < 6; t++)
            for (uint64_t b = bb[c][t]; b; b &= b - 1) {
                if (n > MAX_MEN) return Result{};
                pc[n++] = {PieceType(t), Color(c), std::countr_zero(b)};
            }
    if (n > MAX_MEN) return Result{};
    return impl_->probe(pc, n, on_move);
}

} // namespace elton::egtb
