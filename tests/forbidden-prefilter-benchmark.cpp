// Isolated before/after native test, same inputs and search limits.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <random>
#include <vector>
struct ForbiddenExportResult { uint8_t forbidden, forbiddenType, realThreeDirections, reserved; };
extern "C" int vcfAnalyzeForbidden(const uint8_t*,int,int,int,ForbiddenExportResult*);
struct SearchStats { uint32_t nodes, elapsedMicros; uint16_t routeCount,candidateCount,maxPly; uint8_t aborted,reserved; };
static_assert(sizeof(SearchStats)==16);
extern "C" int vcfBbFindDistanceV1(const uint8_t*,int,int,int,int,int,uint32_t,uint8_t*,uint16_t*,int,SearchStats*);
using Board=std::array<uint8_t,225>;
static std::mt19937 rng(20261216);
static uint64_t mix(uint64_t h,uint64_t n){return (h^n)*1099511628211ull;}
static ForbiddenExportResult get(const Board& b,int p) {
  ForbiddenExportResult r{};
  if(!vcfAnalyzeForbidden(b.data(),p,2,0,&r))std::abort();
  return r;
}
static bool five(const Board& b,int p,int c){
  const int dx[]={1,0,1,1},dy[]={0,1,1,-1};
  for(int d=0;d<4;d++){int n=1;
    for(int s:{-1,1}){int x=p%15+s*dx[d],y=p/15+s*dy[d];
      while(x>=0&&x<15&&y>=0&&y<15&&b[y*15+x]==c){n++;x+=s*dx[d];y+=s*dy[d];}}
    if(n>=5)return true;}
  return false;
}
static Board randomBoard(int stones){
  Board b{};std::vector<int> played;
  for(int i=0;i<stones;i++){bool ok=false;int c=i%2+1;
    for(int a=0;a<1000;a++){int p=rng()%225;
      if(!played.empty()&&rng()%2){int q=played[rng()%played.size()];int x=q%15+int(rng()%7)-3,y=q/15+int(rng()%7)-3;if(x>=0&&x<15&&y>=0&&y<15)p=y*15+x;}
      if(b[p]||five(b,p,c)||(c==1&&get(b,p).forbidden))continue;
      b[p]=c;played.push_back(p);ok=true;break;}
    if(!ok)std::abort();}
  return b;
}
static uint64_t edgeCases(){
  uint64_t h=0;
  const int dx[]={1,0,1,1},dy[]={0,1,1,-1};
  for(int p=0;p<225;p++){
    Board b{};for(int q=0;q<225;q++)if((q*17+p)%7==0)b[q]=1;
    std::vector<int> near;
    for(int d=0;d<4;d++)for(int k:{-2,-1,1,2}){int x=p%15+k*dx[d],y=p/15+k*dy[d];if(x>=0&&x<15&&y>=0&&y<15)near.push_back(y*15+x);}
    b[p]=0;for(int q:near)b[q]=2;
    h=mix(h,get(b,p).forbidden);
    for(int q:near){b[q]=1;auto r=get(b,p);h=mix(h,r.forbidden*256+r.forbiddenType);if(r.forbidden)std::abort();b[q]=2;}
  }
  // Exactly 14 nearby white and 2 nearby black; a farther black run makes an overline.
  Board b{};int p=7*15+5;
  for(int d=0;d<4;d++)for(int k:{-2,-1,1,2})b[(p/15+k*dy[d])*15+p%15+k*dx[d]]=2;
  for(int k=1;k<=5;k++)b[p+k]=1;
  auto r=get(b,p);if(!r.forbidden||r.forbiddenType!=3)std::abort();
  return mix(h,r.forbiddenType);
}
int main(){
  get(Board{},112);
  std::cout<<"EDGE "<<edgeCases()<<"\n";
  std::vector<Board> mid;
  for(int n:{5,25,55}){
    std::vector<Board> b;for(int i=0;i<3000;i++)b.push_back(randomBoard(n));
    if(n==55)mid=b;
    uint64_t h=1469598103934665603ull;size_t calls=0;
    auto start=std::chrono::steady_clock::now();
    for(int rep=0;rep<3;rep++)for(auto& x:b)for(int p=0;p<225;p++)if(!x[p]){auto r=get(x,p);h=mix(h,r.forbidden*65536+r.forbiddenType*256+r.realThreeDirections);calls++;}
    double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    std::cout<<"POINT "<<n<<" "<<calls<<" "<<h<<" "<<ms<<"\n";
  }
  uint64_t h=1469598103934665603ull,nodes=0;int solved=0;
  auto start=std::chrono::steady_clock::now();
  for(int i=0;i<100;i++){
    auto b=mid[i];for(int side:{1,2}){
      std::array<uint8_t,224> moves{};uint16_t len=0;SearchStats stats{};
      int found=vcfBbFindDistanceV1(b.data(),side,2,0,0,15,100000,moves.data(),&len,224,&stats);
      h=mix(h,found);h=mix(h,len);h=mix(h,stats.nodes);h=mix(h,stats.aborted);
      for(int j=0;j<len;j++)h=mix(h,moves[j]);nodes+=stats.nodes;solved+=found>0;
    }
  }
  double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
  std::cout<<"SEARCH "<<solved<<" "<<nodes<<" "<<h<<" "<<ms<<"\n";
}
