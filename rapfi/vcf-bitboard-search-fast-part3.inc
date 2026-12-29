            Candidate &candidate = candidates.items[i];
            candidate.directionScore = candidateDirectionStoneScore(position, candidate.idx, attacker, rule);
        }

        // Explicit point tie-break is identical to the former ascending point
        // order followed by stable_sort, without temporary allocation.
        std::sort(candidates.begin(), candidates.end(), [&](const Candidate &a, const Candidate &b) {
            if (a.immediate != b.immediate)
                return a.immediate > b.immediate;
            const bool aFree = a.defenseCount >= 2;
            const bool bFree = b.defenseCount >= 2;
            if (aFree != bFree)
                return aFree > bFree;
            if (a.directionScore != b.directionScore)
                return a.directionScore > b.directionScore;
            const int da=distanceKey(a.idx, center), db=distanceKey(b.idx, center);
            return da != db ? da < db : a.idx < b.idx;
        });
    }
}

// Read-only single-VCF diagnostics; counters never affect search decisions.
constexpr int SINGLE_SEARCH_DEPTH_BUCKETS = MAX_ROUTE_PLY / 2 + 1;
struct SingleSearchDiagnostics {
    std::array<uint32_t, SINGLE_SEARCH_DEPTH_BUCKETS> depthNodes {};
    std::array<uint32_t, BOARD_CELLS> rootNodes {};
    uint32_t rootCandidates = 0;
    uint32_t maxPly = 0;
};
#ifdef VCF_SMP
thread_local
#endif
SingleSearchDiagnostics singleSearchDiagnostics {};

// Only the interactive single search enables cooperative cancellation.
// Asyncify lets the Worker receive a stop message at this sparse checkpoint,
// even on sites without cross-origin isolation / SharedArrayBuffer.
constexpr uint32_t SINGLE_STOP_INTERVAL = 2000000u;
#ifdef __EMSCRIPTEN__
EM_ASYNC_JS(int, vcfPollSingleStop, (), {
    await new Promise(resolve => setTimeout(resolve, 0));
    return Module["vcfSingleStopRequested"] ? 1 :
        Module["vcfSinglePauseRequested"] ? 2 : 0;
});
EM_ASYNC_JS(double, vcfWaitSingleResume, (const uint32_t *words, int length,
                                        int root, uint32_t activeRootNodes, double elapsedMs), {
    return await Module["vcfSinglePause"](words, length, root, activeRootNodes >>> 0, elapsedMs);
});
#endif

struct SearchContext {
    uint32_t maxNodes = 5000000;
    int maxDepth = 200;
    uint32_t nodes = 0;
    int maxPlySeen = 0;
    bool aborted = false;
    double startedMs = 0;
    int activeRoot = -1;
    uint32_t activeRootStart = 0;

    bool touch(int ply)
    {
#ifdef VCF_SMP
        if (!smpTouch(nodes)) { aborted = true; return false; }
#endif
        maxPlySeen = std::max(maxPlySeen, ply);
        if ((maxNodes != UINT32_MAX && nodes >= maxNodes) || ply > maxDepth) {
            aborted = true;
            return false;
        }
#ifdef __EMSCRIPTEN__
        if (nodes != 0 && nodes % SINGLE_STOP_INTERVAL == 0
            && EM_ASM_INT({ return Module["vcfSingleStopEnabled"] ? 1 : 0; })) {
            const int action = vcfPollSingleStop();
            if (action == 1) {
                aborted = true;
                return false;
            }
            if (action == 2) {
                constexpr int WORDS = 8 + SINGLE_SEARCH_DEPTH_BUCKETS + BOARD_CELLS;
                std::array<uint32_t, WORDS> snapshot {};
                ::vcfBbGetSingleSearchDiagnostics(snapshot.data(), WORDS);
                const double paused = vcfWaitSingleResume(snapshot.data(), WORDS,
                    activeRoot, activeRoot >= 0 ? nodes - activeRootStart : 0,
                    legacyNowMs() - startedMs);
                legacyPausedMs += std::abs(paused);
                if (paused < 0) {
                    aborted = true;
                    return false;
                }
            }
        }
#endif
        nodes++;
        return true;
    }

    uint32_t remaining() const
    {
        if (maxNodes == UINT32_MAX) return UINT32_MAX;
        return maxNodes > nodes ? maxNodes - nodes : 0;
    }
};

// The shortest-route proof still uses exact bitboards.
struct CompactPosition {
    std::array<uint64_t, BIT_WORDS> black {};
    std::array<uint64_t, BIT_WORDS> white {};
    uint64_t hash = 0;

