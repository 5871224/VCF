    bool empty(int idx) const { return board.empty(idx); }

    uint8_t count(int id, int side) const
    {
        return side == BLACK ? packedCount[id]&7 : packedCount[id]>>3;
    }

    uint8_t opponentCount(int id, int side) const
    {
        return side == BLACK ? packedCount[id]>>3 : packedCount[id]&7;
    }

    template <bool put, bool prepared = false> void pairMove(int a, int b, int side)
    {
        const auto &c = pairTable.plans[pairTable.index[a][b]];
        if (put && !prepared) {
            board.play(a, side);
            board.play(b, 3 - side);
        }
        const auto &ta = policy->transitions[(side == BLACK ? 0 : 2) + !put];
        const auto &tb = policy->transitions[(side == BLACK ? 2 : 0) + !put];
        int k = 0;
        for (; k < c.attackEnd; k++)
            applyTransition(c.ids[k], ta);
        for (; k < c.defenseEnd; k++)
            applyTransition(c.ids[k], tb);
        for (; k < c.total; k++) {
            int id = c.ids[k]; // One black and one white stone, packed into adjacent 3-bit counts.
            packedCount[id] += put ? 9 : -9;
            setCategory(id, put ? NO_CATEGORY : policy->category[packedCount[id]]);
        }
        if (!put) {
            board.undoPair(a, b, side);
        }
    }
    void play(int idx, int side)
    {
        board.play(idx, side);
        const auto &transitions=policy->transitions[side==BLACK?0:2];
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++)
            applyTransition(WINDOW_TABLE.byPoint[idx][i],transitions);
    }

    void undo(int idx)
    {
        const int side = board.cells[idx];
        if (side!=BLACK && side!=WHITE) return;
        const auto &transitions=policy->transitions[side==BLACK?1:3];
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++)
            applyTransition(WINDOW_TABLE.byPoint[idx][i],transitions);
        board.undo(idx);
    }

    template <typename Fn>
    void forEachCategory(int side, int stones, Fn &&fn) const
    {
        const int categoryIndex = (side == BLACK ? 0 : 3) + stones - 3;
        for (int word = 0; word < WINDOW_BIT_WORDS; word++) {
            uint64_t bits = active[categoryIndex][word];
            while (bits) {
                const int bit = ctz64(bits);
                const int id = word * 64 + bit;
                if (id < WINDOW_TABLE.count)
                    fn(id);
                bits &= bits - 1;
            }
        }
    }
};

// -1: production defaults (L for single VCF, original G otherwise).
// Explicit G/L/M overrides are used only by the dedicated benchmark RPC.
int forbiddenBenchmarkVariant = -1;
bool fullLegal(const Position &position, int idx, int side, int rule)
{
    const Board &board=position.board;
    if (!board.empty(idx))
        return false;
    if (rule != RENJU || side != BLACK)
        return true;
    const int variant = forbiddenBenchmarkVariant >= 0 ? forbiddenBenchmarkVariant
        : (position.policy == &FULL_WINDOW_POLICY ? 0 : 1);
    if (variant == 1) {
        // L: four centered windows, edge fallback to G.
        if (idx%15>=2 && idx%15<=12 && idx/15>=2 && idx/15<=12) {
            unsigned count=0;
            for (auto id:WINDOW_TABLE.centered[idx]) {
                count+=position.count(id,BLACK);
                if (count>=2)
                    return vcfIsForbiddenPrechecked(board.cells.data(),idx)==0;
            }
            return true;
        }
    } else if (variant == 2) {
        // M: query only the windows containing the requested point.
        for (int i=0;i<WINDOW_TABLE.byPointCount[idx];++i) {
            const int id=WINDOW_TABLE.byPoint[idx][i];
            if (position.count(id,WHITE)==0 && position.count(id,BLACK)>=2)
                return vcfIsForbiddenPrechecked(board.cells.data(),idx)==0;
        }
        return true;
    }
    return vcfIsForbiddenForSearch(board.cells.data(), idx) == 0;
}

int firstEmpty(const Board &board, const Window &window)
{
    for (uint8_t idx : window.points)
        if (board.cells[idx] == EMPTY)
            return idx;
    return NIL;
}

struct Threat {
    bool hasFive = false;
    uint8_t count = 0;
    std::array<uint8_t, 2> points {NIL, NIL};

    bool contains(int idx) const
    {
        for (int i = 0; i < count; i++)
            if (points[i] == idx)
                return true;
        return false;
    }

