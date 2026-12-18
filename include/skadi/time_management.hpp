#pragma once

#include "skadi/chess.hpp"

namespace skadi {

// What "go" says about the clocks, seen from the side to move.
struct Clock {
    int remaining_ms = 0;
    int increment_ms = 0;
    int rival_remaining_ms = -1;        // not positive = the GUI did not tell
    int rival_increment_ms = 0;
    int moves_to_go = 30;
    bool explicit_moves_to_go = false;  // "movestogo" was given
    int overhead_ms = 0;
};

// Two limits for one move. The search aims at `soft_ms`, scaled by how settled it looks between iterations, and never goes
// beyond `hard_ms`.
struct TimeBudget {
    int soft_ms = 1;
    int hard_ms = 1;
};

// The time for the next move, in three steps:
//   1. a share of the clock: Elton Spend Plan with an increment, a plain share otherwise
//   2. Elton Clock Ratio: more time when the engine leads on the clock
//   3. Elton Spend Feedback: corrected by how much of its target time the search has really used in this game
// `spend_ratio` is the running mean from update_spend_ratio, or negative before the first move of a game.
TimeBudget plan_time(const Position& position, const Clock& clock, double spend_ratio);
double update_spend_ratio(double spend_ratio, double used_per_target);

// The three steps by themselves. For tests.
TimeBudget base_budget(const Position& position, const Clock& clock);
TimeBudget apply_clock_ratio(const TimeBudget& base, const Position& position, const Clock& clock);
TimeBudget apply_spend_feedback(const TimeBudget& base, const Clock& clock, double spend_ratio);

} // namespace skadi