    bool operator==(const CompactPosition &other) const
    {
        return hash == other.hash && black == other.black && white == other.white;
    }
};

struct CompactPositionHasher {
    size_t operator()(const CompactPosition &position) const
    {
        return size_t(position.hash ^ (position.hash >> 32));
    }
};

struct J8Key {
    uint64_t hash, secondHash;
};
static_assert(sizeof(J8Key) == 16);

#ifdef VCF_SMP
#include "vcf-smp-table.inc"
#else
class LegacyTransTable {
public:
    explicit LegacyTransTable(int) {}

    bool has(const J8Key &key, size_t *probe = nullptr) const
    {
        const auto &set = table;
        const size_t slot = set.slotFor(key);
        if (probe)
            *probe = slot;
        return set.findAt(key, slot) != set.end();
    }

    bool has(const Position &position, int ply, size_t *probe = nullptr) const
    {
        return has({position.board.hash, position.board.secondHash}, probe);
    }

    void store(const Position &position, int ply, size_t probe = size_t(-1))
    {
        auto &set = table;
        if (set.empty())
            set.reserve(64);
        const J8Key key {position.board.hash, position.board.secondHash};
        if (probe == size_t(-1))
            set.insert(key);
        else
            set.insertAt(key, probe);
    }

private:
    std::unordered_set<J8Key, CompactPositionHasher> table;
};

#endif

// The table reads only the two hashes. J8 also claims a miss, so DFS must not probe it again.
bool tryPair(Position &position, LegacyTransTable &table, int nextPly, int maxDepth,
             int attack, int defense, int side, size_t *probe = nullptr)
{
    if (nextPly >= maxDepth)
        return false;
    // Only the J8 key is needed on a hit. Never expose the partially
    // updated board to candidate generation or legality checks.
    auto &board = position.board;
    const int other = 3 - side;
    const J8Key key {
        board.hash ^ ZOBRIST.stones[side][attack] ^ ZOBRIST.stones[other][defense],
        board.secondHash ^ ZOBRIST_SECOND.stones[side][attack]
                         ^ ZOBRIST_SECOND.stones[other][defense],
    };
    if (table.has(key, probe))
        return false;
    board.hash = key.hash;
    board.secondHash = key.secondHash;
    const uint64_t attackBit = uint64_t(1) << (attack & 63);
    const uint64_t defenseBit = uint64_t(1) << (defense & 63);
    if (side == BLACK) {
        board.black[attack >> 6] |= attackBit;
        board.white[defense >> 6] |= defenseBit;
    } else {
        board.white[attack >> 6] |= attackBit;
        board.black[defense >> 6] |= defenseBit;
    }
    board.cells[attack] = uint8_t(side);
    board.cells[defense] = uint8_t(other);
    position.pairMove<true, true>(attack, defense, side);
    return true;
}

bool routeValidOld(Position position, int attacker, int rule, const std::vector<uint8_t> &route)
{
    const int defender = 3 - attacker;
    int lastDefense = -1;
    CandidateBuildScratch scratch;
    CandidateList candidates;
    for (size_t ply = 0; ply < route.size(); ply += 2) {
        const Threat counter = ply == 0
            ? scanThreatAll(position, defender, rule)
            : scanThreatThrough(position, lastDefense, defender, rule);
        if (counter.hasFive || counter.count >= 2)
            return false;
        const int forced = counter.count == 1 ? counter.points[0] : NIL;
        const int attack = route[ply];
        if (!position.empty(attack) || (forced < BOARD_CELLS && attack != forced))
            return false;
        scanCandidates(position, attacker, rule, forced, attack, scratch, candidates);
        const Candidate *found = nullptr;
        for (int i = 0; i < candidates.count; i++) {
            if (candidates.items[i].idx == attack) {
                found = &candidates.items[i];
                break;
            }
        }
        if (!found)
            return false;
        const Candidate selected = *found;
        position.play(attack, attacker);
        if (selected.immediate || selected.defenseCount >= 2)
            return true;
        if (selected.defenseCount != 1 || ply + 1 >= route.size())
            return false;
        const int defense = route[ply + 1];
        if (defense != selected.defenses[0] || !fullLegal(position, defense, defender, rule))
            return false;
        position.play(defense, defender);
        lastDefense = defense;
    }
    return false;
}

