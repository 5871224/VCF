// Test-only translation unit: exercise exact production internals, never linked into timed Wasm.
#include "vcf-bitboard-search-v2.cpp"
#include <cstdlib>

static uint32_t rng=0xa123bc45;
static uint32_t random32() { rng^=rng<<13; rng^=rng>>17; rng^=rng<<5; return rng; }

static bool equalPosition(const Position &a,const Position &b) {
    if(a.board.cells!=b.board.cells || a.board.black!=b.board.black ||
       a.board.white!=b.board.white || a.board.hash!=b.board.hash ||
       a.category!=b.category || a.active!=b.active) return false;
    for(int id=0;id<WINDOW_COUNT;++id)
        for(int side:{BLACK,WHITE})
            if(a.count(id,side)!=b.count(id,side)) return false;
    return true;
}

// All 21 possible count states and every legal one-stone transition,
// exercised on each direction at edge and center windows.
static int exhaustiveTransitions() {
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
                if(!equalPosition(p,reference)) return 2;
                const int nb=b+(side==BLACK?(play?1:-1):0);
                const int nw=white+(side==WHITE?(play?1:-1):0);
                if(p.category[id]!=classifyWindow(nb,nw)) return 3;
                if(play) p.undo(idx); else p.play(idx,side);
                reference.load(board.data());
                if(!equalPosition(p,reference)) return 4;
                ++cases;
            }
        }
    }
    std::printf("EXHAUSTIVE_TRANSITIONS_OK cases=%u\n",cases);
    return 0;
}

int main() {
    if(exhaustiveTransitions()!=0) return 11;
    if(vcfBbSearchV2SelfTest()!=0) return 1;
    uint64_t transitions=0;
    // Rebuild after every random mutation, and compare all count arrays,
    // category bitsets, both board masks, cells and Zobrist hash.
    for(int trial=0;trial<80;++trial) {
        std::array<uint8_t,BOARD_CELLS> initial {};
        for(auto &c:initial) { auto n=random32()%12; c=n<2?BLACK:n<4?WHITE:EMPTY; }
        Position p, reference;
        p.load(initial.data());
        std::vector<int> stack;
        for(int step=0;step<500;++step) {
            if(!stack.empty() && (random32()%3==0)) {
                p.undo(stack.back());stack.pop_back();
            } else {
                int idx=random32()%BOARD_CELLS;
                for(int n=0;n<BOARD_CELLS && !p.empty(idx);++n) idx=(idx+1)%BOARD_CELLS;
                if(!p.empty(idx)) continue;
                p.play(idx,1+random32()%2);
                stack.push_back(idx);
            }
            reference.load(p.board.cells.data());
            if(!equalPosition(p,reference)) return 2;
            ++transitions;
        }
        while(!stack.empty()) {p.undo(stack.back());stack.pop_back();}
        reference.load(initial.data());
        if(!equalPosition(p,reference)) return 3;
    }
    using TT=std::VcfSingleFourWayTransTableV5<CompactPosition,CompactPositionHasher>;
    if(!TT::configureExponent(18)) return 4;
    std::array<CompactPosition,7> keys{};
    // Same hash => same bucket & tag; exact board masks must distinguish.
    for(unsigned i=0;i<keys.size();++i) {keys[i].hash=0x123456789abcdef0ull;keys[i].black[0]=1ull<<i;}
    for(int session=0;session<3;++session) {
        TT t, other;
        for(auto &key:keys) if(t.find(key)!=t.end()) return 5;
        for(int i=0;i<4;++i) {
            t.insert(keys[i]);
            for(int j=0;j<=i;++j) if(other.find(keys[j])==other.end()) return 6;
            for(int j=i+1;j<7;++j) if(t.find(keys[j])!=t.end()) return 7;
        }
        t.insert(keys[0]); // duplicate cannot consume replacement slot
        t.insert(keys[4]); // victim 0
        t.insert(keys[5]); // victim 1
        if(t.find(keys[0])!=t.end() || t.find(keys[1])!=t.end() || t.find(keys[6])!=t.end()) return 8;
        for(int i=2;i<=5;++i) if(t.find(keys[i])==t.end()) return 9;
        const auto counts=TT::readTelemetry();
        if(counts.writes!=6 || counts.replacements!=2) return 10;
    }
    std::printf("INVARIANTS_OK transitions=%llu exact_collision_generation_eviction=ok\n",
                static_cast<unsigned long long>(transitions));
}
