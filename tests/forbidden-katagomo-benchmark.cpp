// Ten-way native benchmark. Experimental wrappers only; production sources unchanged.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <memory>
#include <numeric>
#include <random>
#include <string>
#include <vector>
#include "ForbiddenPointFinder.h"
// Include the unmodified pinned upstream bulk implementation in this TU so
// experimental versions can reuse the exact window predicate without copying it.
#include "ForbiddenPointFinderBulk.cpp"
// Test-only second class, compiled from the same pinned source with only
// IsDoubleThree replaced. Keep the original class and bulk code intact.
#undef FORBIDDENPOINTFINDER_H_INCLUDED_
#define CForbiddenPointFinder CForbiddenPointFinderVcfThree
#include "ForbiddenPointFinder.h"
#undef CForbiddenPointFinder
struct ForbiddenExportResult { uint8_t forbidden, forbiddenType, realThreeDirections, reserved; };
using Fn=int(*)(const uint8_t*,int,int,int,ForbiddenExportResult*);
extern "C" int vcfAnalyzeForbiddenBefore(const uint8_t*,int,int,int,ForbiddenExportResult*);
extern "C" int vcfAnalyzeForbiddenAfter(const uint8_t*,int,int,int,ForbiddenExportResult*);
extern "C" int vcfAnalyzeForbiddenOptimized(const uint8_t*,int,int,int,ForbiddenExportResult*);
extern "C" int vcfAnalyzeForbiddenOptimizedNoNear(const uint8_t*,int,int,int,ForbiddenExportResult*);
struct PointExportResult { uint8_t directions[4],pattern4,forbidden,forbiddenType,actualOverlineMask,sameLineDoubleFourMask,realThreeDirections,reserved[6]; };
static_assert(sizeof(PointExportResult)==16);
extern "C" int vcfAnalyzePointAfter(const uint8_t*,int,int,int,int,PointExportResult*);
extern "C" int vcfAnalyzePointOptimized(const uint8_t*,int,int,int,int,PointExportResult*);
using Board=std::array<uint8_t,225>;
// Rapfi's headers use global Board/Color names. Keep its untouched
// Board implementation in its own translation unit.
extern "C" void* rapfiCreate();
extern "C" void rapfiDestroy(void*);
extern "C" int rapfiLoad(void*,const uint8_t*);
extern "C" bool rapfiCheck(void*,int);
extern "C" uint64_t rapfiFingerprint(void*,const uint8_t*);
extern "C" uint64_t rapfiPlayUndo(void*,int);
using RapfiHandle=std::unique_ptr<void,decltype(&rapfiDestroy)>;
static RapfiHandle rapfiBoard(){return RapfiHandle(rapfiCreate(),&rapfiDestroy);}
// Masks represent an unchanged board. Single-point timings use prepared masks;
// full-board timings include creating these masks from the flat board.
struct WindowMasks {
    std::array<uint16_t,88> black{}, blocked{};
    explicit WindowMasks(const Board& board) {
        for(int p=0;p<225;p++)if(board[p]){
            const int x=p%15,y=p/15;
            auto& m=board[p]==1?black:blocked;
            for(int d=0;d<4;d++)
                m[lineIndex15(x,y,d)]|=uint16_t(1u<<lineBit15(x,y,d));
        }
    }
    bool possible(int p) const {
        return hasStrictWindowPotential15(p%15,p/15,black.data(),blocked.data());
    }
};
struct NearbyPoints {
    std::array<uint8_t,16> indices{};
    uint8_t count=0;
};
constexpr auto makeNearbyTable(){
    std::array<NearbyPoints,225> table{};
    constexpr int dx[]={1,0,1,1},dy[]={0,1,1,-1};
    for(int p=0;p<225;p++)
        for(int distance=1;distance<=2;distance++)
            for(int d=0;d<4;d++)
                for(int sign:{-1,1}){
                    int x=p%15+sign*distance*dx[d],y=p/15+sign*distance*dy[d];
                    if(x>=0&&x<15&&y>=0&&y<15)
                        table[p].indices[table[p].count++]=uint8_t(y*15+x);
                }
    return table;
}
constexpr auto NEAR=makeNearbyTable();
// Same geometry, order and early exit as the production 16-neighbor filter.
static bool nearby(const Board& b,int p){
    const auto& n=NEAR[p];unsigned count=0;
    for(unsigned i=0;i<n.count;i++)if(b[n.indices[i]]==1&&++count==2)return true;
    return false;
}
struct Sample { Board board{}; CForbiddenPointFinder kata{15}; CForbiddenPointFinderVcfThree kataThree{15}; };
static std::mt19937 rng(20261216);
static volatile uint64_t sink=0;
static ForbiddenExportResult vcf(Fn fn,const Board& b,int p){
    ForbiddenExportResult r{};
    if(!fn(b.data(),p,2,0,&r))std::abort();
    return r;
}
static bool on(int x,int y){return x>=0&&x<15&&y>=0&&y<15;}
template<class Finder> static void load(Finder& k,const Board& b){
    for(int p=0;p<225;p++)k.SetStone(p%15,p/15,b[p]);
}
static bool five(const Board& b,int p,int c){
    const int dx[]={1,0,1,1},dy[]={0,1,1,-1};
    for(int d=0;d<4;d++){int n=1;
        for(int s:{-1,1}){int x=p%15+s*dx[d],y=p/15+s*dy[d];
            while(on(x,y)&&b[y*15+x]==c){n++;x+=s*dx[d];y+=s*dy[d];}}
        if(n>=5)return true;
    }
    return false;
}
static Sample generate(int stones,bool blackOnly){
    Sample s;
    std::vector<int> placed;
    for(int turn=0;turn<stones;turn++){
        int color=blackOnly?1:turn%2+1;
        bool ok=false;
        for(int attempt=0;attempt<5000;attempt++){
            int p=rng()%225;
            if(!placed.empty()&&rng()%2){
                int q=placed[rng()%placed.size()];
                int x=q%15+int(rng()%7)-3,y=q/15+int(rng()%7)-3;
                if(on(x,y))p=y*15+x;
            }
            if(s.board[p]||five(s.board,p,color))continue;
            if(!blackOnly&&color==1&&
                (vcf(vcfAnalyzeForbiddenBefore,s.board,p).forbidden||
                 s.kata.isForbidden(p%15,p/15)))continue;
            // For black-only stress boards allow arbitrary placement (except existing five).
            // There is no alternating legal-game history in this corpus.
            s.board[p]=color;s.kata.SetStone(p%15,p/15,color);placed.push_back(p);ok=true;break;
        }
        if(!ok)std::abort();
    }
    load(s.kataThree,s.board);
    return s;
}
// Experimental wrappers return ONLY the forbidden boolean. A skipped legal
// point might be a legal exact-five or fake-three; no type/count is invented.
// C/D use the original VCF core. H/I use the G core with the same
// KataGomo window predicate and the same optional 16-point prefilter.
// Both full predicates bypass the 16-point prefilter, so I never counts
// the same neighbors twice.
static bool hybrid(const Board& b,const WindowMasks& w,int p,bool use16,
                   Fn exact=vcfAnalyzeForbiddenBefore){
    if(use16&&!nearby(b,p))return false;
    if(!w.possible(p))return false;
    return vcf(exact,b,p).forbidden!=0;
}
template<class F> static double timeMs(F&& f){
    auto start=std::chrono::steady_clock::now();
    auto n=f();auto end=std::chrono::steady_clock::now();sink+=n;
    return std::chrono::duration<double,std::milli>(end-start).count();
}
template<size_t N> static double median(std::array<double,N> v){std::sort(v.begin(),v.end());return (v[(N-1)/2]+v[N/2])*0.5;}
constexpr int VARIANTS=10;
using Times=std::array<std::array<double,VARIANTS>,VARIANTS>;
static void output(const std::string& label,const Times& times){
    std::cout<<label
        <<" before_ms="<<median(times[0])
        <<" after_ms="<<median(times[1])
        <<" window_ms="<<median(times[2])
        <<" both_ms="<<median(times[3])
        <<" kata_ms="<<median(times[4])<<" kata_vcf_three_ms="<<median(times[5])<<" optimized_ms="<<median(times[6])
        <<" optimized_window_ms="<<median(times[7])<<" optimized_both_ms="<<median(times[8])<<" rapfi_ms="<<median(times[9])<<"\n";
}
static void runGroup(int stones,bool blackOnly){
    constexpr int N=3333;
    std::vector<Sample> samples;samples.reserve(N);
    for(int i=0;i<N;i++)samples.push_back(generate(stones,blackOnly));
    std::vector<WindowMasks> masks;masks.reserve(N);
    for(auto& s:samples)masks.emplace_back(s.board);
    // Prepared boards are reused for the single-point benchmark, exactly
    // as Rapfi's search reuses incremental pattern4 data after move/undo.
    std::vector<RapfiHandle> rapfi;rapfi.reserve(N);
    for(auto& s:samples){
        auto r=rapfiBoard();
        if(rapfiLoad(r.get(),s.board.data())!=stones)std::abort();
        rapfi.emplace_back(std::move(r));
    }
    const std::string group=std::string(blackOnly?"black":"mixed")+std::to_string(stones);
    uint64_t points=0,changed=0,ab=0,ak=0,kbulk=0,forbidden=0;
    uint64_t diffWindow=0,diffBoth=0,passNear=0,passWindow=0,passBoth=0;
    uint64_t diffKataThree=0, diffKataThreeBulk=0, diffOptimized=0, diffPoint=0, pointChecks=0;
    uint64_t diffNoNear=0,diffOptimizedWindow=0,diffOptimizedBoth=0;
    uint64_t rapfiDiff=0,rapfiExtra=0,rapfiMissing=0,rapfiMutations=0,rapfiForbidden=0;
    std::array<uint64_t,8> rapfiDiffType{};
    std::array<uint64_t,8> types{};
    std::array<std::vector<std::pair<size_t,int>>,3> tactical;
    int shown=0;
    for(size_t i=0;i<samples.size();i++){
        auto& s=samples[i];const auto b=s.board;
        const auto rapfiState=rapfiFingerprint(rapfi[i].get(),b.data());
        std::array<uint8_t,225> bulk{}, bulkThree{};s.kata.fillForbiddenMap(bulk.data());s.kataThree.fillForbiddenMap(bulkThree.data());
        for(int p=0;p<225;p++)if(!s.board[p]){
            auto a=vcf(vcfAnalyzeForbiddenBefore,s.board,p);
            auto z=vcf(vcfAnalyzeForbiddenAfter,s.board,p);
            auto opt=vcf(vcfAnalyzeForbiddenOptimized,s.board,p);
            diffOptimized+=std::memcmp(&z,&opt,sizeof(z))!=0;
            auto optNoNear=vcf(vcfAnalyzeForbiddenOptimizedNoNear,s.board,p);
            diffNoNear+=std::memcmp(&opt,&optNoNear,sizeof(opt))!=0;
            bool optWindow=hybrid(s.board,masks[i],p,false,vcfAnalyzeForbiddenOptimizedNoNear);
            bool optBoth=hybrid(s.board,masks[i],p,true,vcfAnalyzeForbiddenOptimizedNoNear);
            diffOptimizedWindow+=optWindow!=bool(opt.forbidden);
            diffOptimizedBoth+=optBoth!=bool(opt.forbidden);
            // Test full classification for both colors in all rule modes on
            // a deterministic subset of the exact same positions.
            if ((i*225+p)%13==0) for(int side:{1,2})for(int rule:{0,1,2}) {
                PointExportResult u{},v{};
                if(!vcfAnalyzePointAfter(s.board.data(),p,side,rule,0,&u)||!vcfAnalyzePointOptimized(s.board.data(),p,side,rule,0,&v))std::abort();
                diffPoint+=std::memcmp(&u,&v,sizeof(u))!=0;pointChecks++;
            }
            const bool rp=rapfiCheck(rapfi[i].get(),p);
            rapfiForbidden+=rp;
            if(rp!=bool(a.forbidden)){
                ++rapfiDiff;rapfiExtra+=rp;rapfiMissing+=!rp;
                if(a.forbiddenType<rapfiDiffType.size())rapfiDiffType[a.forbiddenType]++;
                if(rapfiDiff<=10){
                    std::cout<<"RAPFI_DIFF "<<group<<" p="<<p<<" vcf="<<int(a.forbidden)
                        <<" vcf_type="<<int(a.forbiddenType)<<" rapfi="<<rp<<" board=";
                    for(auto c:b)std::cout<<char('0'+c);
                    std::cout<<"\n";
                }
            }
            bool k=s.kata.isForbidden(p%15,p/15);
            bool kt=s.kataThree.isForbidden(p%15,p/15);
            diffKataThree+=kt!=bool(a.forbidden);diffKataThreeBulk+=kt!=bool(bulkThree[p]);
            bool n=nearby(s.board,p),w=masks[i].possible(p);
            bool h=hybrid(s.board,masks[i],p,false),j=hybrid(s.board,masks[i],p,true);
            bool diff=std::memcmp(&a,&z,sizeof(a))!=0;
            ab+=diff;ak+=bool(a.forbidden)!=k;kbulk+=k!=bool(bulk[p]);
            diffWindow+=h!=bool(a.forbidden);diffBoth+=j!=bool(a.forbidden);
            passNear+=n;passWindow+=w;passBoth+=n&&w;
            forbidden+=a.forbidden;points++;
            if(a.forbiddenType<types.size())types[a.forbiddenType]++;
            if(a.forbiddenType==5)tactical[0].emplace_back(i,p);
            if(a.forbiddenType==6)tactical[1].emplace_back(i,p);
            if(a.forbiddenType==4)tactical[2].emplace_back(i,p);
            if((diff||optWindow!=bool(a.forbidden)||optBoth!=bool(a.forbidden)||std::memcmp(&opt,&optNoNear,sizeof(opt))!=0||h!=bool(a.forbidden)||j!=bool(a.forbidden)||bool(a.forbidden)!=k||k!=bool(bulk[p])||kt!=bool(a.forbidden)||kt!=bool(bulkThree[p]))&&shown++<10){
                std::cout<<"DIFF "<<group<<" p="<<p<<" before="<<int(a.forbidden)
                    <<" after="<<int(z.forbidden)<<" window="<<h<<" both="<<j
                    <<" optimized_window="<<optWindow<<" optimized_both="<<optBoth
                    <<" kata="<<k<<" bulk="<<int(bulk[p])<<" kata_vcf_three="<<kt<<" three_bulk="<<int(bulkThree[p])<<" board=";
                for(auto c:b)std::cout<<char('0'+c);
                std::cout<<"\n";
            }
        }
        if(rapfiFingerprint(rapfi[i].get(),b.data())!=rapfiState)rapfiMutations++;
        if(s.board!=b)changed++;
        for(int p=0;p<225;p++)if(s.kataThree.cBoard[p%15+1][p/15+1]!=b[p]){changed++;break;}
        for(int p=0;p<225;p++)if(s.kata.cBoard[p%15+1][p/15+1]!=b[p]){changed++;break;}
    }
    std::cout<<"CORRECT "<<group<<" boards="<<N<<" points="<<points<<" before_after_diff="<<ab
        <<" window_diff="<<diffWindow<<" both_diff="<<diffBoth<<" before_kata_diff="<<ak
        <<" kata_bulk_diff="<<kbulk<<" kata_vcf_three_diff="<<diffKataThree<<" kata_vcf_three_bulk_diff="<<diffKataThreeBulk<<" mutations="<<changed
        <<" optimized_diff="<<diffOptimized<<" no_near_diff="<<diffNoNear
        <<" optimized_window_diff="<<diffOptimizedWindow<<" optimized_both_diff="<<diffOptimizedBoth
        <<" full_point_checks="<<pointChecks<<" full_point_diff="<<diffPoint<<" forbidden="<<forbidden<<" three="<<types[5]<<" fake_three="<<types[6]
        <<" four="<<types[4]<<" overline="<<types[3]<<"\n";
    std::cout<<"RAPFI_CORRECT "<<group<<" points="<<points<<" differences="<<rapfiDiff<<" extra="<<rapfiExtra<<" missing="<<rapfiMissing<<" rapfi_forbidden="<<rapfiForbidden<<" mutations="<<rapfiMutations<<" by_vcf_type=";
    for(size_t t=0;t<rapfiDiffType.size();t++)std::cout<<(t?",":"")<<rapfiDiffType[t];
    std::cout<<"\n";
    std::cout<<"FILTER "<<group<<" points="<<points<<" pass16="<<passNear
        <<" passWindow="<<passWindow<<" passBoth="<<passBoth<<"\n";
    if(rapfiMutations||ab||ak||kbulk||changed||diffWindow||diffBoth||diffKataThree||diffKataThreeBulk||diffOptimized||diffPoint||diffNoNear||diffOptimizedWindow||diffOptimizedBoth)std::abort();
    // Ten trials; each variant takes every position in the timing order once.
    Times pt{},sc{};
    const int repeats=int((1000000+points-1)/points);
    auto pointV=[&](Fn fn){uint64_t count=0;for(int r=0;r<repeats;r++)for(auto& s:samples)
        for(int p=0;p<225;p++)if(!s.board[p])count+=vcf(fn,s.board,p).forbidden;return count;};
    auto pointH=[&](bool use16,Fn exact=vcfAnalyzeForbiddenBefore){uint64_t count=0;for(int r=0;r<repeats;r++)for(size_t i=0;i<samples.size();i++)
        for(int p=0;p<225;p++)if(!samples[i].board[p])count+=hybrid(samples[i].board,masks[i],p,use16,exact);return count;};
    auto pointK=[&]{uint64_t count=0;for(int r=0;r<repeats;r++)for(auto& s:samples)
        for(int p=0;p<225;p++)if(!s.board[p])count+=s.kata.isForbidden(p%15,p/15);return count;};
    auto pointKT=[&]{uint64_t count=0;for(int r=0;r<repeats;r++)for(auto& s:samples)
        for(int p=0;p<225;p++)if(!s.board[p])count+=s.kataThree.isForbidden(p%15,p/15);return count;};
    auto pointR=[&]{uint64_t count=0;for(int r=0;r<repeats;r++)for(size_t i=0;i<samples.size();i++)
        for(int p=0;p<225;p++)if(!samples[i].board[p])count+=rapfiCheck(rapfi[i].get(),p);return count;};
    auto scanV=[&](Fn fn){uint64_t count=0;for(auto& s:samples){std::array<uint8_t,225> map{};
        for(int p=0;p<225;p++)if(!s.board[p])map[p]=vcf(fn,s.board,p).forbidden;
        for(auto v:map)count+=v;}return count;};
    auto scanH=[&](bool use16,Fn exact=vcfAnalyzeForbiddenBefore){uint64_t count=0;for(auto& s:samples){WindowMasks w(s.board);std::array<uint8_t,225> map{};
        for(int p=0;p<225;p++)if(!s.board[p])map[p]=hybrid(s.board,w,p,use16,exact);
        for(auto v:map)count+=v;}return count;};
    auto scanK=[&]{uint64_t count=0;for(auto& s:samples){CForbiddenPointFinder f(15,false);load(f,s.board);
        std::array<uint8_t,225> map{};f.fillForbiddenMap(map.data());for(auto v:map)count+=v;}return count;};
    auto scanKT=[&]{uint64_t count=0;for(auto& s:samples){CForbiddenPointFinderVcfThree f(15,false);load(f,s.board);
        std::array<uint8_t,225> map{};f.fillForbiddenMap(map.data());for(auto v:map)count+=v;}return count;};
    // One reusable scratch board: include newGame + replay of all
    // stones, without charging heap allocation on every board.
    auto scratch=rapfiBoard();
    auto scanR=[&]{uint64_t count=0;for(const auto& s:samples){
        rapfiLoad(scratch.get(),s.board.data());
        std::array<uint8_t,225> map{};
        for(int p=0;p<225;p++)if(!s.board[p])map[p]=rapfiCheck(scratch.get(),p);
        for(auto v:map)count+=v;
    }return count;};
    auto preparedScanR=[&]{uint64_t count=0;for(size_t i=0;i<samples.size();i++){
        std::array<uint8_t,225> map{};
        for(int p=0;p<225;p++)if(!samples[i].board[p])map[p]=rapfiCheck(rapfi[i].get(),p);
        for(auto v:map)count+=v;
    }return count;};
    auto rebuildR=[&]{uint64_t count=0;for(const auto& s:samples)count+=rapfiLoad(scratch.get(),s.board.data());return count;};
    // Actual incremental pattern maintenance for a black move and undo.
    std::vector<int> movePoints;movePoints.reserve(N);
    for(const auto& s:samples)movePoints.push_back(int(std::find(s.board.begin(),s.board.end(),uint8_t(0))-s.board.begin()));
    auto updateR=[&]{uint64_t count=0;for(int r=0;r<20;r++)for(size_t i=0;i<samples.size();i++)
        count+=rapfiPlayUndo(rapfi[i].get(),movePoints[i]);return count;};
    std::array<double,VARIANTS> prepR{},loadR{},updateTimes{};
    for(int t=0;t<VARIANTS;t++)for(int order=0;order<VARIANTS;order++){
        int i=(t+order)%VARIANTS;
        if(i==0){pt[i][t]=timeMs([&]{return pointV(vcfAnalyzeForbiddenBefore);});sc[i][t]=timeMs([&]{return scanV(vcfAnalyzeForbiddenBefore);});}
        if(i==1){pt[i][t]=timeMs([&]{return pointV(vcfAnalyzeForbiddenAfter);});sc[i][t]=timeMs([&]{return scanV(vcfAnalyzeForbiddenAfter);});}
        if(i==2){pt[i][t]=timeMs([&]{return pointH(false);});sc[i][t]=timeMs([&]{return scanH(false);});}
        if(i==3){pt[i][t]=timeMs([&]{return pointH(true);});sc[i][t]=timeMs([&]{return scanH(true);});}
        if(i==4){pt[i][t]=timeMs(pointK);sc[i][t]=timeMs(scanK);}
        if(i==5){pt[i][t]=timeMs(pointKT);sc[i][t]=timeMs(scanKT);}
        if(i==6){pt[i][t]=timeMs([&]{return pointV(vcfAnalyzeForbiddenOptimized);});sc[i][t]=timeMs([&]{return scanV(vcfAnalyzeForbiddenOptimized);});}
        if(i==7){pt[i][t]=timeMs([&]{return pointH(false,vcfAnalyzeForbiddenOptimizedNoNear);});sc[i][t]=timeMs([&]{return scanH(false,vcfAnalyzeForbiddenOptimizedNoNear);});}
        if(i==8){pt[i][t]=timeMs([&]{return pointH(true,vcfAnalyzeForbiddenOptimizedNoNear);});sc[i][t]=timeMs([&]{return scanH(true,vcfAnalyzeForbiddenOptimizedNoNear);});}
        if(i==9){pt[i][t]=timeMs(pointR);sc[i][t]=timeMs(scanR);prepR[t]=timeMs(preparedScanR);loadR[t]=timeMs(rebuildR);updateTimes[t]=timeMs(updateR);}
    }
    output("POINT "+group+" calls="+std::to_string(points*repeats),pt);
    output("SCAN "+group+" boards="+std::to_string(N),sc);
    std::cout<<"RAPFI_CACHE "<<group<<" boards="<<N<<" prepared_scan_ms="<<median(prepR)<<" rebuild_ms="<<median(loadR)<<" rebuild_and_scan_ms="<<median(sc[9])<<" play_undo_pairs="<<20*N<<" play_undo_ms="<<median(updateTimes)<<"\n";
    const char* names[]={"three","fake_three","four"};
    for(int category=0;category<3;category++){
        auto& q=tactical[category];if(q.empty())continue;
        int rounds=std::max(1,int((100000+q.size()-1)/q.size()));
        auto tv=[&](Fn fn){uint64_t c=0;for(int r=0;r<rounds;r++)for(auto [i,p]:q)c+=vcf(fn,samples[i].board,p).forbidden;return c;};
        auto th=[&](bool use16,Fn exact=vcfAnalyzeForbiddenBefore){uint64_t c=0;for(int r=0;r<rounds;r++)for(auto [i,p]:q)c+=hybrid(samples[i].board,masks[i],p,use16,exact);return c;};
        auto tk=[&]{uint64_t c=0;for(int r=0;r<rounds;r++)for(auto [i,p]:q)c+=samples[i].kata.isForbidden(p%15,p/15);return c;};
        auto tkt=[&]{uint64_t c=0;for(int r=0;r<rounds;r++)for(auto [i,p]:q)c+=samples[i].kataThree.isForbidden(p%15,p/15);return c;};
        auto tr=[&]{uint64_t c=0;for(int r=0;r<rounds;r++)for(auto [i,p]:q)c+=rapfiCheck(rapfi[i].get(),p);return c;};
        Times tt{};
        for(int t=0;t<VARIANTS;t++)for(int order=0;order<VARIANTS;order++){
            int i=(t+order)%VARIANTS;
            if(i==0)tt[i][t]=timeMs([&]{return tv(vcfAnalyzeForbiddenBefore);});
            if(i==1)tt[i][t]=timeMs([&]{return tv(vcfAnalyzeForbiddenAfter);});
            if(i==2)tt[i][t]=timeMs([&]{return th(false);});
            if(i==3)tt[i][t]=timeMs([&]{return th(true);});
            if(i==4)tt[i][t]=timeMs(tk);
            if(i==5)tt[i][t]=timeMs(tkt);
            if(i==6)tt[i][t]=timeMs([&]{return tv(vcfAnalyzeForbiddenOptimized);});
            if(i==7)tt[i][t]=timeMs([&]{return th(false,vcfAnalyzeForbiddenOptimizedNoNear);});
            if(i==8)tt[i][t]=timeMs([&]{return th(true,vcfAnalyzeForbiddenOptimizedNoNear);});
            if(i==9)tt[i][t]=timeMs(tr);
        }
        output("TACTICAL "+group+" "+names[category]+" unique="+std::to_string(q.size())+" calls="+std::to_string(q.size()*rounds),tt);
    }
    // Full point classification, not just forbidden boolean, measured with
    // the same data for before/after engines, using all three rules and both colors.
    auto full=[&](bool fast){uint64_t count=0;
        for(const auto& s:samples)for(int p=0;p<225;p++)if(!s.board[p])
            for(int side:{1,2})for(int rule:{0,1,2}){
                PointExportResult out{};
                if(!(fast?vcfAnalyzePointOptimized:vcfAnalyzePointAfter)(s.board.data(),p,side,rule,0,&out))std::abort();
                count+=out.pattern4+out.forbiddenType;
            }
        return count;
    };
    std::array<double,7> fa{},fg{};
    for(int t=0;t<7;t++){
        if(t%2==0){fa[t]=timeMs([&]{return full(false);});fg[t]=timeMs([&]{return full(true);});}
        else{fg[t]=timeMs([&]{return full(true);});fa[t]=timeMs([&]{return full(false);});}
    }
    std::cout<<"FULLPOINT "<<group<<" calls="<<points*6<<" after_ms="<<median(fa)<<" optimized_ms="<<median(fg)<<"\n";
    std::cout<<std::flush;
}
int forbiddenBenchmarkMain(){
    std::cout<<std::fixed<<std::setprecision(3);
    vcf(vcfAnalyzeForbiddenBefore,Board{},112);
    vcf(vcfAnalyzeForbiddenAfter,Board{},112);
    vcf(vcfAnalyzeForbiddenOptimized,Board{},112);
    vcf(vcfAnalyzeForbiddenOptimizedNoNear,Board{},112);
    for(bool black:{false,true})for(int n:{25,55})runGroup(n,black);
    std::cout<<"DONE "<<sink<<"\n";
    return 0;
}
