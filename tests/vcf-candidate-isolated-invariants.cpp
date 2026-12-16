// All variants use the same independently compiled candidate reference test.
#include "vcf-bitboard-search-v2.cpp"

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


int main() {
    const int base=vcfBbSearchV2SelfTest();
    if(base) {std::printf("base self-test: %d\n",base);return 1;}
    const int diff=candidateHotPathSelfTest();
    if(diff) {std::printf("candidate reference mismatch: %d\n",diff);return 2;}
    std::printf("CANDIDATE_INVARIANTS_OK 160 boards, 3 rules, 2 sides, 3 forced-point cases\n");
}
