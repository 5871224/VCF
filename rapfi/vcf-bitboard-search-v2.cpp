// VCF 搜尋以舊版 Evaluator 的 findVCF 流程為主；
// 熱路徑另外維護 572 個五格視窗的增量狀態：
// 每手只更新最多 20 個相關視窗，搜尋時只列舉有效的三／四／五子視窗。
// 單組搜尋使用 64/256/512/1024 MiB可選的四路組相連 J8 同型表；多組 V3 使用自己的精確同型表，
// 再依模式選擇嚴格完全同盤剪枝或高速勝型子集剪枝。
//
// 分檔僅為方便維護；inc 依序組成同一個翻譯單元。
#include <type_traits>
#include "vcf-bitboard-search-single-tt-v5.inc"
#define unordered_set VcfSingleFourWayTransTableV5
#include "vcf-bitboard-search-fast-part1.inc"
#include "vcf-bitboard-search-fast-part2.inc"
#include "vcf-bitboard-search-fast-part3.inc"
#undef unordered_set

// 保留舊 V3 實作供對照，但正式匯出由 multi-v3 接管。
#define vcfBbFindModeV3 vcfBbFindModeV3Legacy
#define vcfBbScanPointsModeV3 vcfBbScanPointsModeV3Legacy
#define vcfBbSearchV2SelfTest vcfBbSearchV2SelfTestLegacy
#include "vcf-bitboard-search-fast-part4.inc"
#undef vcfBbFindModeV3
#undef vcfBbScanPointsModeV3
#undef vcfBbSearchV2SelfTest

// 選用的距離限制快速探索；原有 runAtDepth / SearchRunner 不改動。
#include "vcf-bitboard-search-distance-v1.inc"

namespace {
// Failed probes fall through to runMode on the incremental scan position.
uint16_t probeAddPoint(Position &position, const uint8_t *board, int attacker, int rule, bool simplify,
                       int maxDepth, uint32_t maxNodes, SearchContext &total)
{
    std::array<uint8_t, MAX_ROUTE_PLY> moves;
    uint16_t length = 0;
    SearchStats stats {};
    for (int phase = 0; phase < 3; ++phase) {
        const int found = runDistanceProbe(position, false, board, attacker, rule, simplify, phase, maxDepth,
                                              maxNodes, moves.data(), &length, MAX_ROUTE_PLY, &stats);
        total.nodes = uint32_t(std::min<uint64_t>(UINT32_MAX, uint64_t(total.nodes) + stats.nodes));
        total.maxPlySeen = std::max(total.maxPlySeen, int(stats.maxPly));
        if (found > 0) {
            total.aborted |= stats.aborted != 0;
            return length;
        }
    }
    return 0;
}
} // namespace

// 共用完整候選流程驗證四方向加權與原盤不變。雙方向連接應優先於單方向連接；
// 同方向重疊視窗只能取最佳一段，不能多次累加。
static int candidateDirectionScoreSelfTest()
{
    std::array<uint8_t, BOARD_CELLS> board {};
    const int row = 7 * BOARD_SIZE;
    for (int col : {6, 7, 8})
        board[row + col] = BLACK;
    board[6 * BOARD_SIZE + 9] = BLACK;
    board[8 * BOARD_SIZE + 9] = BLACK;

    Position position;
    position.load(board.data());
    const auto before = position.board.cells;
    const uint64_t originalHash = position.board.hash;
    const uint8_t left = candidateDirectionStoneScore(position, row + 5, BLACK, FREESTYLE);
    const uint8_t right = candidateDirectionStoneScore(position, row + 9, BLACK, FREESTYLE);
    if (left != 3 || right != 5)
        return 1;
    if (position.board.cells != before || position.board.hash != originalHash)
        return 2;

    CandidateBuildScratch scratch;
    CandidateList candidates;
    scanCandidates(position, BLACK, FREESTYLE, NIL, CENTER, scratch, candidates);
    if (position.board.cells != before || position.board.hash != originalHash)
        return 3;
    int leftIndex = -1;
    int rightIndex = -1;
    for (int i = 0; i < candidates.count; ++i) {
        if (candidates.items[i].idx == row + 5) leftIndex = i;
        if (candidates.items[i].idx == row + 9) rightIndex = i;
    }
    if (leftIndex < 0 || rightIndex < 0 || rightIndex >= leftIndex)
        return 4;
    // Single search counts all 20 windows at the center. An adjacent
    // stone contributes to four overlapping windows or blocks all four.
    board.fill(EMPTY);
    position.load(board.data(), BLACK);
    if (singleOrderScore(position, CENTER, BLACK, CENTER + 2 * BOARD_SIZE + 3) != 31
        || singleOrderScore(position, 0, WHITE, BOARD_CELLS - 1) != 3)
        return 8;
    // Compare the incremental score to a full recount, including shared windows.
    for (int side : {BLACK, WHITE}) {
        auto cells = board;
        for (int offset : {-2, -1, 2}) cells[CENTER + offset] = side;
        cells[CENTER + BOARD_SIZE] = 3 - side;
        Position test;
        test.load(cells.data(), side);
        const SingleCandidate move{CENTER, CENTER + 1, 0};
        for (const auto *weights : {&orderG, &orderC, &orderB}) {
            auto total = [&] {
                int sum = 0;
                for (auto count : test.packedCount)
                    sum += weights->loss[side == WHITE][count];
                return sum;
            };
            const int expected = total() + pairOrderDelta(test, move, side, *weights);
            test.play(move.idx, side);
            test.play(move.defense, 3 - side);
            if (total() != expected) return 9;
            test.undo(move.defense);
            test.undo(move.idx);
        }
    }
    if (windowScore(position, CENTER, BLACK) != 20)
        return 5;
    board[CENTER + 1] = BLACK;
    position.load(board.data(), BLACK);
    if (windowScore(position, CENTER, BLACK) != 24 ||
        windowScore(position, CENTER, WHITE) != 16)
        return 6;
    board[CENTER - 1] = WHITE;
    position.load(board.data(), WHITE);
    if (windowScore(position, CENTER, BLACK) != 17 ||
        windowScore(position, CENTER, WHITE) != 17)
        return 7;
    return 0;
}

