// Isolated native CPU benchmark. No production engine changes.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <vector>
#include "ForbiddenPointFinder.h"

struct ForbiddenExportResult { uint8_t forbidden, forbiddenType, realThreeDirections, reserved; };
static_assert(sizeof(ForbiddenExportResult)==4);
extern "C" int vcfAnalyzeForbidden(const uint8_t*,int,int,int,ForbiddenExportResult*);
using Board=std::array<uint8_t,225>;
struct Sample { Board board{}; CForbiddenPointFinder kata{15}; int target=-1; };
struct Query { size_t board; int point; };
static std::mt19937 rng(20261216);
static volatile uint64_t sink=0;
static ForbiddenExportResult vcf(const Board& b,int p) {
  ForbiddenExportResult r{};
  if(!vcfAnalyzeForbidden(b.data(),p,2,0,&r)) std::abort();
  return r;
}
static void load(CForbiddenPointFinder& k,const Board& b) {
  for(int p=0;p<225;++p) k.SetStone(p%15,p/15,b[p]);
}
static bool kata(CForbiddenPointFinder& k,int p) {
  return k.isForbidden(p%15,p/15);
}
static bool on(int x,int y) { return x>=0&&x<15&&y>=0&&y<15; }
static bool five(const Board& b,int p,uint8_t c) {
  const int dx[]={1,0,1,1},dy[]={0,1,1,-1};
  for(int d=0;d<4;d++) {
    int n=1;
    for(int sign:{-1,1}) {
      int x=p%15+sign*dx[d],y=p/15+sign*dy[d];
      while(on(x,y)&&b[y*15+x]==c) { n++; x+=sign*dx[d];y+=sign*dy[d]; }
    }
    if(n>=5) return true;
  }
  return false;
}
static Sample randomBoard(int stones) {
  Sample s; std::vector<int> placed;
  for(int turn=0;turn<stones;turn++) {
    uint8_t side=turn%2+1; bool ok=false;
    for(int attempt=0;attempt<1000;attempt++) {
      int p=int(rng()%225);
      if(!placed.empty() && rng()%2) {
        int c=placed[rng()%placed.size()];
        int x=c%15+int(rng()%7)-3,y=c/15+int(rng()%7)-3;
        if(on(x,y))p=y*15+x;
      }
      if(s.board[p] || five(s.board,p,side)) continue;
      if(side==1 && (vcf(s.board,p).forbidden || kata(s.kata,p))) continue;
      s.board[p]=side;s.kata.SetStone(p%15,p/15,side);placed.push_back(p);ok=true;break;
    }
    if(!ok) std::abort();
  }
  return s;
}
static Sample crossBoard(int i) {
  Sample s;
  int x=4+rng()%7,y=4+rng()%7; s.target=y*15+x;
  const int dx[]={1,0,1,1},dy[]={0,1,1,-1};
  int a=rng()%4,b=(a+1+rng()%3)%4;
  for(int d:{a,b}) {
    int type=rng()%3;
    int u=type==0?-1:type==1?-2:1;
    int v=type==0?1:type==1?-1:2;
    s.board[(y+u*dy[d])*15+x+u*dx[d]]=1;
    s.board[(y+v*dy[d])*15+x+v*dx[d]]=1;
  }
  // Constructed stress positions: not asserted to arise from a legal move history.
  int extra= i%3==0?0:i%3==1?8:20;
  for(int j=0;j<extra;j++){
    int xx=x+int(rng()%9)-4, yy=y+int(rng()%9)-4;
    int p=yy*15+xx;
    if(p==s.target || s.board[p])continue;
    s.board[p]=1+rng()%2;
  }
  load(s.kata,s.board);return s;
}
template<class F> static double timing(F&& f) {
  auto start=std::chrono::steady_clock::now(); auto checksum=f();
  auto stop=std::chrono::steady_clock::now(); sink^=checksum;
  return std::chrono::duration<double,std::milli>(stop-start).count();
}
static double median(std::array<double,3> a){std::sort(a.begin(),a.end());return a[1];}
static void points(const std::string& name,std::vector<Sample>& samples,const std::vector<Query>& q) {
  if(q.empty())return;
  int loops=std::max(1,int((1000000+q.size()-1)/q.size()));
  auto vf=[&]{uint64_t c=0;for(int r=0;r<loops;r++)for(auto z:q)c+=vcf(samples[z.board].board,z.point).forbidden;return c;};
  auto kf=[&]{uint64_t c=0;for(int r=0;r<loops;r++)for(auto z:q)c+=kata(samples[z.board].kata,z.point);return c;};
  std::array<double,3> vt{},kt{};
  for(int r=0;r<3;r++){if(r%2==0){vt[r]=timing(vf);kt[r]=timing(kf);}else{kt[r]=timing(kf);vt[r]=timing(vf);}}
  std::cout<<"POINT "<<name<<" unique="<<q.size()<<" calls="<<q.size()*loops<<" vcf_ms="<<median(vt)<<" kata_ms="<<median(kt)<<" kata_over_vcf="<<median(kt)/median(vt)<<"\n";
}
static void scans(const std::string& name,std::vector<Sample>& samples,size_t begin,size_t end) {
  // Both consume identical flat input boards. Kata loading cost is included.
  auto vf=[&]{uint64_t c=0;for(size_t i=begin;i<end;i++)for(int p=0;p<225;p++)if(!samples[i].board[p])c+=vcf(samples[i].board,p).forbidden;return c;};
  auto kf=[&]{uint64_t c=0;for(size_t i=begin;i<end;i++){CForbiddenPointFinder k(15,false);load(k,samples[i].board);std::array<uint8_t,225> map{};k.fillForbiddenMap(map.data());for(auto v:map)c+=v;}return c;};
  std::array<double,3> vt{},kt{};
  for(int r=0;r<3;r++){if(r%2==0){vt[r]=timing(vf);kt[r]=timing(kf);}else{kt[r]=timing(kf);vt[r]=timing(vf);}}
  std::cout<<"SCAN "<<name<<" boards="<<end-begin<<" vcf_ms="<<median(vt)<<" kata_ms="<<median(kt)<<" kata_over_vcf="<<median(kt)/median(vt)<<"\n";
}
static void showMismatch(const Sample& s,int p,int v,int type,int k,int bulk) {
  std::cout<<"DIFF point="<<p<<" x="<<p%15<<" y="<<p/15<<" vcf="<<v<<" vcf_type="<<type<<" kata="<<k<<" kata_bulk="<<bulk<<" board=";
  for(uint8_t c:s.board)std::cout<<char('0'+c);
  std::cout<<"\n";
}
int main() {
  std::cout<<std::fixed<<std::setprecision(3);
  std::vector<Sample> samples; samples.reserve(20000);
  // Initialize table outside measured sections.
  vcf(Board{},112);
  std::array<size_t,4> bounds{0,3334,6667,10000};
  const int stoneCounts[]={5,25,55};
  for(int g=0;g<3;g++)for(size_t i=bounds[g];i<bounds[g+1];i++) samples.push_back(randomBoard(stoneCounts[g]));
  for(int i=0;i<10000;i++) samples.push_back(crossBoard(i));
  std::array<std::vector<Query>,3> all;
  std::vector<Query> suspect,trueThree,fakeThree,four,overline;
  uint64_t checked=0,disagree=0,bulkDisagree=0,originalChanged=0;
  uint64_t targetChecked=0,targetDisagree=0;
  for(size_t i=0;i<samples.size();i++){
    auto& s=samples[i];auto original=s.board;auto before=s.kata;
    std::array<uint8_t,225> map{};s.kata.fillForbiddenMap(map.data());
    for(int p=0;p<225;p++){
      if(s.board[p]||(i>=10000&&p!=s.target))continue;
      auto v=vcf(s.board,p);bool k=kata(s.kata,p);
      if(i<10000) {checked++; if(bool(v.forbidden)!=k)disagree++;if(bool(map[p])!=k)bulkDisagree++;all[i<bounds[1]?0:i<bounds[2]?1:2].push_back({i,p});}
      else {targetChecked++;if(bool(v.forbidden)!=k)targetDisagree++;}
      if(bool(v.forbidden)!=k || bool(map[p])!=k) {
        if(disagree+bulkDisagree+targetDisagree<=25)showMismatch(s,p,v.forbidden,v.forbiddenType,k,map[p]);
      }
      if(v.forbiddenType==5||v.forbiddenType==6)suspect.push_back({i,p});
      if(v.forbiddenType==5)trueThree.push_back({i,p});
      if(v.forbiddenType==6)fakeThree.push_back({i,p});
      if(v.forbiddenType==4)four.push_back({i,p});
      if(v.forbiddenType==3)overline.push_back({i,p});
    }
    if(s.board!=original)originalChanged++;
    for(int p=0;p<225;p++)if(s.kata.cBoard[p%15+1][p/15+1]!=before.cBoard[p%15+1][p/15+1]){originalChanged++;break;}
  }
  std::cout<<"CORRECTNESS random_boards=10000 empty_points="<<checked<<" vcf_kata_differences="<<disagree<<" kata_single_bulk_differences="<<bulkDisagree<<" target_boards="<<targetChecked<<" target_differences="<<targetDisagree<<" board_mutations="<<originalChanged<<"\n";
  for(int g=0;g<3;g++){points("stones"+std::to_string(stoneCounts[g]),samples,all[g]);scans("stones"+std::to_string(stoneCounts[g]),samples,bounds[g],bounds[g+1]);}
  points("suspect_three_vcf_classified",samples,suspect);
  points("true_three_vcf_classified",samples,trueThree);
  points("fake_three_vcf_classified",samples,fakeThree);
  points("double_four_vcf_classified",samples,four);
  points("overline_vcf_classified",samples,overline);
  scans("all_random",samples,0,10000);
  std::cout<<"DONE checksum="<<sink<<"\n";
  return originalChanged?1:0;
}
