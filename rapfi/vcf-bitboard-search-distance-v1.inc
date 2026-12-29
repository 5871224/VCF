// Opt-in distance-pruned single VCF probe.
// This is deliberately separate from SearchRunner::dfs and runAtDepth: the
// exhaustive single-VCF engine is never changed. Failed probes are not proofs
// of no VCF. The Worker must fall back to the original full search.
namespace {

struct DistanceSearchRunnerV1 {
    const uint8_t *initialBoard = nullptr;
    int attacker = BLACK;
    int rule = RENJU;
    int phase = 0;
    bool simplify = false;
    SearchContext *ctx = nullptr;
    LegacyTransTable *transTable = nullptr;
    std::vector<SingleList> candidatesByDepth;
    CandidateBuildScratch buildScratch;
    std::vector<uint8_t> solution;
    int rootCandidates = 0;

    bool dfs(Position &position, int ply, int lastDefense, int previousAttack,
             std::vector<uint8_t> &route, bool checked = false,
             size_t probe = size_t(-1))
    {
        if (ctx->aborted || ply >= ctx->maxDepth)
            return false;
        if (!checked && transTable->has(position, ply, &probe))
            return false;

        const int defender = 3 - attacker;
        // The previous attack covered the defender's only winning point,
        // if any. The forced reply can create a counter-four but not a five.
        const Threat counter = ply == 0
            ? scanThreatAll(position, defender, rule)
            : scanThreatThroughSingle<false>(position, lastDefense, defender, rule);
        if (counter.hasFive || counter.count >= 2) {
            transTable->store(position, ply);
            return false;
        }
        const int forcedPoint = counter.count == 1 ? counter.points[0] : NIL;
        SingleList &candidates = candidatesByDepth[
            std::min<size_t>(size_t(ply / 2), candidatesByDepth.size() - 1)];
        const auto &weights = phase == 0 ? orderG : phase == 1 ? orderC : orderB;
        scanCandidates<false>(position, attacker, rule, forcedPoint, previousAttack,
                              buildScratch, candidates,
#ifdef VCF_SMP
                              smpOrder(weights),
#else
                              weights,
#endif
                              ply == 0 ? -1 : phase);
        if (ply == 0) {
            rootCandidates = candidates.count;
#ifndef VCF_SMP
            singleSearchDiagnostics.rootCandidates = uint32_t(candidates.count);
#endif
        }

        for (int i = 0; i < candidates.count; i++) {
            const auto candidate = candidates.items[i];
            if (!ctx->touch(ply + 1))
                break;

#ifndef VCF_SMP
            singleSearchDiagnostics.depthNodes[ply / 2]++;
            singleSearchDiagnostics.maxPly = uint32_t(
                std::max<int>(singleSearchDiagnostics.maxPly, ply + 1));
            const uint32_t rootStartNodes = ctx->nodes - 1;
            if (ply == 0) {
                ctx->activeRoot = candidate.idx;
                ctx->activeRootStart = rootStartNodes;
            }
#endif
            const size_t oldSize = route.size();
            // Black may be forbidden to defend. Check that reply on the intermediate board.
            const bool pairable = hasReply(candidate) &&
                                  (defender != BLACK || rule != RENJU) && ply + 2 <= ctx->maxDepth;
            if (!pairable)
                position.play(candidate.idx, attacker);
            route.push_back(candidate.idx);

            bool terminalWin = wins(candidate);
            bool childWin = false;
            if (hasReply(candidate)) {
                const int defense = replyPoint(candidate);
                if (!pairable && !fullLegal(position, defense, defender, rule))
                    terminalWin = true;
                else if (ply + 2 <= ctx->maxDepth) {
                    if (pairable) {
                        size_t childProbe = size_t(-1);
                        if (tryPair(position, *transTable, ply + 2, ctx->maxDepth,
                                    candidate.idx, defense, attacker, &childProbe)) {
                            route.push_back(uint8_t(defense));
                            childWin = dfs(position, ply + 2, defense, candidate.idx,
                                           route, true, childProbe);
                            position.pairMove<false>(candidate.idx, defense, attacker);
                        }
                    } else {
                        position.play(defense, defender);
                        route.push_back(uint8_t(defense));
                        childWin = dfs(position, ply + 2, defense, candidate.idx, route);
                        position.undo(defense);
                    }
                }
            }

            if (terminalWin)
                solution = simplify ? simplifyOld(initialBoard, attacker, rule, route) : route;

            route.resize(oldSize);
            if (!pairable)
                position.undo(candidate.idx);
#ifndef VCF_SMP
            if (ply == 0) {
                singleSearchDiagnostics.rootNodes[candidate.idx] += ctx->nodes - rootStartNodes;
                ctx->activeRoot = -1;
            }
#endif
            if (terminalWin || childWin)
                return true;
            if (ctx->aborted)
                break;
        }
        if (!ctx->aborted)
            transTable->store(position, ply, probe);
        return false;
    }
};

} // namespace

