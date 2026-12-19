#include "skadi/transposition.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstring>

#if defined(__GNUC__) || defined(__clang__)
#define SKADI_PREFETCH(address) __builtin_prefetch(address)
#elif defined(_MSC_VER)
#include <xmmintrin.h>
#define SKADI_PREFETCH(address) _mm_prefetch(reinterpret_cast<const char*>(address), _MM_HINT_T0)
#else
#define SKADI_PREFETCH(address) ((void)(address))
#endif

namespace skadi {
namespace {
std::uint64_t load(const std::uint64_t& word) {
#if defined(__clang__) || defined(__GNUC__)
    // Use compiler atomics on Clang/GCC. Some Android NDK libc++ versions
    // do not expose std::atomic_ref even when compiling as C++20.
    return __atomic_load_n(&word, __ATOMIC_RELAXED);
#else
    return std::atomic_ref<std::uint64_t>(const_cast<std::uint64_t&>(word)).load(std::memory_order_relaxed);
#endif
}
void save(std::uint64_t& word, std::uint64_t value) {
#if defined(__clang__) || defined(__GNUC__)
    __atomic_store_n(&word, value, __ATOMIC_RELAXED);
#else
    std::atomic_ref<std::uint64_t>(word).store(value, std::memory_order_relaxed);
#endif
}
} // namespace

// data: from(6) to(6) promotion(3) flags(3) score(16) depth+1(8) bound(2) generation(8) pv(1)
// extra: eval(16)
HashEntry TranspositionTable::decode(const Slot& slot) {
    const std::uint64_t data = load(slot.data);
    const std::uint64_t extra = load(slot.extra);
    HashEntry e;
    e.key = load(slot.check) ^ data ^ extra;
    e.move.from = static_cast<std::uint8_t>(data & 63);
    e.move.to = static_cast<std::uint8_t>((data >> 6) & 63);
    e.move.promotion = static_cast<std::uint8_t>((data >> 12) & 7);
    e.move.flags = static_cast<std::uint8_t>((data >> 15) & 7);
    e.score = static_cast<std::int16_t>(static_cast<std::uint16_t>((data >> 18) & 0xFFFF));
    e.depth = static_cast<std::int16_t>(static_cast<int>((data >> 34) & 0xFF) - 1);
    e.bound = static_cast<Bound>((data >> 42) & 3);
    e.generation = static_cast<std::uint8_t>((data >> 44) & 0xFF);
    e.pv = ((data >> 52) & 1) != 0;
    e.eval = static_cast<std::int16_t>(static_cast<std::uint16_t>(extra & 0xFFFF));
    return e;
}

void TranspositionTable::encode(Slot& slot, const HashEntry& e) {
    const std::uint64_t depth = static_cast<std::uint64_t>(std::clamp<int>(e.depth + 1, 0, 255));
    const std::uint64_t score = static_cast<std::uint16_t>(
        static_cast<std::int16_t>(std::clamp<std::int32_t>(e.score, -32767, 32767)));
    const std::uint64_t data =
        static_cast<std::uint64_t>(e.move.from & 63) |
        (static_cast<std::uint64_t>(e.move.to & 63) << 6) |
        (static_cast<std::uint64_t>(e.move.promotion & 7) << 12) |
        (static_cast<std::uint64_t>(e.move.flags & 7) << 15) |
        (score << 18) | (depth << 34) |
        (static_cast<std::uint64_t>(e.bound) << 42) |
        (static_cast<std::uint64_t>(e.generation) << 44) |
        (static_cast<std::uint64_t>(e.pv ? 1 : 0) << 52);
    const std::uint64_t extra = static_cast<std::uint16_t>(e.eval);
    save(slot.data, data);
    save(slot.extra, extra);
    save(slot.check, e.key ^ data ^ extra);
}

void TranspositionTable::resize(int mb) {
    megabytes_ = std::clamp(mb, 0, 65536);
    if (megabytes_ == 0) {
        buckets_.clear();
        buckets_.shrink_to_fit();
        mask_ = 0; used_.store(0, std::memory_order_relaxed);
        return;
    }
    const std::size_t wanted = (static_cast<std::size_t>(megabytes_) * 1024 * 1024) / sizeof(Bucket);
    const std::size_t count = std::bit_floor(std::max(std::size_t{1}, wanted));
    buckets_.assign(count, Bucket{});
    mask_ = count - 1;
    used_.store(0, std::memory_order_relaxed);
    generation_.store(0, std::memory_order_relaxed);
}

void TranspositionTable::clear() {
    if (!buckets_.empty())
        std::memset(static_cast<void*>(buckets_.data()), 0, buckets_.size() * sizeof(Bucket));
    used_.store(0, std::memory_order_relaxed);
    generation_.store(0, std::memory_order_relaxed);
}

void TranspositionTable::prefetch(std::uint64_t key) const {
    if (buckets_.empty()) return;
    // A bucket is 96 bytes and covers two cache lines.
    const auto* c = reinterpret_cast<const char*>(&buckets_[static_cast<std::size_t>(key) & mask_]);
    SKADI_PREFETCH(c);
    SKADI_PREFETCH(c + sizeof(Bucket) - 1);
}

std::optional<HashEntry> TranspositionTable::probe(std::uint64_t key) const {
    if (buckets_.empty()) return std::nullopt;
    const auto& bucket = buckets_[static_cast<std::size_t>(key) & mask_];
    for (const auto& slot : bucket.slot) {
        if ((load(slot.check) ^ load(slot.data) ^ load(slot.extra)) != key) continue;
        const HashEntry entry = decode(slot);
        if (entry.bound != Bound::NONE && entry.key == key) return entry;
    }
    return std::nullopt;
}

void TranspositionTable::store(std::uint64_t key, int depth, int score, Bound bound,
                               Move best, int eval, bool pv) {
    if (buckets_.empty()) return;
    auto& bucket = buckets_[static_cast<std::size_t>(key) & mask_];
    const auto generation = generation_.load(std::memory_order_relaxed);
    HashEntry entries[WAYS];
    for (std::size_t i = 0; i < WAYS; ++i) entries[i] = decode(bucket.slot[i]);
    int dest = -1;
    for (std::size_t i = 0; i < WAYS; ++i) {
        HashEntry& entry = entries[i];
        if (entry.bound != Bound::NONE && entry.key == key) {
            // A deeper entry is kept, but takes over the new move.
            entry.generation = generation;
            if (entry.depth > depth && bound != Bound::EXACT) {
                if (best != Move{}) entry.move = best;
                entry.pv = entry.pv || pv;
                encode(bucket.slot[i], entry);
                return;
            }
            if (best == Move{}) best = entry.move;
            dest = static_cast<int>(i);
            break;
        }
    }
    if (dest < 0) {
        for (std::size_t i = 0; i < WAYS; ++i) {
            if (entries[i].bound == Bound::NONE) {
                dest = static_cast<int>(i);
                used_.fetch_add(1, std::memory_order_relaxed);
                break;
            }
        }
    }
    if (dest < 0) {
        // Dion Fade: what an entry is worth fades on a Hill curve with the number of searches since it was last stored: full
        // worth in the current search, half after DION_FADE_HALF searches. The least worthy entry is replaced.
        auto worth = [generation](const HashEntry& entry) {
            constexpr int half_sq = DION_FADE_HALF * DION_FADE_HALF;
            const int age = static_cast<std::uint8_t>(generation - entry.generation);
            const int fresh_worth = entry.depth + 2 + (entry.bound == Bound::EXACT ? 3 : 0);  // always > 0
            return fresh_worth * 65536 / (half_sq + age * age);
        };
        dest = static_cast<int>(std::min_element(std::begin(entries), std::end(entries),
                                   [&](const HashEntry& a, const HashEntry& b) {
                                       return worth(a) < worth(b);
                                   }) - std::begin(entries));
    }
    HashEntry fresh;
    fresh.key = key;
    fresh.move = best;
    fresh.score = score;
    fresh.depth = static_cast<std::int16_t>(std::clamp(depth, -1, 254));
    fresh.bound = bound;
    fresh.generation = generation;
    fresh.eval = static_cast<std::int16_t>(std::clamp(eval, -32767, 32767));
    fresh.pv = pv;
    encode(bucket.slot[dest], fresh);
}

int TranspositionTable::hashfull() const {
    if (capacity() == 0) return 0;
    return static_cast<int>(std::min<std::size_t>(
        1000, 1000ULL * used_.load(std::memory_order_relaxed) / capacity()));
}

} // namespace skadi