    void add(int idx)
    {
        if (contains(idx))
            return;
        if (count < 2)
            points[count++] = uint8_t(idx);
    }
};

void scanThreatWindow(const Position &position, int id, int side, int rule, Threat &threat)
{
    const Window &window = WINDOW_TABLE.windows[id];
    if (!exactWindowAllowed(position.board, window, side, rule))
        return;
    const int stones = position.count(id, side);
    if (position.opponentCount(id, side) != 0)
        return;
    if (stones == 5) {
        threat.hasFive = true;
        return;
    }
    if (stones != 4 || threat.count >= 2)
        return;
    const int idx = firstEmpty(position.board, window);
    // An unobstructed exact-five completion is legal under Renju even
    // if another direction would otherwise be forbidden.
    if (idx < BOARD_CELLS && !threat.contains(idx))
        threat.add(idx);
}

Threat scanThreatAllSingle(const Position &position, int side, int rule)
{
    Threat threat;
    // Five-stone windows are terminal, not active VCF categories.
    // Search the existing packed counts only at the root (also supports
    // arbitrary imported positions and scanPoints' temporary moves).
    const uint8_t packedFive = side == BLACK ? 5 : (5 << 3);
    const uint8_t *cursor = position.packedCount.data();
    const uint8_t *end = cursor + position.packedCount.size();
    while (cursor < end) {
        const auto *hit = static_cast<const uint8_t *>(
            std::memchr(cursor, packedFive, size_t(end - cursor)));
        if (!hit) break;
        const int id = int(hit - position.packedCount.data());
        scanThreatWindow(position, id, side, rule, threat);
        if (threat.hasFive) break;
        cursor = hit + 1;
    }
    if (threat.hasFive)
        return threat;
    position.forEachCategory(side, 4, [&](int id) {
        if (threat.count < 2)
            scanThreatWindow(position, id, side, rule, threat);
    });
    return threat;
}


struct LastRayBits {
    std::array<uint64_t,BIT_WORDS> mask {};
    uint8_t length=0, first=0, last=0;
};
constexpr auto LAST_RAY_BITS=[] {
    std::array<std::array<LastRayBits,8>,BOARD_CELLS> table {};
    for(int idx=0;idx<BOARD_CELLS;++idx) for(int d=0;d<4;++d)
        for(int ray=0;ray<2;++ray) {
            auto &r=table[idx][d*2+ray];
            const int sign=ray==0?1:-1;
            r.first=r.last=uint8_t(idx>>6);
            for(int k=1;k<=5;++k) {
                const int x=idx%BOARD_SIZE+sign*k*DX[d],y=idx/BOARD_SIZE+sign*k*DY[d];
                if(x<0||x>=BOARD_SIZE||y<0||y>=BOARD_SIZE) break;
                const int p=y*BOARD_SIZE+x,w=p>>6;
                r.mask[w]|=uint64_t(1)<<(p&63);
                if(w<r.first)r.first=uint8_t(w);
                if(w>r.last)r.last=uint8_t(w);
                ++r.length;
            }
        }
    return table;
}();
inline int occupiedRay(const std::array<uint64_t,BIT_WORDS> &bits,
                       const LastRayBits &r,int idx,int step)
{
    if(step>0) {
        for(int w=r.first;w<=r.last;++w) {
            const uint64_t missing=r.mask[w]&~bits[w];
            if(missing)return (w*64+ctz64(missing)-idx)/step-1;
        }
    } else {
        for(int w=r.last;w>=r.first;--w) {
            const uint64_t missing=r.mask[w]&~bits[w];
            if(missing)return (idx-(w*64+msb64(missing)))/(-step)-1;
        }
    }
    return r.length;
}
bool fiveThroughLastMove(const Board &board,int idx,int side,int rule)
{
    const auto &bits=side==BLACK?board.black:board.white;
    const bool exact=checksOverline(side,rule);
    constexpr int step[4]={1,BOARD_SIZE,BOARD_SIZE+1,1-BOARD_SIZE};
    for(int d=0;d<4;++d) {
        const auto &r=LAST_RAY_BITS[idx];
        const int a=occupiedRay(bits,r[2*d],idx,step[d]);
        const int total=1+a+(a>=5?0:occupiedRay(bits,r[2*d+1],idx,-step[d]));
        if(exact?total==5:total>=5)return true;
    }
    return false;
}


