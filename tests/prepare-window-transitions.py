"""Create independently compiled variants from one immutable baseline.
Only benchmark copies are edited; no compile-time or runtime switch in hot code.
"""
from pathlib import Path
import shutil

BASE = Path("old")
TT = "rapfi/vcf-bitboard-search-single-tt-v5.inc"
P1 = "rapfi/vcf-bitboard-search-fast-part1.inc"
P2 = "rapfi/vcf-bitboard-search-fast-part2.inc"

def replace(s, old, new):
    assert s.count(old) == 1, repr(old[:100])
    return s.replace(old, new)

def update_lut(s, packed=False):
    s = replace(s, "uint8_t classifyWindow(uint8_t blackCount, uint8_t whiteCount)", "constexpr uint8_t classifyWindow(uint8_t blackCount, uint8_t whiteCount)")
    s = replace(s, "struct Position {", """constexpr auto WINDOW_CATEGORY_TABLE = [] {
    std::array<uint8_t,64> table {};
    for (unsigned w=0; w<8; ++w)
        for (unsigned b=0; b<8; ++b)
            table[b|(w<<3)]=classifyWindow(uint8_t(b),uint8_t(w));
    return table;
}();

struct Position {""")
    if packed:
        return replace(s, "        setCategory(id, classifyWindow(packedCount[id]&7, packedCount[id]>>3));", "        setCategory(id, WINDOW_CATEGORY_TABLE[packedCount[id]]);")
    return replace(s, "        setCategory(id, classifyWindow(blackCount[id], whiteCount[id]));", "        setCategory(id, WINDOW_CATEGORY_TABLE[blackCount[id] | (whiteCount[id]<<3)]);")

def update_packed(p1,p2):
    p1 = replace(p1, """    std::array<uint8_t, WINDOW_COUNT> blackCount {};
    std::array<uint8_t, WINDOW_COUNT> whiteCount {};""", """    // Each window has at most five stones. Three bits per color suffice.
    std::array<uint8_t, WINDOW_COUNT> packedCount {};""")
    p1 = replace(p1, "        blackCount.fill(0);\n        whiteCount.fill(0);", "        packedCount.fill(0);")
    p1 = replace(p1, "        setCategory(id, classifyWindow(blackCount[id], whiteCount[id]));", "        setCategory(id, classifyWindow(packedCount[id]&7, packedCount[id]>>3));")
    p2 = replace(p2, "            blackCount[id] = black;\n            whiteCount[id] = white;", "            packedCount[id] = uint8_t(black | (white<<3));")
    p2 = replace(p2, "        return side == BLACK ? blackCount[id] : whiteCount[id];", "        return side == BLACK ? packedCount[id]&7 : packedCount[id]>>3;")
    p2 = replace(p2, "        return side == BLACK ? whiteCount[id] : blackCount[id];", "        return side == BLACK ? packedCount[id]>>3 : packedCount[id]&7;")
    p2 = replace(p2, """        board.play(idx, side);
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++) {
            const int id = WINDOW_TABLE.byPoint[idx][i];
            if (side == BLACK)
                blackCount[id]++;
            else
                whiteCount[id]++;
            refresh(id);
        }""", """        board.play(idx, side);
        const uint8_t delta=side==BLACK?1:8;
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++) {
            const int id = WINDOW_TABLE.byPoint[idx][i];
            packedCount[id]+=delta;
            refresh(id);
        }""")
    p2 = replace(p2, """        const int side = board.cells[idx];
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++) {
            const int id = WINDOW_TABLE.byPoint[idx][i];
            if (side == BLACK)
                blackCount[id]--;
            else if (side == WHITE)
                whiteCount[id]--;
            refresh(id);
        }
        board.undo(idx);""", """        const int side = board.cells[idx];
        if (side!=BLACK && side!=WHITE) return;
        const uint8_t delta=side==BLACK?1:8;
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++) {
            const int id = WINDOW_TABLE.byPoint[idx][i];
            packedCount[id]-=delta;
            refresh(id);
        }
        board.undo(idx);""")
    p2 = replace(p2,"count+=position.blackCount[id];","count+=position.count(id,BLACK);")
    p2 = replace(p2,"position.whiteCount[id]==0 && position.blackCount[id]>=2","position.count(id,WHITE)==0 && position.count(id,BLACK)>=2")
    return p1,p2


# U2+U3, deliberately without TT layout changes.
p1,p2=update_packed((BASE/P1).read_text(),(BASE/P2).read_text())
p1=update_lut(p1,True)

