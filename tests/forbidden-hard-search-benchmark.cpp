// Real existing hard position from tests/bitboard-worker-runtime.test.js.
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
struct SearchStats { uint32_t nodes, elapsedMicros; uint16_t routeCount,candidateCount,maxPly; uint8_t aborted,reserved; };
static_assert(sizeof(SearchStats)==16);
extern "C" int vcfBbSetSingleTTExponent(int);
extern "C" int vcfBbFindDistanceV1(const uint8_t*,int,int,int,int,int,uint32_t,uint8_t*,uint16_t*,int,SearchStats*);
extern "C" int vcfBbGetSingleSearchDiagnostics(uint32_t*,int);
extern "C" int vcfPatternSelfTest();
using Board=std::array<uint8_t,225>;
static uint64_t mix(uint64_t h,uint64_t n){return (h^n)*1099511628211ull;}
static Board fixture(bool mirror){
    Board b{};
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
int main(){
    // Warm the table and caches separately from timed searches.
    if(vcfPatternSelfTest()!=0||!vcfBbSetSingleTTExponent(18))std::abort();
    for(bool mirror:{false,true}){
        Board b=fixture(mirror);const Board original=b;
        std::array<uint8_t,224> moves{};uint16_t len=0;SearchStats stats{};
        auto start=std::chrono::steady_clock::now();
        int found=vcfBbFindDistanceV1(b.data(),1,2,0,0,200,2000001,moves.data(),&len,224,&stats);
        double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        if(b!=original)std::abort();
        uint64_t h=1469598103934665603ull;
        for(int i=0;i<len;i++)h=mix(h,moves[i]);
        std::array<uint32_t,346> diag{};
        int words=vcfBbGetSingleSearchDiagnostics(diag.data(),int(diag.size()));
        if(words<=0||diag[1]!=stats.nodes)std::abort();
        for(int i=0;i<words;i++)h=mix(h,diag[i]);
        std::cout<<"HARD "<<mirror<<" "<<found<<" "<<len<<" "<<stats.nodes<<" "<<int(stats.aborted)<<" "<<h<<" "<<ms<<"\n";
    }
}