template<bool checkFive = true>
Threat scanThreatThroughSingle(const Position &position, int lastMove, int side, int rule)
{
    Threat threat;
    if (lastMove < 0 || lastMove >= BOARD_CELLS || position.board.cells[lastMove] != side)
        return threat;
    if (checkFive && fiveThroughLastMove(position.board,lastMove,side,rule)) {
        threat.hasFive=true;
        return threat;
    }
    // Keep the original window iteration order for four/forced-defense
    // points. Only four-stone windows need the existing detailed check.
    const uint8_t four=side==BLACK?BLACK4:WHITE4;
    const int n=WINDOW_TABLE.byPointCount[lastMove];
    for(int i=0;i<n;++i) {
        const int id=WINDOW_TABLE.byPoint[lastMove][i];
        if(position.category[id]!=four) continue;
        const Window &window=WINDOW_TABLE.windows[id];
        if (!exactWindowAllowed(position.board,window,side,rule)) continue;
        for (uint8_t point:window.points)
            if (position.board.cells[point]==EMPTY) {
                threat.add(point);
                break;
            }
        if(threat.count>=2) break;
    }
    return threat;
}


Threat scanThreatAll(const Position &position, int side, int rule)
{
    if(position.policy!=&FULL_WINDOW_POLICY) return scanThreatAllSingle(position,side,rule);
    Threat threat;
    position.forEachCategory(side, 5, [&](int id) {
        if (!threat.hasFive)
            scanThreatWindow(position, id, side, rule, threat);
    });
    if (threat.hasFive)
        return threat;
    position.forEachCategory(side, 4, [&](int id) {
        if (threat.count < 2)
            scanThreatWindow(position, id, side, rule, threat);
    });
    return threat;
}

Threat scanThreatThrough(const Position &position, int lastMove, int side, int rule)
{
    if(position.policy!=&FULL_WINDOW_POLICY) return scanThreatThroughSingle(position,lastMove,side,rule);
    Threat threat;
    if (lastMove < 0 || lastMove >= BOARD_CELLS || position.board.cells[lastMove] != side)
        return threat;
    const int n = WINDOW_TABLE.byPointCount[lastMove];
    for (int i = 0; i < n; i++) {
        scanThreatWindow(position, WINDOW_TABLE.byPoint[lastMove][i], side, rule, threat);
        if (threat.hasFive || threat.count >= 2)
            break;
    }
    return threat;
}

std::vector<uint8_t> scanWinningMovesAll(const Position &position, int side, int rule, int limit)
{
    std::array<uint8_t, BOARD_CELLS> seen {};
    std::vector<uint8_t> moves;
    moves.reserve(std::min(limit, BOARD_CELLS));
    position.forEachCategory(side, 4, [&](int id) {
        if (int(moves.size()) >= limit)
            return;
        const Window &window = WINDOW_TABLE.windows[id];
        if (!exactWindowAllowed(position.board, window, side, rule))
            return;
        const int idx = firstEmpty(position.board, window);
        if (idx < BOARD_CELLS && !seen[idx]) {
            seen[idx] = 1;
            moves.push_back(uint8_t(idx));
        }
    });
    return moves;
}

struct CandidateAcc {
    bool used = false;
    bool immediate = false;
    uint8_t defenseCount = 0;
    std::array<uint8_t, 2> defenses {NIL, NIL};

    void addDefense(int idx)
    {
        for (int i = 0; i < defenseCount; i++)
            if (defenses[i] == idx)
                return;
        if (defenseCount < 2)
            defenses[defenseCount++] = uint8_t(idx);
    }
};

struct Candidate {
    uint8_t idx = NIL;
    uint8_t defenseCount = 0;
    std::array<uint8_t, 2> defenses {NIL, NIL};
    uint8_t directionScore = 0;
    bool immediate = false;
};

// After the root win check, every single-search attack has a reply or wins.
struct SingleCandidate {
    uint8_t idx;
    uint8_t defense; // NIL means at least two distinct winning points.
    uint8_t score;
};
static_assert(sizeof(SingleCandidate) == 3);

template<class Entry> struct CandidateBuffer {
    // scanCandidates writes [0,count) before any read; avoid zeroing 225 slots per depth.
    CandidateBuffer() {}
    std::array<Entry, BOARD_CELLS> items;
    int count = 0;

    Entry *begin() { return items.data(); }
    Entry *end() { return items.data() + count; }
    const Entry *begin() const { return items.data(); }
    const Entry *end() const { return items.data() + count; }
};

using CandidateList = CandidateBuffer<Candidate>;
using SingleList = CandidateBuffer<SingleCandidate>;

