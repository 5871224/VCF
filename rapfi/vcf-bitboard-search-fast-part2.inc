            }
            packedCount[id] = uint8_t(black | (white<<3));
            refresh(id);
        }
    }

    bool empty(int idx) const { return board.empty(idx); }

    uint8_t count(int id, int side) const
    {
        return side == BLACK ? packedCount[id]&7 : packedCount[id]>>3;
    }

    uint8_t opponentCount(int id, int side) const
    {
        return side == BLACK ? packedCount[id]>>3 : packedCount[id]&7;
    }

    void play(int idx, int side)
    {
        board.play(idx, side);
        const auto &transitions=WINDOW_TRANSITIONS[side==BLACK?0:2];
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++)
            applyTransition(WINDOW_TABLE.byPoint[idx][i],transitions);
    }

    void undo(int idx)
    {
        const int side = board.cells[idx];
        if (side!=BLACK && side!=WHITE) return;
        const auto &transitions=WINDOW_TRANSITIONS[side==BLACK?1:3];
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++)
            applyTransition(WINDOW_TABLE.byPoint[idx][i],transitions);
        board.undo(idx);
    }

    template <typename Fn>
    void forEachCategory(int side, int stones, Fn &&fn) const
    {
        if (stones != 3 && stones != 4) return;
        const int categoryIndex = (side == BLACK ? BLACK3 : WHITE3) + stones - 3;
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

// Worker-local, G by default. Only the dedicated benchmark RPC changes this.
int forbiddenBenchmarkVariant = 0;
bool fullLegal(const Position &position, int idx, int side, int rule)
{
    const Board &board=position.board;
    if (!board.empty(idx))
        return false;
    if (rule != RENJU || side != BLACK)
        return true;
    if (forbiddenBenchmarkVariant == 1) {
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
    } else if (forbiddenBenchmarkVariant == 2) {
        // M: query only the windows containing the requested point.
        for (int i=0;i<WINDOW_TABLE.byPointCount[idx];++i) {
            const int id=WINDOW_TABLE.byPoint[idx][i];
            if (position.count(id,WHITE)==0 && position.count(id,BLACK)>=2)
                return vcfIsForbiddenPrechecked(board.cells.data(),idx)==0;
        }
        return true;
    }
    ForbiddenExportResult result {};
    return vcfAnalyzeForbidden(board.cells.data(), idx, rule, 0, &result) != 0 && !result.forbidden;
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

Threat scanThreatAll(const Position &position, int side, int rule)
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

Threat scanThreatThrough(const Position &position, int lastMove, int side, int rule)
{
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

struct CandidateList {
    std::array<Candidate, BOARD_CELLS> items {};
    int count = 0;

    Candidate *begin() { return items.data(); }
    Candidate *end() { return items.data() + count; }
    const Candidate *begin() const { return items.data(); }
    const Candidate *end() const { return items.data() + count; }
};

struct CandidateBuildScratch {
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

void scanCandidates(Position &position,
                    int attacker,
                    int rule,
                    int forcedPoint,
                    int center,
                    CandidateBuildScratch &scratch,
                    CandidateList &candidates)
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
        const int categoryIndex=(attacker==BLACK?BLACK3:WHITE3)+stones-3;
        for (int i=0;i<WINDOW_TABLE.byPointCount[forcedPoint];++i) {
            const int id=WINDOW_TABLE.byPoint[forcedPoint][i];
            if (position.category[id]==categoryIndex) fn(id);
        }
    };
    forCandidateCategory(4, [&](int id) {
        const Window &window = WINDOW_TABLE.windows[id];
        if (!exactWindowAllowed(position.board, window, attacker, rule))
            return;
        const int attack = firstEmpty(position.board, window);
        if (attack >= BOARD_CELLS || (forcedPoint < BOARD_CELLS && attack != forcedPoint))
            return;
        touch(attack).immediate = true;
    });

    forCandidateCategory(3, [&](int id) {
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

    for (int i = 0; i < touchedCount; i++) {
        const int idx = scratch.touched[i];
        const CandidateAcc acc = scratch.acc[idx];
        // Reset only entries used by this scan; no 225-entry clear per node.
        scratch.acc[idx] = CandidateAcc {};
        if (!position.empty(idx) || (!acc.immediate && !fullLegal(position, idx, attacker, rule)))
            continue;
        Candidate &candidate = candidates.items[candidates.count++];
        candidate = Candidate {};
        candidate.idx = uint8_t(idx);
        candidate.immediate = acc.immediate;
        candidate.defenseCount = acc.defenseCount;
        candidate.defenses = acc.defenses;
    }

    for (int i = 0; i < candidates.count; i++) {
