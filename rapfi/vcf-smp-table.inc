// Included only in the parallel reactor. Each shard serializes lookup and insertion.
const PairWeights &smpOrder(const PairWeights &base) {
  static constexpr PairWeights d({0, 1, 3, 9, 0}), e({0, 1, 5, 25, 0}),
      f({1, 2, 4, 8, 0}), g({0, 1, 8, 64, 0}), h({0, 1, 6, 36, 0});
  switch (smpLane) {
  case 0: return base;
  case 1: return orderG;
  case 2: return orderC;
  case 3: return d;
  case 4: return e;
  case 5: return f;
  case 6: return g;
  case 7: return h;
  default: return base;
  }
}
// J8: four packed 11-bit tags + 7-bit search generations + 14-bit record IDs.
// Stale generations are reused without clearing the table until generation wraps.
struct alignas(64) SmpShard {
  static constexpr unsigned bits = 14, mask = (1u << bits) - 1;
  static constexpr unsigned generationBits = 7, generationShift = bits;
  static constexpr unsigned generationMask = ((1u << generationBits) - 1) << generationShift;
  static constexpr unsigned generationMax = (1u << generationBits) - 1;
  static constexpr unsigned tagShift = bits + generationBits;
  static constexpr unsigned tagBits = 32 - tagShift;
  static constexpr unsigned tagMask = (1u << tagBits) - 1;
  static constexpr unsigned limit = 12 * 1024;
  static_assert(limit <= mask);
  struct Group { uint32_t slot[4]; };
  static_assert(sizeof(Group) == 16);
  std::atomic_flag busy = ATOMIC_FLAG_INIT;
  Group *table = nullptr;
  J8Key *blocks[12]{};
  unsigned used = 0, cap = 0, generation = 0;
  void reset() {
    used = 0;
    if (++generation > generationMax) {
      if (table) std::memset(table, 0, cap * sizeof(Group));
      generation = 1;
    }
  }
  J8Key *at(unsigned id) {
    --id;
    return blocks[id >> 10] + (id & 1023);
  }
  bool grow() {
    const unsigned size = cap ? cap * 2 : 1024;
    auto dst = static_cast<Group *>(std::calloc(size, sizeof(Group)));
    if (!dst) return false;
    for (unsigned i = 0; i < cap; ++i) {
      for (auto entry : table[i].slot) {
        if (!entry || (entry & generationMask) != (generation << generationShift))
          continue;
        const J8Key *key = at(entry & mask);
        unsigned k = uint32_t(key->hash >> 12) & (size - 1), lane = 0;
        while (dst[k].slot[lane]) {
          if (++lane == 4) {
            lane = 0;
            k = (k + 1) & (size - 1);
          }
        }
        dst[k].slot[lane] = entry;
      }
    }
    std::free(table);
    table = dst;
    cap = size;
    return true;
  }
  bool claim(const J8Key &key) {
    const uint32_t tag = uint32_t(key.hash >> (12 + 18 - tagBits)) & tagMask;
    const uint32_t packed = (tag << tagShift) | (generation << generationShift);
    const uint32_t generationPrefix = generation << generationShift;
    while (busy.test_and_set(std::memory_order_acquire)) {}
    struct Unlock {
      std::atomic_flag &flag;
      ~Unlock() { flag.clear(std::memory_order_release); }
    } unlock{busy};
    // Keep at least one empty slot even if growing the index fails.
    if (used < limit && used >= cap * 3 && !grow() && !cap) return false;
    unsigned k = uint32_t(key.hash >> 12) & (cap - 1);
    for (;; k = (k + 1) & (cap - 1)) {
      auto &g = table[k];
#ifdef __wasm_simd128__
      const auto v = wasm_v128_load(g.slot);
      auto tags = wasm_v128_and(v, wasm_i32x4_splat(~mask));
      unsigned hits = wasm_i32x4_bitmask(wasm_i32x4_eq(tags, wasm_i32x4_splat(packed)));
      auto generations = wasm_v128_and(v, wasm_i32x4_splat(generationMask));
      unsigned current = wasm_i32x4_bitmask(
          wasm_i32x4_eq(generations, wasm_i32x4_splat(generationPrefix)));
      unsigned empty = (~current) & 0xfu;
#else
      unsigned hits = 0, empty = 0;
      for (unsigned j = 0; j < 4; ++j) {
        hits |= unsigned((g.slot[j] & ~mask) == packed) << j;
        empty |= unsigned((g.slot[j] & generationMask) != generationPrefix) << j;
      }
#endif
      for (; hits; hits &= hits - 1) {
        const unsigned id = g.slot[__builtin_ctz(hits)] & mask;
        if (id && at(id)->hash == key.hash && at(id)->secondHash == key.secondHash)
          return true;
      }
      if (!empty) continue;
      if (used >= limit || used >= cap * 3) return false;
      auto &block = blocks[used >> 10];
      if (!block) {
        block = static_cast<J8Key *>(std::malloc(1024 * sizeof(J8Key)));
        if (!block) return false;
      }
      g.slot[__builtin_ctz(empty)] = packed | (++used);
      *at(used) = key;
      return false;
    }
  }
};
SmpShard shards[4096];

class LegacyTransTable {
public:
  explicit LegacyTransTable(int) {}
  bool has(const J8Key &key, size_t *probe = nullptr) const {
    if (probe) *probe = 0;
    const unsigned shard = uint32_t(key.hash) & (shardCount - 1);
    return shards[shard].claim(key);
  }
  bool has(const Position &p, int ply, size_t *probe = nullptr) const {
    if (probe) *probe = 0;
    return ply && has({p.board.hash, p.board.secondHash}, probe);
  }
  void store(const Position &, int, size_t = 0) {}
};
