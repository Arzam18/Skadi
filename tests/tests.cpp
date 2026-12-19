// Skadi's tests. "tests" runs all of them, "tests <name>" one group.
#include "skadi/bitboard.hpp"
#include "skadi/elton_egtb.hpp"
#include "skadi/nnue.hpp"
#include "skadi/search.hpp"
#include "skadi/see.hpp"
#include "skadi/time_management.hpp"
#include "skadi/transposition.hpp"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace skadi;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (ok) return;
    ++failures;
    std::printf("FAIL: %s\n", what.c_str());
}

Position position(const std::string& fen) {
    Position p;
    std::string error;
    check(p.set_fen(fen, &error), fen + ": " + error);
    return p;
}
Move move(Position& p, const std::string& uci) {
    MoveBuffer moves;
    p.legal_moves(moves);
    for (int i = 0; i < moves.count; ++i)
        if (moves.moves[i].uci() == uci) return moves.moves[i];
    check(false, uci + " is not legal in " + p.fen());
    return Move{};
}

const char* const FENS[] = {
    START_FEN,
    "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
    "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
    "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1",
    "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8",
    "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
};

// Plays random games and calls `visit` in every position.
template <class Visit>
void random_games(int games, int plies, Visit visit) {
    std::mt19937 random(2026);
    for (int g = 0; g < games; ++g) {
        Position p = position(FENS[static_cast<std::size_t>(g) % std::size(FENS)]);
        for (int i = 0; i < plies; ++i) {
            visit(p);
            MoveBuffer moves;
            p.legal_moves(moves);
            if (!moves.count) break;
            Undo undo;
            p.make_move(moves.moves[random() % static_cast<unsigned>(moves.count)], undo);
        }
    }
}

SearchResult search(Search& s, const Position& p, int depth) {
    const std::atomic<bool> never{false};
    SearchLimits limits;
    limits.depth = depth;
    return s.run(p, limits, never, [](const SearchInfo&) {});
}

// ----- The rules of chess -----
void test_board() {
    // Known node counts, from the Chess Programming Wiki.
    struct Perft { int position, depth; std::uint64_t nodes; };
    for (const auto& t : {Perft{0, 5, 4865609}, Perft{1, 4, 4085603}, Perft{2, 5, 674624}, Perft{3, 4, 422333},
                          Perft{4, 4, 2103487}, Perft{5, 4, 3894594}}) {
        Position p = position(FENS[t.position]);
        check(perft(p, t.depth) == t.nodes, "perft " + p.fen());
    }
    random_games(60, 120, [](Position& p) {
        check(p.consistent(), "state after moves: " + p.fen());
        check(position(p.fen()).key() == p.key(), "key from FEN: " + p.fen());
        MoveBuffer all, tactical, quiet;
        p.pseudo_legal_moves(all, MoveKind::ALL);
        p.pseudo_legal_moves(tactical, MoveKind::TACTICAL);
        p.pseudo_legal_moves(quiet, MoveKind::QUIET);
        check(all.count == tactical.count + quiet.count, "tactical + quiet = all: " + p.fen());
        const std::string before = p.fen();
        const Color own = p.side_to_move();
        for (int i = 0; i < all.count; ++i) {
            const Move m = all.moves[i];
            check(p.is_pseudo_legal(m), "pseudo-legal " + m.uci() + " in " + before);
            const bool legal = p.is_legal(m), checks = p.delivers_check(m);
            Undo undo;
            p.make_move(m, undo);
            check(legal == !p.in_check(own), "legality of " + m.uci() + " in " + before);
            if (legal) check(checks == (p.checking_pieces() != 0), "check by " + m.uci() + " in " + before);
            p.unmake_move(m, undo);
        }
        check(p.fen() == before && p.consistent(), "undo in " + before);
    });
    Position p;
    for (const char* bad : {"", "8/8/8/8/8/8/8/8 w - - 0 1", "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBN w KQkq - 0 1",
                            "4k3/8/8/8/8/8/8/4K2P w - - 0 1", "4k3/8/8/8/8/8/8/4K3 w K - 0 1", "4k3/8/8/8/8/8/8/4K3 x - - 0 1"})
        check(!p.set_fen(bad), std::string("accepted a bad FEN: ") + bad);
}

