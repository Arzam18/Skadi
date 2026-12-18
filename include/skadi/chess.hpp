#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace skadi {

using Bitboard = std::uint64_t;
enum Color : int { WHITE = 0, BLACK = 1 };
enum PieceType : int { EMPTY = 0, PAWN = 1, KNIGHT = 2, BISHOP = 3,
                      ROOK = 4, QUEEN = 5, KING = 6 };
enum MoveFlag : std::uint8_t { QUIET = 0, EN_PASSANT = 1, CASTLE = 2,
                               DOUBLE_PUSH = 4 };

constexpr const char* START_FEN =
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

struct Move {
    std::uint8_t from = 0;
    std::uint8_t to = 0;
    std::uint8_t promotion = 0; // 0 or KNIGHT, BISHOP, ROOK, QUEEN
    std::uint8_t flags = QUIET;
    bool operator==(const Move&) const = default;
    std::string uci() const;
};

struct MoveBuffer {
    std::array<Move, 256> moves{};
    int count = 0;
    void add(int from, int to, int promotion = 0, int flags = QUIET);
};

// The piece changes of one move, for the step by step update of the network. Castling needs four.
struct FeatureChange {
    std::int8_t piece = 0;
    std::uint8_t square = 0;
    bool added = false;
};
struct FeatureDelta {
    std::array<FeatureChange, 4> changes{};
    int count = 0;
    void record(int piece, int square, bool added) {
        changes[count++] = FeatureChange{static_cast<std::int8_t>(piece),
                                         static_cast<std::uint8_t>(square), added};
    }
};

// What a null move (a pass, used only inside the search) has to restore.
struct NullUndo {
    int ep = -1;
    int halfmove = 0;
    int fullmove = 1;
    std::uint64_t key = 0;
    Bitboard checking_pieces = 0;
    Bitboard pinned = 0;
    int hashed_ep = -1;
};

struct Undo {
    int captured = 0;
    int captured_square = -1;
    int previous_castling = 0;
    int previous_ep = -1;
    int previous_halfmove = 0;
    int previous_fullmove = 1;
    std::uint64_t previous_key = 0;
    FeatureDelta features{};
    Bitboard previous_checking_pieces = 0;
    Bitboard previous_pinned = 0;
    int previous_hashed_ep = -1;
};

// Which pseudo-legal moves to generate. TACTICAL = captures, en passant and every promotion. QUIET = everything else,
// castling included.
enum class MoveKind { ALL, TACTICAL, QUIET };

class Position {
public:
    Position();
    bool set_fen(const std::string& fen, std::string* error = nullptr);
    std::string fen() const;
    void startpos();

    Color side_to_move() const { return side_; }
    int piece_at(int square) const { return board_[square]; }
    Bitboard pieces(Color c, PieceType t) const { return pieces_[c][t]; }
    Bitboard all_occupied() const { return all_; }
    int halfmove_clock() const { return halfmove_; }
    std::uint64_t key() const { return key_; }

    bool square_attacked(int square, Color by) const;
    bool in_check(Color c) const;
    void legal_moves(MoveBuffer& out);
    bool has_legal_move();
    void make_move(const Move& m, Undo& undo);
    void make_null_move(NullUndo& undo);
    void unmake_null_move(const NullUndo& undo);
    void unmake_move(const Move& m, const Undo& undo);
    bool play_uci(const std::string& uci_move);
    bool insufficient_material() const;
    bool consistent() const;   // everything kept up to date agrees with the board; for tests

    // Pseudo-legal moves, in the same order as legal_moves(). The search tests each one with is_legal() when it gets there.
    void pseudo_legal_moves(MoveBuffer& out, MoveKind type) const;
    bool is_legal(const Move& m) const;        // m must be pseudo-legal
    bool is_pseudo_legal(const Move& m) const; // for hash moves and killers
    bool delivers_check(const Move& m) const;
    bool is_capture(const Move& m) const {
        return board_[m.to] != 0 || (m.flags & EN_PASSANT);
    }
    Bitboard checking_pieces() const { return checking_pieces_; }
    Bitboard attackers_of(int square, Bitboard occupancy) const;
    int king_square(Color c) const;
    bool has_non_pawn_material(Color c) const {
        return (pieces_[c][KNIGHT] | pieces_[c][BISHOP] | pieces_[c][ROOK] | pieces_[c][QUEEN]) != 0;
    }
    // A repetition after the root counts at once. A position from the game before the root must occur for the third time.
    bool is_search_repetition(std::size_t root_history_size) const;
    std::size_t history_size() const { return history_.size(); }
    // Hash of the pawn structure.
    std::uint64_t pawn_hash() const;

    // Piece changes per ply, for the network. Position 0 is the one from set_fen, change i turns position i into i + 1 (nothing
    // for a null move), and nnue_key(i) is the key of position i.
    std::size_t nnue_ply() const { return nnue_deltas_.size(); }
    const FeatureDelta& nnue_delta(std::size_t i) const { return nnue_deltas_[i]; }
    std::uint64_t nnue_key(std::size_t i) const { return nnue_keys_[i]; }

private:
    std::array<std::int8_t, 64> board_{}; // white positive, black negative
    std::array<std::array<Bitboard, 7>, 2> pieces_{};
    std::array<Bitboard, 2> occupied_{};
    Bitboard all_ = 0;
    Color side_ = WHITE;
    int castling_ = 0; // 1 WK, 2 WQ, 4 BK, 8 BQ
    int ep_ = -1;
    int halfmove_ = 0;
    int fullmove_ = 1;
    std::uint64_t key_ = 0;
    std::vector<std::uint64_t> history_;
    // Pieces that give check to the side to move, and its pinned pieces.
    Bitboard checking_pieces_ = 0;
    Bitboard pinned_ = 0;
    int hashed_ep_ = -1; // en passant file currently folded into key_
    std::vector<FeatureDelta> nnue_deltas_;
    std::vector<std::uint64_t> nnue_keys_;

    void put(int square, int signed_piece);
    void remove(int square);
    bool castle_allowed(int king_to) const;
    void emit_promotions(MoveBuffer& out, int from, int to) const;
    static int type(int signed_piece);
    static Color color(int signed_piece);
    int hashable_ep_file() const;
    void rebuild_key();
    void update_check_info();
};

int parse_square(const std::string& s);
std::string square_name(int sq);
std::uint64_t perft(Position& p, int depth);

} // namespace skadi
