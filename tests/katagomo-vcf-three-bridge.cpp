// Benchmark-only bridge into the unchanged optimized VCF recursive core.
// Build this TU instead of the updated engine TU, with after/rapfi on include path.
#include "vcf-pattern-engine-optimized.cpp"

// KataGomo stores a padded board as cBoard[x+1][y+1]. Encode the root
// directional keys directly from it; convert to flat layout only when
// recursion is necessary. The complete VCF recursive kernel is reused.
extern "C" bool vcfDoubleThreeFromKata(const char* padded, int stride, int x, int y) {
    ensureInitialized();
    if(x<0||x>=BOARD_SIZE||y<0||y>=BOARD_SIZE)return false;
    auto cell=[&](int a,int b)->uint8_t {
        return uint8_t(padded[(a+1)*stride+b+1]);
    };
    if(cell(x,y)!=EMPTY)return false;
    RecursivePointInfo point;
    for(int d=0;d<4;d++){
        uint32_t key=0;int bit=0;
        for(int offset=-MAX_HALF;offset<=MAX_HALF;offset++){
            if(!offset)continue;
            int a=x+DX[d]*offset,b=y+DY[d]*offset;
            uint8_t c=inBoard(a,b)?cell(a,b):WHITE;
            if(c==BLACK)key+=POW3[bit];
            else if(c!=EMPTY)key+=POW3[bit]*2;
            bit++;
        }
        const auto& line=recursiveLineInfoForKey(key);
        // Original IsDoubleThree / IsOpenThree suppress true threes when
        // the root move itself makes five or overline in any direction.
        if(line.flags&RECURSIVE_HAS_FIVE_RUN)return false;
        if(line.openFourMask){
            point.openFourMasks[d]=line.openFourMask;
            point.suspectDirectionMask|=uint8_t(1u<<d);
        }
    }
    if(countDirectionBits(point.suspectDirectionMask)<2)return false;
    std::array<uint8_t,BOARD_CELLS> board{};
    for(int b=0;b<BOARD_SIZE;b++)
        for(int a=0;a<BOARD_SIZE;a++)
            board[b*BOARD_SIZE+a]=cell(a,b);
    int idx=y*BOARD_SIZE+x;
    board[idx]=BLACK;
    return verifyDoubleThreePlacedMutable(board,idx,point,0,false).forbidden;
}
