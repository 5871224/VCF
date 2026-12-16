// Test-only access to the unchanged G core, before the optional 16-point
// check. This translation unit is built against the pinned optimized checkout.
#include "vcf-pattern-engine-optimized.cpp"

extern "C" int vcfAnalyzeForbiddenOptimizedNoNear(const uint8_t *board,
                                                  int idx, int rule, int method,
                                                  ForbiddenExportResult *out)
{
    ensureInitialized();
    if (!board || !out || idx < 0 || idx >= BOARD_CELLS
        || rule != RENJU || method != TERNARY_MAINTAINED)
        return 0;
    const ForbiddenResult forbidden = board[idx] == EMPTY
        ? analyzeRenjuBlackForbidden(board, idx)
        : ForbiddenResult {false, FORBID_OCCUPIED, 0};
    *out = ForbiddenExportResult {};
    out->forbidden = forbidden.forbidden ? 1 : 0;
    out->forbiddenType = forbidden.type;
    out->realThreeDirections = forbidden.realThreeDirections;
    return 1;
}
