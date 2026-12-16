"""Isolate the four previously tested candidate hot-path changes."""
from pathlib import Path
import shutil

base=Path("old")
combined=Path("combined")
P2="rapfi/vcf-bitboard-search-fast-part2.inc"
P3="rapfi/vcf-bitboard-search-fast-part3.inc"
p2=(base/P2).read_text()
p3=(base/P3).read_text()
c2=(combined/P2).read_text()
c3=(combined/P3).read_text()

def rep(s,a,b):
    assert s.count(a)==1,repr(a[:120])
    return s.replace(a,b)

# C1: only forced-point local window iteration.
forced=c2[c2.index("    // Forced counters can only"):c2.index("    forCandidateCategory(4,")]
s1=rep(p2,"    position.forEachCategory(attacker, 4, [&](int id) {",forced+"    forCandidateCategory(4, [&](int id) {")
s1=rep(s1,"    position.forEachCategory(attacker, 3, [&](int id) {","    forCandidateCategory(3, [&](int id) {")

# C2: only already-confirmed legal five completions, in all three callers.
s2=rep(p2,"    if (idx < BOARD_CELLS && !threat.contains(idx) && fullLegal(position, idx, side, rule))","    if (idx < BOARD_CELLS && !threat.contains(idx))")
s2=rep(s2,"        if (idx < BOARD_CELLS && !seen[idx] && fullLegal(position, idx, side, rule)) {","        if (idx < BOARD_CELLS && !seen[idx]) {")
s2=rep(s2,"        if (!position.empty(idx) || !fullLegal(position, idx, attacker, rule))","        if (!position.empty(idx) || (!scratch.acc[idx].immediate && !fullLegal(position, idx, attacker, rule)))")

# C3: only sparse scratch clearing. Retain both original sorts and full legality.
s3=rep(p2,"    scratch.acc.fill(CandidateAcc {});\n","")
s3=rep(s3,"""        if (!position.empty(idx) || !fullLegal(position, idx, attacker, rule))
            continue;
        Candidate &candidate = candidates.items[candidates.count++];
        candidate = Candidate {};
        candidate.idx = uint8_t(idx);
        candidate.immediate = scratch.acc[idx].immediate;
        candidate.defenseCount = scratch.acc[idx].defenseCount;
        candidate.defenses = scratch.acc[idx].defenses;""","""        const CandidateAcc acc = scratch.acc[idx];
        scratch.acc[idx] = CandidateAcc {};
        if (!position.empty(idx) || !fullLegal(position, idx, attacker, rule))
            continue;
        Candidate &candidate = candidates.items[candidates.count++];
        candidate = Candidate {};
        candidate.idx = uint8_t(idx);
        candidate.immediate = acc.immediate;
        candidate.defenseCount = acc.defenseCount;
        candidate.defenses = acc.defenses;""")

# C4: only one total-order sort, preserving original point tie-break.
s4=rep(p2,"    std::sort(scratch.touched.begin(), scratch.touched.begin() + touchedCount);\n","")
# The previous combined change's part3 is exactly the sort optimization.
assert c3[c3.index("// Read-only single-VCF diagnostics"):]==p3[p3.index("// Read-only single-VCF diagnostics"):]

variants={
    "C1":{P2:s1},
    "C2":{P2:s2},
    "C3":{P2:s3},
    "C4":{P2:s4,P3:c3},
    "ALL":{P2:c2,P3:c3},
}
for name,edits in variants.items():
    target=Path(name)
    target.mkdir()
    shutil.copytree(base/"rapfi",target/"rapfi")
    for file,content in edits.items():
        (target/file).write_text(content)
    print("Variant",name,":",", ".join(edits))
