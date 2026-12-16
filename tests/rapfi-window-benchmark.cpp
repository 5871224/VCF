// Use exactly the VCF benchmark's generator and baseline, but time only
// Rapfi's native Board operations in the J measurements.
#define main vcfWindowBenchmarkMain
#include "forbidden-k-window-benchmark.cpp"
#undef main
#include <memory>
extern "C" void* rapfiCreate();
extern "C" void rapfiDestroy(void*);
extern "C" int rapfiLoad(void*,const uint8_t*);
extern "C" bool rapfiCheck(void*,int);
extern "C" uint64_t rapfiFingerprint(void*,const uint8_t*);
extern "C" uint64_t rapfiPlayUndo(void*,int);
extern "C" void rapfiMixedPlay(void*,int);
extern "C" void rapfiMixedUndo(void*);
using Handle=std::unique_ptr<void,decltype(&rapfiDestroy)>;
static Handle makeRapfi(){return Handle(rapfiCreate(),&rapfiDestroy);}
extern "C" bool rapfiSuspectThree(void*,int);
// Force true and fake three candidates instead of diluting their cost among
// hundreds of ordinary empty points. Same corpus and order in J and Q.
static int runThreeBenchmark(){
    std::mt19937 random(286910);
    struct Case{TestBoard board;int idx;Handle handle;};
    std::vector<Case> cases;
    uint64_t diff=0,mutations=0,actualTrue=0,actualFake=0,hash=1469598103934665603ull;
    TestBoard zero{};Position warm;warm.load(zero.data());legalG(warm,112);
    for(int i=0;i<1800;++i){
        TestBoard b{};
        int x=3+random()%9,y=3+random()%9,k=y*15+x;
        for(int q:{k-1,k+1,k-15,k+15})b[q]=1;
        // Deliberately make both horizontal extensions create another four.
        // Some cases remain true, some become fake, some fail the root gate.
        if(i%3==1)for(int dx:{-2,2})for(int dy:{-3,-2,-1})
            b[(y+dy)*15+x+dx]=1;
        int extra=i%31;
        for(int j=0;j<extra;++j){
            int q=random()%225;
            if(q!=k&&!b[q])b[q]=i%2?1:1+random()%2;
        }
        auto h=makeRapfi();rapfiLoad(h.get(),b.data());
        if(!rapfiSuspectThree(h.get(),k))continue;
        Position p;p.load(b.data());
        auto before=rapfiFingerprint(h.get(),b.data());
        bool expected=!legalG(p,k),actual=rapfiCheck(h.get(),k);
        mutations+=before!=rapfiFingerprint(h.get(),b.data());
        diff+=expected!=actual;actualTrue+=actual;actualFake+=!actual;
        hash=mixBench(hash,(uint64_t(i)<<1)|actual);
        if(expected!=actual&&diff<=10){
            std::cout<<"THREE_MISMATCH "<<i<<" "<<k<<" "<<expected<<" "<<actual<<" ";
            for(auto c:b)std::cout<<int(c);std::cout<<"\n";
        }
        cases.push_back({b,k,std::move(h)});
    }
    require(!cases.empty()&&mutations==0);
    std::cout<<"THREE_CORRECT "<<cases.size()<<" "<<actualTrue<<" "<<actualFake<<" "<<diff<<" "<<mutations<<" "<<hash<<"\n";
    // Warm up the exact branch, including G's lazy line tables.
    for(auto& c:cases)benchSink+=rapfiCheck(c.handle.get(),c.idx);
    for(int trial=0;trial<7;++trial){
        uint64_t count=0;
        auto start=std::chrono::steady_clock::now();
        for(int r=0;r<64;++r)for(auto& c:cases)count+=rapfiCheck(c.handle.get(),c.idx);
        auto stop=std::chrono::steady_clock::now();benchSink+=count;
        std::cout<<"THREE "<<cases.size()*64<<" "<<count<<" "
            <<std::chrono::duration<double,std::milli>(stop-start).count()<<"\n";
    }
    return 0;
}
int forbiddenBenchmarkMain(int argc,char**argv){
    const std::string mode=argc>1?argv[1]:"point";
    if(mode=="three")return runThreeBenchmark();
    require(mode=="point"||mode=="black");
    TestBoard zero{};Position warm;warm.load(zero.data());legalG(warm,112);
    auto scratch=makeRapfi();rapfiLoad(scratch.get(),zero.data());rapfiCheck(scratch.get(),112);
    uint64_t checks=0;
    for(int n:{5,25,55}){
        std::vector<Position> ps(1500);
        std::vector<Handle> rs;rs.reserve(ps.size());
        std::vector<int> indices;
        uint64_t diff=0,extra=0,missing=0,mutations=0,undoDiff=0,groupChecks=0;
        for(auto& p:ps){
            auto b=generate(n,mode=="black");p.load(b.data());
            auto r=makeRapfi();require(rapfiLoad(r.get(),b.data())==n);
            rs.push_back(std::move(r));
            int k=0;while(!p.empty(k))++k;indices.push_back(k);
        }
        for(size_t i=0;i<ps.size();++i){
            auto& p=ps[i];auto* r=rs[i].get();
            auto original=p.board.cells;
            auto verify=[&](){
                auto before=rapfiFingerprint(r,p.board.cells.data());
                for(int k=0;k<225;++k)if(p.empty(k)){
                    bool base=!legalG(p,k),actual=rapfiCheck(r,k);
                    diff+=base!=actual;extra+=actual&&!base;missing+=base&&!actual;
                    ++checks;++groupChecks;
                }
                mutations+=before!=rapfiFingerprint(r,p.board.cells.data());
            };
            verify();
            for(int k=0;k<225;++k)if(p.empty(k)&&legalG(p,k)){
                p.play(k,1);require(rapfiLoad(r,p.board.cells.data())==n+1);verify();
                p.undo(k);require(rapfiLoad(r,original.data())==n);break;
            }
            verify();
            auto before=rapfiFingerprint(r,original.data());
            rapfiPlayUndo(r,indices[i]);
            undoDiff+=before!=rapfiFingerprint(r,original.data());
        }
        std::cout<<"RAPFI_DIFF "<<n<<" "<<groupChecks<<" "<<diff<<" "<<extra<<" "<<missing<<" "<<mutations<<" "<<undoDiff<<"\n";
        require(mutations==0&&undoDiff==0);
        auto scan=[&](){
            uint64_t count=0;
            for(int rep=0;rep<3;++rep)for(size_t i=0;i<ps.size();++i)
                for(int k=0;k<225;++k)if(ps[i].empty(k))count+=!rapfiCheck(rs[i].get(),k);
            return count;
        };
        auto plans=makeMixedPlans(ps);
        benchSink+=scan();
        for(int trial=0;trial<7;++trial){
            auto start=std::chrono::steady_clock::now();
            auto count=scan();
            auto stop=std::chrono::steady_clock::now();benchSink+=count;
            std::cout<<"JUDGE "<<n<<" "<<ps.size()*3*(225-n)<<" "<<count<<" "<<
                std::chrono::duration<double,std::milli>(stop-start).count()<<"\n";
            start=std::chrono::steady_clock::now();
            count=0;
            for(int rep=0;rep<3;++rep)for(const auto& p:ps)count+=rapfiLoad(scratch.get(),p.board.cells.data());
            stop=std::chrono::steady_clock::now();benchSink+=count;
            std::cout<<"INIT "<<n<<" "<<ps.size()*3<<" "<<
                std::chrono::duration<double,std::milli>(stop-start).count()<<"\n";
            start=std::chrono::steady_clock::now();count=0;
            for(int rep=0;rep<3;++rep)for(size_t i=0;i<ps.size();++i)count+=rapfiPlayUndo(rs[i].get(),indices[i]);
            stop=std::chrono::steady_clock::now();benchSink+=count;
            std::cout<<"MOVE_UNDO "<<n<<" "<<ps.size()*3<<" "<<
                std::chrono::duration<double,std::milli>(stop-start).count()<<"\n";
            start=std::chrono::steady_clock::now();count=scan();
            stop=std::chrono::steady_clock::now();benchSink+=count;
            std::cout<<"QUERY "<<n<<" "<<ps.size()*3*(225-n)<<" "<<count<<" "<<
                std::chrono::duration<double,std::milli>(stop-start).count()<<"\n";
        }
        for(int q:mixedSizes){
            const int limit=q?q:224-n;
            for(int trial=0;trial<7;++trial){
                uint64_t count=0;
                auto start=std::chrono::steady_clock::now();
                for(int rep=0;rep<3;++rep)for(size_t i=0;i<ps.size();++i){
                    auto* r=rs[i].get();const auto& plan=plans[i];
                    rapfiMixedPlay(r,plan.move);
                    for(int j=0;j<limit;++j)count+=!rapfiCheck(r,plan.points[j]);
                    rapfiMixedUndo(r);
                }
                auto stop=std::chrono::steady_clock::now();benchSink+=count;
                std::cout<<"MIXED "<<n<<" "<<(q?std::to_string(q):"all")<<" "
                    <<ps.size()*3*limit<<" "<<count<<" "
                    <<std::chrono::duration<double,std::milli>(stop-start).count()<<"\n";
            }
        }
    }
    std::cout<<"CHECKS "<<checks<<"\n";
    return 0;
}
