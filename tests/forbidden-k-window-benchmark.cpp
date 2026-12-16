// Native-only G/K/L benchmark. Include search TU to exercise actual Position.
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
static volatile uint64_t benchSink=0;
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
                auto verify=[&](){for(int k=0;k<225;++k)if(p.empty(k)){
                    require(fullLegal(p,k,1,2)==legalG(p,k));++checks;
                }};
                verify();
                for(int k=0;k<225;++k)if(p.empty(k)&&legalG(p,k)){
                    p.play(k,1);verify();p.undo(k);break;
                }
                require(p.board.cells==orig&&p.blackCount==counts);
                verify();
            }
            uint64_t eligible=0, total=0;
            for(const auto& p:ps)for(int k=0;k<225;++k)if(p.empty(k)){
                unsigned nearby=0;
                for(int d=0;d<4;++d)for(int z:{-2,-1,1,2}){
                    int x=k%15+z*DX[d],y=k/15+z*DY[d];
                    if(x>=0&&x<15&&y>=0&&y<15&&p.board.cells[y*15+x]==1)++nearby;
                }
                eligible+=nearby>=2;++total;
            }
            std::cout<<"PASS "<<n<<" "<<eligible<<" "<<total<<"\n";
            const int repeats=3;
            for(int trial=0;trial<7;++trial){
                uint64_t count=0, calls=0;
                auto start=std::chrono::steady_clock::now();
                for(int r=0;r<repeats;++r)for(auto& p:ps)
                    for(int k=0;k<225;++k)if(p.empty(k)){
                        count+=fullLegal(p,k,1,2);++calls;
                    }
                auto stop=std::chrono::steady_clock::now();benchSink+=count;
                std::cout<<"POINT "<<n<<" "<<calls<<" "<<count<<" "<<
                    std::chrono::duration<double,std::milli>(stop-start).count()<<"\n";
            }
            for(int trial=0;trial<7;++trial){
                uint64_t count=0;
                auto start=std::chrono::steady_clock::now();
                for(int r=0;r<repeats;++r)for(const auto& saved:ps){
                    Position p;p.load(saved.board.cells.data());
                    for(int k=0;k<225;++k)if(p.empty(k))count+=fullLegal(p,k,1,2);
                }
                auto stop=std::chrono::steady_clock::now();benchSink+=count;
                std::cout<<"SCAN "<<n<<" "<<ps.size()*repeats<<" "<<count<<" "<<
                    std::chrono::duration<double,std::milli>(stop-start).count()<<"\n";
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