void test_draws() {
    Position p;
    const std::size_t root = p.history_size();
    for (const char* m : {"g1f3", "g8f6", "f3g1", "f6g8"}) p.play_uci(m);
    check(p.is_search_repetition(root), "a repetition inside the search");
    check(!p.is_search_repetition(p.history_size()), "the second occurrence in the game is no draw yet");
    for (const char* m : {"g1f3", "g8f6", "f3g1", "f6g8"}) p.play_uci(m);
    check(p.is_search_repetition(p.history_size()), "the third occurrence in the game");
    for (const char* fen : {"4k3/8/8/8/8/8/8/4K3 w - - 0 1", "4k3/8/8/8/8/8/8/4KN2 w - - 0 1", "2b1k3/8/8/8/8/8/8/4KB2 w - - 0 1"})
        check(position(fen).insufficient_material(), std::string("a dead draw: ") + fen);
    for (const char* fen : {"4k3/8/8/8/8/8/8/3NKN2 w - - 0 1", "4k1n1/8/8/8/8/8/8/4KB2 w - - 0 1", "4k3/8/8/8/8/8/4P3/4K3 w - - 0 1"})
        check(!position(fen).insufficient_material(), std::string("not a dead draw: ") + fen);
}

// The fast exchange test against a plain recursion. Pins are ignored in both, and a king that captures does not open a line for
// the piece behind it.
int exchange(std::array<int, 64> board, int target, int side, int gain_now, Bitboard blocked = 0) {
    // `side` may now capture the piece on `target`, worth gain_now, or stop.
    static constexpr int value[] = {0, 100, 320, 330, 500, 900, 20000};
    Bitboard occupied = blocked;
    for (int s = 0; s < 64; ++s)
        if (board[static_cast<std::size_t>(s)]) occupied |= bb::square_mask(s);
    for (int type = PAWN; type <= KING; ++type)
        for (int s = 0; s < 64; ++s) {
            if (board[static_cast<std::size_t>(s)] != side * type) continue;
            const Bitboard reach = type == PAWN ? bb::pawn_attacks(side > 0 ? WHITE : BLACK, s) : bb::piece_attacks(type, s, occupied);
            if (!(reach & bb::square_mask(target))) continue;
            board[static_cast<std::size_t>(s)] = 0;
            board[static_cast<std::size_t>(target)] = side * type;
            if (type == KING) blocked |= bb::square_mask(s);
            return std::max(0, gain_now - exchange(board, target, -side, value[type], blocked));
        }
    return 0;
}
void test_see() {
    random_games(60, 120, [](Position& p) {
        MoveBuffer moves;
        p.legal_moves(moves);
        for (int i = 0; i < moves.count; ++i) {
            const Move m = moves.moves[i];
            if (m.flags & CASTLE) continue;
            std::array<int, 64> board{};
            for (int s = 0; s < 64; ++s) board[static_cast<std::size_t>(s)] = p.piece_at(s);
            const int side = p.side_to_move() == WHITE ? 1 : -1;
            const int type = std::abs(p.piece_at(m.from)), placed = m.promotion ? m.promotion : type;
            const int victim = (m.flags & EN_PASSANT) ? static_cast<int>(PAWN) : std::abs(p.piece_at(m.to));
            if (m.flags & EN_PASSANT) board[static_cast<std::size_t>(m.to - 8 * side)] = 0;
            board[m.from] = 0;
            board[m.to] = side * placed;
            const int first = (victim ? see_piece_value(victim) : 0) + (m.promotion ? see_piece_value(placed) - 100 : 0);
            const int gain = first - exchange(board, m.to, -side, type == KING ? 0 : see_piece_value(placed));
            for (int threshold : {gain - 1, gain, gain + 1, -100, 0, 100})
                check(see_at_least(p, m, threshold) == (gain >= threshold),
                      "exchange " + m.uci() + " in " + p.fen() + ", gain " + std::to_string(gain));
        }
    });
    Position p = position("4k3/8/3p4/4p3/3P4/8/8/4K3 w - - 0 1");
    check(static_exchange_eval(p, move(p, "d4e5")) == 0, "pawn for pawn");
}

