// 單組 VCF 專用精確同型表。
//
// 單組 VCF 可在搜尋前選擇 2^18～2^23 筆表項，預設 2^20。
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

namespace std {

template<class Key, class Hash>
class VcfSingleFourWayTransTableV5 {
private:
    static constexpr size_t WAY_COUNT = 4;
    static constexpr int DEFAULT_EXPONENT = 20;
    static constexpr int MIN_EXPONENT = 18;
    static constexpr int MAX_EXPONENT = 23;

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

        void beginSearch()
        {
            // Allocate lazily: non-search Wasm instances and scan Workers need not
            // reserve a 2^23-entry table at initialization.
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
