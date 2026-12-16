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

def tt_layout(s):
    s = replace(s, """    struct Slot {
        Key key {};
        uint64_t tag = 0;
        uint32_t generation = 0;
    };""", """    struct Meta {
        uint64_t tag = 0;
        uint32_t generation = 0;
    };""")
    s = replace(s, "        vector<Slot> slots;", "        vector<Meta> metadata;\n        vector<Key> keys;")
    s = replace(s, """            if (slots.empty())
                slots.resize(size_t(1) << exponent);""", """            if (metadata.empty()) {
                metadata.resize(size_t(1) << exponent);
                keys.resize(size_t(1) << exponent);
            }""")
    s = replace(s, "                for (Slot &slot : slots)", "                for (Meta &slot : metadata)")
    s = replace(s, """    static bool exactMatch(const Slot &slot, const Key &key, uint64_t tag)
    {
        return slot.generation == storage.generation
            && slot.tag == tag
            && slot.key == key;
    }

    static void writeSlot(Slot &slot, const Key &key, uint64_t tag)
    {
        slot.key = key;
        slot.tag = tag;
        slot.generation = storage.generation;""", """    static bool exactMatch(size_t index, const Key &key, uint64_t tag)
    {
        const Meta &slot=storage.metadata[index];
        return slot.generation == storage.generation
            && slot.tag == tag
            && storage.keys[index] == key;
    }

    static void writeSlot(size_t index, const Key &key, uint64_t tag)
    {
        Meta &slot=storage.metadata[index];
        storage.keys[index] = key;
        slot.tag = tag;
        slot.generation = storage.generation;""")
    s = replace(s, "        vector<Slot>().swap(storage.slots);", "        vector<Meta>().swap(storage.metadata);\n        vector<Key>().swap(storage.keys);")
    s = replace(s, """            const Slot &slot = storage.slots[base + way];
            if (exactMatch(slot, key, tag)) {
                storage.telemetry.hits++;
                return &slot.key;""", """            const size_t index=base+way;
            if (exactMatch(index, key, tag)) {
                storage.telemetry.hits++;
                return &storage.keys[index];""")
    s = replace(s, """            Slot &slot = storage.slots[base + way];
            if (exactMatch(slot, key, tag))
                return;
            if (slot.generation != storage.generation) {
                writeSlot(slot, key, tag);""", """            const size_t index=base+way;
            if (exactMatch(index, key, tag))
                return;
            if (storage.metadata[index].generation != storage.generation) {
                writeSlot(index, key, tag);""")
    s = replace(s, "        writeSlot(storage.slots[base + victim], key, tag);", "        writeSlot(base + victim, key, tag);")
    return s

def tt_early(s):
    if "vector<Meta>" in s:
        return replace(s, """            const size_t index=base+way;
            if (exactMatch(index, key, tag)) {""", """            const size_t index=base+way;
            // Insertion always fills the first stale generation; no deletion.
            if (storage.metadata[index].generation != storage.generation) return nullptr;
            if (exactMatch(index, key, tag)) {""")
    return replace(s, """            const Slot &slot = storage.slots[base + way];
            if (exactMatch(slot, key, tag)) {""", """            const Slot &slot = storage.slots[base + way];
            // Insertion always fills the first stale generation; no deletion.
            if (slot.generation != storage.generation) return nullptr;
            if (exactMatch(slot, key, tag)) {""")

def update_hoist(s):
    s = replace(s, """        board.play(idx, side);
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++) {
            const int id = WINDOW_TABLE.byPoint[idx][i];
            if (side == BLACK)
                blackCount[id]++;
            else
                whiteCount[id]++;
            refresh(id);
        }""", """        board.play(idx, side);
        auto &own = side == BLACK ? blackCount : whiteCount;
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++) {
            const int id = WINDOW_TABLE.byPoint[idx][i];
            ++own[id];
            refresh(id);
        }""")
    s = replace(s, """        const int side = board.cells[idx];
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
        if (side != BLACK && side != WHITE) return;
        auto &own = side == BLACK ? blackCount : whiteCount;
        const int n = WINDOW_TABLE.byPointCount[idx];
        for (int i = 0; i < n; i++) {
            const int id = WINDOW_TABLE.byPoint[idx][i];
            --own[id];
            refresh(id);
        }
        board.undo(idx);""")
    return s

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

tt=(BASE/TT).read_text()
p1=(BASE/P1).read_text()
p2=(BASE/P2).read_text()
pk1,pk2=update_packed(p1,p2)
variants={
    "T1": {TT: tt_layout(tt)},
    "T2": {TT: tt_early(tt)},
    "U1": {P2: update_hoist(p2)},
    "U2": {P1: update_lut(p1)},
    "U3": {P1: pk1, P2: pk2},
    "ALL": {TT: tt_early(tt_layout(tt)), P1: update_lut(pk1,True), P2: pk2},
}
for name, edits in variants.items():
    target=Path(name)
    target.mkdir()
    shutil.copytree(BASE/"rapfi",target/"rapfi")
    for file, content in edits.items():
        (target/file).write_text(content)
    print("Variant",name,":",", ".join(edits))
