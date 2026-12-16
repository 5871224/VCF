"""Experimental native benchmark; modify only temporary copies of pinned G."""
import os, pathlib, shutil, statistics, subprocess, tempfile
ROOT=pathlib.Path(__file__).resolve().parents[1]
def replace_once(s,a,b):
    assert s.count(a)==1,(a,s.count(a))
    return s.replace(a,b)
with tempfile.TemporaryDirectory(prefix="vcf-k-window-") as tmp:
    t=pathlib.Path(tmp)
    for variant in ("G","K","L","M","N","O"):
        d=t/variant
        shutil.copytree(ROOT/"rapfi",d,ignore=shutil.ignore_patterns("*.wasm","*.js","*.mjs"))
        p=d/"vcf-bitboard-search-fast-part1.inc"
        s=p.read_text()
        if variant in ("K","L"):
            s=replace_once(s,"    int count = 0;\n\n    WindowTable()","    std::array<std::array<uint16_t,4>,BOARD_CELLS> centered {};\n    int count = 0;\n\n    WindowTable()")
            s=replace_once(s,"    WindowTable()\n    {","    WindowTable()\n    {\n        for(auto& ids:centered) ids.fill(WINDOW_COUNT);")
            s=replace_once(s,"                    const int bx =","                    centered[window.points[2]][direction] = uint16_t(count);\n                    const int bx =")
            p.write_text(s)
        if variant in ("N","O"):
            # Preserve category numbers for all existing search logic.
            s=replace_once(s,"    WHITE5 = 5,","    WHITE5 = 5,\n    BLACK2 = 6,")
            s=replace_once(s,"        if (blackCount == 3)","        if (blackCount == 2) return BLACK2;\n        if (blackCount == 3)")
            s=replace_once(s,"WINDOW_BIT_WORDS>, 6> active","WINDOW_BIT_WORDS>, 7> active")
            s=replace_once(s,"if (previous < 6)","if (previous < 7)")
            s=replace_once(s,"if (next < 6)","if (next < 7)")
            # Static sparse intersection masks: only nonzero window words for each point.
            s=replace_once(s,"    int count = 0;\n\n    WindowTable()","""    struct PointWord { uint64_t mask = 0; uint8_t word = 0; };
    std::array<std::array<PointWord,WINDOW_BIT_WORDS>,BOARD_CELLS> pointWords {};
    std::array<uint8_t,BOARD_CELLS> pointWordCount {};
    int count = 0;

    WindowTable()""")
            s=replace_once(s,"                        const int slot = byPointCount[idx]++;","""                        auto& n = pointWordCount[idx];
                        auto& entries = pointWords[idx];
                        const int word = count >> 6;
                        if (!n || entries[n-1].word != word)
                            entries[n++].word = uint8_t(word);
                        entries[n-1].mask |= uint64_t(1) << (count & 63);
                        const int slot = byPointCount[idx]++;""")
            p.write_text(s)
        if variant=="O":
            # Same active categories as N. Precompute immutable window masks once.
            s=replace_once(s,"    std::array<Window, WINDOW_COUNT> windows {};","    std::array<Window, WINDOW_COUNT> windows {};\n    std::array<std::array<uint64_t,BIT_WORDS>,WINDOW_COUNT> candidateMasks {};")
            s=replace_once(s,"                        window.points[i] = uint8_t(idx);","                        window.points[i] = uint8_t(idx);\n                        candidateMasks[count][idx>>6] |= uint64_t(1) << (idx&63);")
            s=replace_once(s,"    void clearActive()","""    mutable std::array<uint64_t,BIT_WORDS> forbiddenCandidates {};
    mutable bool forbiddenCandidatesDirty = true;

    std::array<uint64_t,BIT_WORDS> buildForbiddenCandidates() const
    {
        std::array<uint64_t,BIT_WORDS> mask {};
        for(int word=0;word<WINDOW_BIT_WORDS;++word){
            uint64_t bits=active[BLACK2][word]|active[BLACK3][word]|active[BLACK4][word];
            while(bits){
                int id=word*64+ctz64(bits);
                for(int w=0;w<BIT_WORDS;++w) mask[w]|=WINDOW_TABLE.candidateMasks[id][w];
                bits&=bits-1;
            }
        }
        for(int w=0;w<BIT_WORDS;++w)mask[w]&=~(board.black[w]|board.white[w]);
        return mask;
    }
    const std::array<uint64_t,BIT_WORDS>& getForbiddenCandidates() const
    {
        if(forbiddenCandidatesDirty){
            forbiddenCandidates=buildForbiddenCandidates();
            forbiddenCandidatesDirty=false;
        }
        return forbiddenCandidates;
    }

    void clearActive()""")
            s=replace_once(s,"        blackCount.fill(0);","        forbiddenCandidatesDirty=true;\n        blackCount.fill(0);")
            p.write_text(s)
        # All call sites have Position available; G still uses the original body.
        for p in d.glob("vcf-bitboard-search-*.inc"):
            s=p.read_text().replace("fullLegal(position.board,","fullLegal(position,").replace("fullLegal(original.board,","fullLegal(original,")
            if p.name=="vcf-bitboard-search-fast-part2.inc":
                if variant=="O":
                    s=replace_once(s,"            refresh(id);\n        }\n    }\n\n    bool empty","            refresh(id);\n        }\n        getForbiddenCandidates();\n    }\n\n    bool empty")
                    s=replace_once(s,"        board.play(idx, side);","        forbiddenCandidatesDirty=true;\n        board.play(idx, side);")
                    s=replace_once(s,"        board.undo(idx);","        board.undo(idx);\n        forbiddenCandidatesDirty=true;")
                s=replace_once(s,"bool fullLegal(const Board &board, int idx, int side, int rule)\n{","bool fullLegal(const Position &position, int idx, int side, int rule)\n{\n    const Board& board=position.board;")
                if variant!="G":
                    old="    ForbiddenExportResult result {};\n    return vcfAnalyzeForbidden(board.cells.data(), idx, rule, 0, &result) != 0 && !result.forbidden;"
                    fn="vcfAnalyzeForbidden" if variant=="K" else "vcfAnalyzeForbiddenPrechecked"
                    new="""    ForbiddenExportResult result {};
    const auto& ids=WINDOW_TABLE.centered[idx];
    // At any edge lacking a centered window, use the original G path once.
    if(idx%15<2||idx%15>12||idx/15<2||idx/15>12)
        return vcfAnalyzeForbidden(board.cells.data(),idx,rule,0,&result)!=0&&!result.forbidden;
    unsigned count=0;
    for(auto id:ids){
        count+=position.blackCount[id];
        if(count>=2)
            return """+fn+"""(board.cells.data(),idx,rule,0,&result)!=0&&!result.forbidden;
    }
    return true;"""
                    if variant=="M":
                        new="""    ForbiddenExportResult result {};
    for(int i=0;i<WINDOW_TABLE.byPointCount[idx];++i){
        const int id=WINDOW_TABLE.byPoint[idx][i];
        if(position.whiteCount[id]==0&&position.blackCount[id]>=2)
            return vcfAnalyzeForbiddenPrechecked(board.cells.data(),idx,rule,0,&result)!=0&&!result.forbidden;
    }
    return true;"""
                    if variant=="N":
                        new="""    ForbiddenExportResult result {};
    for(int i=0;i<WINDOW_TABLE.pointWordCount[idx];++i){
        const auto& entry=WINDOW_TABLE.pointWords[idx][i];
        const int w=entry.word;
        if(entry.mask & (position.active[BLACK2][w] | position.active[BLACK3][w] | position.active[BLACK4][w]))
            return vcfAnalyzeForbiddenPrechecked(board.cells.data(),idx,rule,0,&result)!=0&&!result.forbidden;
    }
    return true;"""
                    if variant=="O":
                        new="""    const auto& mask=position.getForbiddenCandidates();
    if(!(mask[idx>>6] & (uint64_t(1) << (idx&63))))return true;
    ForbiddenExportResult result {};
    return vcfAnalyzeForbiddenPrechecked(board.cells.data(),idx,rule,0,&result)!=0&&!result.forbidden;"""
                    s=replace_once(s,old,new)
            p.write_text(s)
        if variant in ("L","M","N","O"):
            p=d/"vcf-forbidden-api.h"
            with p.open("a") as f:f.write('\nextern "C" int vcfAnalyzeForbiddenPrechecked(const uint8_t*,int,int,int,ForbiddenExportResult*);\n')
            p=d/"vcf-pattern-engine-optimized.cpp"
            with p.open("a") as f:f.write("""
extern "C" int vcfAnalyzeForbiddenPrechecked(const uint8_t* board,int idx,int rule,int method,ForbiddenExportResult* out){
    if(!board||!out||idx<0||idx>=BOARD_CELLS||rule!=RENJU||method!=TERNARY_MAINTAINED||board[idx]!=EMPTY)
        return vcfAnalyzeForbidden(board,idx,rule,method,out);
    ensureInitialized();
    const ForbiddenResult r=analyzeRenjuBlackForbidden(board,idx);
    *out=ForbiddenExportResult{};
    out->forbidden=r.forbidden?1:0;
    out->forbiddenType=r.type;
    out->realThreeDirections=r.realThreeDirections;
    return 1;
}
""")
        exe=t/("bench-"+variant)
        print("BUILD",variant,flush=True)
        subprocess.run(["g++","-std=c++17","-O3","-DNDEBUG","-march=native","-I"+str(d),
            *(["-DVCF_BENCH_WINDOW_M"] if variant in ("M","N","O") else []),
            *(["-DVCF_BENCH_WINDOW_N"] if variant in ("N","O") else []),
            *(["-DVCF_BENCH_WINDOW_O"] if variant=="O" else []),
            str(ROOT/"tests/forbidden-k-window-benchmark.cpp"),
            *[str(d/f) for f in ("vcf-pattern-engine-optimized.cpp","vcf-bitboard-engine.cpp","vcf-bitboard-legacy-extra.cpp")],
            "-o",str(exe)],check=True)
    # Build the pinned release using its own CMake target; only protocol
    # main is replaced. Both engine families use O3/native, without LTO.
    upstream=pathlib.Path(os.environ["RAPFI_UPSTREAM"]).resolve()
    shutil.copytree(upstream,t/"rapfi-release",ignore=shutil.ignore_patterns(".git"))
    source=t/"rapfi-release"/"Rapfi"
    shutil.copyfile(ROOT/"tests/rapfi-window-benchmark-bridge.cpp",source/"main.cpp")
    g=t/"G"
    # Q calls the original G recursive verifier on a scratch board. Root
    # directions are already known by Rapfi; only those keys are needed.
    with (g/"vcf-pattern-engine-optimized.cpp").open("a") as f:
        f.write("""
extern "C" bool vcfVerifyRapfiThree(std::array<uint8_t,225>* board,int idx,unsigned mask)
{
    ensureInitialized();
    RecursivePointInfo point;
    for(int d=0;d<4;++d)if(mask & (1U<<d)){
        const auto& line=recursiveLineInfoForKey(encodeRenjuBlackDirectionKey(board->data(),idx,d));
        if(line.openFourMask){
            point.openFourMasks[d]=line.openFourMask;
            point.suspectDirectionMask|=uint8_t(1U<<d);
        }
    }
    (*board)[idx]=BLACK;
    // Boolean-only verification: G's recursive early-failure pruning is safe.
    const bool result=verifyDoubleThreePlacedMutable(*board,idx,point,0,false).forbidden;
    (*board)[idx]=EMPTY;
    return result;
}
""")
    objs=[]
    for i,f in enumerate([ROOT/"tests/rapfi-window-benchmark.cpp",
                          *[g/x for x in ("vcf-pattern-engine-optimized.cpp","vcf-bitboard-engine.cpp","vcf-bitboard-legacy-extra.cpp")]]):
        obj=t/f"rapfi-bridge-{i}.o"
        subprocess.run(["g++","-std=c++17","-O3","-DNDEBUG","-march=native","-I"+str(g),
                        "-c",str(f),"-o",str(obj)],check=True)
        objs.append(obj)
    with (source/"CMakeLists.txt").open("a") as f:
        f.write("\ntarget_compile_options(rapfi PRIVATE -O3 -march=native)\n")
        f.write("target_link_libraries(rapfi PRIVATE "+" ".join('"'+str(o)+'"' for o in objs)+")\n")
    build=t/"rapfi-build"
    subprocess.run(["cmake","-S",str(source),"-B",str(build),"-DCMAKE_BUILD_TYPE=Release",
                    "-DNO_COMMAND_MODULES=ON","-DENABLE_LTO=OFF","-DCMAKE_CXX_COMPILER=g++"],check=True)
    subprocess.run(["cmake","--build",str(build),"--parallel","2"],check=True)
    shutil.copyfile(build/"pbrain-rapfi",t/"bench-J")
    (t/"bench-J").chmod(0o755)
    # Rebuild the exact same Rapfi executable, changing only the suspected
    # double-three branch; retain native recursion on other board sizes.
    boardcpp=source/"game/board.cpp"
    s=boardcpp.read_text()
    s=replace_once(s,'#include "board.h"','#include "board.h"\n#include <array>\nextern "C" bool vcfVerifyRapfiThree(std::array<uint8_t,225>*,int,unsigned);')
    s=replace_once(s,"    // Check false forbidden point by putting stones recursively.",
        """    // Q: isolate speculative black moves from all Rapfi caches.
    if (boardSize == 15) {
        std::array<uint8_t,225> flat;
        for(int y=0;y<15;++y)for(int x=0;x<15;++x){
            Color c=get(Pos(x,y));
            flat[y*15+x]=c==BLACK?1:c==WHITE?2:0;
        }
        // Rapfi RIGHT,DOWN,UP_RIGHT,DOWN_RIGHT vs G RIGHT,DOWN,DOWN_RIGHT,UP_RIGHT.
        constexpr int map[4]={0,1,3,2};
        unsigned mask=0;
        for(int d=0;d<4;++d){
            const auto pat=fpCell.pattern2x[d].patBlack;
            if(pat==F3||pat==F3S)mask|=1U<<map[d];
        }
        return vcfVerifyRapfiThree(&flat,pos.y()*15+pos.x(),mask);
    }
    // Check false forbidden point by putting stones recursively.""")
    boardcpp.write_text(s)
    print("BUILD Q Rapfi with G recursive verifier",flush=True)
    subprocess.run(["cmake","--build",str(build),"--parallel","2"],check=True)
    shutil.copyfile(build/"pbrain-rapfi",t/"bench-Q")
    (t/"bench-Q").chmod(0o755)
    def run(v,mode):
        out=subprocess.check_output([str(t/("bench-"+v)),mode],text=True)
        print(v,mode,"\n"+out,flush=True)
        return [r.split() for r in out.splitlines() if r.startswith(("JUDGE ","INIT ","MOVE_UNDO ","QUERY ","PASS ","HARD ","CHECKS ","RAPFI_DIFF ","MIXED ","THREE ","THREE_CORRECT ","THREE_MISMATCH "))]
    for mode in ("point","black"):
        pts={v:run(v,mode) for v in ("G","K","L","M","N","O","J","Q")}
        assert pts["J"][-1]==pts["Q"][-1]==pts["G"][-1]
        for v in ("K","L","M","N","O"):
            assert [x[:-1] if x[0] in ("JUDGE","INIT","MOVE_UNDO","QUERY","MIXED") else x for x in pts[v] if x[0]!="PASS"]==[x[:-1] if x[0] in ("JUDGE","INIT","MOVE_UNDO","QUERY","MIXED") else x for x in pts["G"] if x[0]!="PASS"]
        assert [x for x in pts["N"] if x[0]=="PASS"]==[x for x in pts["M"] if x[0]=="PASS"]
        assert [x for x in pts["O"] if x[0]=="PASS"]==[x for x in pts["M"] if x[0]=="PASS"]
        for n in ("5","25","55"):
            for v,rows in pts.items():
                if v in ("J","Q"):
                    print("RAPFI_DIFF_SUMMARY",mode,n,v,next(x[2:] for x in rows if x[0]=="RAPFI_DIFF" and x[1]==n),flush=True)
                    continue
                passrow=next(x for x in rows if x[0]=="PASS" and x[1]==n)
                print("PASS_RATE",mode,n,v,int(passrow[2])/int(passrow[3]),flush=True)
            for kind in ("INIT","JUDGE","MOVE_UNDO","QUERY"):
                med={v:statistics.median(float(x[-1]) for x in rows if x[0]==kind and x[1]==n) for v,rows in pts.items()}
                print(kind+"_MEDIAN",mode,n,med,flush=True)
            for q in ("1","2","4","8","16","32","64","all"):
                med={v:statistics.median(float(x[-1]) for x in rows if x[0]=="MIXED" and x[1]==n and x[2]==q) for v,rows in pts.items()}
                counts={v:sorted(set(int(x[-2]) for x in rows if x[0]=="MIXED" and x[1]==n and x[2]==q)) for v,rows in pts.items()}
                print("MIXED_MEDIAN",mode,n,q,med,flush=True)
                print("MIXED_COUNTS",mode,n,q,counts,flush=True)
        print("CORRECT",mode,pts["G"][-1],flush=True)
    three={v:run(v,"three") for v in ("J","Q")}
    for v,rows in three.items():
        print("THREE_SUMMARY",v,next(x[1:] for x in rows if x[0]=="THREE_CORRECT"),
              statistics.median(float(x[-1]) for x in rows if x[0]=="THREE"),flush=True)
    hard={v:[] for v in ("G","K","L","M","N","O")}
    for trial in range(15):
        order=("G","K","L","M","N","O")
        for v in order[trial%len(order):]+order[:trial%len(order)]:
            hard[v].append(run(v,"hard"))
    base=[r[:-1] for r in hard["G"][0]]
    for v, runs in hard.items():
        assert all([r[:-1] for r in run]==base for run in runs),(v,base,runs)
    for i,row in enumerate(base):
        med={v:statistics.median(float(run[i][-1]) for run in runs) for v,runs in hard.items()}
        print("HARD_MEDIAN",row,med,flush=True)
    print("VCF_RESULTS_IDENTICAL",pts["G"][-1],flush=True)