static int singleFourWayTransTableV5SelfTest()
{
    using TestTable = std::VcfSingleFourWayTransTableV5<J8Key, CompactPositionHasher>;
    if (TestTable::configureExponent(17) || TestTable::configureExponent(24))
        return 4;
    if (!TestTable::configureExponent(22) || TestTable::configuredExponent() != 22)
        return 5;
    if (!TestTable::configureExponent(23) || TestTable::configuredExponent() != 23)
        return 8;
    if (!TestTable::configureExponent(64) || TestTable::configuredExponent() != 64)
        return 10;
    if (!TestTable::configureExponent(18) || TestTable::configuredExponent() != 18)
        return 6;
    if (!TestTable::configureExponent(20) || TestTable::configuredExponent() != 20)
        return 7;

    const J8Key base {0x123456789abcdef0ULL, 0x53279acb13579bdfULL};
    J8Key sameHashDifferentBoard = base;
    sameHashDifferentBoard.secondHash ^= 1ULL << 9;

    {
        // 不同 Legacy ply bucket 必須共用同一張 J8 表。
        TestTable shallowBucket;
        TestTable deepBucket;
        shallowBucket.insert(base);
        if (deepBucket.find(base) == deepBucket.end())
            return 1;
        if (deepBucket.find(sameHashDifferentBoard) != deepBucket.end())
            return 2;
        deepBucket.insert(sameHashDifferentBoard);
        if (shallowBucket.find(sameHashDifferentBoard) == shallowBucket.end()
            || shallowBucket.find(base) == shallowBucket.end())
            return 9;
    }

    {
        // 新搜尋只切換 generation，不得命中上一輪資料。
        TestTable nextSearch;
        if (nextSearch.find(base) != nextSearch.end())
            return 3;
    }

    return 0;
}

// 新版多組搜尋使用獨立的直接對映精確表與時間限制 context；
// 不會改寫單組四路同型表、第一組立即返回或單組 DFS 熱路徑。
#include "vcf-bitboard-search-exact-tt-v3.inc"
#include "vcf-bitboard-search-time-limit-v4.inc"
#include "vcf-bitboard-search-shortest-one-v1.inc"
#define LegacyTransTable ExactPositionTransTableV3
#define SearchContext TimedSearchContextV4
#define writeStats writeStatsMultiV4
#define vcfBbFindModeV3 vcfBbFindModeV3MultiInternal
#define vcfBbScanPointsModeV3 vcfBbScanPointsModeV3MultiInternal
#define vcfBbSearchV2SelfTest vcfBbSearchV2SelfTestMultiV3
// 多組快速與嚴格模式共同套用可選的節點內活四支配剪枝；單組核心不受影響。
#define scanCandidates scanCandidatesWithOpenFourStopV4
#include "vcf-bitboard-search-multi-v3.inc"
#undef scanCandidates
#undef vcfBbSearchV2SelfTest
#undef vcfBbScanPointsModeV3
#undef vcfBbFindModeV3
#undef writeStats
#undef SearchContext
#undef LegacyTransTable

// 專供題目產生器使用：略過目標完成盤面，找到第一條較短／其他 VCF 即返回。
#include "vcf-bitboard-search-first-nontarget-v1.inc"

// ABI accepts MiB presets or legacy exponents 18..23 before search.
extern "C" VCF_LEGACY_SEARCH_KEEPALIVE int vcfBbSetSingleTTExponent(int exponent)
{
    using SingleTT = std::VcfSingleFourWayTransTableV5<J8Key, CompactPositionHasher>;
    return SingleTT::configureExponent(exponent) ? 1 : 0;
}

// Read-only ABI for latest single VCF call in this Worker.
// words: [version, countedNodes, probes, hits, writes, replacements,
//         rootCandidateCount, maxPly, depthNodes[113], rootNodes[225]].
extern "C" VCF_LEGACY_SEARCH_KEEPALIVE int vcfBbGetSingleSearchDiagnostics(uint32_t *out, int capacity)
{
    constexpr int HEADER_WORDS = 8;
    constexpr int WORDS = HEADER_WORDS + SINGLE_SEARCH_DEPTH_BUCKETS + BOARD_CELLS;
    if (!out || capacity < WORDS)
        return 0;
    const auto tt = std::VcfSingleFourWayTransTableV5<J8Key, CompactPositionHasher>::readTelemetry();
    uint32_t totalNodes = 0;
    for (uint32_t count : singleSearchDiagnostics.depthNodes)
        totalNodes += count;
    out[0] = 1;
    out[1] = totalNodes;
    out[2] = tt.probes;
    out[3] = tt.hits;
    out[4] = tt.writes;
    out[5] = tt.replacements;
    out[6] = singleSearchDiagnostics.rootCandidates;
    out[7] = singleSearchDiagnostics.maxPly;
    for (int i = 0; i < SINGLE_SEARCH_DEPTH_BUCKETS; i++)
        out[HEADER_WORDS + i] = singleSearchDiagnostics.depthNodes[i];
    for (int i = 0; i < BOARD_CELLS; i++)
        out[HEADER_WORDS + SINGLE_SEARCH_DEPTH_BUCKETS + i] = singleSearchDiagnostics.rootNodes[i];
    return WORDS;
}

