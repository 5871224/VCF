// Included only in the parallel reactor. Never wait on a contested bucket.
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
struct SmpBucket {
  std::atomic_flag lock = ATOMIC_FLAG_INIT;
  unsigned replace = 0, generation[4]{};
  CompactPosition entries[4]{};
};
std::unique_ptr<SmpBucket[]> buckets;
unsigned mask, stamp;
class LegacyTransTable {
  bool access(const Position &pos, bool put) const {
    auto &b = pos.board;
    auto &bucket = buckets[(b.hash ^ (b.hash >> 32)) & mask];
    if (bucket.lock.test_and_set(std::memory_order_acquire))
      return false;
    unsigned w = 0;
    bool hit = false;
    for (; w < 4 && bucket.generation[w] == stamp; ++w) {
      auto &entry = bucket.entries[w];
      if (entry.hash == b.hash && entry.black == b.black &&
          entry.white == b.white) {
        hit = true;
        break;
      }
    }
    if (put && !hit) {
      if (w == 4)
        w = bucket.replace++ & 3;
      bucket.generation[w] = stamp;
      bucket.entries[w] = {b.black, b.white, b.hash};
    }
    bucket.lock.clear(std::memory_order_release);
    return hit;
  }

public:
  explicit LegacyTransTable(int) {}
  bool has(const Position &p, int ply) const { return ply && access(p, false); }
  void store(const Position &p, int ply) {
    if (ply)
      access(p, true);
  }
};
