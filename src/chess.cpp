#include "skadi/chess.hpp"
#include "skadi/bitboard.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <charconv>
#include <sstream>
#include <stdexcept>

namespace skadi {
using bb::square_mask;
namespace {
constexpr Bitboard bit(int square) { return Bitboard{1} << square; }
constexpr int column_of(int square) { return square & 7; }
constexpr int row_of(int square) { return square >> 3; }
constexpr Color other(Color c) { return c == WHITE ? BLACK : WHITE; }
constexpr int abs_piece(int piece) { return piece < 0 ? -piece : piece; }
constexpr int signed_piece(Color c, int piece) { return c == WHITE ? piece : -piece; }

// SplitMix64 (Sebastiano Vigna, public domain) with a fixed seed: the same keys on every computer.
std::uint64_t next_random(std::uint64_t& state) {
    state += 0x9e3779b97f4a7c15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}
struct Zobrist {
    std::uint64_t piece[2][7][64]{};
    std::uint64_t castle[16]{};
    std::uint64_t ep[8]{};
    std::uint64_t side{};
    Zobrist() {
        std::uint64_t seed = 0x47454e4553495331ULL;   // "GENESIS1", the name the engine began under
        for (auto& color : piece)
            for (auto& type : color)
                for (auto& square : type) square = next_random(seed);
        for (auto& v : castle) v = next_random(seed);
        for (auto& v : ep) v = next_random(seed);
        side = next_random(seed);
    }
};
// Built before other static objects, so that a lookup needs no test.
#if defined(__GNUC__)
__attribute__((init_priority(101))) const Zobrist g_zobrist;
inline const Zobrist& zobrist() { return g_zobrist; }
#else
const Zobrist& zobrist() {
    static const Zobrist z;
    return z;
}
#endif
} // namespace

int parse_square(const std::string& s) {
    if (s.size() != 2 || s[0] < 'a' || s[0] > 'h' || s[1] < '1' || s[1] > '8')
        return -1;
    return (s[1] - '1') * 8 + (s[0] - 'a');
}
std::string square_name(int s) {
    return std::string{char('a' + column_of(s)), char('1' + row_of(s))};
}
std::string Move::uci() const {
    std::string result = square_name(from) + square_name(to);
    if (promotion) {
        constexpr char letters[] = " pnbrqk";
        result += letters[promotion];
    }
    return result;
}
void MoveBuffer::add(int from, int to, int promotion, int flags) {
    if (count >= static_cast<int>(moves.size()))
        throw std::runtime_error("move list overflow");
    moves[count++] = Move{static_cast<std::uint8_t>(from),
                          static_cast<std::uint8_t>(to),
                          static_cast<std::uint8_t>(promotion),
                          static_cast<std::uint8_t>(flags)};
}

int Position::type(int p) { return abs_piece(p); }
Color Position::color(int p) { return p > 0 ? WHITE : BLACK; }
Position::Position() { startpos(); }
void Position::put(int sq, int p) {
    board_[sq] = static_cast<std::int8_t>(p);
    const auto c = color(p);
    pieces_[c][type(p)] |= bit(sq);
    occupied_[c] |= bit(sq);
    all_ |= bit(sq);
    key_ ^= zobrist().piece[c][type(p)][sq];
}
void Position::remove(int sq) {
    const int p = board_[sq];
    if (!p) return;
    const auto c = color(p);
    pieces_[c][type(p)] &= ~bit(sq);
    occupied_[c] &= ~bit(sq);
    all_ &= ~bit(sq);
    key_ ^= zobrist().piece[c][type(p)][sq];
    board_[sq] = 0;
}
int Position::king_square(Color c) const { return std::countr_zero(pieces_[c][KING]); }

Bitboard Position::attackers_of(int sq, Bitboard occ) const {
    return (bb::pawn_attacks(BLACK, sq) & pieces_[WHITE][PAWN]) |
           (bb::pawn_attacks(WHITE, sq) & pieces_[BLACK][PAWN]) |
           (bb::knight_attacks(sq) & (pieces_[WHITE][KNIGHT] | pieces_[BLACK][KNIGHT])) |
           (bb::king_attacks(sq) & (pieces_[WHITE][KING] | pieces_[BLACK][KING])) |
           (bb::rook_attacks(sq, occ) & (pieces_[WHITE][ROOK] | pieces_[BLACK][ROOK] |
                                         pieces_[WHITE][QUEEN] | pieces_[BLACK][QUEEN])) |
           (bb::bishop_attacks(sq, occ) & (pieces_[WHITE][BISHOP] | pieces_[BLACK][BISHOP] |
                                           pieces_[WHITE][QUEEN] | pieces_[BLACK][QUEEN]));
}

// En passant is part of the key only if it can be played legally.
int Position::hashable_ep_file() const {
    if (ep_ == -1) return -1;
    const Color rival = other(side_);
    Bitboard candidates = bb::pawn_attacks(rival, ep_) & pieces_[side_][PAWN];
    if (!candidates) return -1;
    const int king_at = king_square(side_);
    const int captured = ep_ + (side_ == WHITE ? -8 : 8);
    while (candidates) {
        const int from = bb::take_lowest(candidates);
        const Bitboard occ = (all_ ^ bit(from) ^ bit(captured)) | bit(ep_);
        const bool attacked =
            (bb::rook_attacks(king_at, occ) & (pieces_[rival][ROOK] | pieces_[rival][QUEEN])) ||
            (bb::bishop_attacks(king_at, occ) & (pieces_[rival][BISHOP] | pieces_[rival][QUEEN])) ||
            (bb::knight_attacks(king_at) & pieces_[rival][KNIGHT]) ||
            (bb::pawn_attacks(side_, king_at) & pieces_[rival][PAWN] & ~bit(captured)) ||
            (bb::king_attacks(king_at) & pieces_[rival][KING]);
        if (!attacked) return column_of(ep_);
    }
    return -1;
}
void Position::rebuild_key() {
    key_ = zobrist().castle[castling_];
    hashed_ep_ = hashable_ep_file();
    if (hashed_ep_ != -1) key_ ^= zobrist().ep[hashed_ep_];
    if (side_ == BLACK) key_ ^= zobrist().side;
    for (int s = 0; s < 64; ++s)
        if (board_[s]) key_ ^= zobrist().piece[color(board_[s])][type(board_[s])][s];
}
void Position::update_check_info() {
    const Color own = side_, rival = other(side_);
    const int king_at = king_square(own);
    checking_pieces_ = attackers_of(king_at, all_) & occupied_[rival];
    // Pins: look outwards from the own king along each of the eight rays. The first piece on a ray is pinned when it is an own
    // piece and the next one behind it is an enemy that moves along that ray.
    pinned_ = 0;
    const Bitboard straight = pieces_[rival][ROOK] | pieces_[rival][QUEEN];
    const Bitboard diagonal = pieces_[rival][BISHOP] | pieces_[rival][QUEEN];
    for (int d = bb::EAST; d <= bb::SOUTH_WEST; ++d) {
        Bitboard on_ray = bb::ray(d, king_at) & all_;
        if (!on_ray) continue;
        const bool outward_up = bb::ascending(d);
        const int first = outward_up ? bb::lsb(on_ray) : bb::msb(on_ray);
        if (!(occupied_[own] & bit(first))) continue;
        on_ray ^= bit(first);
        if (!on_ray) continue;
        const int second = outward_up ? bb::lsb(on_ray) : bb::msb(on_ray);
        const Bitboard movers = d <= bb::SOUTH ? straight : diagonal;
        if (movers & bit(second)) pinned_ |= bit(first);
    }
}
void Position::startpos() {
    if (!set_fen(START_FEN)) throw std::logic_error("invalid built-in FEN");
}

bool Position::set_fen(const std::string& fen_text, std::string* error) {
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    std::istringstream in(fen_text);
    std::string placement, on_move, castles, ep, half, full, extra;
    if (!(in >> placement >> on_move >> castles >> ep >> half >> full) || (in >> extra))
        return fail("FEN needs exactly six fields");
    Position temp = *this;
    temp.board_.fill(0);
    temp.pieces_ = {};
    temp.occupied_ = {};
    temp.all_ = 0;
    temp.key_ = 0;
    temp.history_.clear();
    int r = 7, f = 0, slashes = 0;
    for (char ch : placement) {
        if (ch == '/') {
            if (f != 8 || r == 0) return fail("invalid FEN rank separator");
            --r; f = 0; ++slashes;
        } else if (ch >= '1' && ch <= '8') {
            f += ch - '0';
            if (f > 8) return fail("FEN rank exceeds 8 squares");
        } else {
            const bool white = std::isupper(static_cast<unsigned char>(ch)) != 0;
            const char low = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            const std::string letters = " pnbrqk";
            const auto idx = letters.find(low);
            if (idx == std::string::npos || idx == 0 || f >= 8)
                return fail("invalid piece or square in FEN");
            if (idx == PAWN && (r == 0 || r == 7))
                return fail("pawn on first or eighth rank");
            temp.put(r * 8 + f, white ? static_cast<int>(idx) : -static_cast<int>(idx));
            ++f;
        }
    }
    if (slashes != 7 || f != 8 || r != 0) return fail("FEN must describe eight ranks");
    if (std::popcount(temp.pieces_[WHITE][KING]) != 1 ||
        std::popcount(temp.pieces_[BLACK][KING]) != 1)
        return fail("FEN must contain one king of each color");
    if (on_move == "w") temp.side_ = WHITE;
    else if (on_move == "b") temp.side_ = BLACK;
    else return fail("invalid side to move");
    temp.castling_ = 0;
    if (castles != "-") {
        for (char c : castles) {
            int mask = c == 'K' ? 1 : c == 'Q' ? 2 : c == 'k' ? 4 : c == 'q' ? 8 : 0;
            if (!mask || (temp.castling_ & mask)) return fail("invalid castling rights");
            temp.castling_ |= mask;
        }
        if ((temp.castling_ & 3) && temp.board_[4] != KING) return fail("white castling without king");
        if ((temp.castling_ & 12) && temp.board_[60] != -KING) return fail("black castling without king");
        if ((temp.castling_ & 1) && temp.board_[7] != ROOK) return fail("white kingside rook absent");
        if ((temp.castling_ & 2) && temp.board_[0] != ROOK) return fail("white queenside rook absent");
        if ((temp.castling_ & 4) && temp.board_[63] != -ROOK) return fail("black kingside rook absent");
        if ((temp.castling_ & 8) && temp.board_[56] != -ROOK) return fail("black queenside rook absent");
    }
    temp.ep_ = ep == "-" ? -1 : parse_square(ep);
    if (ep != "-" && temp.ep_ < 0) return fail("invalid en passant square");
    if (temp.ep_ != -1) {
        const int expected_rank = temp.side_ == WHITE ? 5 : 2;
        const int pawn_square = temp.ep_ + (temp.side_ == WHITE ? -8 : 8);
        if (row_of(temp.ep_) != expected_rank || temp.board_[temp.ep_] != 0 ||
            temp.board_[pawn_square] != signed_piece(other(temp.side_), PAWN))
            return fail("invalid en passant target");
    }
    auto parse_positive = [](const std::string& field, int& value) {
        const char* first = field.data();
        const char* last = first + field.size();
        auto result = std::from_chars(first, last, value);
        return result.ec == std::errc{} && result.ptr == last;
    };
    if (!parse_positive(half, temp.halfmove_) || temp.halfmove_ < 0 ||
        !parse_positive(full, temp.fullmove_) || temp.fullmove_ < 1)
        return fail("invalid halfmove or fullmove counter");
    if ((bb::king_attacks(std::countr_zero(temp.pieces_[WHITE][KING])) &
         temp.pieces_[BLACK][KING]) != 0)
        return fail("kings cannot be adjacent");
    temp.rebuild_key();
    temp.history_.reserve(512);
    temp.history_.push_back(temp.key_);
    temp.nnue_deltas_.clear();
    temp.nnue_deltas_.reserve(512);
    temp.nnue_keys_.clear();
    temp.nnue_keys_.reserve(513);
    temp.nnue_keys_.push_back(temp.key_);
    temp.update_check_info();
    *this = std::move(temp);
    if (error) error->clear();
    return true;
}

std::string Position::fen() const {
    std::string s;
    const std::string letters = " pnbrqk";
    for (int r = 7; r >= 0; --r) {
        int blanks = 0;
        for (int f = 0; f < 8; ++f) {
            int p = board_[r * 8 + f];
            if (!p) { ++blanks; continue; }
            if (blanks) { s += char('0' + blanks); blanks = 0; }
            char c = letters[type(p)];
            s += p > 0 ? static_cast<char>(std::toupper(c)) : c;
        }
        if (blanks) s += char('0' + blanks);
        if (r) s += '/';
    }
    s += side_ == WHITE ? " w " : " b ";
    if (!castling_) s += '-';
    if (castling_ & 1) s += 'K';
    if (castling_ & 2) s += 'Q';
    if (castling_ & 4) s += 'k';
    if (castling_ & 8) s += 'q';
    s += ' ';
    s += ep_ == -1 ? "-" : square_name(ep_);
    s += ' ' + std::to_string(halfmove_) + ' ' + std::to_string(fullmove_);
    return s;
}

bool Position::square_attacked(int s, Color by) const {
    return (bb::pawn_attacks(other(by), s) & pieces_[by][PAWN]) ||
           (bb::knight_attacks(s) & pieces_[by][KNIGHT]) ||
           (bb::king_attacks(s) & pieces_[by][KING]) ||
           (bb::rook_attacks(s, all_) & (pieces_[by][ROOK] | pieces_[by][QUEEN])) ||
           (bb::bishop_attacks(s, all_) & (pieces_[by][BISHOP] | pieces_[by][QUEEN]));
}
bool Position::in_check(Color c) const {
    if (c == side_) return checking_pieces_ != 0;
    return square_attacked(king_square(c), other(c));
}
void Position::emit_promotions(MoveBuffer& out, int from, int to) const {
    for (int p : {QUEEN, ROOK, BISHOP, KNIGHT}) out.add(from, to, p);
}

bool Position::castle_allowed(int king_to) const {
    if (side_ == WHITE) {
        if (board_[4] != KING || checking_pieces_) return false;
        if (king_to == 6)
            return (castling_ & 1) && board_[7] == ROOK && !board_[5] && !board_[6] &&
                   !square_attacked(5, BLACK);
        if (king_to == 2)
            return (castling_ & 2) && board_[0] == ROOK && !board_[1] && !board_[2] &&
                   !board_[3] && !square_attacked(3, BLACK);
        return false;
    }
    if (board_[60] != -KING || checking_pieces_) return false;
    if (king_to == 62)
        return (castling_ & 4) && board_[63] == -ROOK && !board_[61] && !board_[62] &&
               !square_attacked(61, WHITE);
    if (king_to == 58)
        return (castling_ & 8) && board_[56] == -ROOK && !board_[57] && !board_[58] &&
               !board_[59] && !square_attacked(59, WHITE);
    return false;
}

// The order of the moves: by origin square from a1 to h8; pawn pushes before captures; the rays of rooks (east, west, north,
// south) before those of bishops, each from near to far; castling last, king side first.
void Position::pseudo_legal_moves(MoveBuffer& out, MoveKind gen) const {
    out.count = 0;
    const bool want_quiet = gen != MoveKind::TACTICAL;
    const bool want_tactical = gen != MoveKind::QUIET;
    const int forward = side_ == WHITE ? 8 : -8;
    const int home_rank = side_ == WHITE ? 1 : 6;
    const int promo_rank = side_ == WHITE ? 7 : 0;
    const Color opponent = other(side_);
    const Bitboard enemies = occupied_[opponent] & ~pieces_[opponent][KING];
    Bitboard own = occupied_[side_];
    while (own) {
        const int from = bb::take_lowest(own);
        const int t = type(board_[from]);
        if (t == PAWN) {
            const int to = from + forward;
            if (!board_[to]) {
                if (row_of(to) == promo_rank) {
                    if (want_tactical) emit_promotions(out, from, to);
                } else if (want_quiet) {
                    out.add(from, to);
                }
                if (want_quiet && row_of(from) == home_rank && !board_[to + forward])
                    out.add(from, to + forward, 0, DOUBLE_PUSH);
            }
            if (!want_tactical) continue;
            const int f = column_of(from);
            for (int df : {-1, 1}) {
                if (f + df < 0 || f + df >= 8) continue;
                const int target = to + df;
                if (enemies & bit(target)) {
                    if (row_of(target) == promo_rank) emit_promotions(out, from, target);
                    else out.add(from, target);
                } else if (target == ep_ &&
                           board_[target - forward] == signed_piece(opponent, PAWN)) {
                    out.add(from, target, 0, EN_PASSANT);
                }
            }
        } else if (t == KNIGHT || t == KING) {
            Bitboard targets = t == KNIGHT ? bb::knight_attacks(from) : bb::king_attacks(from);
            targets &= gen == MoveKind::TACTICAL ? enemies
                     : gen == MoveKind::QUIET ? ~all_ : (enemies | ~all_);
            while (targets) out.add(from, bb::take_lowest(targets));
        } else {
            const int first_dir = t == BISHOP ? bb::NORTH_EAST : bb::EAST;
            const int last_dir = t == ROOK ? bb::SOUTH : bb::SOUTH_WEST;
            const Bitboard reach = t == ROOK ? bb::rook_attacks(from, all_)
                                 : t == BISHOP ? bb::bishop_attacks(from, all_)
                                 : bb::queen_attacks(from, all_);
            for (int d = first_dir; d <= last_dir; ++d) {
                Bitboard targets = reach & bb::ray(d, from);
                const bool up = bb::ascending(d);
                while (targets) {
                    const int to = up ? bb::lsb(targets) : bb::msb(targets);
                    targets ^= bit(to);
                    if (board_[to]) {
                        if (want_tactical && (enemies & bit(to))) out.add(from, to);
                    } else if (want_quiet) {
                        out.add(from, to);
                    }
                }
            }
        }
    }
    if (!want_quiet) return;
    const int king_from = side_ == WHITE ? 4 : 60;
    if (castle_allowed(king_from + 2)) out.add(king_from, king_from + 2, 0, CASTLE);
    if (castle_allowed(king_from - 2)) out.add(king_from, king_from - 2, 0, CASTLE);
}

bool Position::is_legal(const Move& m) const {
    const Color own = side_, rival = other(side_);
    const int king_at = king_square(own);
    if (m.from == king_at) {
        Bitboard occ = all_ ^ bit(m.from) ^ bit(m.to);
        if (board_[m.to]) occ |= bit(m.to); // a captured piece stays a blocker
        if (m.flags & CASTLE) {
            const bool king_side = m.to > m.from;
            const int base = own == WHITE ? 0 : 56;
            occ ^= bit(base + (king_side ? 7 : 0)) | bit(base + (king_side ? 5 : 3));
        }
        return !(attackers_of(m.to, occ) & occupied_[rival] & ~bit(m.to));
    }
    if (m.flags & EN_PASSANT) {
        const int captured = m.to + (own == WHITE ? -8 : 8);
        const Bitboard occ = (all_ ^ bit(m.from) ^ bit(captured)) | bit(m.to);
        return !((bb::rook_attacks(king_at, occ) & (pieces_[rival][ROOK] | pieces_[rival][QUEEN])) ||
                 (bb::bishop_attacks(king_at, occ) & (pieces_[rival][BISHOP] | pieces_[rival][QUEEN])) ||
                 (bb::knight_attacks(king_at) & pieces_[rival][KNIGHT]) ||
                 (bb::pawn_attacks(own, king_at) & pieces_[rival][PAWN] & ~bit(captured)));
    }
    if (checking_pieces_) {
        if (bb::has_several(checking_pieces_)) return false;
        const int checker = bb::lsb(checking_pieces_);
        if (!((bb::between(king_at, checker) | checking_pieces_) & bit(m.to))) return false;
    }
    // A pinned piece may only move along the line through the own king and itself.
    if (pinned_ & bit(m.from)) return (bb::line(king_at, m.from) & bit(m.to)) != 0;
    return true;
}

bool Position::is_pseudo_legal(const Move& m) const {
    if (m.from > 63 || m.to > 63 || m.from == m.to || m.promotion > QUEEN) return false;
    const int p = board_[m.from];
    if (!p || color(p) != side_) return false;
    const int target = board_[m.to];
    if (target && (color(target) == side_ || type(target) == KING)) return false;
    const int t = type(p);
    if (m.flags & CASTLE) {
        return m.flags == CASTLE && !m.promotion && t == KING &&
               m.from == (side_ == WHITE ? 4 : 60) && castle_allowed(m.to);
    }
    if (t == PAWN) {
        const int forward = side_ == WHITE ? 8 : -8;
        const int promo_rank = side_ == WHITE ? 7 : 0;
        if (m.flags == EN_PASSANT)
            return !m.promotion && m.to == ep_ && !target &&
                   (bb::pawn_attacks(side_, m.from) & bit(m.to)) &&
                   board_[m.to - forward] == signed_piece(other(side_), PAWN);
        if (m.flags == DOUBLE_PUSH)
            return !m.promotion && row_of(m.from) == (side_ == WHITE ? 1 : 6) &&
                   m.to == m.from + 2 * forward && !board_[m.from + forward] && !target;
        if (m.flags != QUIET) return false;
        const bool last_rank = row_of(m.to) == promo_rank;
        if (last_rank != (m.promotion != 0)) return false;
        if (m.promotion && m.promotion < KNIGHT) return false;
        if (m.to == m.from + forward) return !target;
        return target && (bb::pawn_attacks(side_, m.from) & bit(m.to));
    }
    if (m.flags != QUIET || m.promotion) return false;
    return (bb::piece_attacks(t, m.from, all_) & bit(m.to)) != 0;
}

bool Position::delivers_check(const Move& m) const {
    const Color own = side_, rival = other(side_);
    const int king_at = king_square(rival);
    const int moving = type(board_[m.from]);
    const int placed = m.promotion ? m.promotion : moving;
    std::array<Bitboard, 7> ours = pieces_[own];
    Bitboard occ = (all_ ^ bit(m.from)) | bit(m.to);
    ours[moving] ^= bit(m.from);
    ours[placed] |= bit(m.to);
    if (m.flags & EN_PASSANT) occ ^= bit(m.to + (own == WHITE ? -8 : 8));
    if (m.flags & CASTLE) {
        const bool king_side = m.to > m.from;
        const int base = own == WHITE ? 0 : 56;
        const int rook_from = base + (king_side ? 7 : 0), rook_to = base + (king_side ? 5 : 3);
        occ = (occ & ~bit(rook_from)) | bit(rook_to);
        ours[ROOK] = (ours[ROOK] & ~bit(rook_from)) | bit(rook_to);
    }
    return (bb::pawn_attacks(rival, king_at) & ours[PAWN]) ||
           (bb::knight_attacks(king_at) & ours[KNIGHT]) ||
           (bb::bishop_attacks(king_at, occ) & (ours[BISHOP] | ours[QUEEN])) ||
           (bb::rook_attacks(king_at, occ) & (ours[ROOK] | ours[QUEEN]));
}

void Position::make_move(const Move& m, Undo& u) {
    const int p = board_[m.from];
    const Color own = side_;
    u = Undo{};
    u.captured_square = m.to;
    u.previous_castling = castling_;
    u.previous_ep = ep_;
    u.previous_halfmove = halfmove_;
    u.previous_fullmove = fullmove_;
    u.previous_key = key_;
    u.previous_checking_pieces = checking_pieces_;
    u.previous_pinned = pinned_;
    u.previous_hashed_ep = hashed_ep_;
    key_ ^= zobrist().castle[castling_];
    if (hashed_ep_ != -1) key_ ^= zobrist().ep[hashed_ep_];
    ep_ = -1;
    if (m.flags & EN_PASSANT) u.captured_square = m.to + (own == WHITE ? -8 : 8);
    u.captured = board_[u.captured_square];
    if (u.captured) {
        u.features.record(u.captured, u.captured_square, false);
        remove(u.captured_square);
    }
    u.features.record(p, m.from, false);
    remove(m.from);
    const int placed = m.promotion ? signed_piece(own, m.promotion) : p;
    put(m.to, placed);
    u.features.record(placed, m.to, true);
    if (m.flags & CASTLE) {
        const bool king_side = m.to > m.from;
        const int rook_from = (own == WHITE ? 0 : 56) + (king_side ? 7 : 0);
        const int rook_to = (own == WHITE ? 0 : 56) + (king_side ? 5 : 3);
        const int rook = signed_piece(own, ROOK);
        u.features.record(rook, rook_from, false);
        remove(rook_from);
        put(rook_to, rook);
        u.features.record(rook, rook_to, true);
    }
    if (type(p) == KING) castling_ &= (own == WHITE ? ~3 : ~12);
    if (m.from == 0 || m.to == 0) castling_ &= ~2;
    if (m.from == 7 || m.to == 7) castling_ &= ~1;
    if (m.from == 56 || m.to == 56) castling_ &= ~8;
    if (m.from == 63 || m.to == 63) castling_ &= ~4;
    if (m.flags & DOUBLE_PUSH) ep_ = m.from + (own == WHITE ? 8 : -8);
    halfmove_ = (type(p) == PAWN || u.captured) ? 0 : halfmove_ + 1;
    if (own == BLACK) ++fullmove_;
    side_ = other(own);
    key_ ^= zobrist().side;
    key_ ^= zobrist().castle[castling_];
    hashed_ep_ = ep_ == -1 ? -1 : hashable_ep_file();
    if (hashed_ep_ != -1) key_ ^= zobrist().ep[hashed_ep_];
    history_.push_back(key_);
    nnue_deltas_.push_back(u.features);
    nnue_keys_.push_back(key_);
    update_check_info();
}
// The zero in the history keeps repetitions from being counted across a null move.
void Position::make_null_move(NullUndo& u) {
    u = NullUndo{ep_, halfmove_, fullmove_, key_, checking_pieces_, pinned_, hashed_ep_};
    if (hashed_ep_ != -1) key_ ^= zobrist().ep[hashed_ep_];
    hashed_ep_ = -1;
    ep_ = -1;
    ++halfmove_;
    if (side_ == BLACK) ++fullmove_;
    side_ = other(side_);
    key_ ^= zobrist().side;
    history_.push_back(0);
    history_.push_back(key_);
    nnue_deltas_.push_back(FeatureDelta{});
    nnue_keys_.push_back(key_);
    update_check_info();
}

void Position::unmake_null_move(const NullUndo& u) {
    history_.pop_back();
    history_.pop_back();
    nnue_deltas_.pop_back();
    nnue_keys_.pop_back();
    side_ = other(side_);
    ep_ = u.ep;
    halfmove_ = u.halfmove;
    fullmove_ = u.fullmove;
    key_ = u.key;
    checking_pieces_ = u.checking_pieces;
    pinned_ = u.pinned;
    hashed_ep_ = u.hashed_ep;
}

void Position::unmake_move(const Move& m, const Undo& u) {
    history_.pop_back();
    nnue_deltas_.pop_back();
    nnue_keys_.pop_back();
    side_ = other(side_);
    const int promoted_or_piece = board_[m.to];
    remove(m.to);
    put(m.from, m.promotion ? signed_piece(side_, PAWN) : promoted_or_piece);
    if (m.flags & CASTLE) {
        const bool king_side = m.to > m.from;
        const int rook_from = (side_ == WHITE ? 0 : 56) + (king_side ? 7 : 0);
        const int rook_to = (side_ == WHITE ? 0 : 56) + (king_side ? 5 : 3);
        remove(rook_to);
        put(rook_from, signed_piece(side_, ROOK));
    }
    if (u.captured) put(u.captured_square, u.captured);
    castling_ = u.previous_castling;
    ep_ = u.previous_ep;
    halfmove_ = u.previous_halfmove;
    fullmove_ = u.previous_fullmove;
    key_ = u.previous_key;
    checking_pieces_ = u.previous_checking_pieces;
    pinned_ = u.previous_pinned;
    hashed_ep_ = u.previous_hashed_ep;
}
void Position::legal_moves(MoveBuffer& out) {
    pseudo_legal_moves(out, MoveKind::ALL);
    int kept = 0;
    for (int i = 0; i < out.count; ++i)
        if (is_legal(out.moves[i])) out.moves[kept++] = out.moves[i];
    out.count = kept;
}
bool Position::has_legal_move() {
    MoveBuffer pseudo;
    pseudo_legal_moves(pseudo, MoveKind::ALL);
    for (int i = 0; i < pseudo.count; ++i)
        if (is_legal(pseudo.moves[i])) return true;
    return false;
}

bool Position::play_uci(const std::string& move_text) {
    MoveBuffer moves;
    legal_moves(moves);
    for (int i = 0; i < moves.count; ++i) {
        if (moves.moves[i].uci() == move_text) {
            Undo undo;
            make_move(moves.moves[i], undo);
            return true;
        }
    }
    return false;
}
bool Position::is_search_repetition(std::size_t root_history_size) const {
    const std::size_t size = history_.size();
    if (size < 5 || halfmove_ < 4) return false;
    const std::size_t window = static_cast<std::size_t>(halfmove_) + 1;
    const std::size_t begin = size > window ? size - window : 0;
    const std::size_t root_index = root_history_size ? root_history_size - 1 : 0;
    bool seen_before_root = false;
    for (std::size_t i = size - 1; i-- > begin;) {
        if (history_[i] == 0) break;   // a null move
        if (history_[i] != key_) continue;
        if (i >= root_index) return true;   // repeated inside the search tree
        if (seen_before_root) return true;  // third occurrence overall
        seen_before_root = true;
    }
    return false;
}
std::uint64_t Position::pawn_hash() const {
    std::uint64_t x = pieces_[WHITE][PAWN] * 0x9e3779b97f4a7c15ULL;
    x ^= pieces_[BLACK][PAWN] * 0xc2b2ae3d27d4eb4fULL + 0x165667b19e3779f9ULL;
    x ^= x >> 31;
    x *= 0xbf58476d1ce4e5b9ULL;
    return x ^ (x >> 29);
}
bool Position::insufficient_material() const {
    if (pieces_[WHITE][PAWN] || pieces_[BLACK][PAWN] ||
        pieces_[WHITE][ROOK] || pieces_[BLACK][ROOK] ||
        pieces_[WHITE][QUEEN] || pieces_[BLACK][QUEEN]) return false;
    const int wn = std::popcount(pieces_[WHITE][KNIGHT]);
    const int bn = std::popcount(pieces_[BLACK][KNIGHT]);
    const int wb = std::popcount(pieces_[WHITE][BISHOP]);
    const int bb = std::popcount(pieces_[BLACK][BISHOP]);
    const int minors = wn + bn + wb + bb;
    if (minors <= 1) return true;
    if (wn || bn) return false;
    // Only bishops, all on squares of one colour.
    int color_mask = 0;
    Bitboard bishops = pieces_[WHITE][BISHOP] | pieces_[BLACK][BISHOP];
    while (bishops) {
        const int sq = std::countr_zero(bishops);
        bishops &= bishops - 1;
        color_mask |= 1 << ((column_of(sq) + row_of(sq)) & 1);
    }
    return color_mask != 3;
}
bool Position::consistent() const {
    std::array<std::array<Bitboard, 7>, 2> masks{};
    std::array<Bitboard, 2> occupancy{};
    for (int sq = 0; sq < 64; ++sq) {
        int p = board_[sq];
        if (p) {
            if (type(p) < PAWN || type(p) > KING) return false;
            masks[color(p)][type(p)] |= bit(sq);
            occupancy[color(p)] |= bit(sq);
        }
    }
    if (masks != pieces_ || occupancy != occupied_ ||
        (occupancy[WHITE] | occupancy[BLACK]) != all_ ||
        (occupancy[WHITE] & occupancy[BLACK]) != 0) return false;
    Position copy = *this;
    copy.rebuild_key();
    copy.update_check_info();
    return copy.key_ == key_ && copy.hashed_ep_ == hashed_ep_ &&
           copy.checking_pieces_ == checking_pieces_ && copy.pinned_ == pinned_ &&
           !history_.empty() && history_.back() == key_;
}
std::uint64_t perft(Position& p, int depth) {
    if (depth <= 0) return 1;
    MoveBuffer moves;
    p.legal_moves(moves);
    if (depth == 1) return static_cast<std::uint64_t>(moves.count);
    std::uint64_t total = 0;
    for (int i = 0; i < moves.count; ++i) {
        Undo u;
        p.make_move(moves.moves[i], u);
        total += perft(p, depth - 1);
        p.unmake_move(moves.moves[i], u);
    }
    return total;
}
} // namespace skadi
