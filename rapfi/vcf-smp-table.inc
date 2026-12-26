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
// 1024 shards, each with up to twelve 56 KiB slabs and 16K chain heads.
// Reuse slabs across phases. At capacity, miss safely without evicting.
struct alignas(64) SmpShard {
  std::atomic_flag busy = ATOMIC_FLAG_INIT;
  uint32_t *head = nullptr;
  uint64_t *blocks[12]{};
  unsigned used = 0, capacity = 0;
  void reset() {
    used = 0;
    if (head) std::memset(head, 0, capacity * sizeof(uint32_t));
  }
  uint64_t *at(unsigned i) {
    return blocks[(i-1) >> 10] + ((i-1) & 1023) * (keyWords+1);
  }
  bool claim(const Board &b) {
    const uint32_t tag = uint32_t(b.hash >> 10);
    while (busy.test_and_set(std::memory_order_acquire)) {}
    struct Unlock {
      std::atomic_flag &flag;
      ~Unlock() { flag.clear(std::memory_order_release); }
    } unlock{busy};
    if (used == capacity) {
      unsigned size = capacity ? capacity * 2 : initialHeads;
      auto next = static_cast<uint32_t *>(std::calloc(size, sizeof(uint32_t)));
      if (next) {
        for (unsigned i = 1; i <= used; ++i) {
          auto e = at(i);
          auto &h = next[(e[0] >> 32) & (size-1)];
          e[0] = (e[0] & 0xffffffff00000000ULL) | h;
          h = i;
        }
        std::free(head);
        head = next;
        capacity = size;
      } else if (!head) return false;
    }
    auto &h = head[tag & (capacity-1)];
    for (unsigned i = h; i;) {
      auto e = at(i);
      if (e[0] >> 32 == tag && !std::memcmp(e+1, b.tri.data(), 8*keyWords))
        return true;
      i = uint32_t(e[0]);
    }
    if (used >= 12*1024 || used >= capacity) return false;
    auto &block = blocks[used >> 10];
    if (!block) {
      block = static_cast<uint64_t *>(std::malloc(7*1024*sizeof(uint64_t)));
      if (!block) return false;
    }
    auto e = at(++used);
    e[0] = (uint64_t(tag) << 32) | h;
    std::memcpy(e+1, b.tri.data(), 8*keyWords);
    h = used;
    return false;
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