inline bool wins(const Candidate &c) { return c.immediate || c.defenseCount >= 2; }
inline bool wins(const SingleCandidate &c) { return c.defense == NIL; }
inline bool hasReply(const Candidate &c) { return !c.immediate && c.defenseCount == 1; }
inline bool hasReply(const SingleCandidate &c) { return c.defense != NIL; }
inline int replyPoint(const Candidate &c) { return c.defenses[0]; }
inline int replyPoint(const SingleCandidate &c) { return c.defense; }

// The attack and reply are the two empty cells of one exact five-cell window.
// On a 15x15 board the four strides (1, 15, 16, 14) have disjoint multiples 1..4.
constexpr auto FOUR_DIRECTION = [] {
    std::array<uint8_t, 4 * (BOARD_SIZE + 1) + 1> directions {};
    for (int d = 0; d < 4; ++d) {
        const int stride = DX[d] + BOARD_SIZE * DY[d];
        for (int i = 1; i <= 4; ++i)
            directions[i * (stride < 0 ? -stride : stride)] = uint8_t(d);
    }
    return directions;
}();

inline bool legalBlackFour(const Position &position, int attack, int defense)
{
    // Multiple replies can be a same-line double four. Preserve G/L/M benchmarks.
    if (defense == NIL || forbiddenBenchmarkVariant >= 0)
        return fullLegal(position, attack, BLACK, RENJU);
    return !vcfForbiddenOnFour(position.board.cells.data(), attack,
                               FOUR_DIRECTION[std::abs(attack - defense)]);
}

struct CandidateBuildScratch {
    // Single search: zero is unseen, 1..225 encode defense + 1, NIL means multiple defenses.
    std::array<uint8_t, BOARD_CELLS> reply {};
    std::array<CandidateAcc, BOARD_CELLS> acc {};
    std::array<uint8_t, BOARD_CELLS> touched {};
 };

int distanceKey(int idx, int center)
{
    const int dx = idx % BOARD_SIZE - center % BOARD_SIZE;
    const int dy = idx / BOARD_SIZE - center / BOARD_SIZE;
    return dx * dx + dy * dy;
}

// 各方向只計算最佳的五格視窗，避免同一方向的重疊視窗重複加分。
// 直接讀取原盤面既有棋型計數；不暫時落子，也不更新 bitboard/hash/棋型快取。
uint8_t candidateDirectionStoneScore(const Position &position, int idx, int attacker, int rule)
{
    std::array<uint8_t, 4> bestByDirection {};
    const int n = WINDOW_TABLE.byPointCount[idx];
    for (int i = 0; i < n; i++) {
        const int id = WINDOW_TABLE.byPoint[idx][i];
        const Window &window = WINDOW_TABLE.windows[id];
        if (position.opponentCount(id, attacker) != 0
            || !exactWindowAllowed(position.board, window, attacker, rule))
            continue;
        bestByDirection[window.direction] = std::max(
            bestByDirection[window.direction], position.count(id, attacker));
    }
    return uint8_t(bestByDirection[0] + bestByDirection[1]
                 + bestByDirection[2] + bestByDirection[3]);
}

// Each unblocked window contributes the base plus its attacker count.
constexpr auto windowWeights = [] {
    std::array<std::array<uint8_t, 64>, 2> weights {};
    for (int i = 0; i <= 5; ++i) {
        weights[0][i] = 1 + i;
        weights[1][i << 3] = 1 + i;
    }
    return weights;
}();
uint8_t windowScore(const Position &p, int idx, int side)
{
    const auto &weights = windowWeights[side == WHITE];
    unsigned total = 0;
    for (int i = 0; i < WINDOW_TABLE.byPointCount[idx]; ++i)
        total += weights[p.packedCount[WINDOW_TABLE.byPoint[idx][i]]];
    return uint8_t(total);
}
// k = 1. The constant offset preserves ordering and keeps the byte score
// nonnegative. At most 20 windows contribute at most 5 each at an empty point.
inline uint8_t singleOrderScore(const Position &position, int idx, int attacker, int center)
{
    const int dx = std::abs(idx % BOARD_SIZE - center % BOARD_SIZE);
    const int dy = std::abs(idx / BOARD_SIZE - center / BOARD_SIZE);
    return uint8_t(windowScore(position, idx, attacker) + BOARD_SIZE - 1 - std::max(dx, dy));
}

// A shared attack/defence window is blocked after the reply. Count its
// original value once with the other defence windows.
struct PairWeights {
    int8_t gain[2][64]{};
    int8_t loss[2][64]{};