// ----- The network -----
void test_network() {
    nnue::load_embedded();
#if defined(__aarch64__)
    check(std::string(nnue::simd_backend()) == "ARM NEON", "AArch64 must use the ARM NEON NNUE backend");
#endif
    const bool fast = nnue::use_avx2(true);
    random_games(40, 160, [&](Position& p) {
        const int reference = nnue::raw_output(p, true);
        check(nnue::raw_output(p, false) == reference, "step by step = from scratch: " + p.fen());
        if (fast) {
            nnue::use_avx2(false);
            check(nnue::raw_output(p, true) == reference, "with and without AVX2: " + p.fen());
            nnue::use_avx2(true);
        }
        MoveBuffer moves;   // also right after a move is taken back
        p.legal_moves(moves);
        if (!moves.count) return;
        Undo undo;
        p.make_move(moves.moves[0], undo);
        (void)nnue::raw_output(p, false);
        p.unmake_move(moves.moves[0], undo);
        check(nnue::raw_output(p, false) == reference, "after undo: " + p.fen());
    });
    // The board turned round, with the other side to move, is the same position.
    check(nnue::evaluate(position("r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3")) ==
          nnue::evaluate(position("rnbqkb1r/pppp1ppp/5n2/4p3/4P3/2N5/PPPP1PPP/R1BQKBNR b KQkq - 2 3")), "colour symmetry");
}

// ----- The hash table -----
void test_hash() {
    TranspositionTable table(1);
    const Move m{12, 28, 0, DOUBLE_PUSH};
    table.store(0x123456789abcdefULL, 17, -345, Bound::LOWER, m, 77, true);
    const auto e = table.probe(0x123456789abcdefULL);
    check(e && e->depth == 17 && e->score == -345 && e->bound == Bound::LOWER && e->move == m && e->eval == 77 && e->pv,
          "an entry comes back as it was stored");
    check(!table.probe(0x123456789abcdeeULL), "no entry for another key");
    table.store(0x123456789abcdefULL, 5, 10, Bound::UPPER, Move{}, 77);
    check(table.probe(0x123456789abcdefULL)->depth == 17, "a deeper entry is kept");

    // Five keys in one bucket. Dion Fade halves the worth (depth + 2) after two searches.
    const auto key = [](std::uint64_t i) { return (i << 40) | 5; };
    for (const int age : {0, 1, 2, 3}) {
        TranspositionTable t(1);
        t.store(key(1), 18, 0, Bound::LOWER, m);          // worth 20 when new
        for (int i = 0; i < age; ++i) t.next_generation();
        for (std::uint64_t i = 2; i <= 4; ++i) t.store(key(i), 10, 0, Bound::LOWER, m);   // worth 12 now
        t.store(key(9), 1, 0, Bound::LOWER, m);
        // 20 * 4 / (4 + age^2) = 20, 16, 10, 6.2 against 12
        check(t.probe(key(1)).has_value() == (age < 2), "Dion Fade after " + std::to_string(age) + " searches");
        check(t.probe(key(9)).has_value(), "the new entry is always stored");
    }

    // Threads that write the same few buckets at once: an entry is either whole or a miss.
    TranspositionTable shared(1);
    std::atomic<int> wrong{0};
    std::vector<std::thread> threads;
    for (int id = 0; id < 4; ++id)
        threads.emplace_back([&, id] {
            std::mt19937_64 random(static_cast<std::uint64_t>(id));
            for (int i = 0; i < 400000; ++i) {
                const std::uint64_t k = ((random() % 64) << 40) | (random() % 2);
                const int value = static_cast<int>((k >> 40) * 100 + (k & 1));
                if (const auto hit = shared.probe(k); hit && (hit->score != value || hit->eval != -value)) ++wrong;
                shared.store(k, i % 30, value, Bound::EXACT, m, -value);
            }
        });
    for (auto& t : threads) t.join();
    check(wrong == 0, "torn entries");
}