extern "C" VCF_LEGACY_SEARCH_KEEPALIVE int vcfBbFindModeV3(const uint8_t *board,
                                                               int attacker,
                                                               int rule,
                                                               int mode,
                                                               int simplify,
                                                               int pruning,
                                                               int maxRoutes,
                                                               int maxDepth,
                                                               uint32_t encodedLimits,
                                                               uint8_t *outMoves,
                                                               uint16_t *outLengths,
                                                               int maxMovesPerRoute,
                                                               SearchStats *stats)
{
    const uint32_t maxNodes = configureMultiLimitsV4(encodedLimits);
    if (mode == MODE_FIRST_NON_TARGET_V1) {
        return findFirstNonTargetModeV1(
            board,
            attacker,
            rule,
            simplify != 0,
            pruning,
            maxRoutes,
            maxDepth,
            maxNodes,
            outMoves,
            outLengths,
            maxMovesPerRoute,
            stats
        );
    }
    return vcfBbFindModeV3MultiInternal(board, attacker, rule, mode, simplify, pruning,
                                        maxRoutes, maxDepth, maxNodes, outMoves, outLengths,
                                        maxMovesPerRoute, stats);
}

extern "C" VCF_LEGACY_SEARCH_KEEPALIVE int vcfBbScanPointsModeV3(const uint8_t *board,
                                                                     int attacker,
                                                                     int placeColor,
                                                                     int rule,
                                                                     int mode,
                                                                     int simplify,
                                                                     int pruning,
                                                                     const uint16_t *indices,
                                                                     int indexCount,
                                                                     int maxDepth,
                                                                     uint32_t encodedLimits,
                                                                     uint16_t *outIndices,
                                                                     uint16_t *outLabels,
                                                                     int maxResults,
                                                                     SearchStats *stats)
{
    const uint32_t maxNodes = configureMultiLimitsV4(encodedLimits);
    // In single scans only, pruning=2 requests three distance probes before full DFS.
    if (mode == MODE_SINGLE && pruning == 2)
        return scanPointsImpl(board, attacker, placeColor, rule, mode, simplify, indices,
                              indexCount, maxDepth, maxNodes, outIndices, outLabels,
                              maxResults, stats, true);
    return vcfBbScanPointsModeV3MultiInternal(board, attacker, placeColor, rule, mode,
                                               simplify, pruning, indices, indexCount,
                                               maxDepth, maxNodes, outIndices, outLabels,
                                               maxResults, stats);
}

static int pairTransitionSelfTest()
{
    std::array<uint8_t, BOARD_CELLS> cells{};
    for (int i = 0; i < BOARD_CELLS; i++)
        cells[i] = uint8_t((i * 31 + i / 7) % 3);
    auto same = [](const Position &a, const Position &b) {
        return a.board.cells == b.board.cells && a.board.black == b.board.black &&
               a.board.white == b.board.white && a.board.hash == b.board.hash &&
               a.board.secondHash == b.board.secondHash &&
               a.packedCount == b.packedCount && a.category == b.category && a.active == b.active;
    };
    for (const auto &window : WINDOW_TABLE.windows)
        for (int a : window.points)
            for (int b : window.points) {
                if (a == b)
                    continue;
                if (!pairTable.index[a][b])
                    return 1;
                for (int side : {BLACK, WHITE}) {
                    auto input = cells;
                    input[a] = input[b] = EMPTY;
                    Position before;
                    before.load(input.data(), side);
                    Position ref = before, actual = before;
                    ref.play(a, side);
                    ref.play(b, 3 - side);
                    actual.pairMove<true>(a, b, side);
                    if (!same(ref, actual))
                        return 2;
                    actual.pairMove<false>(a, b, side);
                    if (!same(before, actual))
                        return 3;
                }
            }
    return 0;
}

// Compare the single-search shortcut with the full-window reference.
static int singleForcedReplySelfTest()
{
    for (int side : {BLACK, WHITE}) {
        for (int rule : {FREESTYLE, STANDARD, RENJU}) {
            for (int direct = 0; direct <= 1; ++direct) {
                std::array<uint8_t, BOARD_CELLS> board {};
                const int center = 7 * BOARD_SIZE + 7;
                for (int i = 1; i <= 3; ++i) {
                    board[center - i] = side;
                    board[center + 1 - i * BOARD_SIZE] = 3 - side;
                }
                board[center - 4] = 3 - side;
                if (direct) board[center] = side;
                Position reference, single;
                reference.load(board.data());
                single.load(board.data(), side);
                SearchContext a {}, b {};
                int rootsA = 0, rootsB = 0;
                const auto expected = runAtDepth(reference, board.data(), side, rule,
                    1, false, 15, 10000, a, rootsA);
                const auto actual = runAtDepth(single, board.data(), side, rule,
                    1, false, 15, 10000, b, rootsB);
                if (expected != actual || a.nodes != b.nodes || rootsA != rootsB ||
                    a.aborted || b.aborted || !a.nodes) return 1;
                if (direct && (actual.size() != 1 || actual.front().size() != 1 ||
                               actual.front()[0] != center + 1)) return 2;
                if (!direct && !actual.empty()) return 3;
            }
        }
    }
    return 0;
}

