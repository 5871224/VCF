#pragma once
#include <cstdint>

// Shared native / Wasm ABI for callers that only need forbidden information.
#pragma pack(push, 1)
struct ForbiddenExportResult {
    uint8_t forbidden;
    uint8_t forbiddenType;
    uint8_t realThreeDirections;
    uint8_t reserved;
};
#pragma pack(pop)
static_assert(sizeof(ForbiddenExportResult) == 4, "ForbiddenExportResult must remain a 4-byte ABI");

extern "C" int vcfAnalyzeForbidden(const uint8_t *board, int idx, int rule,
                                   int method, ForbiddenExportResult *out);

// Internal boolean-only path after a proven safe search prefilter. -1 invalid.
extern "C" int vcfIsForbiddenPrechecked(const uint8_t *board, int idx);

// Internal Renju black legality check with nearby-stone prefilter.
int vcfIsForbiddenForSearch(const uint8_t *board, int idx);

// Internal only. The caller proved a closed four with a single winning point.
bool vcfForbiddenOnFour(const uint8_t *board, int idx, int direction);
