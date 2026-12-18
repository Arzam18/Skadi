#include "skadi/time_management.hpp"

#include <algorithm>
#include <bit>

namespace skadi {
namespace {
// Elton Spend Plan
constexpr double RESERVE_INCREMENTS = 3.0;   // the clock to keep for the end: three increments ...
constexpr double RESERVE_OVERHEADS = 2.0;    // ... or two Move Overheads
constexpr double HORIZON_OPEN = 38.0;        // own moves to plan for with all pieces on the board ...
constexpr double HORIZON_END = 16.0;         // ... and with none
// Elton Clock Ratio
constexpr double RATIO_MAX = 1.40;           // at most 40 % more time
constexpr double LEAD_SHARE = 0.25;          // at most a quarter of the lead on one move
constexpr int TROUBLE_MS = 60;               // no extra time when the target is below this plus four Move Overheads
// Elton Spend Feedback
constexpr double SPEND_TARGET = 1.15;        // used time / target time that counts as "on plan"
constexpr double SPEND_RATE = 0.20;          // weight of the newest move in the running mean
constexpr double DIVISOR_MIN = 0.70;
constexpr double DIVISOR_MAX = 1.50;

// Minor pieces count 1, rooks 2, queens 4, at most 24: the pieces of the start position.
int material(const Position& p) {
    int sum = 0;
    for (int t = KNIGHT; t <= QUEEN; ++t) {
        const int weight = t == QUEEN ? 4 : t == ROOK ? 2 : 1;
        const auto type = static_cast<PieceType>(t);
        sum += weight * std::popcount(p.pieces(WHITE, type) | p.pieces(BLACK, type));
    }
    return std::min(sum, 24);
}

// How many own moves the clock should last for, without a spend plan: more while there are many pieces on the board.
double plain_horizon(const Position& p, const Clock& c) {
    return c.explicit_moves_to_go ? std::clamp(c.moves_to_go, 1, 60) : 26.0 + 0.5 * material(p);
}

bool last_move(const Clock& c) { return c.explicit_moves_to_go && c.moves_to_go <= 1; }
double usable_ms(const Clock& c) { return std::max(1, c.remaining_ms - std::max(0, c.overhead_ms)); }
double soft_cap(const Clock& c) { return usable_ms(c) * (last_move(c) ? 0.70 : 0.35); }
double hard_cap(const Clock& c) { return usable_ms(c) * (last_move(c) ? 0.85 : 0.45); }
} // namespace

TimeBudget base_budget(const Position& p, const Clock& c) {
    TimeBudget out;
    if (c.remaining_ms <= 0) return out;
    const double usable = usable_ms(c);
    const double increment = std::max(0, c.increment_ms);
    double soft;
    if (increment > 0 && !c.explicit_moves_to_go) {
        // Elton Spend Plan: the increment pays for the long tail of the game, so the clock is planned to end near a small
        // reserve, and the whole increment is spent on every move.
        const double reserve = std::max(RESERVE_INCREMENTS * increment, RESERVE_OVERHEADS * std::max(0, c.overhead_ms));
        const double horizon = HORIZON_END + (HORIZON_OPEN - HORIZON_END) * material(p) / 24.0;
        soft = std::max(0.0, usable - reserve) / horizon + increment;
    } else {
        // With a time control ahead, one move more than needed is planned for, unless it is the last one.
        const double horizon = plain_horizon(p, c) + (c.explicit_moves_to_go && c.moves_to_go > 1 ? 1.0 : 0.0);
        soft = usable / horizon + 0.8 * increment;
    }
    soft = std::min(soft, soft_cap(c));
    const double hard = std::max(std::min(soft * 4.5, hard_cap(c)), soft);
    out.soft_ms = std::max(1, static_cast<int>(soft));
    out.hard_ms = std::max(out.soft_ms, static_cast<int>(hard));
    return out;
}

// The factor is the ratio between the two clocks, each with the increments still to come. It only ever adds time.
TimeBudget apply_clock_ratio(const TimeBudget& base, const Position& p, const Clock& c) {
    if (c.remaining_ms <= 0 || c.rival_remaining_ms <= 0) return base;
    if (base.soft_ms < TROUBLE_MS + 4 * std::max(0, c.overhead_ms)) return base;
    const double horizon = plain_horizon(p, c);
    const double own = c.remaining_ms + horizon * std::max(0, c.increment_ms);
    const double rival = c.rival_remaining_ms + horizon * std::max(0, c.rival_increment_ms);
    const double lead = std::max(0.0, static_cast<double>(c.remaining_ms) - c.rival_remaining_ms);
    const double factor = std::min(std::clamp(own / rival, 1.0, RATIO_MAX), 1.0 + LEAD_SHARE * lead / std::max(1, base.soft_ms));
    if (factor == 1.0) return base;
    TimeBudget out;
    out.soft_ms = std::max(1, static_cast<int>(std::min(base.soft_ms * factor, std::max<double>(base.soft_ms, soft_cap(c)))));
    out.hard_ms = std::max(out.soft_ms,
                           static_cast<int>(std::min(base.hard_ms * factor, std::max<double>(base.hard_ms, hard_cap(c)))));
    return out;
}

// The search does not use exactly its target time: more with many pieces on the board, less in the ending. Dividing by the
// measured ratio gives every part of the game the time the plan meant for it.
TimeBudget apply_spend_feedback(const TimeBudget& base, const Clock& c, double spend_ratio) {
    if (c.remaining_ms <= 0 || spend_ratio <= 0) return base;
    const double divisor = std::clamp(spend_ratio / SPEND_TARGET, DIVISOR_MIN, DIVISOR_MAX);
    TimeBudget out;
    out.soft_ms = std::max(1, static_cast<int>(std::min(base.soft_ms / divisor, std::max<double>(base.soft_ms, soft_cap(c)))));
    out.hard_ms = std::max(base.hard_ms, out.soft_ms);
    return out;
}

TimeBudget plan_time(const Position& position, const Clock& clock, double spend_ratio) {
    return apply_spend_feedback(apply_clock_ratio(base_budget(position, clock), position, clock), clock, spend_ratio);
}

double update_spend_ratio(double spend_ratio, double used_per_target) {
    const double old = spend_ratio > 0 ? spend_ratio : SPEND_TARGET;
    return old + SPEND_RATE * (std::clamp(used_per_target, 0.2, 3.0) - old);
}

} // namespace skadi