static int addPointSingleSelfTest()
{
    for (int rule : {FREESTYLE, STANDARD, RENJU})
        for (int attacker : {BLACK, WHITE})
            for (int place : {BLACK, WHITE})
                for (int distance : {0, 2}) {
                    std::array<uint8_t, BOARD_CELLS> board {};
                    const uint16_t idx = 0;
                    for (int n : {0, 3}) {
                        for (int x = 0; x < n; ++x) board[CENTER - x] = attacker;
                        const auto before = board;
                        uint16_t out = 999, length = 0, expectedLength = 0;
                        SearchStats scan {}, direct {};
                        int found = vcfBbScanPointsModeV3(board.data(), attacker, place, rule,
                            MODE_SINGLE, 0, distance, &idx, 1, 15, 100000, &out, &length, 1, &scan);
                        if (board != before || scan.aborted) return 1;
                        auto placed = board;
                        placed[idx] = place;
                        std::array<uint8_t, MAX_ROUTE_PLY> route {};
                        int expected = findModeImpl(placed.data(), attacker, rule, MODE_SINGLE, 0,
                            1, 15, 100000, route.data(), &expectedLength, MAX_ROUTE_PLY, &direct);
                        if (found != expected || found != (n != 0) ||
                            (found && (out != idx || length != expectedLength))) return 2;
                        if ((!distance && scan.nodes != direct.nodes) ||
                            (distance && !found && scan.nodes != 4 * direct.nodes)) return 3;
                    }
                }
    return 0;
}

static int distanceSearchV1SelfTest()
{
    if (distanceRadiusV1(0, 0) != 5 || distanceRadiusV1(0, 1) != 5
        || distanceRadiusV1(0, 2) != 5 || distanceRadiusV1(0, 3) != 4
        || distanceRadiusV1(0, 21) != 2 || distanceRadiusV1(1, 2) != 7
        || distanceRadiusV1(2, 2) != 9
        || !distanceAllowedV1(CENTER + 5, CENTER, 5)
        || distanceAllowedV1(CENTER + 6, CENTER, 5))
        return 4;
    // Three candidates imply radius four. Removing one must not widen
    // the radius to five, and a distant winning move must survive.
    SingleList probe {};
    probe.items[0] = {CENTER + 5, CENTER + 6, 0};
    probe.items[1] = {CENTER + 4, CENTER + 3, 0};
    probe.items[2] = {CENTER - 7, NIL, 0};
    probe.count = 3;
    filterByDistance(probe, CENTER, 0);
    if (probe.count != 2 || probe.items[0].idx != CENTER + 4 || !wins(probe.items[1]))
        return 5;
    std::array<uint8_t, BOARD_CELLS> board {};
    for (int x : {5, 6, 7})
        board[7 * BOARD_SIZE + x] = BLACK;
    std::array<uint8_t, MAX_ROUTE_PLY> moves {};
    uint16_t length = 0;
    SearchStats stats {};
    const auto original = board;
    const int found = vcfBbFindDistanceV1(board.data(), BLACK, RENJU,
                                          0, 0, 15, 100000,
                                          moves.data(), &length, MAX_ROUTE_PLY, &stats);
    const auto telemetry = std::VcfSingleFourWayTransTableV5<
        J8Key, CompactPositionHasher>::readTelemetry();
    uint32_t counted = 0;
    for (uint32_t count : singleSearchDiagnostics.depthNodes)
        counted += count;
    if (board != original || found != 1 || length == 0)
        return 1;
    if (counted != stats.nodes || telemetry.hits > telemetry.probes)
        return 2;

    // A non-winning root must not accidentally pass a heuristic probe.
    board.fill(EMPTY);
    length = 0;
    const int empty = vcfBbFindDistanceV1(board.data(), BLACK, RENJU,
                                          0, 2, 11, 1000,
                                          moves.data(), &length, MAX_ROUTE_PLY, &stats);
    if (empty != 0 || length != 0)
        return 3;
    return 0;
}

extern "C" VCF_LEGACY_SEARCH_KEEPALIVE int vcfBbSetForbiddenBenchmarkVariant(int variant)
{
    if (variant < -1 || variant > 2) return 0;
    forbiddenBenchmarkVariant=variant;
    return 1;
}

