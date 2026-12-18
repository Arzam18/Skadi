#pragma once

// The numbers of the search, in one place. They were found by measurement and self-play tuning (SPSA), and every set was
// checked in matches before it was kept.
//
// "Error unit": the mean measured difference between the search score and the static evaluation, learned while the engine
// plays (Search::elton_unit). Margins written as "x100 error units" therefore follow how trustworthy the evaluation is in
// the current game. "Logit" is the natural log odds used by Context History.

namespace skadi::param {

// ----- Node pruning -----
inline constexpr int margin_rfp = 44;          // reverse futility: x100 error units per ply of depth
inline constexpr int rfp_rising = 50;          // % of that margin when the static evaluation is rising
inline constexpr int lift_base = 150;          // Elton Lift: x100 error units below alpha ...
inline constexpr int lift_step = 50;           // ... plus this much per ply of depth

// ----- Null move: R = 1 + round(sqrt_scale / 100 * sqrt(depth) + lift) -----
inline constexpr int nm2_sqrt_scale = 150;
inline constexpr int nm2_surplus_half = 500;   // x100 error units above beta that give half of the 4-ply lift
inline constexpr int nm2_waiting = 4;          // safe waiting moves needed to trust a cutoff in an endgame
inline constexpr int nm2_endgame_pieces = 2;   // at most this many pieces besides pawns: do the zugzwang test

// ----- Move pruning -----
inline constexpr int mlmp_k = 134;             // Margin LMP: centipawns below alpha that halve the number of quiet moves
inline constexpr int mlmp_scale = 101;         // % of the measured table
inline constexpr int mlmp_max_depth = 8;
inline constexpr int margin_futility = 80;     // x100 error units per (reduced depth + 1)
inline constexpr int lhp_base = 90;            // Logit History Prune: x100 logit ...
inline constexpr int lhp_slope = 30;           // ... per ply of reduced depth
inline constexpr int lhp_max_depth = 3;        // plies of reduced depth
inline constexpr int see_quiet = 70;           // SEE Margin: x100 error units per (reduced depth + 1)
inline constexpr int see_capture = 120;        // x100 error units per ply of depth
inline constexpr int see_delta_margin = 120;   // quiescence search, centipawns

// ----- Late move reductions, in 1/1024 ply: base + ln(depth) * ln(move number) * 1024 * 100 / div, then the terms -----
inline constexpr int olmr_base = 410;
inline constexpr int olmr_div = 215;
inline constexpr int olmr_not_rising = 1060;   // added
inline constexpr int olmr_cut = 1060;          // added in an expected cut node
inline constexpr int olmr_pv = 900;            // subtracted in a PV node
inline constexpr int olmr_ttpv = 1024;         // subtracted in a node that has been on a PV
inline constexpr int olmr_check = 1024;        // subtracted for a checking move
inline constexpr int olmr_refutation = 1024;   // subtracted for a killer move
inline constexpr int llmr_scale = 50;          // history term: x100 logit per ply
inline constexpr int llmr_max = 2;             // plies, largest smaller reduction
inline constexpr int llmr_max_more = 1;        // plies, largest extra reduction

// ----- Extensions, in x100 of the error learned for the depth -----
inline constexpr int es_margin = 27;           // Elton Singular: hash value minus this margin is the bound to test
inline constexpr int es_step = 47;             // one more ply for each such step below the bound
inline constexpr int lde_margin = 27;          // Low Depth Extension: static evaluation this far below alpha

// ----- Root -----
inline constexpr int rs_min_depth = 9;         // Root Singular: first iteration with the test
inline constexpr int rs_time = 20;             // % of the soft time that must have passed
inline constexpr int rs_max = 400;             // threshold in centipawns at rs_min_depth ...
inline constexpr int rs_min = 200;             // ... never below this ...
inline constexpr int rs_step = 24;             // ... shrinking by this per ply
inline constexpr int kasp_z = 150;             // Kalman Aspiration: x100 standard deviations in the first half window
inline constexpr int kasp_r = 6;               // centipawns, measurement noise
inline constexpr int kasp_q0 = 40;             // centipawns, first guess of the process noise
inline constexpr int kasp_rate = 35;           // %, learning rate of the process noise
inline constexpr int kasp_clip = 250;          // x100 standard deviations, largest surprise that is learned from
inline constexpr int kasp_min = 6;             // centipawns, smallest half window
inline constexpr int kasp_grow = 250;          // x100, the window grows by this factor after a fail
inline constexpr int kasp_min_depth = 4;

// ----- Fifty-move counter -----
inline constexpr int fifty_pawn_slow = 50;     // % speed of the fade while the side ahead can still push a pawn

} // namespace skadi::param
