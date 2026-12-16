// Test harness only. Compiled within the pinned, otherwise unmodified
// Rapfi 250615 source tree. No neural network, search or evaluator needed.
#include "game/board.h"
#include <cstdint>
#include <cstdlib>
#include <iostream>

int forbiddenBenchmarkMain(int argc,char** argv);

extern "C" void* rapfiCreate() { return new Board(15); }
extern "C" void rapfiDestroy(void* b) { delete static_cast<Board*>(b); }

extern "C" int rapfiLoad(void* ptr,const uint8_t* flat)
{
    auto& b=*static_cast<Board*>(ptr);
    b.newGame<RENJU>();
    for(int p=0;p<225;p++)if(flat[p]){
        Color side=flat[p]==1?BLACK:WHITE;
        if(b.sideToMove()!=side)b.flipSide();
        // Replay the supplied position without an evaluator or requiring
        // alternating colors. Rapfi incrementally updates pattern caches.
        b.move<RENJU,Board::MoveType::NO_EVAL>(Pos(p%15,p/15));
    }
    if(b.sideToMove()!=BLACK)b.flipSide();
    return b.ply();
}

extern "C" bool rapfiCheck(void* ptr,int p)
{
    return static_cast<Board*>(ptr)->checkForbiddenPoint(Pos(p%15,p/15));
}

// Same root gate as Rapfi's actual checkForbiddenPoint: count only calls
// that would enter the recursive branch, not simple overlines/double fours.
extern "C" bool rapfiSuspectThree(void* ptr,int p)
{
    const auto& b=*static_cast<Board*>(ptr);
    const auto& c=b.cell(Pos(p%15,p/15));
    if(c.piece!=EMPTY||c.pattern4[BLACK]!=FORBID)return false;
    int fours=0;
    for(int d=0;d<4;++d){
        auto pat=c.pattern2x[d].patBlack;
        if(pat==OL)return false;
        if((pat==B4||pat==F4)&&++fours>=2)return false;
    }
    return true;
}
static uint64_t mix(uint64_t h,uint64_t v){return (h^v)*1099511628211ull;}

extern "C" uint64_t rapfiFingerprint(void* ptr,const uint8_t* flat)
{
    const auto& b=*static_cast<Board*>(ptr);
    uint64_t h=mix(b.zobristKey(),b.ply());
    h=mix(h,b.sideToMove());
    for(int p=0;p<225;p++){
        const auto& c=b.cell(Pos(p%15,p/15));
        Color expected=flat[p]==1?BLACK:flat[p]==2?WHITE:EMPTY;
        if(c.piece!=expected)std::abort();
        h=mix(h,c.piece);h=mix(h,c.cand);
        if(c.piece==EMPTY)
            for(Color side:{BLACK,WHITE}){
                h=mix(h,c.pattern4[side]);
                for(int d=0;d<4;d++)h=mix(h,c.pattern(side,d));
            }
    }
    for(Color side:{BLACK,WHITE})
        for(int p4=0;p4<PATTERN4_NB;p4++)
            h=mix(h,b.p4Count(side,Pattern4(p4)));
    return h;
}

extern "C" void rapfiPlayBlack(void* ptr,int p)
{
    auto& b=*static_cast<Board*>(ptr);
    b.move<RENJU,Board::MoveType::NO_EVAL>(Pos(p%15,p/15));
    if(b.sideToMove()!=BLACK)b.flipSide();
}
extern "C" void rapfiMixedPlay(void* ptr,int p)
{
    static_cast<Board*>(ptr)->move<RENJU,Board::MoveType::NO_EVAL>(Pos(p%15,p/15));
}
extern "C" void rapfiMixedUndo(void* ptr)
{
    static_cast<Board*>(ptr)->undo<RENJU,Board::MoveType::NO_EVAL>();
}
extern "C" uint64_t rapfiPlayUndo(void* ptr,int p)
{
    auto& b=*static_cast<Board*>(ptr);
    b.move<RENJU,Board::MoveType::NO_EVAL>(Pos(p%15,p/15));
    auto result=b.zobristKey();
    b.undo<RENJU,Board::MoveType::NO_EVAL>();
    return result;
}

int main(int argc,char** argv)
{
    std::cout<<"RAPFI_RELEASE 250615 1be1551ced57e38d53ed58f6d74bf6f8b4bdc230\n";
    return forbiddenBenchmarkMain(argc,argv);
}
