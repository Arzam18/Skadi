#pragma once

// Elton Endgame Tables: exact endgame tables (win, draw or loss, and the distance to mate), computed from the rules of chess.
//
//  * Up to four men, kings included. Only one side may have pawns, so en passant never occurs.
//  * The tables that captures and promotions lead to are built along the way.
//  * Colours are handled inside: KvKBN is looked up as KBNvK.
//
// Squares are numbered a1 = 0, b1 = 1, ..., h8 = 63.

#include <cstdint>
#include <memory>
#include <string>

namespace elton::egtb {

enum PieceType : uint8_t { KING = 0, QUEEN, ROOK, BISHOP, KNIGHT, PAWN };
enum Color : uint8_t { WHITE = 0, BLACK = 1 };

struct PieceSq {
    PieceType type;
    Color     color;
    int       sq;
};

struct Result {
    bool found = false;  // false: no table for this material, or not a legal position
    int  wdl   = 0;      // +1 the side to move wins, 0 draw, -1 it loses
    int  dtm   = 0;      // plies to mate (0 = already mated), 0 in a draw
};

class Tablebase {
public:
    Tablebase();
    ~Tablebase();
    Tablebase(const Tablebase&) = delete;
    Tablebase& operator=(const Tablebase&) = delete;

    // Material such as "KQvK", "KPvK" or "KBNvK". Returns false if it is not supported.
    bool generate(const std::string& material);

    Result probe(const uint64_t bb[2][6], Color on_move) const;   // bb[colour][PieceType]

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace elton::egtb