# U4: use the old category for active pure-color windows, with a
# count-table fallback for inactive windows (which merge many states).
u4helper="""    void stepCategory(int id, int ownBase, bool placing)
    {
        const uint8_t previous=category[id];
        uint8_t next;
        if (previous>=6)
            next=WINDOW_CATEGORY_TABLE[packedCount[id]];
        else if (previous>=ownBase && previous<ownBase+3)
            next=placing ? uint8_t(previous+1)
                         : (previous==ownBase ? NO_CATEGORY : uint8_t(previous-1));
        else
            next=NO_CATEGORY;
        setCategory(id,next);
    }

"""
u4p1=replace(p1,"    void load(const uint8_t *source)\n    {\n        board.load(source);",u4helper+"    void load(const uint8_t *source)\n    {\n        board.load(source);")
u4p2=replace(p2,"""        const uint8_t delta=side==BLACK?1:8;
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++) {
            const int id = WINDOW_TABLE.byPoint[idx][i];
            packedCount[id]+=delta;
            refresh(id);
        }""","""        const uint8_t delta=side==BLACK?1:8;
        const int ownBase=side==BLACK?BLACK3:WHITE3;
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++) {
            const int id = WINDOW_TABLE.byPoint[idx][i];
            packedCount[id]+=delta;
            stepCategory(id,ownBase,true);
        }""")
u4p2=replace(u4p2,"""        const uint8_t delta=side==BLACK?1:8;
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++) {
            const int id = WINDOW_TABLE.byPoint[idx][i];
            packedCount[id]-=delta;
            refresh(id);
        }""","""        const uint8_t delta=side==BLACK?1:8;
        const int ownBase=side==BLACK?BLACK3:WHITE3;
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++) {
            const int id = WINDOW_TABLE.byPoint[idx][i];
            packedCount[id]-=delta;
            stepCategory(id,ownBase,false);
        }""")

# Four rows: black play, black undo, white play, white undo.
# U5: one table lookup returns both the new packed count and category.
# U6: also records the old category and whether a bitset change is needed.
table_prefix="""constexpr auto WINDOW_TRANSITIONS = [] {
    std::array<std::array<ENTRY,64>,4> table {};
    constexpr int delta[4]={1,-1,8,-8};
    for (int op=0;op<4;++op) for (int state=0;state<64;++state) {
        const int b=state&7,w=state>>3;
        const bool play=(op&1)==0;
        const bool black=op<2;
        if (b+w>5 || (play && b+w==5) || (!play && (black?b:w)==0))
            continue;
        const int next=state+delta[op];
        const uint8_t from=WINDOW_CATEGORY_TABLE[state],to=WINDOW_CATEGORY_TABLE[next];
        table[op][state]=ENCODE;
    }
    return table;
}();

"""
u5table=table_prefix.replace("ENTRY","uint16_t").replace("ENCODE","uint16_t(next | (uint16_t(to)<<8))")
u6table=table_prefix.replace("ENTRY","uint32_t").replace("ENCODE","uint32_t(next | (uint32_t(to)<<8) | (uint32_t(from)<<16) | (uint32_t(from!=to)<<24))")
u5helper="""    void applyTransition(int id, const std::array<uint16_t,64> &transitions)
    {
        const uint16_t entry=transitions[packedCount[id]];
        packedCount[id]=uint8_t(entry);
        setCategory(id,uint8_t(entry>>8));
    }

"""
u6helper="""    void applyTransition(int id, const std::array<uint32_t,64> &transitions)
    {
        const uint32_t entry=transitions[packedCount[id]];
        packedCount[id]=uint8_t(entry);
        if (!(entry>>24)) return;
        const uint8_t next=uint8_t(entry>>8), previous=uint8_t(entry>>16);
        const int word=id>>6;
        const uint64_t bit=uint64_t(1)<<(id&63);
        if (previous<6) active[previous][word]&=~bit;
        if (next<6) active[next][word]|=bit;
        category[id]=next;
    }

"""
def transition_variant(table,helper):
    a=replace(p1,"struct Position {",table+"struct Position {")
    a=replace(a,"    void load(const uint8_t *source)\n    {\n        board.load(source);",helper+"    void load(const uint8_t *source)\n    {\n        board.load(source);")
    b=replace(p2,"""        const uint8_t delta=side==BLACK?1:8;
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++) {
            const int id = WINDOW_TABLE.byPoint[idx][i];
            packedCount[id]+=delta;
            refresh(id);
        }""","""        const auto &transitions=WINDOW_TRANSITIONS[side==BLACK?0:2];
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++)
            applyTransition(WINDOW_TABLE.byPoint[idx][i],transitions);""")
    b=replace(b,"""        const uint8_t delta=side==BLACK?1:8;
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++) {
            const int id = WINDOW_TABLE.byPoint[idx][i];
            packedCount[id]-=delta;
            refresh(id);
        }""","""        const auto &transitions=WINDOW_TRANSITIONS[side==BLACK?1:3];
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++)
            applyTransition(WINDOW_TABLE.byPoint[idx][i],transitions);""")
    return a,b
u5p1,u5p2=transition_variant(u5table,u5helper)
u6p1,u6p2=transition_variant(u6table,u6helper)
variants={
    "base23":{P1:p1,P2:p2},
    "U4":{P1:u4p1,P2:u4p2},
    "U5":{P1:u5p1,P2:u5p2},
    "U6":{P1:u6p1,P2:u6p2},
}
for name, edits in variants.items():
    target=Path(name)
    target.mkdir()
    shutil.copytree(BASE/"rapfi",target/"rapfi")
    for file, content in edits.items():
        (target/file).write_text(content)
    print("Variant",name,":",", ".join(edits))
