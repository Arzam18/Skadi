#pragma once

// Skadi's evaluation: a small neural network, updated step by step as moves are made (NNUE).
//
//   (768 -> 512) x 2 -> 16 -> 32 -> 1, with 16 output buckets
//
// Inputs. Each side has its own view of the board: 768 inputs, one for every kind of piece on every square, seen from that
// side: (own piece ? 0 : 384) + 64 * (pawn 0 .. king 5) + square. The board is turned for Black, and mirrored when the own
// king stands on files e to h, so the king is always on files a to d.
// Output buckets. Every bucket has its own small layers. The bucket is min((pieces - 2) / 4, 7), plus 8 when there is a queen
// on the board.
//
// The network was trained with bullet (Jamie Whiting, MIT) on positions from Hel's own games against itself only; see
// docs/HISTORY_AND_CREDITS.md. It is built into the executable from net/skadi-1.bin.
#include "skadi/chess.hpp"

#include <string>

namespace skadi::nnue {

// Reads the built-in network. Call once at start; throws std::runtime_error if the data do not have the expected shape.
void load_embedded();
std::string name();

// The evaluation in centipawns for the side to move.
int evaluate(const Position& p);

// The network's own output before it is scaled to the search's centipawns, either updated step by step, as the search uses
// it, or computed from scratch. For tests.
int raw_output(const Position& p, bool from_scratch);
// Turns the AVX2 code on or off (the numbers are the same). Returns whether it is in use. For tests.
bool use_avx2(bool on);

// The compile-time-selected NNUE SIMD backend. Android AArch64 builds must report "ARM NEON".
const char* simd_backend();

} // namespace skadi::nnue
