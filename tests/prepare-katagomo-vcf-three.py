"""Create a test-only KataGomo TU with exactly one substituted method."""
import pathlib, sys
root=pathlib.Path(sys.argv[1])
original=root/"ForbiddenPointFinder.cpp"
source=original.read_text(encoding="utf-8")
start=source.index("bool CForbiddenPointFinder::IsDoubleThree(int x, int y)")
opening=source.index("{",start)+1
# Preserve original implementation for non-15 boards.
insertion="""
    if (f_boardsize == 15) {
        return vcfDoubleThreeFromKata(reinterpret_cast<const char*>(cBoard),
                                    sizeof(cBoard[0]), x, y);
    }
"""
source='extern "C" bool vcfDoubleThreeFromKata(const char*, int, int, int);\n'+source[:opening]+insertion+source[opening:]
(root/"ForbiddenPointFinderVcfThree.cpp").write_text(source,encoding="utf-8")