std::vector<uint8_t> simplifyOld(const uint8_t *initialBoard,
                                 int attacker,
                                 int rule,
                                 const std::vector<uint8_t> &source)
{
    std::vector<uint8_t> result = source;
    if (!initialBoard || result.size() < 5)
        return result;
    for (int start = int(result.size()) - 3; start >= 0; start -= 2) {
        std::vector<uint8_t> tested = result;
        tested.erase(tested.begin() + start, tested.begin() + start + 2);
        Position position;
        position.load(initialBoard);
        if (routeValidOld(position, attacker, rule, tested))
            result.swap(tested);
    }
    return result;
}

bool routeSubsetByColor(const std::vector<uint8_t> &small,
                        const std::vector<uint8_t> &large)
{
    if (small.size() > large.size())
        return false;
    std::array<uint8_t, BOARD_CELLS> position {};
    for (size_t i = 0; i < large.size(); i++)
        position[large[i]] = uint8_t((i & 1) ? 2 : 1);
    for (size_t i = 0; i < small.size(); i++)
        if (position[small[i]] != uint8_t((i & 1) ? 2 : 1))
            return false;
    return true;
}

template<class List> struct SearchRunner {
    const uint8_t *initialBoard = nullptr;
    int attacker = BLACK;
    int rule = RENJU;
    int maxRoutes = 1;
    bool simplify = false;
    SearchContext *ctx = nullptr;
    LegacyTransTable *transTable = nullptr;
    std::vector<std::vector<uint8_t>> routes;
    std::vector<List> candidatesByDepth;
    CandidateBuildScratch buildScratch;
    int rootCandidates = 0;

    bool full() const { return int(routes.size()) >= maxRoutes; }

    void addRoute(const uint8_t *raw, size_t rawSize)
    {
        std::vector<uint8_t> route(raw, raw + rawSize);
        if (simplify)
            route = simplifyOld(initialBoard, attacker, rule, route);
        if (route.empty())
            return;
        if (maxRoutes == 1) {
            routes.clear();
            routes.push_back(std::move(route));
            return;
        }
        for (size_t i = routes.size(); i-- > 0;) {
            if (route.size() < routes[i].size() && routeSubsetByColor(route, routes[i]))
                routes.erase(routes.begin() + i);
            else if (routeSubsetByColor(routes[i], route))
                return;
        }
        auto pos = std::lower_bound(routes.begin(), routes.end(), route.size(), [](const auto &moves, size_t len) {
            return moves.size() < len;
        });
        routes.insert(pos, std::move(route));
    }

    bool dfs(Position &position, int ply, int lastDefense, int center,
             std::array<uint8_t, MAX_ROUTE_PLY + 1> &route, int routeSize,
             bool checked = false,
             size_t probe = size_t(-1))
    {
        if (ctx->aborted || full() || ply >= ctx->maxDepth)
            return false;
        if (!checked && transTable->has(position, ply, &probe))
            return false;

        const int defender = 3 - attacker;
        // The previous attack covered the defender's only winning point,
        // if any. The forced reply can create a counter-four but not a five.
        const Threat counter = ply == 0
            ? scanThreatAll(position, defender, rule)
            : position.policy == &FULL_WINDOW_POLICY
                ? scanThreatThrough(position, lastDefense, defender, rule)
                : scanThreatThroughSingle<false>(position, lastDefense, defender, rule);
        if (counter.hasFive || counter.count >= 2) {
            transTable->store(position, ply);
            return false;
        }
        const int forcedPoint = counter.count == 1 ? counter.points[0] : NIL;

        List &candidates = candidatesByDepth[std::min<size_t>(size_t(ply / 2), candidatesByDepth.size() - 1)];
        if constexpr (std::is_same_v<List, CandidateList>)
            scanCandidates(position, attacker, rule, forcedPoint, center, buildScratch, candidates);
        else
#ifdef VCF_SMP
            scanCandidates<false>(position, attacker, rule, forcedPoint, center, buildScratch, candidates, smpOrder(orderB));
#else
            scanCandidates<false>(position, attacker, rule, forcedPoint, center, buildScratch, candidates);
#endif
        if (ply == 0) {
            rootCandidates = candidates.count;
#ifndef VCF_SMP
            singleSearchDiagnostics.rootCandidates = uint32_t(candidates.count);
#endif
        }
        bool foundAny = false;

        for (int i = 0; i < candidates.count; i++) {
            const auto candidate = candidates.items[i];
            if (full() || ctx->aborted || !ctx->touch(ply + 1))
                break;
#ifndef VCF_SMP
            singleSearchDiagnostics.depthNodes[ply / 2]++;
            singleSearchDiagnostics.maxPly = uint32_t(std::max<int>(singleSearchDiagnostics.maxPly, ply + 1));
            const uint32_t rootStartNodes = ctx->nodes - 1;
            if (ply == 0) {
                ctx->activeRoot = candidate.idx;
                ctx->activeRootStart = rootStartNodes;
            }
#endif
            // Black may be forbidden to defend. Check that reply on the intermediate board.
            const bool pairable = hasReply(candidate) &&
                                  (defender != BLACK || rule != RENJU) && ply + 2 <= ctx->maxDepth;
            if (!pairable)
                position.play(candidate.idx, attacker);
            route[routeSize] = candidate.idx;

            bool terminalWin = wins(candidate);
            bool childWin = false;
            if (hasReply(candidate)) {
                const int defense = replyPoint(candidate);
                if (!pairable && !fullLegal(position, defense, defender, rule)) {
                    terminalWin = true;
                } else if (ply + 2 <= ctx->maxDepth) {
                    if (pairable) {
                        size_t childProbe = size_t(-1);
                        if (tryPair(position, *transTable, ply + 2, ctx->maxDepth,
                                    candidate.idx, defense, attacker, &childProbe)) {
                            route[routeSize + 1] = uint8_t(defense);
                            childWin = dfs(position, ply + 2, defense, candidate.idx,
                                           route, routeSize + 2, true, childProbe);
                            position.pairMove<false>(candidate.idx, defense, attacker);
                        }
                    } else {
                        position.play(defense, defender);
                        route[routeSize + 1] = uint8_t(defense);
                        childWin = dfs(position, ply + 2, defense, candidate.idx,
                                       route, routeSize + 2);
                        position.undo(defense);
                    }
                }
            }

            if (terminalWin) {
                foundAny = true;
                addRoute(route.data(), size_t(routeSize + 1));
            } else if (childWin) {
                foundAny = true;
            }
            if (!pairable)
                position.undo(candidate.idx);
#ifndef VCF_SMP
            if (ply == 0) {
                singleSearchDiagnostics.rootNodes[candidate.idx] += ctx->nodes - rootStartNodes;
                ctx->activeRoot = -1;
            }
#endif

            if (maxRoutes == 1 && foundAny)
                return true;
        }

        if (!foundAny && !ctx->aborted && !full())
            transTable->store(position, ply, probe);
        return foundAny;
    }
};