// Exact same ABI result format as legacy single mode, with one extra 'phase'
// input. The caller decides budgets and the exhaustive fallback policy.
static int runDistanceProbe(Position &position, bool initialize,
    const uint8_t *board, int attacker, int rule, int simplify, int phase,
    int maxDepth, uint32_t maxNodes, uint8_t *outMoves,
    uint16_t *outLengths, int maxMovesPerRoute, SearchStats *stats)
{
#ifndef VCF_SMP
    singleSearchDiagnostics = SingleSearchDiagnostics {};
#endif
    std::VcfSingleFourWayTransTableV5<J8Key, CompactPositionHasher>::clearTelemetry();
    const double start = legacyNowMs();
    SearchContext ctx;
    ctx.startedMs = start;
    int candidateCount = 0;
    if (!board || !outMoves || !outLengths || (attacker != BLACK && attacker != WHITE)
        || rule < FREESTYLE || rule > RENJU || phase < 0 || phase > 2
        || maxMovesPerRoute <= 0) {
        writeStats(stats, ctx, start, 0, 0, true);
        return 0;
    }

    ctx.maxDepth = std::clamp(maxDepth, 1, MAX_ROUTE_PLY);
    ctx.maxNodes = std::max<uint32_t>(1, maxNodes);
    if (initialize) position.load(board, attacker);
    DistanceSearchRunnerV1 runner;
    runner.initialBoard = board;
    runner.attacker = attacker;
    runner.rule = rule;
    runner.phase = phase;
    runner.simplify = simplify != 0;
    runner.ctx = &ctx;
    runner.candidatesByDepth.resize(size_t(ctx.maxDepth / 2 + 2));

    const auto immediate = scanWinningMovesAll(position, attacker, rule, 1);
    if (!immediate.empty()) {
        runner.solution.push_back(immediate[0]);
        candidateCount = 1;
        ctx.nodes = 1;
        ctx.maxPlySeen = 1;
#ifndef VCF_SMP
        singleSearchDiagnostics.rootCandidates = 1;
        singleSearchDiagnostics.rootNodes[immediate[0]] = 1;
        singleSearchDiagnostics.depthNodes[0] = 1;
        singleSearchDiagnostics.maxPly = 1;
#endif
    } else {
        LegacyTransTable transTable(ctx.maxDepth);
        runner.transTable = &transTable;
        std::vector<uint8_t> route;
        route.reserve(size_t(ctx.maxDepth) + 1);
        runner.dfs(position, 0, -1, CENTER, route);
        candidateCount = runner.rootCandidates;
    }

    const int written = runner.solution.empty() ? 0 : 1;
    if (written) {
        const int length = std::min<int>(runner.solution.size(), maxMovesPerRoute);
        outLengths[0] = uint16_t(length);
        std::copy_n(runner.solution.begin(), length, outMoves);
    }
    writeStats(stats, ctx, start, written, candidateCount);
    return written;
}

extern "C" VCF_LEGACY_SEARCH_KEEPALIVE int vcfBbFindDistanceV1(
    const uint8_t *board, int attacker, int rule, int simplify, int phase,
    int maxDepth, uint32_t maxNodes, uint8_t *outMoves,
    uint16_t *outLengths, int maxMovesPerRoute, SearchStats *stats)
{
    Position position;
    return runDistanceProbe(position, true, board, attacker, rule, simplify, phase, maxDepth,
                            maxNodes, outMoves, outLengths, maxMovesPerRoute, stats);
}
