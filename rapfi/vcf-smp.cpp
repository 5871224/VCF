#ifdef __wasm_simd128__
#include <wasm_simd128.h>
#endif
#include <atomic>
#include <memory>
#include <pthread.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#define VCF_SMP 1
thread_local int smpLane;
thread_local unsigned credit;
std::atomic<unsigned> winner, available;
bool smpTouch(unsigned n) {
  if (credit) {
    --credit;
    return true;
  }
  if (winner.load() != 8)
    return false;
  unsigned left = available.load();
  while (left) {
    unsigned block = left > 512 ? 512 : left;
    if (available.compare_exchange_weak(left, left - block)) {
      credit = block - 1;
      return true;
    }
  }
  return false;
}
// Encode only cells empty in this search's initial position.
struct TritLocation { uint64_t power; unsigned word; };
static TritLocation trits[225];
static unsigned keyWords, initialHeads;
#include "vcf-bitboard-search-v2.cpp"
extern "C" void prepareSmpPatterns();
namespace {
uint8_t cells[225], routes[8][225];
SearchStats stats[8];
int attack, ruleId, phaseId, simplifyFlag, depthLimit, threads;
unsigned budget;
std::atomic<int> epochs[8]{}, pending;
unsigned result[5];
void runLane(int id) {
  smpLane = id;
  credit = 0;
  uint16_t length = 0;
  auto &st = stats[id];
  st = {};
  if (phaseId < 3)
    vcfBbFindDistanceV1(cells, attack, ruleId, simplifyFlag, phaseId,
                        depthLimit, budget, routes[id], &length, 224, &st);
  else
    vcfBbFindModeV3(cells, attack, ruleId, 0, simplifyFlag, 0, 1, depthLimit,
                    budget, routes[id], &length, 224, &st);
  if (length) {
    routes[id][224] = length;
    unsigned expected = 8;
    winner.compare_exchange_strong(expected, id);
  }
}
void *worker(void *arg) {
  int id = (int)(intptr_t)arg, e = 0;
  for (;;) {
    while (epochs[id] == e)
      __builtin_wasm_memory_atomic_wait32((int *)&epochs[id], e, -1);
    e = epochs[id];
    runLane(id);
    if (!--pending)
      __builtin_wasm_memory_atomic_notify((int *)&pending, 1);
  }
}
} // namespace
#define API(name) extern "C" __attribute__((export_name(#name))) int name
API(initPool)(int n, int exponent) {
  if (threads || n < 1 || n > 8 || exponent < 18 || exponent > 23)
    return 0;
  prepareSmpPatterns();
  threads = n;
  initialHeads = 1u << (exponent - 10);
  pthread_attr_t a;
  pthread_attr_init(&a);
  pthread_attr_setstacksize(&a, 4194304);
  for (int i = 1; i < n; i++) {
    pthread_t t;
    if (pthread_create(&t, &a, worker, (void *)(intptr_t)i))
      return 0;
  }
  pthread_attr_destroy(&a);
  return (int)cells;
}
API(solve)
(int color, int rule, int phase, int simplify, int depth, unsigned maxNodes) {
  if (!threads || color < 1 || color > 2 || rule < 0 || rule > 2 || phase < 0 ||
      phase > 3 || depth < 1 || depth > 224 || !maxNodes)
    return 0;
  for (auto c : cells)
    if (c > 2)
      return 0;
  unsigned empty = 0;
  uint64_t power = 1;
  for (unsigned i = 0; i < 225; ++i) {
    trits[i] = {};
    if (cells[i]) continue;
    if (empty % 40 == 0) power = 1;
    trits[i] = {power, empty / 40};
    power *= 3;
    ++empty;
  }
  keyWords = (empty + 39) / 40;
  for (auto &shard : shards) shard.reset();
  attack = color;
  ruleId = rule;
  phaseId = phase;
  simplifyFlag = simplify;
  depthLimit = depth;
  available = budget = maxNodes;
  winner = 8;
  pending = threads - 1;
  for (int i = 1; i < threads; i++) {
    ++epochs[i];
    __builtin_wasm_memory_atomic_notify((int *)&epochs[i], 1);
  }
  runLane(0);
  while (int n = pending)
    __builtin_wasm_memory_atomic_wait32((int *)&pending, n, -1);
  unsigned id = winner;
  result[0] = result[1] = result[2] = 0;
  for (int i = 0; i < threads; i++) {
    result[0] += stats[i].nodes;
    result[1] = std::max(result[1], unsigned(stats[i].maxPly));
    if (id == 8 && stats[i].aborted)
      result[2] = 1;
  }
  result[3] = id == 8 ? 0 : (unsigned)routes[id];
  result[4] = id == 8 ? 0 : routes[id][224];
  return (int)result;
}