static int forbiddenBenchmarkSelfTest()
{
    struct Reset { int previous=forbiddenBenchmarkVariant; ~Reset() { forbiddenBenchmarkVariant=previous; } } reset;
    uint32_t rng=20261216;
    for (int trial=0;trial<180;++trial) {
        std::array<uint8_t, BOARD_CELLS> board {};
        for (int i=0;i<BOARD_CELLS;++i) {
            rng^=rng<<13; rng^=rng>>17; rng^=rng<<5;
            const unsigned v=rng%17;
            board[i]=v<2?BLACK:v==2&&trial%2?WHITE:EMPTY;
        }
        Position p;p.load(board.data());
        for (int idx=0;idx<BOARD_CELLS;++idx) if (p.empty(idx)) {
            forbiddenBenchmarkVariant=0;const bool expected=fullLegal(p,idx,BLACK,RENJU);
            for (int variant:{1,2}) {
                forbiddenBenchmarkVariant=variant;
                if (fullLegal(p,idx,BLACK,RENJU)!=expected) return 1;
            }
        }
        if (p.board.cells!=board) return 2;
    }
    // Same search, route and nodes on a nontrivial fixed board.
    std::array<uint8_t,BOARD_CELLS> board {};
    for (int k:{7*15+6,7*15+7,7*15+8,6*15+9,8*15+9}) board[k]=BLACK;
    std::array<uint8_t,MAX_ROUTE_PLY> baseline {};
    uint16_t baseLen=0;SearchStats baseStats {};
    forbiddenBenchmarkVariant=0;
    int expected=vcfBbFindDistanceV1(board.data(),BLACK,RENJU,0,2,15,100000,baseline.data(),&baseLen,MAX_ROUTE_PLY,&baseStats);
    for (int variant:{1,2}) {
        forbiddenBenchmarkVariant=variant;
        std::array<uint8_t,MAX_ROUTE_PLY> moves {};
        uint16_t len=0;SearchStats stats {};
        int found=vcfBbFindDistanceV1(board.data(),BLACK,RENJU,0,2,15,100000,moves.data(),&len,MAX_ROUTE_PLY,&stats);
        if (found!=expected || len!=baseLen || stats.nodes!=baseStats.nodes ||
            stats.aborted!=baseStats.aborted || !std::equal(moves.begin(),moves.begin()+len,baseline.begin())) return 3;
    }
    forbiddenBenchmarkVariant=-1;
    std::array<uint8_t,MAX_ROUTE_PLY> moves {};
    uint16_t len=0;SearchStats stats {};
    const int found=vcfBbFindDistanceV1(board.data(),BLACK,RENJU,0,2,15,100000,moves.data(),&len,MAX_ROUTE_PLY,&stats);
    if(found!=expected || len!=baseLen || stats.nodes!=baseStats.nodes || stats.aborted!=baseStats.aborted || !std::equal(moves.begin(),moves.begin()+len,baseline.begin())) return 4;
    return 0;
}

static void scanCandidatesReference(Position &position,
                    int attacker,
                    int rule,
                    int forcedPoint,
                    int center,
                    CandidateBuildScratch &scratch,
                    CandidateList &candidates)
{
    scratch.acc.fill(CandidateAcc {});
    int touchedCount = 0;
    candidates.count = 0;

    auto touch = [&](int idx) -> CandidateAcc & {
        if (!scratch.acc[idx].used)
            scratch.touched[touchedCount++] = uint8_t(idx);
        scratch.acc[idx].used = true;
        return scratch.acc[idx];
    };

    position.forEachCategory(attacker, 4, [&](int id) {
        const Window &window = WINDOW_TABLE.windows[id];
        if (!exactWindowAllowed(position.board, window, attacker, rule))
            return;
        const int attack = firstEmpty(position.board, window);
        if (attack >= BOARD_CELLS || (forcedPoint < BOARD_CELLS && attack != forcedPoint))
            return;
        touch(attack).immediate = true;
    });

    position.forEachCategory(attacker, 3, [&](int id) {
        const Window &window = WINDOW_TABLE.windows[id];
        if (!exactWindowAllowed(position.board, window, attacker, rule))
            return;
        std::array<uint8_t, 2> empties {NIL, NIL};
        int n = 0;
        for (uint8_t idx : window.points)
            if (position.board.cells[idx] == EMPTY && n < 2)
                empties[n++] = idx;
        if (n != 2)
            return;
        for (int e = 0; e < 2; e++) {
            const int attack = empties[e];
            if (forcedPoint < BOARD_CELLS && attack != forcedPoint)
                continue;
            touch(attack).addDefense(empties[1 - e]);
        }
    });

    std::sort(scratch.touched.begin(), scratch.touched.begin() + touchedCount);
    for (int i = 0; i < touchedCount; i++) {
        const int idx = scratch.touched[i];
        if (!position.empty(idx) || !fullLegal(position, idx, attacker, rule))
            continue;
        Candidate &candidate = candidates.items[candidates.count++];
        candidate = Candidate {};
        candidate.idx = uint8_t(idx);
        candidate.immediate = scratch.acc[idx].immediate;
        candidate.defenseCount = scratch.acc[idx].defenseCount;
        candidate.defenses = scratch.acc[idx].defenses;
    }

    for (int i = 0; i < candidates.count; i++) {
        Candidate &candidate = candidates.items[i];
        candidate.directionScore = candidateDirectionStoneScore(position, candidate.idx, attacker, rule);
    }

    std::stable_sort(candidates.begin(), candidates.end(), [&](const Candidate &a, const Candidate &b) {
        if (a.immediate != b.immediate)
            return a.immediate > b.immediate;
        const bool aFree = a.defenseCount >= 2;
        const bool bFree = b.defenseCount >= 2;
        if (aFree != bFree)
            return aFree > bFree;
        if (a.directionScore != b.directionScore)
            return a.directionScore > b.directionScore;
        return distanceKey(a.idx, center) < distanceKey(b.idx, center);
    });
}


