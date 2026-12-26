// Included only in the parallel reactor. Each shard serializes lookup and insertion.
const PairWeights &smpOrder(const PairWeights &base) {
  static constexpr PairWeights d({0, 1, 3, 9, 0}), e({0, 1, 5, 25, 0}),
      f({1, 2, 4, 8, 0}), g({0, 1, 8, 64, 0});
  switch (smpLane) {
  case 1:
    return orderG;
  case 2:
    return orderC;
  case 3:
    return orderB;
  case 4:
    return d;
  case 5:
    return e;
  case 6:
    return f;
  case 7:
    return g;
  default:
    return base;
  }
}
// I2: four packed 18-bit tags + 14-bit one-based record IDs per group.
// Never delete individual slots. A zero slot terminates a probe chain.
struct alignas(64) SmpShard {
  static constexpr unsigned bits = 14, mask = (1u << bits) - 1;
  static constexpr unsigned limit = 12 * 1024;
  static_assert(limit <= mask);
  struct Group { uint32_t slot[4]; };
  static_assert(sizeof(Group) == 16);
  std::atomic_flag busy = ATOMIC_FLAG_INIT;
  Group *table = nullptr;
  uint64_t *blocks[12]{};
  unsigned used = 0, cap = 0;
  void reset() {
    used = 0;
    if (table) std::memset(table, 0, cap * sizeof(Group));
  }
  uint64_t *at(unsigned id) {
    --id;
    return blocks[id >> 10] + (id & 1023) * keyWords;
  }
  bool grow() {
    const unsigned size = cap ? cap * 2 : initialHeads / 4;
    auto dst = static_cast<Group *>(std::calloc(size, sizeof(Group)));
    if (!dst) return false;
    for (unsigned i = 0; i < cap; ++i) {
      for (auto entry : table[i].slot) {
        if (!entry) break;
        unsigned k = (entry >> bits) & (size - 1), lane = 0;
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
  bool claim(const Board &b) {
    const uint32_t packed = uint32_t(b.hash >> 12) << bits;
    while (busy.test_and_set(std::memory_order_acquire)) {}
    struct Unlock {
      std::atomic_flag &flag;
      ~Unlock() { flag.clear(std::memory_order_release); }
    } unlock{busy};
    // Keep at least one empty slot even if growing the index fails.
    if (used < limit && used >= cap * 3 && !grow() && !cap) return false;
    unsigned k = (packed >> bits) & (cap - 1);
    for (;; k = (k + 1) & (cap - 1)) {
      auto &g = table[k];
#ifdef __wasm_simd128__
      const auto v = wasm_v128_load(g.slot);
      auto tags = wasm_v128_and(v, wasm_i32x4_splat(~mask));
      unsigned hits = wasm_i32x4_bitmask(wasm_i32x4_eq(tags, wasm_i32x4_splat(packed)));
      unsigned empty = wasm_i32x4_bitmask(wasm_i32x4_eq(v, wasm_i32x4_splat(0)));
#else
      unsigned hits = 0, empty = 0;
      for (unsigned j = 0; j < 4; ++j) {
        hits |= unsigned((g.slot[j] & ~mask) == packed) << j;
        empty |= unsigned(g.slot[j] == 0) << j;
      }
#endif
      for (; hits; hits &= hits - 1) {
        const unsigned id = g.slot[__builtin_ctz(hits)] & mask;
        if (id && !std::memcmp(at(id), b.tri.data(), sizeof(uint64_t) * keyWords))
          return true;
      }
      if (!empty) continue;
      if (used >= limit || used >= cap * 3) return false;
      auto &block = blocks[used >> 10];
      if (!block) {
        block = static_cast<uint64_t *>(std::malloc(7 * 1024 * sizeof(uint64_t)));
        if (!block) return false;
      }
      g.slot[__builtin_ctz(empty)] = packed | (++used);
      std::memcpy(at(used), b.tri.data(), sizeof(uint64_t) * keyWords);
      return false;
    }
  }
};
SmpShard shards[1024];

class LegacyTransTable {
public:
  explicit LegacyTransTable(int) {}
  bool has(const Position &p, int ply) const {
    return ply && shards[p.board.hash & 1023].claim(p.board);
  }
  void store(const Position &, int) {}
};
