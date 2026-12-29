// 單組 VCF 專用 J8 同型表。
//
// Four ways per 64 bytes plus a compact bucket state. Legacy ABI values
// 18..23 retain mask indexing.
// - Zobrist hash 先經 SplitMix64 finalizer。
// - 先以分桶世代確認本輪是否寫入，再核對兩組完整 64-bit Zobrist 值。
// - 四路全滿時以全域循環方式覆蓋近期表項。
// - 所有 ply bucket 共用同一張表，因此 ply 不屬於命中 key。
// - generation 讓各次搜尋重用固定儲存區，不必反覆配置或清空整張表。
//
// 本檔在 vcf-bitboard-search-v2.cpp 中，僅於包含單組核心時以巨集替換
// std::unordered_set；多組 V3 仍使用自己的 ExactPositionTransTableV3。
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_set>
#include <vector>

namespace std {

template<class Key, class Hash>
class VcfSingleFourWayTransTableV5 {
private:
    static constexpr size_t WAY_COUNT = 4;
    static constexpr int DEFAULT_EXPONENT = 20;
    static constexpr int MIN_EXPONENT = 18;
    static constexpr int MAX_EXPONENT = 23;

    // A bucket is one cache line. Its generation and 0..4 used ways live in
    // a compact side array so stale buckets can be rejected with one load.
    struct alignas(64) Bucket {
        uint64_t tag[WAY_COUNT]{};
        uint64_t secondHash[WAY_COUNT]{};
    };
    static_assert(sizeof(Bucket) == 64);
    static constexpr uint32_t GENERATION_MAX = (1u << 5) - 1;
    static constexpr uint8_t USED_MASK = (1u << 3) - 1;
    struct SearchTelemetry {
        uint32_t probes = 0;
        uint32_t hits = 0;
        uint32_t writes = 0;
        uint32_t replacements = 0;
    };

    struct Storage {
        SearchTelemetry telemetry{};
        vector<Bucket> slots;
        vector<uint8_t> states;
        int exponent = DEFAULT_EXPONENT;
        size_t buckets = (size_t(1) << DEFAULT_EXPONENT) / WAY_COUNT;
        size_t index(uint64_t mixed) const {
            if (exponent <= MAX_EXPONENT) return mixed & (buckets - 1);
            return (uint64_t(uint32_t(mixed)) * buckets) >> 32;
        }
        uint32_t generation = 0;
        uint64_t replacementCounter = 0;

        void beginSearch()
        {
            // Allocate lazily: non-search Wasm instances and scan Workers need not
            // reserve a 2^23-entry table at initialization.
            if (slots.empty()) {
                slots.resize(buckets);
                states.assign(buckets, 0);
            }
            telemetry = {};
            replacementCounter = 0;
            if (++generation > GENERATION_MAX) {
                for (auto &state : states)
                    state = 0;
                generation = 1;
            }
        }
    };

    struct Session {};

#ifdef VCF_SMP
    inline static thread_local Storage storage{};
#else
    inline static Storage storage{};
#endif
    inline static weak_ptr<Session> currentSession{};

    shared_ptr<Session> session;

    static uint64_t mixHash(uint64_t value)
    {
        value ^= value >> 30;
        value *= 0xbf58476d1ce4e5b9ULL;
        value ^= value >> 27;
        value *= 0x94d049bb133111ebULL;
        value ^= value >> 31;
        return value;
    }

    static bool keyMatch(const Bucket &b, size_t way, const Key &key)
    {
        return b.tag[way] == key.hash && b.secondHash[way] == key.secondHash;
    }
    static uint8_t currentState()
    {
        return uint8_t(uint32_t(storage.generation) << 3);
    }
    static void writeSlot(Bucket &b, size_t way, const Key &key)
    {
        b.tag[way] = key.hash;
        b.secondHash[way] = key.secondHash;
        storage.telemetry.writes++;
    }

  public:
    using const_iterator = const uint64_t *;
    static SearchTelemetry readTelemetry() { return storage.telemetry; }
    static void clearTelemetry() { storage.telemetry = {}; }
    static int configuredExponent() { return storage.exponent; }

    static bool configureExponent(int exponent)
    {
        const bool mib = exponent == 64 || exponent == 256 || exponent == 512 || exponent == 1024;
        if ((!mib && (exponent < MIN_EXPONENT || exponent > MAX_EXPONENT)) || !currentSession.expired())
            return false;
        if (storage.exponent == exponent)
            return true;
        // Discard the previous size without retaining a second large buffer.
        vector<Bucket>().swap(storage.slots);
        vector<uint8_t>().swap(storage.states);
        storage.exponent = exponent;
        storage.buckets = mib ? size_t(exponent) * 1048576 / (sizeof(Bucket) + sizeof(uint8_t))
                              : (size_t(1) << exponent) / WAY_COUNT;
        return true;
    }

    VcfSingleFourWayTransTableV5()
    {
        // LegacyTransTable 仍保留依 ply 建立容器的外形。第一個容器開始新搜尋，
        // 後續 ply 容器鎖定同一個 session，因此共用 generation 與第二雜湊表。
        session = currentSession.lock();
        if (!session) {
            session = make_shared<Session>();
            currentSession = session;
            storage.beginSearch();
        }
    }

    void max_load_factor(float) {}
    void reserve(size_t) {}
    bool empty() const { return false; }
    const_iterator end() const { return nullptr; }

    size_t slotFor(const Key &key) const
    {
        return storage.index(mixHash(key.hash));
    }
    const_iterator findAt(const Key &key, size_t i) const
    {
        storage.telemetry.probes++;
        const uint8_t state = storage.states[i];
        if ((state >> 3) != storage.generation)
            return nullptr;
        auto &b = storage.slots[i];
        const size_t used = state & USED_MASK;
        for (size_t w = 0; w < used; w++)
            if (keyMatch(b, w, key)) {
                storage.telemetry.hits++;
                return &b.secondHash[w];
            }
        return nullptr;
    }
    const_iterator find(const Key &key) const
    {
        return findAt(key, slotFor(key));
    }
    void insertAt(const Key &key, size_t i)
    {
        auto &b = storage.slots[i];
        uint8_t state = storage.states[i];
        if ((state >> 3) != storage.generation) {
            state = currentState();
            storage.states[i] = state;
        }
        const size_t used = state & USED_MASK;
        for (size_t w = 0; w < used; w++) {
            if (keyMatch(b, w, key))
                return;
        }
        if (used < WAY_COUNT) {
            writeSlot(b, used, key);
            storage.states[i] = uint8_t(state + 1);
            return;
        }
        storage.telemetry.replacements++;
        writeSlot(b, storage.replacementCounter++ & (WAY_COUNT - 1), key);
    }
    void insert(const Key &key)
    {
        insertAt(key, slotFor(key));
    }
};
} // namespace std