// ----- Time -----
void test_time() {
    const Position start, ending = position("8/5pk1/6p1/3R4/7P/6P1/r4PK1/8 b - - 0 40");
    std::mt19937 random(7);
    for (int i = 0; i < 200000; ++i) {
        Clock c;
        c.remaining_ms = 1 + static_cast<int>(random() % (i % 2 ? 2000 : 3000000));
        c.increment_ms = i % 3 ? static_cast<int>(random() % 10000) : 0;
        c.rival_remaining_ms = static_cast<int>(random() % 3000000);
        c.rival_increment_ms = c.increment_ms;
        c.explicit_moves_to_go = i % 5 == 0;
        c.moves_to_go = c.explicit_moves_to_go ? 1 + static_cast<int>(random() % 40) : 30;
        c.overhead_ms = static_cast<int>(random() % 200);
        const double ratio = i % 7 ? 0.2 + (random() % 280) / 100.0 : -1.0;
        const TimeBudget b = plan_time(i % 2 ? start : ending, c, ratio);
        const int usable = std::max(1, c.remaining_ms - c.overhead_ms);
        check(b.soft_ms >= 1 && b.soft_ms <= b.hard_ms && b.hard_ms <= std::max(1, usable * 85 / 100 + 1), "time limits");
    }
    Clock c;
    c.remaining_ms = c.rival_remaining_ms = 60000;
    c.increment_ms = c.rival_increment_ms = 600;
    c.overhead_ms = 100;
    const int even = plan_time(start, c, -1).soft_ms;
    check(even == 2128, "60 + 0.6 at the start: " + std::to_string(even) + " ms");   // (59900 - 1800) / 38 + 600, rounded down
    c.rival_remaining_ms = 30000;
    check(plan_time(start, c, -1).soft_ms > even, "more time when ahead on the clock");
    c.rival_remaining_ms = 120000;
    check(plan_time(start, c, -1).soft_ms == even, "not less when behind");
    c.rival_remaining_ms = 60000;
    check(plan_time(start, c, 1.5).soft_ms < even && plan_time(start, c, 0.9).soft_ms > even, "spend feedback");
    check(update_spend_ratio(-1, 1.15) == 1.15 && update_spend_ratio(1.0, 2.0) > 1.0, "spend ratio");
}

// ----- The endgame tables, checked against the engine's own move generator -----
elton::egtb::Result probe(const elton::egtb::Tablebase& t, const Position& p) {
    static constexpr PieceType order[6] = {KING, QUEEN, ROOK, BISHOP, KNIGHT, PAWN};
    std::uint64_t bb[2][6];
    for (int c = 0; c < 2; ++c)
        for (int k = 0; k < 6; ++k) bb[c][k] = p.pieces(static_cast<Color>(c), order[k]);
    return t.probe(bb, static_cast<elton::egtb::Color>(p.side_to_move()));
}
void test_tables() {
    elton::egtb::Tablebase t;
    std::mt19937 random(11);
    struct Material { const char *name, *pieces; int longest; };   // longest win in moves, from the literature
    for (const auto& material : {Material{"KQvK", "KkQ", 10}, Material{"KRvK", "KkR", 16}, Material{"KPvK", "KkP", 28},
                                 Material{"KBNvK", "KkBN", 33}}) {
        check(t.generate(material.name), material.name);
        int longest = 0;
        for (int tries = 0; tries < 400000; ++tries) {
            char board[64] = {};
            bool ok = true;
            const bool black = tries % 2;
            for (const char* q = material.pieces; *q; ++q) {
                const int s = static_cast<int>(random() % 64);
                ok = ok && !board[s] && !(*q == 'P' && (s < 8 || s > 55));
                board[s] = black ? static_cast<char>(*q ^ 32) : *q;
            }
            if (!ok) continue;
            std::string fen;
            for (int r = 7; r >= 0; --r) {
                for (int f = 0; f < 8; ++f) {
                    const char piece = board[r * 8 + f];
                    if (piece) fen += piece;
                    else if (!fen.empty() && fen.back() >= '1' && fen.back() <= '7') ++fen.back();
                    else fen += '1';
                }
                if (r) fen += '/';
            }
            Position p;
            if (!p.set_fen(fen + (random() % 2 ? " w - - 0 1" : " b - - 0 1"))) continue;
            if (p.in_check(p.side_to_move() == WHITE ? BLACK : WHITE)) continue;
            const auto here = probe(t, p);
            check(here.found, "no value for " + p.fen());
            // The value must follow from the values after every legal move.
            MoveBuffer moves;
            p.legal_moves(moves);
            int best = -1000;   // win in n: 500 - n, draw 0, loss in n: n - 500
            for (int i = 0; i < moves.count; ++i) {
                Undo undo;
                p.make_move(moves.moves[i], undo);
                const auto next = probe(t, p);
                if (p.checking_pieces() || next.found) {
                    const int value = !next.found || next.wdl == 0 ? 0 : next.wdl < 0 ? 500 - (next.dtm + 1) : next.dtm + 1 - 500;
                    best = std::max(best, value);
                }
                p.unmake_move(moves.moves[i], undo);
            }
            if (!moves.count) best = p.checking_pieces() ? -500 : 0;
            const int value = here.wdl == 0 ? 0 : here.wdl > 0 ? 500 - here.dtm : here.dtm - 500;
            check(value == best, std::string("table value of ") + p.fen());
            if (here.wdl > 0) longest = std::max(longest, (here.dtm + 1) / 2);
        }
        check(longest <= material.longest && longest >= material.longest - 2,
              std::string(material.name) + ": longest win found " + std::to_string(longest));
    }
}

