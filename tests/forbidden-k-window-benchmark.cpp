// Native-only G/K/L/M/N/O benchmark. Include search TU to exercise actual Position.
#include "vcf-bitboard-search-v2.cpp"
#include <random>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <iomanip>
using TestBoard = std::array<uint8_t,225>;
static void require(bool b){if(!b)throw std::runtime_error("benchmark mismatch");}
static uint64_t mixBench(uint64_t h,uint64_t v){return (h^v)*1099511628211ull;}
static TestBoard fixture(bool mirror){
    TestBoard b{};
    const std::string colors[2]={
      "G15 J15 O15 B14 F14 L14 M14 A13 G13 J12 M12 O12 P12 P11 C10 H10 P9 A8 C8 H8 N8 F7 P7 A6 L6 L5 A4 C4 K4 O4 F3 B2 C2 F2 L2 N2 O2 E1 G1 J1 O1",
      "A15 D15 F15 M15 N15 A14 C14 E14 H14 K14 C13 D13 L13 A12 A11 K11 A10 K10 A9 G8 K8 L7 M7 B6 C6 F6 H6 K6 B5 M5 G4 P4 D3 J3 K3 H2 J2 P2 B1 M1 N1"};
    for(int side=1;side<=2;side++){
        std::istringstream in(colors[side-1]);std::string p;
        while(in>>p){int x=int(std::string("ABCDEFGHJKLMNOP").find(p[0]));int y=15-std::stoi(p.substr(1));
            if(x<0||x>=15||y<0||y>=15)std::abort();
            if(mirror)x=14-x;
            b[y*15+x]=side;
        }
    }
    return b;
}
static std::mt19937 rng(20261216);
static bool legalG(const Position& p,int idx,int side=1,int rule=2){
    if(!p.empty(idx))return false;
    if(side!=1||rule!=2)return true;
    ForbiddenExportResult r{};
    return vcfAnalyzeForbidden(p.board.cells.data(),idx,rule,0,&r)&&!r.forbidden;
}
static TestBoard generate(int n,bool blackOnly){
    TestBoard b{};Position p;p.load(b.data());
    for(int i=0;i<n;++i){
        int side=blackOnly?1:i%2+1; bool ok=false;
        for(int j=0;j<5000;++j){
            int k=rng()%225;
            if(!p.empty(k)||(!blackOnly&&!legalG(p,k,side)))continue;
            // Exclude five-or-longer positions.
            bool five=false;
            for(int d=0;d<4;++d){int count=1;
                for(int sign:{-1,1}){int x=k%15+sign*DX[d],y=k/15+sign*DY[d];
                    while(x>=0&&x<15&&y>=0&&y<15&&p.board.cells[y*15+x]==side){
                        ++count;x+=sign*DX[d];y+=sign*DY[d];
                    }
                }
                five|=count>=5;
            }
            if(five)continue;
            p.play(k,side);ok=true;break;
        }
        require(ok);
    }
    return p.board.cells;
}
// Static geometry only: no new work during play or undo.
#ifdef VCF_BENCH_WINDOW_M
using CandidateMask=std::array<uint64_t,4>;
static const auto WINDOW_MASKS=[]{
    std::array<CandidateMask,WINDOW_COUNT> masks{};
    for(int id=0;id<WINDOW_TABLE.count;++id)
        for(unsigned idx:WINDOW_TABLE.windows[id].points)
            masks[id][idx>>6]|=uint64_t(1)<<(idx&63);
    return masks;
}();
static CandidateMask candidatesM(const Position& p){
    CandidateMask mask{};
#ifdef VCF_BENCH_WINDOW_N
    for(int word=0;word<WINDOW_BIT_WORDS;++word){
        uint64_t bits=p.active[BLACK2][word]|p.active[BLACK3][word]|p.active[BLACK4][word];
        while(bits){
            const int id=word*64+ctz64(bits);
            for(int w=0;w<4;++w)mask[w]|=WINDOW_MASKS[id][w];
            bits&=bits-1;
        }
    }
#else
    for(int id=0;id<WINDOW_TABLE.count;++id)
        if(p.whiteCount[id]==0&&p.blackCount[id]>=2)
            for(int w=0;w<4;++w)mask[w]|=WINDOW_MASKS[id][w];
#endif
    for(int w=0;w<4;++w)mask[w]&=~(p.board.black[w]|p.board.white[w]);
    return mask;
}
static bool maskContains(const CandidateMask& mask,int idx){
    return (mask[idx>>6]>>(idx&63))&1;
}
static bool preciseLegalM(const Position& p,int idx){
    ForbiddenExportResult r{};
    return vcfAnalyzeForbiddenPrechecked(p.board.cells.data(),idx,2,0,&r)&&!r.forbidden;
}
#endif
static bool passes(const Position& p,int k){
#ifdef VCF_BENCH_WINDOW_M
    for(int i=0;i<WINDOW_TABLE.byPointCount[k];++i){
        int id=WINDOW_TABLE.byPoint[k][i];
        if(p.whiteCount[id]==0&&p.blackCount[id]>=2)return true;
    }
    return false;
#else
    unsigned nearby=0;
    for(int d=0;d<4;++d)for(int z:{-2,-1,1,2}){
        int x=k%15+z*DX[d],y=k/15+z*DY[d];
        if(x>=0&&x<15&&y>=0&&y<15&&p.board.cells[y*15+x]==1)++nearby;
    }
    return nearby>=2;
#endif
}
static uint64_t judge(const Position& p,int emptyCount){
#ifdef VCF_BENCH_WINDOW_M
    auto mask=candidatesM(p);
    uint64_t legal=emptyCount;
    for(int w=0;w<4;++w){
        uint64_t bits=mask[w];
        while(bits){
            int k=64*w+__builtin_ctzll(bits);
            legal-=!preciseLegalM(p,k);
            bits&=bits-1;
        }
    }
    return legal;
#else
    uint64_t legal=0;
    for(int k=0;k<225;++k)if(p.empty(k))legal+=fullLegal(p,k,1,2);
    return legal;
#endif
}
// Fixed independent seed so every engine sees identical moves and requests,
// without changing the six previously benchmarked board corpora.
struct MixedPlan {int move;std::vector<int> points;};
static std::vector<MixedPlan> makeMixedPlans(const std::vector<Position>& ps){
    std::mt19937 orderRng(619832);
    std::vector<MixedPlan> plans;
    for(const auto& p:ps){
        MixedPlan plan{-1,{}};
        for(int k=0;k<225;++k)if(p.empty(k))plan.points.push_back(k);
        std::shuffle(plan.points.begin(),plan.points.end(),orderRng);
        auto it=std::find_if(plan.points.begin(),plan.points.end(),[&](int k){return legalG(p,k);});
        require(it!=plan.points.end());
        plan.move=*it;plan.points.erase(it);
        plans.push_back(std::move(plan));
    }
    return plans;
}
static constexpr std::array<int,8> mixedSizes{1,2,4,8,16,32,64,0};
static volatile uint64_t benchSink=0;
// GCC native benchmark: keep all position writes observable.
static void observe(const Position& p){asm volatile("" : : "g"(&p) : "memory");}
int main(int argc,char**argv){
    require(vcfBbSetSingleTTExponent(18)==1);
    // Warm pattern tables outside timed loops.
    TestBoard zero{}; Position warm;warm.load(zero.data());legalG(warm,112);
    const std::string mode=argc>1?argv[1]:"point";
    if(mode=="point"||mode=="black"){
        const bool blackOnly=mode=="black";
        uint64_t checks=0;
        for(int n:{5,25,55}){
            std::vector<Position> ps(1500);
            for(auto& p:ps){auto b=generate(n,blackOnly);p.load(b.data());}
            for(auto& p:ps){
                const auto orig=p.board.cells;
                const auto counts=p.blackCount;
                auto verify=[&](){
#ifdef VCF_BENCH_WINDOW_M
                    auto mask=candidatesM(p);
#ifdef VCF_BENCH_WINDOW_O
                    require(p.getForbiddenCandidates()==mask);
#endif
#ifdef VCF_BENCH_WINDOW_N
                    CandidateMask reference{};
                    for(int id=0;id<WINDOW_TABLE.count;++id){
                        const bool qualified=p.whiteCount[id]==0&&p.blackCount[id]>=2&&p.blackCount[id]<5;
                        const bool indexed=((p.active[BLACK2][id>>6]|p.active[BLACK3][id>>6]|p.active[BLACK4][id>>6])>>(id&63))&1;
                        require(qualified==indexed);
                        if(qualified)for(int w=0;w<4;++w)reference[w]|=WINDOW_MASKS[id][w];
                    }
                    for(int w=0;w<4;++w)reference[w]&=~(p.board.black[w]|p.board.white[w]);
                    require(mask==reference);
#endif
#endif
                    for(int k=0;k<225;++k)if(p.empty(k)){
                        const bool expected=legalG(p,k);
                        require(fullLegal(p,k,1,2)==expected);
#ifdef VCF_BENCH_WINDOW_M
                        require(maskContains(mask,k)==passes(p,k));
                        require((!maskContains(mask,k)||preciseLegalM(p,k))==expected);
#endif
                        ++checks;
                    }
                };
                verify();
                for(int k=0;k<225;++k)if(p.empty(k)&&legalG(p,k)){
                    p.play(k,1);verify();p.undo(k);break;
                }
                require(p.board.cells==orig&&p.blackCount==counts);
                verify();
#ifdef VCF_BENCH_WINDOW_N
                // White stones must remove qualifying windows, and undo restore them.
                const auto activeBefore=p.active;
                for(int k=0;k<225;++k)if(p.empty(k)){
                    p.play(k,2);
#ifdef VCF_BENCH_WINDOW_O
                    require(p.forbiddenCandidatesDirty);
                    require(p.getForbiddenCandidates()==candidatesM(p));
#endif
                    auto rebuilt=p;rebuilt.load(p.board.cells.data());
                    require(p.active==rebuilt.active&&candidatesM(p)==candidatesM(rebuilt));
                    p.undo(k);require(p.active==activeBefore);
#ifdef VCF_BENCH_WINDOW_O
                    require(p.forbiddenCandidatesDirty);
                    require(p.getForbiddenCandidates()==candidatesM(p));
#endif
                    break;
                }
#endif
            }
            uint64_t eligible=0, total=0;
            for(const auto& p:ps)for(int k=0;k<225;++k)if(p.empty(k)){
                eligible+=passes(p,k);++total;
            }
            std::cout<<"PASS "<<n<<" "<<eligible<<" "<<total<<"\n";
            const int repeats=3;
            auto plans=makeMixedPlans(ps);
            // Same corpus and work counts. One warmup of the bulk path.
            for(const auto& p:ps)benchSink+=judge(p,225-n);
            std::vector<int> moveIndices;
            for(const auto& p:ps){
                int k=0;while(!p.empty(k))++k;
                moveIndices.push_back(k);
            }
            for(int trial=0;trial<7;++trial){
                uint64_t count=0;
                auto start=std::chrono::steady_clock::now();
                for(int r=0;r<repeats;++r)for(const auto& p:ps)count+=judge(p,225-n);
                auto stop=std::chrono::steady_clock::now();benchSink+=count;
                std::cout<<"JUDGE "<<n<<" "<<ps.size()*repeats*(225-n)<<" "<<count<<" "<<
                    std::chrono::duration<double,std::milli>(stop-start).count()<<"\n";

                start=std::chrono::steady_clock::now();
                for(int r=0;r<repeats;++r)for(const auto& saved:ps){
                    Position p;p.load(saved.board.cells.data());observe(p);
                }
                stop=std::chrono::steady_clock::now();
                std::cout<<"INIT "<<n<<" "<<ps.size()*repeats<<" "<<
                    std::chrono::duration<double,std::milli>(stop-start).count()<<"\n";

                start=std::chrono::steady_clock::now();
                for(int r=0;r<repeats;++r)for(size_t i=0;i<ps.size();++i){
                    auto& p=ps[i];int k=moveIndices[i];
                    p.play(k,1);observe(p);p.undo(k);observe(p);
                }
                stop=std::chrono::steady_clock::now();
                std::cout<<"MOVE_UNDO "<<n<<" "<<ps.size()*repeats<<" "<<
                    std::chrono::duration<double,std::milli>(stop-start).count()<<"\n";

                // Independent per-point calls; O reuses the cached candidate mask.
                count=0;
                start=std::chrono::steady_clock::now();
                for(int r=0;r<repeats;++r)for(const auto& p:ps)
                    for(int k=0;k<225;++k)if(p.empty(k))count+=fullLegal(p,k,1,2);
                stop=std::chrono::steady_clock::now();benchSink+=count;
                std::cout<<"QUERY "<<n<<" "<<ps.size()*repeats*(225-n)<<" "<<count<<" "<<
                    std::chrono::duration<double,std::milli>(stop-start).count()<<"\n";
            }
            // A new board state on every cycle. No initialization in timed region.
            for(int q:mixedSizes){
                const int limit=q?q:224-n;
                for(int trial=0;trial<7;++trial){
                    uint64_t count=0;
                    auto start=std::chrono::steady_clock::now();
                    for(int r=0;r<repeats;++r)for(size_t i=0;i<ps.size();++i){
                        auto& p=ps[i];const auto& plan=plans[i];
                        p.play(plan.move,1);
                        for(int j=0;j<limit;++j)count+=fullLegal(p,plan.points[j],1,2);
                        p.undo(plan.move);
                    }
                    auto stop=std::chrono::steady_clock::now();benchSink+=count;
                    std::cout<<"MIXED "<<n<<" "<<(q?std::to_string(q):"all")<<" "
                        <<ps.size()*repeats*limit<<" "<<count<<" "
                        <<std::chrono::duration<double,std::milli>(stop-start).count()<<"\n";
                }
            }
        }
        std::cout<<"CHECKS "<<checks<<"\n";
    }else{
        for(bool mirror:{false,true}){
            auto b=fixture(mirror);const auto original=b;
            std::array<uint8_t,224> moves{};uint16_t len=0;SearchStats stats{};
            auto start=std::chrono::steady_clock::now();
            int found=vcfBbFindDistanceV1(b.data(),1,2,0,0,200,2000001,moves.data(),&len,224,&stats);
            double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            require(b==original);
            uint64_t h=1469598103934665603ull;
            for(int i=0;i<len;++i)h=mixBench(h,moves[i]);
            std::array<uint32_t,346> diag{};
            int words=vcfBbGetSingleSearchDiagnostics(diag.data(),int(diag.size()));
            require(words>0&&diag[1]==stats.nodes);
            for(int i=0;i<words;++i)h=mixBench(h,diag[i]);
            std::cout<<"HARD "<<mirror<<" "<<found<<" "<<len<<" "<<stats.nodes<<" "<<int(stats.aborted)<<" "<<h<<" "<<ms<<"\n";
        }
    }
}
