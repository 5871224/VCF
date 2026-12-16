// VCF 搜尋以舊版 Evaluator 的 findVCF 流程為主；
// 熱路徑另外維護 572 個五格視窗的增量狀態：
// 每手只更新最多 20 個相關視窗，搜尋時只列舉有效的三／四／五子視窗。
// 單組搜尋使用 2^18～2^22 表項可選的四路組相連精確同型表；多組 V3 使用自己的精確同型表，
// 再依模式選擇嚴格完全同盤剪枝或高速勝型子集剪枝。
//
// 分檔僅為方便維護；inc 依序組成同一個翻譯單元。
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

// 驗證四方向加權與原盤不變。雙方向連接應優先於單方向連接；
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
    return 0;
}

static int singleFourWayTransTableV5SelfTest()
{
    using TestTable = std::VcfSingleFourWayTransTableV5<CompactPosition, CompactPositionHasher>;
    if (TestTable::configureExponent(17) || TestTable::configureExponent(23))
        return 4;
    if (!TestTable::configureExponent(22) || TestTable::configuredExponent() != 22)
        return 5;
    if (!TestTable::configureExponent(18) || TestTable::configuredExponent() != 18)
        return 6;
    if (!TestTable::configureExponent(20) || TestTable::configuredExponent() != 20)
        return 7;

    CompactPosition base {};
    base.black[0] = 1ULL << 5;
    base.white[1] = 1ULL << 7;
    base.hash = 0x123456789abcdef0ULL;

    CompactPosition sameHashDifferentBoard = base;
    sameHashDifferentBoard.white[1] ^= 1ULL << 9;

    {
        // 不同 Legacy ply bucket 必須共用同一張完整盤面表。
        TestTable shallowBucket;
        TestTable deepBucket;
        shallowBucket.insert(base);
        if (deepBucket.find(base) == deepBucket.end())
            return 1;
        if (deepBucket.find(sameHashDifferentBoard) != deepBucket.end())
            return 2;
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

// Set single-VCF table capacity to 2^exponent entries before a search.
// Returns 1 for exponents 18..22; invalid values or an active search return 0.
extern "C" VCF_LEGACY_SEARCH_KEEPALIVE int vcfBbSetSingleTTExponent(int exponent)
{
    using SingleTT = std::VcfSingleFourWayTransTableV5<CompactPosition, CompactPositionHasher>;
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
    const auto tt = std::VcfSingleFourWayTransTableV5<CompactPosition, CompactPositionHasher>::readTelemetry();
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
    return vcfBbScanPointsModeV3MultiInternal(board, attacker, placeColor, rule, mode,
                                               simplify, pruning, indices, indexCount,
                                               maxDepth, maxNodes, outIndices, outLabels,
                                               maxResults, stats);
}

static int distanceSearchV1SelfTest()
{
    // Phase 1 must not apply any distance cap when <= 2 moves are available.
    if (distanceRadiusV1(0, 0) != -1 || distanceRadiusV1(0, 1) != -1
        || distanceRadiusV1(0, 2) != -1 || distanceRadiusV1(0, 3) != 4
        || distanceRadiusV1(0, 21) != 2 || distanceRadiusV1(1, 2) != 7
        || distanceRadiusV1(2, 2) != 9)
        return 4;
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
        CompactPosition, CompactPositionHasher>::readTelemetry();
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
    if (variant < 0 || variant > 2) return 0;
    forbiddenBenchmarkVariant=variant;
    return 1;
}

static int forbiddenBenchmarkSelfTest()
{
    struct Reset { ~Reset() { forbiddenBenchmarkVariant=0; } } reset;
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
    return 0;
}

extern "C" VCF_LEGACY_SEARCH_KEEPALIVE int vcfBbSearchV2SelfTest()
{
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