// ----- The search -----
void test_search() {
    nnue::load_embedded();
    elton_endgame_warmup();
    elton_endgame_wait_ready();
    Search s(16);
    struct Mate { const char *fen, *best; int plies; };
    for (const auto& t : {Mate{"6k1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 1", "d1d8", 1},
                          Mate{"6k1/pp3ppp/8/8/8/8/5PPP/1R2R1K1 w - - 0 1", "e1e8", 1},
                          Mate{"r1bqkb1r/pppp1ppp/2n2n2/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR w KQkq - 4 4", "h5f7", 1}}) {
        const auto r = search(s, position(t.fen), 8);
        check(r.best.uci() == t.best && r.score_cp == 30000 - t.plies, std::string("mate in ") + t.fen + ": " + r.best.uci() + " " +
              std::to_string(r.score_cp));
    }
    check(!search(s, position("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1"), 4).has_move, "stalemate has no move");
    check(search(s, position("8/8/8/8/8/5k2/5p2/5K2 w - - 0 1"), 6).has_move == false, "another stalemate");
    // Endgame knowledge.
    check(search(s, position("8/8/8/4k3/8/8/3BN3/4K3 w - - 0 1"), 8).score_cp > 19000, "bishop and knight win");
    check(std::abs(search(s, position("7k/8/8/7P/8/8/2B5/K7 w - - 0 1"), 12).score_cp) <= 30, "the wrong bishop draws");
    check(std::abs(search(s, position("8/8/8/3k4/8/4b3/8/R3K3 w - - 0 1"), 12).score_cp) < 100, "rook against bishop is no win");
    // The fifty-move rule: the same winning position, but the counter leaves no time.
    check(search(s, position("8/8/8/4k3/8/8/3BN3/4K3 w - - 90 80"), 8).score_cp == 0, "no time left to mate");
    // The same search twice gives the same nodes, and the learned errors stay sound.
    Search a(16), b(16);
    const auto ra = search(a, position(FENS[1]), 10), rb = search(b, position(FENS[1]), 10);
    check(ra.nodes == rb.nodes && ra.best == rb.best, "the search is repeatable");
    for (const int error : a.learned_error_cp()) check(error >= 8 && error <= 1000, "learned error");
    // Limits.
    const std::atomic<bool> never{false};
    SearchLimits limits;
    limits.nodes = 5000;
    check(a.run(position(FENS[1]), limits, never, [](const SearchInfo&) {}).nodes <= 5000 + 1024, "node limit");
    limits = SearchLimits{};
    limits.time_ms = 100;
    const auto started = std::chrono::steady_clock::now();
    check(a.run(position(FENS[1]), limits, never, [](const SearchInfo&) {}).has_move, "a move within the time");
    check(std::chrono::steady_clock::now() - started < std::chrono::milliseconds(1000), "time limit");
    // Which thread's result is played.
    SearchResult main_result, deeper;
    main_result.has_move = deeper.has_move = true;
    main_result.completed_depth = 10;
    deeper.completed_depth = 11;
    check(&choose_smp_result(main_result, {}) == &main_result, "no helpers");
    const std::vector<SearchResult> helpers{deeper};
    check(&choose_smp_result(main_result, helpers) == &helpers[0], "a deeper helper");
    main_result.score_cp = 29990;
    check(&choose_smp_result(main_result, helpers) == &main_result, "a proven mate stays");
}

struct Group { const char* name; void (*run)(); };
constexpr Group GROUPS[] = {{"board", test_board}, {"draws", test_draws}, {"see", test_see}, {"network", test_network},
                            {"hash", test_hash}, {"time", test_time}, {"tables", test_tables}, {"search", test_search}};
} // namespace

int main(int argc, char** argv) {
    bool any = false;
    for (const Group& g : GROUPS) {
        if (argc > 1 && std::strcmp(argv[1], g.name) != 0) continue;
        any = true;
        const int before = failures;
        g.run();
        std::printf("%s: %s\n", g.name, failures == before ? "ok" : "FAILED");
    }
    if (!any) std::printf("no such test\n");
    return any && failures == 0 ? 0 : 1;
}
