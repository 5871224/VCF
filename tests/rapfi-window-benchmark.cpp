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
int forbiddenBenchmarkMain(int argc,char**argv){
    const std::string mode=argc>1?argv[1]:"point";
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
