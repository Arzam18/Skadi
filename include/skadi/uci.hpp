#pragma once

#include "skadi/chess.hpp"
#include "skadi/search.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace skadi {

// The UCI front end. The search runs in a worker thread, so that "stop" and "isready" are answered at once.
// Options: Move Overhead, Hash, Threads, MultiPV, Ponder, Clear Hash.
class UciInterface {
public:
    UciInterface();
    ~UciInterface();
    void loop();

private:
    Position position_;
    bool position_valid_ = true;   // false after a rejected "position" command; "go" then answers "bestmove 0000"
    Search search_;
    std::shared_ptr<TranspositionTable> shared_hash_;   // used when there is more than one thread
    // Belou Threads: the helper searches are kept between moves, with everything they have learned. Touched only while no
    // worker runs.
    std::vector<std::unique_ptr<Search>> helpers_;
    std::thread worker_;
    std::atomic<bool> stop_requested_{false};
    SearchControl control_;
    std::mutex output_mutex_;

    int move_overhead_ms_ = 100;
    int hash_mb_ = 128;
    int threads_ = 1;
    int multipv_ = 1;
    // Elton Spend Feedback: running mean of (time used / target time) over the clock searches of this game, < 0 = none yet.
    // Written by the worker after a search, read by "go" when the worker has ended.
    double spend_ratio_ = -1.0;

    void write(const std::string& line);
    void write_info(const SearchInfo& info, std::uint64_t nodes);
    void stop_search();
    void apply_hash_size();
    void new_game();
    void handle_position(const std::string& line);
    void handle_setoption(const std::string& line);
    void handle_go(const std::string& line);
    void handle_perft(int depth);
    void run_bench(int depth);
    SearchLimits parse_limits(const std::string& line, bool& infinite, bool& ponder) const;
    void learn_spending(const Position& position, const SearchLimits& limits, const SearchResult& result, double used_ms);
    void think(const Position& position, const SearchLimits& limits, bool infinite, bool ponder);
};

} // namespace skadi
