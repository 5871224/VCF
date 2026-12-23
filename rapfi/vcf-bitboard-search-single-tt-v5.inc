// 單組 VCF 專用精確同型表。
//
// 單組 VCF 可在搜尋前選擇 2^18～2^22 筆表項，預設 2^20。
// - bucket 數為表項數 / 4，仍採 4-way 與位元遮罩定址。
// - Zobrist hash 先經 SplitMix64 finalizer。
// - 以原始 Hash 為 tag，命中後仍完整比較黑、白 bitboard。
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

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
// Browser workers own separate Wasm heaps. Share only four-way exact entries.
// A busy bucket is a miss, never a reason to wait or prune.
EM_JS(int, vcfLazyTableAccess, (int index, const void *key, int write), {
    var table = Module["lazyTable"];
    var base = index * 78;
    if (Atomics.compareExchange(table, base, 0, 1)) return 0;
    try {
        var gen = Module["lazyGeneration"];
        var src = key >>> 2;
        var free = 0;
        for (var w = 0; w < 4; ++w) {
            var pos = base + 2 + 19*w;
            if (table[pos] !== gen) {
                if (!free) free = pos;
                continue;
            }
            if (table[pos+17] !== HEAP32[src+16] || table[pos+18] !== HEAP32[src+17]) continue;
            var j = 0;
            while (j < 16 && table[pos+1+j] === HEAP32[src+j]) ++j;
            if (j === 16) return 1;
        }
        if (!write) return 0;
        var target = free || base + 2 + 19*(table[base+1]++ & 3);
        for (var k = 0; k < 18; ++k) table[target+1+k] = HEAP32[src+k];
        table[target] = gen;
        return free ? 2 : 3;
    } finally {
        Atomics.store(table, base, 0);
    }
});
#endif

namespace std {

template<class Key, class Hash>
class VcfSingleFourWayTransTableV5 {
private:
    static constexpr size_t WAY_COUNT = 4;
    static constexpr int DEFAULT_EXPONENT = 20;
    static constexpr int MIN_EXPONENT = 18;
    static constexpr int MAX_EXPONENT = 22;

    // Separate 48-byte four-way metadata from the exact 64-byte positions.
    struct Bucket {
        uint64_t tag[WAY_COUNT]{};
        uint32_t generation[WAY_COUNT]{};
    };
    struct Bits {
        decltype(Key::black) black, white;
    };
    static_assert(sizeof(Bucket) == 48 && sizeof(Bits) == 64);
    struct SearchTelemetry {
        uint32_t probes = 0;
        uint32_t hits = 0;
        uint32_t writes = 0;
        uint32_t replacements = 0;
    };

    struct Storage {
        SearchTelemetry telemetry{};
        vector<Bucket> slots;
        vector<Bits> bits;
        int exponent = DEFAULT_EXPONENT;
        size_t bucketMask = ((size_t(1) << DEFAULT_EXPONENT) / WAY_COUNT) - 1;
        uint32_t generation = 0;
        uint64_t replacementCounter = 0;

#ifdef __EMSCRIPTEN__
        bool shared = false;
#endif
        void beginSearch()
        {
#ifdef __EMSCRIPTEN__
            shared = EM_ASM_INT({ return Module["lazyTable"] ? 1 : 0; });
            if (shared) { telemetry = {}; return; }
#endif
            // Allocate lazily: non-search Wasm instances and scan Workers need not
            // reserve a 2^22-entry table at initialization.
            if (slots.empty()) {
                slots.resize(bucketMask + 1);
                bits.resize(size_t(1) << exponent);
            }
            telemetry = {};
            generation++;
            replacementCounter = 0;
            if (generation == 0) {
                for (auto &b : slots)
                    b = Bucket{};
                generation = 1;
            }
        }
    };

    struct Session {};

    inline static Storage storage{};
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

    static bool exactMatch(const Bucket &b, size_t i, size_t way, const Key &key)
    {
        if (b.generation[way] != storage.generation || b.tag[way] != key.hash)
            return false;
        const auto &v = storage.bits[i * WAY_COUNT + way];
        return v.black == key.black && v.white == key.white;
    }
    static void writeSlot(Bucket &b, size_t i, size_t way, const Key &key)
    {
        b.generation[way] = storage.generation;
        b.tag[way] = key.hash;
        storage.bits[i * WAY_COUNT + way] = {key.black, key.white};
        storage.telemetry.writes++;
    }

  public:
    using const_iterator = const Bits *;
    static SearchTelemetry readTelemetry() { return storage.telemetry; }
    static void clearTelemetry() { storage.telemetry = {}; }
    static int configuredExponent() { return storage.exponent; }

    static bool configureExponent(int exponent)
    {
        if (exponent < MIN_EXPONENT || exponent > MAX_EXPONENT || !currentSession.expired())
            return false;
        if (storage.exponent == exponent)
            return true;
        // Discard the previous size without retaining a second large buffer.
        vector<Bucket>().swap(storage.slots);
        vector<Bits>().swap(storage.bits);
        storage.exponent = exponent;
        storage.bucketMask = ((size_t(1) << exponent) / WAY_COUNT) - 1;
        return true;
    }

    VcfSingleFourWayTransTableV5()
    {
        // LegacyTransTable 仍保留依 ply 建立容器的外形。第一個容器開始新搜尋，
        // 後續 ply 容器鎖定同一個 session，因此共用 generation 與完整盤面表。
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

    const_iterator find(const Key &key) const
    {
        size_t i = mixHash(key.hash) & storage.bucketMask;
#ifdef __EMSCRIPTEN__
        if (storage.shared) {
            static_assert(sizeof(Key)==72 && offsetof(Key,hash)==64);
            static const Bits hit{};
            storage.telemetry.probes++;
            if (!vcfLazyTableAccess(int(i), &key, 0)) return nullptr;
            storage.telemetry.hits++;
            return &hit;
        }
#endif
        auto &b = storage.slots[i];
        storage.telemetry.probes++;
        for (size_t w = 0; w < WAY_COUNT; w++)
            if (exactMatch(b, i, w, key)) {
                storage.telemetry.hits++;
                return &storage.bits[i * WAY_COUNT + w];
            }
        return nullptr;
    }
    void insert(const Key &key)
    {
        size_t i = mixHash(key.hash) & storage.bucketMask;
#ifdef __EMSCRIPTEN__
        if (storage.shared) {
            const int status = vcfLazyTableAccess(int(i), &key, 1);
            storage.telemetry.writes += status >= 2;
            storage.telemetry.replacements += status == 3;
            return;
        }
#endif
        auto &b = storage.slots[i];
        for (size_t w = 0; w < WAY_COUNT; w++) {
            if (exactMatch(b, i, w, key))
                return;
            if (b.generation[w] != storage.generation) {
                writeSlot(b, i, w, key);
                return;
            }
        }
        storage.telemetry.replacements++;
        writeSlot(b, i, storage.replacementCounter++ & (WAY_COUNT - 1), key);
    }
};
} // namespace std
