// Three-way native benchmark; all engines receive the same immutable corpus.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <vector>
#include "ForbiddenPointFinder.h"
struct ForbiddenExportResult { uint8_t forbidden, forbiddenType, realThreeDirections, reserved; };
using Fn=int(*)(const uint8_t*,int,int,int,ForbiddenExportResult*);
extern "C" int vcfAnalyzeForbiddenBefore(const uint8_t*,int,int,int,ForbiddenExportResult*);
extern "C" int vcfAnalyzeForbiddenAfter(const uint8_t*,int,int,int,ForbiddenExportResult*);
using Board=std::array<uint8_t,225>;
struct Sample { Board board{}; CForbiddenPointFinder kata{15}; };
static std::mt19937 rng(20261216);
static volatile uint64_t sink=0;
static ForbiddenExportResult vcf(Fn fn,const Board& b,int p){
    ForbiddenExportResult r{};
    if(!fn(b.data(),p,2,0,&r))std::abort();
    return r;
}
static bool on(int x,int y){return x>=0&&x<15&&y>=0&&y<15;}
static void load(CForbiddenPointFinder& k,const Board& b){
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
    return s;
}
template<class F> static double timeMs(F&& f){
    auto start=std::chrono::steady_clock::now();
    auto n=f();auto end=std::chrono::steady_clock::now();sink^=n;
    return std::chrono::duration<double,std::milli>(end-start).count();
}
static double median(std::array<double,3> v){std::sort(v.begin(),v.end());return v[1];}
static void runGroup(int stones,bool blackOnly){
    constexpr int N=3333;
    std::vector<Sample> samples;samples.reserve(N);
    for(int i=0;i<N;i++)samples.push_back(generate(stones,blackOnly));
    const std::string group=std::string(blackOnly?"black":"mixed")+std::to_string(stones);
    uint64_t points=0,changed=0,ab=0,ak=0,kbulk=0,forbidden=0;
    std::array<uint64_t,8> types{};
    std::array<std::vector<std::pair<size_t,int>>,3> tactical; // 33, fake 33, 44
    int shown=0;
    for(size_t i=0;i<samples.size();i++){
        auto& s=samples[i];const auto b=s.board;
        std::array<uint8_t,225> bulk{};s.kata.fillForbiddenMap(bulk.data());
        for(int p=0;p<225;p++)if(!s.board[p]){
            auto a=vcf(vcfAnalyzeForbiddenBefore,s.board,p);
            auto z=vcf(vcfAnalyzeForbiddenAfter,s.board,p);
            bool k=s.kata.isForbidden(p%15,p/15);
            bool diff=std::memcmp(&a,&z,sizeof(a))!=0;
            ab+=diff;ak+=bool(a.forbidden)!=k;kbulk+=k!=bool(bulk[p]);
            forbidden+=a.forbidden;points++;
            if(a.forbiddenType<types.size())types[a.forbiddenType]++;
            if(a.forbiddenType==5)tactical[0].emplace_back(i,p);
            if(a.forbiddenType==6)tactical[1].emplace_back(i,p);
            if(a.forbiddenType==4)tactical[2].emplace_back(i,p);
            if((diff||bool(a.forbidden)!=k||k!=bool(bulk[p]))&&shown++<10){
                std::cout<<"DIFF "<<group<<" p="<<p<<" before="<<int(a.forbidden)
                    <<" after="<<int(z.forbidden)<<" kata="<<k<<" bulk="<<int(bulk[p])
                    <<" board=";
                for(auto c:b)std::cout<<char('0'+c);
                std::cout<<"\n";
            }
        }
        if(s.board!=b)changed++;
        for(int p=0;p<225;p++)if(s.kata.cBoard[p%15+1][p/15+1]!=b[p]){changed++;break;}
    }
    std::cout<<"CORRECT "<<group<<" boards="<<N<<" points="<<points<<" before_after_diff="<<ab
        <<" before_kata_diff="<<ak<<" kata_bulk_diff="<<kbulk<<" mutations="<<changed
        <<" forbidden="<<forbidden<<" three="<<types[5]<<" fake_three="<<types[6]
        <<" four="<<types[4]<<" overline="<<types[3]<<"\n";
    if(ab||changed)std::abort();
    // Three trials rotate the order to reduce clock/cache bias.
    std::array<double,3> a{},z{},k{},as{},zs{},ks{};
    const int repeats=int((1000000+points-1)/points);
    auto pointV=[&](Fn fn){uint64_t count=0;for(int r=0;r<repeats;r++)for(auto& s:samples)
        for(int p=0;p<225;p++)if(!s.board[p])count+=vcf(fn,s.board,p).forbidden;return count;};
    auto pointK=[&]{uint64_t count=0;for(int r=0;r<repeats;r++)for(auto& s:samples)
        for(int p=0;p<225;p++)if(!s.board[p])count+=s.kata.isForbidden(p%15,p/15);return count;};
    auto scanV=[&](Fn fn){uint64_t count=0;for(auto& s:samples){std::array<uint8_t,225> map{};
        for(int p=0;p<225;p++)if(!s.board[p])map[p]=vcf(fn,s.board,p).forbidden;
        for(auto v:map)count+=v;}return count;};
    auto scanK=[&]{uint64_t count=0;for(auto& s:samples){CForbiddenPointFinder f(15,false);load(f,s.board);
        std::array<uint8_t,225> map{};f.fillForbiddenMap(map.data());for(auto v:map)count+=v;}return count;};
    for(int t=0;t<3;t++)for(int order=0;order<3;order++){
        int i=(t+order)%3;
        if(i==0){a[t]=timeMs([&]{return pointV(vcfAnalyzeForbiddenBefore);});as[t]=timeMs([&]{return scanV(vcfAnalyzeForbiddenBefore);});}
        if(i==1){z[t]=timeMs([&]{return pointV(vcfAnalyzeForbiddenAfter);});zs[t]=timeMs([&]{return scanV(vcfAnalyzeForbiddenAfter);});}
        if(i==2){k[t]=timeMs(pointK);ks[t]=timeMs(scanK);}
    }
    std::cout<<"POINT "<<group<<" calls="<<points*repeats<<" before_ms="<<median(a)<<" after_ms="<<median(z)
        <<" kata_ms="<<median(k)<<" speedup="<<median(a)/median(z)<<" kata_over_after="<<median(k)/median(z)<<"\n";
    std::cout<<"SCAN "<<group<<" boards="<<N<<" before_ms="<<median(as)<<" after_ms="<<median(zs)
        <<" kata_ms="<<median(ks)<<" speedup="<<median(as)/median(zs)<<" kata_over_after="<<median(ks)/median(zs)<<"\n";
    const char* names[]={"three","fake_three","four"};
    for(int category=0;category<3;category++){
        auto& q=tactical[category];if(q.empty())continue;
        int rounds=std::max(1,int((100000+q.size()-1)/q.size()));
        auto tv=[&](Fn fn){uint64_t c=0;for(int r=0;r<rounds;r++)for(auto [i,p]:q)c+=vcf(fn,samples[i].board,p).forbidden;return c;};
        auto tk=[&]{uint64_t c=0;for(int r=0;r<rounds;r++)for(auto [i,p]:q)c+=samples[i].kata.isForbidden(p%15,p/15);return c;};
        for(int t=0;t<3;t++)for(int order=0;order<3;order++){
            int i=(t+order)%3;
            if(i==0)a[t]=timeMs([&]{return tv(vcfAnalyzeForbiddenBefore);});
            if(i==1)z[t]=timeMs([&]{return tv(vcfAnalyzeForbiddenAfter);});
            if(i==2)k[t]=timeMs(tk);
        }
        std::cout<<"TACTICAL "<<group<<" "<<names[category]<<" unique="<<q.size()<<" calls="<<q.size()*rounds
            <<" before_ms="<<median(a)<<" after_ms="<<median(z)<<" kata_ms="<<median(k)
            <<" kata_over_after="<<median(k)/median(z)<<"\n";
    }
    std::cout<<std::flush;
}
int main(){
    std::cout<<std::fixed<<std::setprecision(3);
    vcf(vcfAnalyzeForbiddenBefore,Board{},112);
    vcf(vcfAnalyzeForbiddenAfter,Board{},112);
    for(bool black:{false,true})for(int n:{25,55})runGroup(n,black);
    std::cout<<"DONE "<<sink<<"\n";
}
