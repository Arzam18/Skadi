#pragma once

#include "skadi/chess.hpp"

// Static exchange evaluation: what a move wins or loses, in centipawns, when both sides go on capturing on its target square
// with their least valuable piece. Pins are ignored.

namespace skadi {

// The exact gain of a capture or promotion. Used for the order of the root moves.
int static_exchange_eval(const Position& p, Move move);

// Does the move, quiet or not, win at least `threshold` in the exchange? The fast version the search uses.
bool see_at_least(const Position& p, Move move, int threshold);

int see_piece_value(int piece_type);

} // namespace skadi