static int candidateHotPathSelfTest()
{
    uint32_t rng=0x56334346;
    CandidateBuildScratch scratch, referenceScratch;
    CandidateList actual, expected;
    // Exhaust both five-cell margins, including broken fours and same-line double fours.
    for (int code = 0; code < 59049; ++code) {
        std::array<uint8_t, BOARD_CELLS> board {};
        int digits = code;
        for (int i = -5; i <= 5; ++i) {
            if (!i) continue;
            board[CENTER + i] = uint8_t(digits % 3);
            digits /= 3;
        }
        Position p;
        p.load(board.data());
        scanCandidatesReference(p, BLACK, RENJU, CENTER, CENTER, referenceScratch, expected);
        scanCandidates(p, BLACK, RENJU, CENTER, CENTER, scratch, actual);
        if (actual.count != expected.count) return 10;
        if (expected.count && expected.items[0].immediate) continue;
        SingleList single;
        scanCandidates<false>(p, BLACK, RENJU, CENTER, CENTER, scratch, single);
        if (single.count != expected.count) return 11;
    }
    for (int trial=0;trial<160;++trial) {
        std::array<uint8_t,BOARD_CELLS> board {};
        for (auto &cell:board) {
            rng^=rng<<13; rng^=rng>>17; rng^=rng<<5;
            const unsigned n=rng%13;
            cell=n<3?BLACK:n<5?WHITE:EMPTY;
        }
        Position p; p.load(board.data());
        for (int rule:{FREESTYLE,STANDARD,RENJU}) for (int side:{BLACK,WHITE}) {
            for (int forced:{int(NIL),int(rng%BOARD_CELLS),CENTER}) {
                const int center=int((rng+trial)%BOARD_CELLS);
                scanCandidatesReference(p,side,rule,forced,center,referenceScratch,expected);
                scanCandidates(p,side,rule,forced,center,scratch,actual);
                if (actual.count!=expected.count) return 1;
                for(int i=0;i<actual.count;++i) {
                    const auto &a=actual.items[i],&b=expected.items[i];
                    if(a.idx!=b.idx||a.defenseCount!=b.defenseCount||a.defenses!=b.defenses||
                       a.directionScore!=b.directionScore||a.immediate!=b.immediate) return 2;
                }
                if(p.board.cells!=board) return 3;
                // Single search has already ruled out immediate wins. Its ordering differs.
                if (expected.count && expected.items[0].immediate) continue;
                SingleList single;
                scanCandidates<false>(p,side,rule,forced,center,scratch,single);
                if (single.count != expected.count) return 9;
                std::array<uint8_t, BOARD_CELLS> replies {};
                for (const auto &move : expected)
                    replies[move.idx] = move.defenseCount >= 2 ? NIL : move.defenses[0] + 1;
                for (const auto &move : single)
                    if (std::exchange(replies[move.idx], uint8_t(0)) !=
                        (wins(move) ? NIL : move.defense + 1)) return 8;
            }
            for(int id=0;id<WINDOW_TABLE.count;++id) {
                const Window &w=WINDOW_TABLE.windows[id];
                if(p.count(id,side)==4&&p.opponentCount(id,side)==0&&exactWindowAllowed(p.board,w,side,rule)) {
                    const int idx=firstEmpty(p.board,w);
                    if(idx>=BOARD_CELLS||!fullLegal(p,idx,side,rule)) return 4;
                }
            }
        }
    }
    uint32_t sortRng=0x534f5254;
    for (int trial=0;trial<256;++trial) {
        sortRng^=sortRng<<13; sortRng^=sortRng>>17; sortRng^=sortRng<<5;
        const int count=int(sortRng%226);
        SingleList fast, reference;
        fast.count=reference.count=count;
        for (int i=0;i<count;++i) {
            sortRng^=sortRng<<13; sortRng^=sortRng>>17; sortRng^=sortRng<<5;
            const SingleCandidate item {
                uint8_t((i*73+trial)%BOARD_CELLS),
                (sortRng&3)==0?NIL:uint8_t(sortRng&3),
                uint8_t(sortRng>>8),
            };
            fast.items[i]=reference.items[i]=item;
        }
        const auto before=[](const SingleCandidate &a,const SingleCandidate &b) {
            if (wins(a)!=wins(b)) return wins(a);
            return a.score!=b.score ? a.score>b.score : a.idx<b.idx;
        };
        sortSingleCandidates(fast,before);
        std::sort(reference.begin(),reference.end(),before);
        for (int i=0;i<count;++i) {
            const auto &a=fast.items[i],&b=reference.items[i];
            if(a.idx!=b.idx||a.defense!=b.defense||a.score!=b.score) return 6;
        }
    }
    for (int trial=0;trial<9000;++trial) {
        std::VcfSingleFourWayTransTableV5<J8Key,CompactPositionHasher> table;
        const J8Key key {
            uint64_t(0x9e3779b97f4a7c15ULL) * uint64_t(trial + 1),
            uint64_t(0xd1b54a32d192ed03ULL) ^ uint64_t(trial * 7919),
        };
        table.insert(key);
        const auto found=table.find(key);
        if(found==nullptr||*found!=key.secondHash) return 7;
    }
    return 0;
}

