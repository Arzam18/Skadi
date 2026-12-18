#pragma once

#include "skadi/chess.hpp"

#include <atomic>
#include <optional>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace skadi {

enum class Bound : std::uint8_t { NONE, EXACT, LOWER, UPPER };

struct HashEntry {
    std::uint64_t key = 0;
    Move move{};
    std::int32_t score = 0;
    std::int16_t depth = -1;
    Bound bound = Bound::NONE;
    std::uint8_t generation = 0;
    std::int16_t eval = 0;  // static evaluation
    bool pv = false;       // the node has been on a principal variation
};

// The hash table: buckets of four entries, shared by all threads without locks. Every entry is three 64-bit words, {key ^ data ^
// extra, data, extra}. If two threads write the same entry at once the words do not fit together, the key test fails, and the
// entry counts as a miss. probe returns a copy. resize and clear may only be called while no search runs.
class TranspositionTable {
public:
    explicit TranspositionTable(int megabytes = 16) { resize(megabytes); }
    void resize(int megabytes);
    void clear();
    void next_generation() { generation_.fetch_add(1, std::memory_order_relaxed); }
    std::optional<HashEntry> probe(std::uint64_t key) const;
    void store(std::uint64_t key, int depth, int score, Bound bound, Move best, int eval = 0, bool pv = false);
    void prefetch(std::uint64_t key) const;
    std::size_t capacity() const { return buckets_.size() * WAYS; }
    int hashfull() const;   // per mille

private:
    static constexpr std::size_t WAYS = 4;
    static constexpr int DION_FADE_HALF = 2;   // searches until an entry has lost half its worth
    struct Slot {
        std::uint64_t check = 0;   // key ^ data ^ extra
        std::uint64_t data = 0;
        std::uint64_t extra = 0;
    };
    struct Bucket { Slot slot[WAYS]; };
    int megabytes_ = 0;
    std::vector<Bucket> buckets_;
    std::size_t mask_ = 0;
    std::atomic<std::size_t> used_{0};
    std::atomic<std::uint8_t> generation_{0};
    static HashEntry decode(const Slot& slot);
    static void encode(Slot& slot, const HashEntry& entry);
};

} // namespace skadi