    constexpr PairWeights(std::array<int, 5> values)
    {
        for (int side = 0; side < 2; ++side) {
            for (int n = 0; n < 5; ++n) {
                const int packed = side ? n << 3 : n;
                loss[side][packed] = values[n];
                if (n < 4) gain[side][packed] = values[n+1] - values[n];
            }
        }
    }
};

constexpr PairWeights orderG({1, 4, 16, 64, 0});
constexpr PairWeights orderC({0, 1, 4, 16, 0});
constexpr PairWeights orderB({0, 1, 2, 4, 0});

inline int pairOrderDelta(const Position &p, const SingleCandidate &move,
                          int attacker, const PairWeights &weights)
{
    if (wins(move)) return 0;
    const auto &plan = pairTable.plans[pairTable.index[move.idx][move.defense]];
    const auto &gain = weights.gain[attacker == WHITE];
    const auto &loss = weights.loss[attacker == WHITE];
    int delta = 0, j = 0;
    for (; j < plan.attackEnd; ++j)
        delta += gain[p.packedCount[plan.ids[j]]];
    for (; j < plan.total; ++j)
        delta -= loss[p.packedCount[plan.ids[j]]];
    return delta;
}

int distanceRadiusV1(int phase, int candidateCount)
{
    // Exploratory ranges inspired by VCF Helper's staged distance concept;
    // not claimed to be a literal reproduction of its proprietary engine.
    if (phase >= 2) return 9;
    int base = candidateCount > 20 ? 2 : candidateCount > 2 ? 4 : 5;
    return phase == 1 ? std::min(9, base + 2) : base;
}

bool distanceAllowedV1(int candidate, int previousAttack, int radius)
{
    const int dx = std::abs(candidate % BOARD_SIZE - previousAttack % BOARD_SIZE);
    const int dy = std::abs(candidate / BOARD_SIZE - previousAttack / BOARD_SIZE);
    return std::max(dx, dy) <= radius;
}

// K5: freeze the radius before compaction. The first move, forced
// counters and winning moves are exempt from distance pruning.
inline void filterByDistance(SingleList &moves, int center, int phase)
{
    const int radius = distanceRadiusV1(phase, moves.count);
    int kept = 0;
    for (const auto move : moves)
        if (wins(move) || distanceAllowedV1(move.idx, center, radius))
            moves.items[kept++] = move;
    moves.count = kept;
}

template<class Compare>
inline void sortSingleCandidates(SingleList &candidates, Compare before)
{
    // Candidate lists are normally tiny; avoid the generic sort overhead
    // while retaining O(n log n) behavior for unusually dense positions.
    if (candidates.count <= 64) {
        for (int i = 1; i < candidates.count; ++i) {
            const SingleCandidate item = candidates.items[i];
            int j = i;
            while (j && before(item, candidates.items[j - 1])) {
                candidates.items[j] = candidates.items[j - 1];
                --j;
            }
            candidates.items[j] = item;
        }
    } else {
        std::sort(candidates.begin(), candidates.end(), before);
    }
}