static uint32_t windowTransitionTestRng=0xa123bc45;
static uint32_t windowTransitionRandom32() { windowTransitionTestRng^=windowTransitionTestRng<<13; windowTransitionTestRng^=windowTransitionTestRng>>17; windowTransitionTestRng^=windowTransitionTestRng<<5; return windowTransitionTestRng; }

static bool windowTransitionEqualPosition(const Position &a,const Position &b) {
    if(a.board.cells!=b.board.cells || a.board.black!=b.board.black ||
       a.board.white!=b.board.white || a.board.hash!=b.board.hash ||
       a.board.secondHash!=b.board.secondHash ||
       a.category!=b.category || a.active!=b.active) return false;
    for(int id=0;id<WINDOW_COUNT;++id)
        for(int side:{BLACK,WHITE})
            if(a.count(id,side)!=b.count(id,side)) return false;
    return true;
}

// All 21 possible count states and every legal one-stone transition,
// exercised on each direction at edge and center windows.
static int windowTransitionExhaustiveTest() {
    unsigned cases=0;
    for(int id=0;id<WINDOW_COUNT;id+=7) {
        const auto &w=WINDOW_TABLE.windows[id];
        for(int b=0;b<=5;++b) for(int white=0;b+white<=5;++white) {
            std::array<uint8_t,BOARD_CELLS> board {};
            for(int i=0;i<b;++i) board[w.points[i]]=BLACK;
            for(int i=b;i<b+white;++i) board[w.points[i]]=WHITE;
            for(int side:{BLACK,WHITE}) for(bool play:{false,true}) {
                if(play && b+white==5) continue;
                if(!play && (side==BLACK?b:white)==0) continue;
                const int idx=play?w.points[b+white]:w.points[side==BLACK?0:b];
                Position p,reference;
                p.load(board.data());
                if(p.category[id]!=classifyWindow(b,white)) return 1;
                auto expected=board;
                expected[idx]=play?uint8_t(side):EMPTY;
                if(play) p.play(idx,side); else p.undo(idx);
                reference.load(expected.data());
                if(!windowTransitionEqualPosition(p,reference)) return 2;
                const int nb=b+(side==BLACK?(play?1:-1):0);
                const int nw=white+(side==WHITE?(play?1:-1):0);
                if(p.category[id]!=classifyWindow(nb,nw)) return 3;
                if(play) p.undo(idx); else p.play(idx,side);
                reference.load(board.data());
                if(!windowTransitionEqualPosition(p,reference)) return 4;
                ++cases;
            }
        }
    }
    return cases==4920 ? 0 : 5;
}


static int windowTransitionSelfTest()
{
    windowTransitionTestRng=0xa123bc45;
    const int exhaustive=windowTransitionExhaustiveTest();
    if (exhaustive) return 10+exhaustive;
    uint64_t transitions=0;
    // Rebuild after every random mutation, and compare all count arrays,
    // category bitsets, both board masks, cells and Zobrist hash.
    for(int trial=0;trial<80;++trial) {
        std::array<uint8_t,BOARD_CELLS> initial {};
        for(auto &c:initial) { auto n=windowTransitionRandom32()%12; c=n<2?BLACK:n<4?WHITE:EMPTY; }
        Position p, reference;
        p.load(initial.data());
        std::vector<int> stack;
        for(int step=0;step<500;++step) {
            if(!stack.empty() && (windowTransitionRandom32()%3==0)) {
                p.undo(stack.back());stack.pop_back();
            } else {
                int idx=windowTransitionRandom32()%BOARD_CELLS;
                for(int n=0;n<BOARD_CELLS && !p.empty(idx);++n) idx=(idx+1)%BOARD_CELLS;
                if(!p.empty(idx)) continue;
                p.play(idx,1+windowTransitionRandom32()%2);
                stack.push_back(idx);
            }
            reference.load(p.board.cells.data());
            if(!windowTransitionEqualPosition(p,reference)) return 2;
            ++transitions;
        }
        while(!stack.empty()) {p.undo(stack.back());stack.pop_back();}
        reference.load(initial.data());
        if(!windowTransitionEqualPosition(p,reference)) return 3;
    }
    return transitions==38052 ? 0 : 4;
}

static int incrementalLoadSelfTest()
{
    uint32_t rng = 0x51a7c0de;
    for (int trial = 0; trial < 16; ++trial) {
        std::array<uint8_t, BOARD_CELLS> board {};
        for (auto &cell : board) {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            const unsigned value = rng % 11;
            cell = value < 2 ? BLACK : value < 4 ? WHITE : EMPTY;
        }
        for (int singleAttacker : {EMPTY, BLACK, WHITE}) {
            Position position;
            position.load(board.data(), singleAttacker);
            for (int id = 0; id < WINDOW_COUNT; ++id) {
                unsigned black = 0, white = 0;
                for (uint8_t idx : WINDOW_TABLE.windows[id].points) {
                    black += board[idx] == BLACK;
                    white += board[idx] == WHITE;
                }
                if (position.packedCount[id] != uint8_t(black | (white << 3)))
                    return 1;
                const uint8_t expected = position.policy->category[black | (white << 3)];
                if (position.category[id] != expected)
                    return 2;
                const int word = id >> 6;
                const uint64_t bit = uint64_t(1) << (id & 63);
                for (int category = 0; category < 6; ++category)
                    if (bool(position.active[category][word] & bit) != (expected == category))
                        return 3;
            }
        }
    }
    return 0;
}

