"""Create a test-only KataGomo TU with exactly one substituted method."""
import pathlib, sys
root=pathlib.Path(sys.argv[1])
source=(root/"ForbiddenPointFinder.cpp").read_bytes()
start=source.index(b"bool CForbiddenPointFinder::IsDoubleThree(int x, int y)")
opening=source.index(b"{",start)+1
# Preserve the original encoding, including non-UTF-8 comments, and
# retain the original implementation for non-15 boards.
insertion=b"""
    if (f_boardsize == 15) {
        return vcfDoubleThreeFromKata(reinterpret_cast<const char*>(cBoard),
                                    sizeof(cBoard[0]), x, y);
    }
"""
source=b'extern "C" bool vcfDoubleThreeFromKata(const char*, int, int, int);\n'+source[:opening]+insertion+source[opening:]
(root/"ForbiddenPointFinderVcfThree.cpp").write_bytes(source)
