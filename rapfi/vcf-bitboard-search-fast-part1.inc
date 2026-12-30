#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <limits>
#include <unordered_set>
#include <utility>
#include <vector>
#include "vcf-forbidden-api.h"

#if defined(_MSC_VER)
#include <intrin.h>
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define VCF_LEGACY_SEARCH_KEEPALIVE EMSCRIPTEN_KEEPALIVE
static double legacyPausedMs = 0;
static double legacyNowMs() { return emscripten_get_now() - legacyPausedMs; }
extern "C" int vcfBbGetSingleSearchDiagnostics(uint32_t *out, int capacity);
#else
#define VCF_LEGACY_SEARCH_KEEPALIVE
static double legacyNowMs()
{
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double, std::milli>(clock::now().time_since_epoch()).count();
}
#endif

namespace {

constexpr int BOARD_SIZE = 15;
constexpr int BOARD_CELLS = 225;
constexpr int BIT_WORDS = 4;
constexpr int WINDOW_COUNT = 572;
constexpr int WINDOW_BIT_WORDS = (WINDOW_COUNT + 63) / 64;
constexpr int MAX_WINDOWS_PER_POINT = 20;
constexpr int MAX_ROUTE_PLY = 224;
constexpr int FREESTYLE = 0;
constexpr int STANDARD = 1;
constexpr int RENJU = 2;
constexpr int EMPTY = 0;
constexpr int BLACK = 1;
constexpr int WHITE = 2;
constexpr int MODE_SINGLE = 0;
constexpr int MODE_MULTI = 1;
constexpr int MODE_SHORTEST = 2;
constexpr int CENTER = 7 * BOARD_SIZE + 7;
constexpr uint8_t A_FIVE = 13;
constexpr uint8_t F5 = 13;
constexpr uint8_t NIL = 255;
constexpr int DX[4] = {1, 0, 1, 1};
constexpr int DY[4] = {0, 1, 1, -1};

enum WindowCategory : uint8_t {
    BLACK3 = 0,
    BLACK4 = 1,
    WHITE3 = 2,
    WHITE4 = 3,
    ACTIVE_CATEGORY_COUNT = 4,
    NO_CATEGORY = 255,
};

#pragma pack(push, 1)
struct PatternExportResult {
    uint8_t directions[4];
    uint8_t pattern4;
    uint8_t forbidden;
    uint8_t forbiddenType;
    uint8_t actualOverlineMask;
    uint8_t sameLineDoubleFourMask;
    uint8_t realThreeDirections;
    uint8_t reserved[6];
};

struct SearchStats {
    uint32_t nodes;
    uint32_t elapsedMicros;
    uint16_t routeCount;
    uint16_t candidateCount;
    uint16_t maxPly;
    uint8_t aborted;
    uint8_t reserved;
};
#pragma pack(pop)

static_assert(sizeof(PatternExportResult) == 16, "pattern ABI mismatch");
static_assert(sizeof(SearchStats) == 16, "stats ABI mismatch");

extern "C" int vcfAnalyzePoint(const uint8_t *board,
                                int idx,
                                int side,
                                int rule,
                                int method,
                                PatternExportResult *out);
extern "C" int vcfPatternSelfTest();

inline int ctz64(uint64_t value)
{
#if defined(_MSC_VER)
    unsigned long bit = 0;
    _BitScanForward64(&bit, value);
    return int(bit);
#else
    return __builtin_ctzll(value);
#endif
}

inline int msb64(uint64_t value)
{
#if defined(_MSC_VER)
    unsigned long bit = 0;
    _BitScanReverse64(&bit, value);
    return int(bit);
#else
    return 63 - __builtin_clzll(value);
#endif
}

uint64_t splitmix64(uint64_t &state)
{
    uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

struct ZobristData {
    std::array<std::array<uint64_t, BOARD_CELLS>, 3> stones {};

    explicit ZobristData(uint64_t seed)
    {
        for (int side = 0; side < 3; side++)
            for (int idx = 0; idx < BOARD_CELLS; idx++)
                stones[side][idx] = splitmix64(seed);
    }
};

const ZobristData ZOBRIST(0x5643462d4f4c4431ULL);
const ZobristData ZOBRIST_SECOND(1876321987ULL);

struct Board {
    std::array<uint8_t, BOARD_CELLS> cells {};
    std::array<uint64_t, BIT_WORDS> black {};
    std::array<uint64_t, BIT_WORDS> white {};
    uint64_t hash = 0, secondHash = 0;

    void clear()
    {
        cells.fill(EMPTY);
        black.fill(0);
        white.fill(0);
        hash = secondHash = 0;
    }

    void load(const uint8_t *source)
    {
        clear();
        if (!source)
            return;
        for (int idx = 0; idx < BOARD_CELLS; idx++) {
            const int side = source[idx];
            if (side == BLACK || side == WHITE)
                play(idx, side);
        }
    }

    bool empty(int idx) const
    {
        return idx >= 0 && idx < BOARD_CELLS && cells[idx] == EMPTY;
    }

    void play(int idx, int side)
    {
        cells[idx] = uint8_t(side);
        const uint64_t bit = uint64_t(1) << (idx & 63);
        if (side == BLACK)
            black[idx >> 6] |= bit;
        else
            white[idx >> 6] |= bit;
        hash ^= ZOBRIST.stones[side][idx];
        secondHash ^= ZOBRIST_SECOND.stones[side][idx];
    }

    void undo(int idx)
    {
        const int side = cells[idx];
        if (side != BLACK && side != WHITE)
            return;
        const uint64_t bit = uint64_t(1) << (idx & 63);
        if (side == BLACK)
            black[idx >> 6] &= ~bit;
        else
            white[idx >> 6] &= ~bit;
        hash ^= ZOBRIST.stones[side][idx];
        secondHash ^= ZOBRIST_SECOND.stones[side][idx];
        cells[idx] = EMPTY;
    }

    void undoPair(int a, int b, int side)
    {
        const int other = 3 - side;
        cells[a] = cells[b] = EMPTY;
        auto &own = side == BLACK ? black : white;
        auto &opponent = side == BLACK ? white : black;
        own[a >> 6] &= ~(uint64_t(1) << (a & 63));
        opponent[b >> 6] &= ~(uint64_t(1) << (b & 63));
        hash ^= ZOBRIST.stones[side][a] ^ ZOBRIST.stones[other][b];
        secondHash ^= ZOBRIST_SECOND.stones[side][a] ^ ZOBRIST_SECOND.stones[other][b];
    }
};

struct Window {
    std::array<uint8_t, 5> points {};
    uint8_t before = NIL;
    uint8_t after = NIL;
    uint8_t direction = 0;
};

struct WindowTable {
    std::array<Window, WINDOW_COUNT> windows {};
    std::array<std::array<uint16_t, MAX_WINDOWS_PER_POINT>, BOARD_CELLS> byPoint {};
    std::array<uint8_t, BOARD_CELLS> byPointCount {};
    std::array<std::array<uint16_t,4>,BOARD_CELLS> centered {};
    int count = 0;

    WindowTable()
    {
        for(auto& ids:centered) ids.fill(WINDOW_COUNT);
        for (int direction = 0; direction < 4; direction++) {
            for (int y = 0; y < BOARD_SIZE; y++) {
                for (int x = 0; x < BOARD_SIZE; x++) {
                    const int endX = x + DX[direction] * 4;
                    const int endY = y + DY[direction] * 4;
                    if (endX < 0 || endX >= BOARD_SIZE || endY < 0 || endY >= BOARD_SIZE)
                        continue;
                    Window &window = windows[count];
                    window.direction = uint8_t(direction);
                    for (int i = 0; i < 5; i++) {
                        const int idx = (y + DY[direction] * i) * BOARD_SIZE + x + DX[direction] * i;
                        window.points[i] = uint8_t(idx);
                    }
                    centered[window.points[2]][direction] = uint16_t(count);
                    const int bx = x - DX[direction];
                    const int by = y - DY[direction];
                    const int ax = endX + DX[direction];
                    const int ay = endY + DY[direction];
                    if (bx >= 0 && bx < BOARD_SIZE && by >= 0 && by < BOARD_SIZE)
                        window.before = uint8_t(by * BOARD_SIZE + bx);
                    if (ax >= 0 && ax < BOARD_SIZE && ay >= 0 && ay < BOARD_SIZE)
                        window.after = uint8_t(ay * BOARD_SIZE + ax);
                    for (uint8_t idx : window.points) {
                        const int slot = byPointCount[idx]++;
                        if (slot < MAX_WINDOWS_PER_POINT)
                            byPoint[idx][slot] = uint16_t(count);
                    }
                    count++;
                }
            }
        }
    }
};

const WindowTable WINDOW_TABLE;

bool checksOverline(int side, int rule)
{
    return rule == STANDARD || (rule == RENJU && side == BLACK);
}

bool exactWindowAllowed(const Board &board, const Window &window, int side, int rule)
{
    if (!checksOverline(side, rule))
        return true;
    return (window.before == NIL || board.cells[window.before] != side)
        && (window.after == NIL || board.cells[window.after] != side);
}

constexpr uint8_t classifyWindow(uint8_t blackCount, uint8_t whiteCount)
{
    if (whiteCount == 0) {
        if (blackCount == 3) return BLACK3;
        if (blackCount == 4) return BLACK4;
    }
    else if (blackCount == 0) {
        if (whiteCount == 3) return WHITE3;
        if (whiteCount == 4) return WHITE4;
    }
    return NO_CATEGORY;
}

// Single VCF maintains only attacker three/four and defender four.
// Full-mode classification remains unchanged; packed counts are always retained.
struct WindowPolicy {
    std::array<uint8_t,64> category {};
    std::array<std::array<uint32_t,64>,4> transitions {};
};
constexpr WindowPolicy makeWindowPolicy(int attacker)
{
    WindowPolicy p {};
    for(unsigned w=0;w<8;++w) for(unsigned b=0;b<8;++b) {
        uint8_t c=classifyWindow(uint8_t(b),uint8_t(w));
        if(attacker!=EMPTY) {
            if(c==BLACK5||c==WHITE5)c=NO_CATEGORY;
            if(c==(attacker==BLACK?WHITE3:BLACK3))c=NO_CATEGORY;
        }
        p.category[b|(w<<3)]=c;
    }
    constexpr int delta[4]={1,-1,8,-8};
    for(int op=0;op<4;++op) for(int state=0;state<64;++state) {
        const int b=state&7,w=state>>3;
        const bool play=(op&1)==0,black=op<2;
        if(b+w>5||(play&&b+w==5)||(!play&&(black?b:w)==0))continue;
        const int next=state+delta[op];
        const uint8_t from=p.category[state],to=p.category[next];
        p.transitions[op][state]=uint32_t(next|(uint32_t(to)<<8)|(uint32_t(from)<<16)|(uint32_t(from!=to)<<24));
    }
    return p;
}
constexpr auto FULL_WINDOW_POLICY=makeWindowPolicy(EMPTY);
constexpr auto SINGLE_BLACK_POLICY=makeWindowPolicy(BLACK);
constexpr auto SINGLE_WHITE_POLICY=makeWindowPolicy(WHITE);


// Every one-defense four gives two distinct points in the same five-cell window.
// Partition the affected windows once. Shared windows never become active after the pair.
struct PairPlan {
    uint16_t ids[2 * MAX_WINDOWS_PER_POINT]{};
    uint8_t attackEnd = 0, defenseEnd = 0, total = 0;
};
struct PairTable {
    uint16_t index[BOARD_CELLS][BOARD_CELLS]{};
    std::vector<PairPlan> plans;
    PairTable()
    {
        // 0 is reserved for unrelated points.
        plans.emplace_back();
        for (const auto &window : WINDOW_TABLE.windows)
            for (int a : window.points)
                for (int b : window.points) {
                    if (a == b || index[a][b])
                        continue;
                    const auto &u = WINDOW_TABLE.byPoint[a];
                    const auto &v = WINDOW_TABLE.byPoint[b];
                    const int m = WINDOW_TABLE.byPointCount[a], n = WINDOW_TABLE.byPointCount[b];
                    auto has = [](const auto &ar, int len, int id) {
                        return std::find(ar.begin(), ar.begin() + len, id) != ar.begin() + len;
                    };
                    index[a][b] = uint16_t(plans.size());
                    PairPlan &plan = plans.emplace_back();
                    for (int i = 0; i < m; i++)
                        if (!has(v, n, u[i]))
                            plan.ids[plan.total++] = u[i];
                    plan.attackEnd = plan.total;
                    for (int i = 0; i < n; i++)
                        if (!has(u, m, v[i]))
                            plan.ids[plan.total++] = v[i];
                    plan.defenseEnd = plan.total;
                    for (int i = 0; i < m; i++)
                        if (has(v, n, u[i]))
                            plan.ids[plan.total++] = u[i];
                }
    }
};
const PairTable pairTable;

struct Position {
    Board board;
    const WindowPolicy *policy=&FULL_WINDOW_POLICY;
    // Each window has at most five stones. Three bits per color suffice.
    std::array<uint8_t, WINDOW_COUNT> packedCount {};
    std::array<uint8_t, WINDOW_COUNT> category {};
    std::array<std::array<uint64_t, WINDOW_BIT_WORDS>, ACTIVE_CATEGORY_COUNT> active {};

    void clearActive()
    {
        packedCount.fill(0);
        category.fill(NO_CATEGORY);
        for (auto &bits : active)
            bits.fill(0);
    }

    void setCategory(int id, uint8_t next)
    {
        const int word = id >> 6;
        const uint64_t bit = uint64_t(1) << (id & 63);
        const uint8_t previous = category[id];
        if (previous == next)
            return;
        if (previous < ACTIVE_CATEGORY_COUNT)
            active[previous][word] &= ~bit;
        category[id] = next;
        if (next < ACTIVE_CATEGORY_COUNT)
            active[next][word] |= bit;
    }

    void refresh(int id)
    {
        setCategory(id, policy->category[packedCount[id]]);
    }

    void applyTransition(int id, const std::array<uint32_t,64> &transitions)
    {
        const uint32_t entry=transitions[packedCount[id]];
        packedCount[id]=uint8_t(entry);
        if (!(entry>>24)) return;
        const uint8_t next=uint8_t(entry>>8), previous=uint8_t(entry>>16);
        const int word=id>>6;
        const uint64_t bit=uint64_t(1)<<(id&63);
        if (previous<ACTIVE_CATEGORY_COUNT) active[previous][word]&=~bit;
        if (next<ACTIVE_CATEGORY_COUNT) active[next][word]|=bit;
        category[id]=next;
    }

    void load(const uint8_t *source, int singleAttacker=EMPTY)
    {
        policy=singleAttacker==BLACK?&SINGLE_BLACK_POLICY:singleAttacker==WHITE?&SINGLE_WHITE_POLICY:&FULL_WINDOW_POLICY;
        board.clear();
        clearActive();
        if (!source)
            return;
        for (int idx = 0; idx < BOARD_CELLS; idx++) {
            const uint8_t side = source[idx];
            if (side != BLACK && side != WHITE)
                continue;
            board.play(idx, side);
            const uint8_t delta = side == BLACK ? 1 : 8;
            const int n = WINDOW_TABLE.byPointCount[idx];
            for (int i = 0; i < n; i++)
                packedCount[WINDOW_TABLE.byPoint[idx][i]] += delta;
        }
        for (int id = 0; id < WINDOW_TABLE.count; id++)
            refresh(id);
    }