static int lastMoveFourDirectionSelfTest()
{
    // Independent oracle: exact five-window test for every window
    // through the last stone. Exercise edges, all colors, all rules,
    // every combination of contiguous ray lengths up to five.
    for(int idx=0;idx<BOARD_CELLS;++idx) for(int d=0;d<4;++d)
        for(int side:{BLACK,WHITE})
            for(int a=0;a<=5;++a) for(int b=0;b<=5;++b) {
                Board board;
                board.play(idx,side);
                for(int ray=0;ray<2;++ray) {
                    const int sign=ray==0?1:-1;
                    for(int k=1;k<=(ray==0?a:b);++k) {
                        const int x=idx%BOARD_SIZE+sign*k*DX[d];
                        const int y=idx/BOARD_SIZE+sign*k*DY[d];
                        if(x<0||x>=BOARD_SIZE||y<0||y>=BOARD_SIZE) break;
                        board.play(y*BOARD_SIZE+x,side);
                    }
                }
                for(int rule:{FREESTYLE,STANDARD,RENJU}) {
                    bool expected=false;
                    for(int j=0;j<WINDOW_TABLE.byPointCount[idx];++j) {
                        const auto &w=WINDOW_TABLE.windows[WINDOW_TABLE.byPoint[idx][j]];
                        bool same=true;
                        for(int p:w.points) if(board.cells[p]!=side) {same=false;break;}
                        if(same&&exactWindowAllowed(board,w,side,rule)) {expected=true;break;}
                    }
                    if(fiveThroughLastMove(board,idx,side,rule)!=expected) return 1;
                }
            }
    return 0;
}


static int matrixScopeSelfTest()
{
    for(int attacker:{BLACK,WHITE}) {
        Position full,p;
        std::array<uint8_t,BOARD_CELLS> src {};
        full.load(src.data());p.load(src.data(),attacker);
        auto equal=[&](){
            if(p.packedCount!=full.packedCount||p.board.cells!=full.board.cells)return false;
            for(int id=0;id<WINDOW_COUNT;++id) {
                const auto original=full.category[id];
                const auto c=(original==BLACK5||original==WHITE5||original==(attacker==BLACK?WHITE3:BLACK3))?NO_CATEGORY:original;
                if(p.category[id]!=c)return false;
                for(int k=0;k<6;++k)
                    if(bool(p.active[k][id>>6]&(uint64_t(1)<<(id&63)))!=(c==k))return false;
            }
            return true;
        };
        if(!equal())return 1;
        for(int i=0;i<BOARD_CELLS;++i) {
            const int idx=(i*47)%BOARD_CELLS;
            const int side=(idx/15)%2?BLACK:WHITE;
            p.play(idx,side);full.play(idx,side);
            if(!equal())return 2;
        }
        for(int i=BOARD_CELLS-1;i>=0;--i) {
            const int idx=(i*47)%BOARD_CELLS;
            p.undo(idx);full.undo(idx);
            if(!equal())return 3;
        }
        p.load(src.data());
        if(p.policy!=&FULL_WINDOW_POLICY||p.active!=full.active||p.category!=full.category)return 4;
    }
    return 0;
}


extern "C" VCF_LEGACY_SEARCH_KEEPALIVE int vcfBbSearchV2SelfTest()
{
    if (int rc = addPointSingleSelfTest()) return 740 + rc;
    if (int rc = incrementalLoadSelfTest()) return 760 + rc;
    if (int rc = pairTransitionSelfTest()) return 730 + rc;
    if (int rc = singleForcedReplySelfTest()) return 720 + rc;
    if(lastMoveFourDirectionSelfTest()) return 701;
    if(int rc=matrixScopeSelfTest()) return 710+rc;
    const int windowResult=windowTransitionSelfTest();
    if (windowResult) return 600+windowResult;
    const int hotPathResult=candidateHotPathSelfTest();
    if (hotPathResult) return 500+hotPathResult;
    const int benchmarkResult=forbiddenBenchmarkSelfTest();
    if (benchmarkResult) return 400+benchmarkResult;
    const int distanceResult = distanceSearchV1SelfTest();
    if (distanceResult != 0)
        return 300 + distanceResult;
    const int directionResult = candidateDirectionScoreSelfTest();
    if (directionResult != 0)
        return 200 + directionResult;
    const int singleTtResult = singleFourWayTransTableV5SelfTest();
    if (singleTtResult != 0)
        return 100 + singleTtResult;
    const int shortestResult = shortestOneV1SelfTest();
    if (shortestResult != 0)
        return shortestResult;
    const int firstNonTargetResult = firstNonTargetV1SelfTest();
    if (firstNonTargetResult != 0)
        return firstNonTargetResult;
    const int multiResult = vcfBbSearchV2SelfTestMultiV3();
    if (multiResult != 0)
        return multiResult;
    const int exactResult = exactPositionTransTableV3SelfTest();
    if (exactResult != 0)
        return exactResult;
    return multiTimeLimitV4SelfTest();
}