std::vector<std::vector<uint8_t>> runAtDepth(Position &position,
                                             const uint8_t *initialBoard,
                                             int attacker,
                                             int rule,
                                             int maxRoutes,
                                             bool simplify,
                                             int maxDepth,
                                             uint32_t maxNodes,
                                             SearchContext &ctx,
                                             int &rootCandidates)
{
    ctx.maxDepth = std::clamp(maxDepth, 1, MAX_ROUTE_PLY);
    ctx.maxNodes = std::max<uint32_t>(1, maxNodes);

    const std::vector<uint8_t> immediate = scanWinningMovesAll(position, attacker, rule,
                                                               std::clamp(maxRoutes, 1, 64));
    if (!immediate.empty()) {
        std::vector<std::vector<uint8_t>> routes;
        routes.reserve(immediate.size());
        for (uint8_t move : immediate)
            routes.push_back({move});
        rootCandidates = int(immediate.size());
        ctx.nodes = uint32_t(immediate.size());
        ctx.maxPlySeen = 1;
#ifndef VCF_SMP
        singleSearchDiagnostics.rootCandidates = ctx.nodes;
        singleSearchDiagnostics.maxPly = 1;
        singleSearchDiagnostics.depthNodes[0] = ctx.nodes;
        for (uint8_t idx : immediate)
            singleSearchDiagnostics.rootNodes[idx]++;
#endif
        return routes;
    }

    LegacyTransTable transTable(ctx.maxDepth);
    auto run = [&](auto &runner) {
        runner.initialBoard = initialBoard;
        runner.attacker = attacker;
        runner.rule = rule;
        runner.maxRoutes = std::clamp(maxRoutes, 1, 64);
        runner.simplify = simplify;
        runner.ctx = &ctx;
        runner.transTable = &transTable;
        runner.routes.reserve(runner.maxRoutes);
        runner.candidatesByDepth.resize(size_t(ctx.maxDepth / 2 + 2));
        std::array<uint8_t, MAX_ROUTE_PLY + 1> route {};
        runner.dfs(position, 0, -1, CENTER, route, 0);