// Only a search that checked root wins and forced every unique reply
// may skip immediate wins. Validation and arbitrary boards need both scans.
template<bool checkImmediate = true, class List>
void scanCandidates(Position &position,
                    int attacker,
                    int rule,
                    int forcedPoint,
                    int center,
                    CandidateBuildScratch &scratch,
                    List &candidates,
                    const PairWeights &weights = orderB,
                    int distancePhase = -1)
{
    int touchedCount = 0;
    candidates.count = 0;

    auto touch = [&](int idx) -> CandidateAcc & {
        if (!scratch.acc[idx].used)
            scratch.touched[touchedCount++] = uint8_t(idx);
        scratch.acc[idx].used = true;
        return scratch.acc[idx];
    };

    // Forced counters can only be played at the one forced intersection.
    // byPoint preserves the ascending window-id order of active-bit scans.
    auto forCandidateCategory = [&](int stones, auto &&fn) {
        if (forcedPoint >= BOARD_CELLS) {
            position.forEachCategory(attacker, stones, fn);
            return;
        }
        const int categoryIndex=(attacker==BLACK?0:3)+stones-3;
        for (int i=0;i<WINDOW_TABLE.byPointCount[forcedPoint];++i) {
            const int id=WINDOW_TABLE.byPoint[forcedPoint][i];
            if (position.category[id]==categoryIndex) fn(id);
        }
    };
    if constexpr (checkImmediate) {
        forCandidateCategory(4, [&](int id) {
            const Window &window = WINDOW_TABLE.windows[id];
            if (!exactWindowAllowed(position.board, window, attacker, rule))
                return;
            const int attack = firstEmpty(position.board, window);
            if (attack >= BOARD_CELLS || (forcedPoint < BOARD_CELLS && attack != forcedPoint))
                return;
            touch(attack).immediate = true;
        });
}

    forCandidateCategory(3, [&](int id) {
        const Window &window = WINDOW_TABLE.windows[id];
        if (!exactWindowAllowed(position.board, window, attacker, rule))
            return;
        unsigned mask = 0;
        for (unsigned i = 0; i < 5; ++i)
            mask |= unsigned(position.board.cells[window.points[i]] == EMPTY) << i;
        const unsigned rest = mask & (mask - 1);
        if (!rest || (rest & (rest - 1))) return;
        const uint8_t empties[] = {window.points[ctz64(mask)], window.points[ctz64(rest)]};
        for (int e = 0; e < 2; e++) {
            const int attack = empties[e];
            if (forcedPoint < BOARD_CELLS && attack != forcedPoint)
                continue;
            if constexpr (!checkImmediate) {
                auto &reply = scratch.reply[attack];
                const uint8_t encoded = empties[1 - e] + 1;
                if (!reply) {
                    scratch.touched[touchedCount++] = uint8_t(attack);
                    reply = encoded;
                } else if (reply != encoded)
                    reply = NIL;
            } else {
                touch(attack).addDefense(empties[1 - e]);
            }
        }
    });

    for (int i = 0; i < touchedCount; i++) {
        const int idx = scratch.touched[i];
        // Clear each touched entry before any legality check can skip it.
        if constexpr (!checkImmediate) {
            const uint8_t reply = std::exchange(scratch.reply[idx], uint8_t(0));
            const uint8_t defense = reply == NIL ? NIL : reply - 1;
            if (attacker == BLACK && rule == RENJU && !legalBlackFour(position, idx, defense))
                continue;
            candidates.items[candidates.count++] = {uint8_t(idx), defense, 0};
        } else {
            const CandidateAcc acc = std::exchange(scratch.acc[idx], CandidateAcc {});
            if (!acc.immediate && attacker == BLACK && rule == RENJU
                && !legalBlackFour(position, idx, acc.defenseCount == 1 ? acc.defenses[0] : NIL))
                continue;
            Candidate &candidate = candidates.items[candidates.count++];
            candidate = Candidate {};
            candidate.idx = uint8_t(idx);
            candidate.immediate = acc.immediate;
            candidate.defenseCount = acc.defenseCount;
            candidate.defenses = acc.defenses;
        }
    }

    if constexpr (!checkImmediate) {
        if (distancePhase >= 0 && forcedPoint == NIL)
            filterByDistance(candidates, center, distancePhase);
        if (candidates.count < 2) return;
        // One signed value per legal attack, outside the per-depth buffer.
        int delta[BOARD_CELLS];
        int16_t secondary[BOARD_CELLS];
#ifndef VCF_SMP
        uint16_t distanceRank[BOARD_CELLS];
#endif
        auto tieScore = [&](int idx) {
            auto &value = secondary[idx];
            if (value < 0)
                value = singleOrderScore(position, idx, attacker, center);
            return value;
        };
#ifndef VCF_SMP
        auto distance = [&](int idx) {
            auto &value = distanceRank[idx];
            if (value == UINT16_MAX)
                value = uint16_t(distanceKey(idx, center));
            return value;
        };
#endif
        for (auto &c : candidates) {
            delta[c.idx] = pairOrderDelta(position, c, attacker, weights);
            secondary[c.idx] = -1;
#ifndef VCF_SMP
            distanceRank[c.idx] = UINT16_MAX;
#endif
        }
#ifdef VCF_SMP
        const auto distance = [center](int idx) { return distanceKey(idx, center); };
#endif
        const auto before = [&](const SingleCandidate &a, const SingleCandidate &b) {
            if (wins(a) != wins(b)) return wins(a);
            if (delta[a.idx] != delta[b.idx]) return delta[a.idx] > delta[b.idx];
            const auto sa = tieScore(a.idx), sb = tieScore(b.idx);
            if (sa != sb) return sa > sb;
            const int da = distance(a.idx), db = distance(b.idx);
            return da != db ? da < db : a.idx < b.idx;
        };
        sortSingleCandidates(candidates, before);
    } else {
        for (int i = 0; i < candidates.count; i++) {
