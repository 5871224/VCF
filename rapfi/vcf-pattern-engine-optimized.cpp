// 正式建置入口：保留原棋型查表核心，改寫對外禁手判斷流程。
// 第一次四方向棋型結果直接用於正五、長連、四四與疑似三三初篩；
// 只有疑似三三需要複製完整棋盤並驗證活四延伸點。

#ifdef VCF_PATTERN_TEST_MAIN
#define VCF_PATTERN_OPTIMIZED_TEST_MAIN 1
#undef VCF_PATTERN_TEST_MAIN
#endif

#if defined(_MSC_VER)
#include <intrin.h>
#endif

#define vcfPatternSelfTest vcfPatternSelfTestLegacy
#define vcfLookupBenchmark vcfLookupBenchmarkLegacy
#define vcfAnalyzePoint vcfAnalyzePointLegacy
#include "vcf-pattern-engine.cpp"
#undef vcfAnalyzePoint
#undef vcfLookupBenchmark
#undef vcfPatternSelfTest

#include "vcf-forbidden-api.h"
extern "C" int vcfAnalyzePoint(const uint8_t *board,
                                int idx,
                                int side,
                                int rule,
                                int method,
                                ExportResult *out);

namespace {

constexpr uint8_t RECURSIVE_LINE_READY = 1U << 7;
constexpr uint8_t RECURSIVE_HAS_FIVE_RUN = 1U << 0;
constexpr uint8_t RECURSIVE_HAS_FIVE_COMPLETION = 1U << 1;

inline int firstSetBit32(unsigned value)
{
#if defined(_MSC_VER)
    unsigned long bit = 0;
    _BitScanForward(&bit, value);
    return int(bit);
#else
    return __builtin_ctz(value);
#endif
}

struct RecursiveLineInfo {
    uint16_t openFourMask = 0;
    uint8_t flags = 0;
};

struct RecursivePointInfo {
    std::array<uint16_t, 4> openFourMasks {};
    uint8_t suspectDirectionMask = 0;
};

struct RecursiveDoubleThreeResult {
    bool forbidden = false;
    uint8_t realThreeDirections = 0;
};

std::array<RecursiveLineInfo, TERNARY_KEY_COUNT> RECURSIVE_LINE_TABLE {};

bool resolveSimpleForbidden(const PointResult &analysis, ForbiddenResult &result)
{
    if (analysis.pattern4 != FORBID) {
        result = {
            false,
            analysis.pattern4 == A_FIVE ? FORBID_LEGAL_FIVE : FORBID_LEGAL,
            0,
        };
        return true;
    }
    if (analysis.actualOverlineMask) {
        result = {true, FORBID_OVERLINE, 0};
        return true;
    }
    if (analysis.sameLineDoubleFourMask) {
        result = {true, FORBID_DOUBLE_FOUR, 0};
        return true;
    }

    int fourCount = 0;
    for (uint8_t pattern : analysis.directions)
        if (pattern == B4 || pattern == F4)
            fourCount++;
    if (fourCount >= 2) {
        result = {true, FORBID_DOUBLE_FOUR, 0};
        return true;
    }
    return false;
}

int variableBitFromLineIndex(int lineIndex)
{
    return lineIndex < MAX_HALF ? lineIndex : lineIndex - 1;
}

int offsetFromVariableBit(int bit)
{
    return bit < MAX_HALF ? bit - MAX_HALF : bit - MAX_HALF + 1;
}

// Geometry is constant for a 15x15 board. A key uses the contiguous
// in-board variable slots and a precomputed contribution from wall slots.
// No coordinates, bounds checks, Line construction or relative-color
// branches inside the hot direction loop.
constexpr std::array<uint16_t, 10> FAST_POW3 {
    1, 3, 9, 27, 81, 243, 729, 2187, 6561, 19683
};
struct DirectionKeyGeometry {
    std::array<uint8_t, 10> indices {};
    uint16_t blockedKey = 0;
    uint8_t begin = 10;
    uint8_t end = 0;
};

template<int Half>
constexpr auto makeDirectionKeyGeometry()
{
    std::array<std::array<DirectionKeyGeometry, 4>, BOARD_CELLS> result {};
    for (int idx = 0; idx < BOARD_CELLS; ++idx)
        for (int direction = 0; direction < 4; ++direction) {
            auto &g = result[idx][direction];
            for (int bit = 0; bit < Half * 2; ++bit) {
                const int offset = bit < Half ? bit - Half : bit - Half + 1;
                const int x = idx % BOARD_SIZE + DX[direction] * offset;
                const int y = idx / BOARD_SIZE + DY[direction] * offset;
                if (x >= 0 && x < BOARD_SIZE && y >= 0 && y < BOARD_SIZE) {
                    g.indices[bit] = uint8_t(y * BOARD_SIZE + x);
                    if (g.begin > bit)
                        g.begin = uint8_t(bit);
                    g.end = uint8_t(bit + 1);
                }
                else
                    g.blockedKey += uint16_t(2 * FAST_POW3[bit]);
            }
        }
    return result;
}

template<int Half>
constexpr auto DIRECTION_KEY_GEOMETRY = makeDirectionKeyGeometry<Half>();

template<uint8_t Side>
inline unsigned fastDigit(uint8_t cell)
{
    if constexpr (Side == BLACK)
        return cell > BLACK ? 2U : unsigned(cell);
    return cell == EMPTY ? 0U : cell == WHITE ? 1U : 2U;
}

template<int Half, uint8_t Side>
uint32_t encodeDirectionKeyFast(const uint8_t *board, int idx, int direction)
{
    const auto &g = DIRECTION_KEY_GEOMETRY<Half>[idx][direction];
    uint32_t key = g.blockedKey;
    // Interior slots form a fixed-size loop that the compiler can unroll.
    if (g.begin == 0 && g.end == Half * 2) {
        for (int bit = 0; bit < Half * 2; ++bit)
            key += fastDigit<Side>(board[g.indices[bit]]) * FAST_POW3[bit];
    }
    else {
        for (int bit = g.begin; bit < g.end; ++bit)
            key += fastDigit<Side>(board[g.indices[bit]]) * FAST_POW3[bit];
    }
    return key;
}

uint32_t encodeRenjuBlackDirectionKey(const uint8_t *board, int idx, int direction)
{
    return encodeDirectionKeyFast<5, BLACK>(board, idx, direction);
}

constexpr uint8_t ROOT_PATTERN_MASK = 0x0f;
constexpr uint8_t ROOT_OVERLINE = 0x10;
constexpr uint8_t ROOT_SAME_LINE_DOUBLE_FOUR = 0x20;

// Only Renju black OL conflates two distinct patterns. Resolve that
// ambiguity once per key, rather than calling countLine at every point.
const std::array<uint8_t, TERNARY_KEY_COUNT>& renjuBlackRootTable()
{
    static const auto table = [] {
        std::array<uint8_t, TERNARY_KEY_COUNT> result {};
        const ModeTables &mode = MODES[modeIndex(RENJU, BLACK)];
        for (uint32_t key = 0; key < TERNARY_KEY_COUNT; ++key) {
            uint8_t value = mode.ternaryTable[key];
            if (value == OL) {
                const Line line = decodeTernaryLine(key, mode.variableCells);
                value |= countLine(line).realLen >= 6
                    ? ROOT_OVERLINE : ROOT_SAME_LINE_DOUBLE_FOUR;
            }
            result[key] = value;
        }
        return result;
    }();
    return table;
}

using DirectionKeys = std::array<uint32_t, 4>;

template<int Half, uint8_t Side>
PointResult classifyPointFastImpl(const uint8_t *board, int idx, int rule,
                                 DirectionKeys *keys)
{
    PointResult point;
    const bool renjuBlack = rule == RENJU && Side == BLACK;
    const uint8_t *table = renjuBlack ? renjuBlackRootTable().data()
        : MODES[modeIndex(rule, Side)].ternaryTable.data();
    for (int d = 0; d < 4; ++d) {
        const uint32_t key = encodeDirectionKeyFast<Half, Side>(board, idx, d);
        if (keys)
            (*keys)[d] = key;
        const uint8_t value = table[key];
        point.directions[d] = value & ROOT_PATTERN_MASK;
        if ((value & ROOT_OVERLINE) || (rule == STANDARD && value == OL))
            point.actualOverlineMask |= uint8_t(1U << d);
        if (value & ROOT_SAME_LINE_DOUBLE_FOUR)
            point.sameLineDoubleFourMask |= uint8_t(1U << d);
    }
    point.pattern4 = combinePattern4(point.directions, rule, Side);
    return point;
}

PointResult classifyPointFast(const uint8_t *board, int idx, int side, int rule,
                              DirectionKeys *keys = nullptr)
{
    if (side == BLACK)
        return rule == FREESTYLE ? classifyPointFastImpl<4, BLACK>(board, idx, rule, keys)
                                 : classifyPointFastImpl<5, BLACK>(board, idx, rule, keys);
    return rule == FREESTYLE ? classifyPointFastImpl<4, WHITE>(board, idx, rule, keys)
                             : classifyPointFastImpl<5, WHITE>(board, idx, rule, keys);
}

const RecursiveLineInfo &recursiveLineInfoForKey(uint32_t key)
{
    RecursiveLineInfo &result = RECURSIVE_LINE_TABLE[key];
    if (result.flags & RECURSIVE_LINE_READY)
        return result;

    ModeTables &mode = MODES[modeIndex(RENJU, BLACK)];
    const Line line = decodeTernaryLine(key, mode.variableCells);
    const CountInfo count = countLine(line);
    const uint8_t pattern = mode.ternaryTable[key];

    uint8_t flags = RECURSIVE_LINE_READY;
    if (count.realLen >= 5)
        flags |= RECURSIVE_HAS_FIVE_RUN;

    // 遞迴層只需要知道是否至少存在一個合法連五點。
    // B4、F4，以及沒有實際長連的同線雙四，都符合這個條件。
    if (pattern == B4 || pattern == F4 || (pattern == OL && count.realLen < 6))
        flags |= RECURSIVE_HAS_FIVE_COMPLETION;

    uint16_t openFourMask = 0;
    if (pattern == F3 || pattern == F3S) {
        const int mid = line.len >> 1;
        for (int lineIndex = count.start; lineIndex <= count.end; lineIndex++) {
            if (line.cells[lineIndex] != EMPT)
                continue;

            Line shifted = shiftLine(line, lineIndex);
            shifted.cells[mid] = SELF;
            if (classifyLine(mode, shifted) == F4)
                openFourMask |= uint16_t(1U << variableBitFromLineIndex(lineIndex));
        }
    }

    result.openFourMask = openFourMask;
    result.flags = flags;
    return result;
}

const RecursiveLineInfo &recursiveLineInfo(const uint8_t *board,
                                           int idx,
                                           int direction)
{
    return recursiveLineInfoForKey(encodeRenjuBlackDirectionKey(board, idx, direction));
}

int countDirectionBits(uint8_t mask)
{
    int count = 0;
    while (mask) {
        mask &= uint8_t(mask - 1);
        count++;
    }
    return count;
}

int extensionIndexFromBit(int idx, int direction, int bit)
{
    const int offset = offsetFromVariableBit(bit);
    const int x = idx % BOARD_SIZE + DX[direction] * offset;
    const int y = idx / BOARD_SIZE + DY[direction] * offset;
    return inBoard(x, y) ? y * BOARD_SIZE + x : -1;
}

RecursiveDoubleThreeResult verifyDoubleThreePlacedMutable(
    std::array<uint8_t, BOARD_CELLS> &board,
    int idx,
    const RecursivePointInfo &point,
    int depth,
    bool needExactCount);

bool isOpenFourExtensionLegalMutable(std::array<uint8_t, BOARD_CELLS> &board,
                                     int extensionIdx,
                                     int originalDirection,
                                     int depth)
{
    if (extensionIdx < 0 || extensionIdx >= BOARD_CELLS || board[extensionIdx] != EMPTY)
        return false;
    if (depth > BOARD_CELLS)
        return false;

    board[extensionIdx] = BLACK;

    RecursivePointInfo nestedPoint;
    bool rejected = false;
    for (int direction = 0; direction < 4; direction++) {
        if (direction == originalDirection)
            continue;

        const RecursiveLineInfo &line = recursiveLineInfo(board.data(), extensionIdx, direction);
        if (line.flags & (RECURSIVE_HAS_FIVE_RUN | RECURSIVE_HAS_FIVE_COMPLETION)) {
            rejected = true;
            break;
        }
        if (line.openFourMask) {
            nestedPoint.openFourMasks[direction] = line.openFourMask;
            nestedPoint.suspectDirectionMask |= uint8_t(1U << direction);
        }
    }

    bool legal = false;
    if (!rejected) {
        if (countDirectionBits(nestedPoint.suspectDirectionMask) < 2)
            legal = true;
        else {
            const RecursiveDoubleThreeResult nested = verifyDoubleThreePlacedMutable(
                board, extensionIdx, nestedPoint, depth + 1, false);
            legal = !nested.forbidden;
        }
    }

    board[extensionIdx] = EMPTY;
    return legal;
}

RecursiveDoubleThreeResult verifyDoubleThreePlacedMutable(
    std::array<uint8_t, BOARD_CELLS> &board,
    int idx,
    const RecursivePointInfo &point,
    int depth,
    bool needExactCount)
{
    if (depth > BOARD_CELLS)
        return {true, 2};

    int confirmedReal = 0;
    int remainingPossible = countDirectionBits(point.suspectDirectionMask);
    uint8_t pending = point.suspectDirectionMask;

    while (pending) {
        const int direction = firstSetBit32(unsigned(pending));
        pending &= uint8_t(pending - 1);
        remainingPossible--;

        bool real = false;
        uint16_t candidates = point.openFourMasks[direction];
        while (candidates) {
            const int bit = firstSetBit32(unsigned(candidates));
            candidates &= uint16_t(candidates - 1);
            const int extensionIdx = extensionIndexFromBit(idx, direction, bit);
            if (isOpenFourExtensionLegalMutable(
                    board, extensionIdx, direction, depth)) {
                real = true;
                break;
            }
        }

        if (real)
            confirmedReal++;

        if (confirmedReal >= 2)
            return {true, uint8_t(confirmedReal)};

        if (confirmedReal + remainingPossible < 2) {
            // 遞迴內層只需要禁／非禁，可立即剪枝；最外層為維持
            // realThreeDirections 的既有輸出，最多再驗證最後一個方向。
            if (!needExactCount || remainingPossible == 0)
                return {false, uint8_t(confirmedReal)};
        }
    }

    return {false, uint8_t(confirmedReal)};
}

ForbiddenResult verifyDoubleThreeMutable(std::array<uint8_t, BOARD_CELLS> &board,
                                         int idx,
                                         const PointResult &analysis,
                                         const DirectionKeys *keys,
                                         bool needExactCount)
{
    board[idx] = BLACK;

    RecursivePointInfo point;
    for (int direction = 0; direction < 4; direction++) {
        const uint8_t pattern = analysis.directions[direction];
        if (pattern != F3 && pattern != F3S)
            continue;

        const RecursiveLineInfo &line = keys
            ? recursiveLineInfoForKey((*keys)[direction])
            : recursiveLineInfo(board.data(), idx, direction);
        if (line.openFourMask) {
            point.openFourMasks[direction] = line.openFourMask;
            point.suspectDirectionMask |= uint8_t(1U << direction);
        }
    }

    const RecursiveDoubleThreeResult verified = verifyDoubleThreePlacedMutable(
        board, idx, point, 0, needExactCount);
    board[idx] = EMPTY;

    if (verified.forbidden)
        return {true, FORBID_DOUBLE_THREE, verified.realThreeDirections};
    return {false, FORBID_FAKE, verified.realThreeDirections};
}

// Precompute the valid 16 positions (four directions, +/-1 and +/-2).
// Fewer than two nearby black stones cannot make any forbidden pattern,
// or an exact five, so the complete forbidden-result ABI is preserved.
struct NearbyBlackPoints {
    std::array<uint8_t, 16> indices {};
    uint8_t count = 0;
};

constexpr auto makeNearbyBlackTable()
{
    std::array<NearbyBlackPoints, BOARD_CELLS> table {};
    for (int idx = 0; idx < BOARD_CELLS; ++idx) {
        auto &points = table[idx];
        for (int distance = 1; distance <= 2; ++distance)
            for (int direction = 0; direction < 4; ++direction)
                for (int sign : {-1, 1}) {
                    const int x = idx % BOARD_SIZE + sign * distance * DX[direction];
                    const int y = idx / BOARD_SIZE + sign * distance * DY[direction];
                    if (x >= 0 && x < BOARD_SIZE && y >= 0 && y < BOARD_SIZE)
                        points.indices[points.count++] = uint8_t(y * BOARD_SIZE + x);
                }
    }
    return table;
}

constexpr auto NEARBY_BLACK_POINTS = makeNearbyBlackTable();

bool hasTwoNearbyBlack(const uint8_t *board, int idx)
{
    const auto &points = NEARBY_BLACK_POINTS[idx];
    unsigned count = 0;
    for (unsigned i = 0; i < points.count; ++i)
        if (board[points.indices[i]] == BLACK && ++count == 2)
            return true;
    return false;
}

// The pure forbidden path does not need a complete combined pattern.
// Preserve the exact exported type/count and rule priority: five first,
// then actual overline, double four, then true/false double three.
template<bool knownFour = false>
ForbiddenResult analyzeRenjuBlackForbidden(const uint8_t *board, int idx, bool needExactCount,
                                           int fourDirection = 0)
{
    const auto &table = renjuBlackRootTable();
    DirectionKeys keys {};
    PointResult point;
    uint8_t flags = 0;
    unsigned fours = knownFour ? 1 : 0, threes = 0;
    if constexpr (knownFour)
        point.directions[fourDirection] = B4;
    // Keep original direction indices for recursive three verification.
    for (int i = 0; i < (knownFour ? 3 : 4); ++i) {
        const int d = knownFour ? (fourDirection + 1 + i) & 3 : i;
        if constexpr (knownFour) {
            // Off-board slots read cell 0, which can only cause an extra lookup.
            const auto &slots = DIRECTION_KEY_GEOMETRY<5>[idx][d].indices;
            if (board[slots[4]] != BLACK && board[slots[5]] != BLACK &&
                board[slots[3]] != BLACK && board[slots[6]] != BLACK) {
                point.directions[d] = DEAD;
                continue;
            }
        }
        const uint32_t key = encodeRenjuBlackDirectionKey(board, idx, d);
        keys[d] = key;
        const uint8_t value = table[key];
        const uint8_t pattern = value & ROOT_PATTERN_MASK;
        if (pattern == F5)
            return {false, FORBID_LEGAL_FIVE, 0};
        flags |= value;
        fours += pattern == B4 || pattern == F4;
        threes += pattern == F3 || pattern == F3S;
        point.directions[d] = pattern;
    }
    if (flags & ROOT_OVERLINE)
        return {true, FORBID_OVERLINE, 0};
    if ((flags & ROOT_SAME_LINE_DOUBLE_FOUR) || fours >= 2)
        return {true, FORBID_DOUBLE_FOUR, 0};
    if (threes < 2)
        return {false, FORBID_LEGAL, 0};
    std::array<uint8_t, BOARD_CELLS> copy;
    std::copy_n(board, BOARD_CELLS, copy.begin());
    return verifyDoubleThreeMutable(copy, idx, point, &keys, needExactCount);
}

ForbiddenResult analyzeForbiddenFast(const uint8_t *board,
                                     int idx,
                                     int rule,
                                     int method,
                                     const PointResult *knownAnalysis = nullptr,
                                     const DirectionKeys *knownKeys = nullptr)
{
    if (rule != RENJU)
        return {false, FORBID_NOT_APPLICABLE, 0};
    if (idx < 0 || idx >= BOARD_CELLS || board[idx] != EMPTY)
        return {false, FORBID_OCCUPIED, 0};

    // A caller requesting full pattern information already has the four
    // directions; do not add redundant work to that path.
    if (!knownAnalysis && !hasTwoNearbyBlack(board, idx))
        return {false, FORBID_LEGAL, 0};
    if (!knownAnalysis && method == TERNARY_MAINTAINED)
        return analyzeRenjuBlackForbidden(board, idx, true);

    const PointResult analysis = knownAnalysis
        ? *knownAnalysis
        : classifyPoint(board, idx, BLACK, rule, method);

    ForbiddenResult simple;
    if (resolveSimpleForbidden(analysis, simple))
        return simple;

    std::array<uint8_t, BOARD_CELLS> boardCopy;
    std::copy_n(board, BOARD_CELLS, boardCopy.begin());
    return verifyDoubleThreeMutable(boardCopy, idx, analysis, knownKeys, true);
}

bool equalExportOptimized(const ExportResult &a, const ExportResult &b)
{
    return std::equal(std::begin(a.directions), std::end(a.directions), std::begin(b.directions))
        && a.pattern4 == b.pattern4
        && a.forbidden == b.forbidden
        && a.forbiddenType == b.forbiddenType
        && a.actualOverlineMask == b.actualOverlineMask
        && a.sameLineDoubleFourMask == b.sameLineDoubleFourMask
        && a.realThreeDirections == b.realThreeDirections;
}

bool recursiveLineTableMatchesCanonical()
{
    ModeTables &mode = MODES[modeIndex(RENJU, BLACK)];
    for (uint32_t key = 0; key < uint32_t(mode.ternaryCount); key++) {
        const Line line = decodeTernaryLine(key, mode.variableCells);
        const CountInfo count = countLine(line);
        bool hasFiveCompletion = false;
        uint16_t openFourMask = 0;
        const int mid = line.len >> 1;

        for (int lineIndex = count.start; lineIndex <= count.end; lineIndex++) {
            if (line.cells[lineIndex] != EMPT)
                continue;
            Line shifted = shiftLine(line, lineIndex);
            shifted.cells[mid] = SELF;
            const uint8_t child = classifyLine(mode, shifted);
            if (child == F5)
                hasFiveCompletion = true;
            else if ((mode.ternaryTable[key] == F3 || mode.ternaryTable[key] == F3S)
                     && child == F4)
                openFourMask |= uint16_t(1U << variableBitFromLineIndex(lineIndex));
        }

        const RecursiveLineInfo &actual = recursiveLineInfoForKey(key);
        if (bool(actual.flags & RECURSIVE_HAS_FIVE_RUN) != (count.realLen >= 5)
            || bool(actual.flags & RECURSIVE_HAS_FIVE_COMPLETION) != hasFiveCompletion
            || actual.openFourMask != openFourMask)
            return false;
    }
    return true;
}

int optimizedSelfTestInternal()
{
    if (vcfPatternSelfTestLegacy() != 0)
        return 1;
    if (!recursiveLineTableMatchesCanonical())
        return 2;

    std::array<uint8_t, BOARD_CELLS> board {};
    uint32_t state = 0x12345678U;
    for (int test = 0; test < 12000; test++) {
        board.fill(EMPTY);
        const uint32_t density = test < 4000 ? 10 : test < 8000 ? 18 : 28;
        for (int i = 0; i < BOARD_CELLS; i++) {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            const uint32_t value = state % density;
            board[i] = value < 2 ? BLACK : value < 4 ? WHITE : EMPTY;
        }
        const int idx = (test * 37) % BOARD_CELLS;
        board[idx] = EMPTY;
        const int side = (test & 1) ? BLACK : WHITE;
        const int rule = test % 3;
        const int method = test % 3;

        ExportResult legacy {};
        ExportResult optimized {};
        if (!vcfAnalyzePointLegacy(board.data(), idx, side, rule, method, &legacy)
            || !vcfAnalyzePoint(board.data(), idx, side, rule, method, &optimized)
            || !equalExportOptimized(legacy, optimized))
            return 3;

        if (side == BLACK) {
            ForbiddenExportResult forbidden {};
            if (!vcfAnalyzeForbidden(board.data(), idx, rule, method, &forbidden)
                || forbidden.forbidden != optimized.forbidden
                || forbidden.forbiddenType != optimized.forbiddenType
                || forbidden.realThreeDirections != optimized.realThreeDirections)
                return 4;
        }
    }

    board.fill(EMPTY);
    for (int x = 2; x <= 6; x++)
        board[7 * BOARD_SIZE + x] = BLACK;
    ExportResult overline {};
    if (!vcfAnalyzePoint(board.data(), 7 * BOARD_SIZE + 7, BLACK, RENJU, 0, &overline)
        || !overline.forbidden || overline.forbiddenType != FORBID_OVERLINE)
        return 5;

    board.fill(EMPTY);
    for (int x = 3; x <= 6; x++)
        board[7 * BOARD_SIZE + x] = BLACK;
    ExportResult five {};
    if (!vcfAnalyzePoint(board.data(), 7 * BOARD_SIZE + 7, BLACK, RENJU, 0, &five)
        || five.forbidden || five.pattern4 != A_FIVE)
        return 6;

    board.fill(EMPTY);
    const int center = 7 * BOARD_SIZE + 7;
    board[7 * BOARD_SIZE + 6] = BLACK;
    board[7 * BOARD_SIZE + 8] = BLACK;
    board[6 * BOARD_SIZE + 7] = BLACK;
    board[8 * BOARD_SIZE + 7] = BLACK;
    const auto before = board;
    ForbiddenExportResult doubleThree {};
    if (!vcfAnalyzeForbidden(board.data(), center, RENJU, 0, &doubleThree)
        || !doubleThree.forbidden
        || doubleThree.forbiddenType != FORBID_DOUBLE_THREE
        || board != before)
        return 7;

    // H8: F8 would be a double three, so only the vertical three is real.
    // The boolean path can stop early; the public analysis must still count it.
    for (int i : {94, 126, 124, 96}) board[i] = BLACK;
    board[115] = WHITE;
    ForbiddenExportResult singleThree {};
    if (!vcfAnalyzeForbidden(board.data(), center, RENJU, 0, &singleThree)
        || singleThree.forbidden || singleThree.realThreeDirections != 1
        || vcfIsForbiddenPrechecked(board.data(), center) != 0)
        return 13;
    board[94] = EMPTY;
    if (vcfIsForbiddenForSearch(board.data(), center) != 1)
        return 14;

    // Check all board locations, including corners and edges, with zero or
    // one nearby black stone and additional distant black/white stones.
    // Compare every exported result field against full point classification.
    for (int idx = 0; idx < BOARD_CELLS; ++idx) {
        const auto &near = NEARBY_BLACK_POINTS[idx];
        for (int one = -1; one < near.count; ++one) {
            board.fill(EMPTY);
            for (int q = 0; q < BOARD_CELLS; ++q)
                board[q] = (q * 17 + idx * 13) % 7 == 0 ? BLACK
                    : (q * 11 + idx) % 5 == 0 ? WHITE : EMPTY;
            board[idx] = EMPTY;
            for (unsigned n = 0; n < near.count; ++n)
                board[near.indices[n]] = (n % 3 == 0 ? WHITE : EMPTY);
            if (one >= 0)
                board[near.indices[one]] = BLACK;
            const auto original = board;
            for (int method = TERNARY_MAINTAINED; method <= BINARY_TABLE; ++method) {
                ForbiddenExportResult fast {};
                ExportResult full {};
                if (!vcfAnalyzeForbidden(board.data(), idx, RENJU, method, &fast)
                    || !vcfAnalyzePoint(board.data(), idx, BLACK, RENJU, method, &full)
                    || fast.forbidden || fast.forbidden != full.forbidden
                    || fast.forbiddenType != full.forbiddenType
                    || fast.realThreeDirections != full.realThreeDirections
                    || fast.reserved != 0 || board != original)
                    return 8;
            }
        }
    }

    // Independent exhaustive line-key check against the canonical classifier.
    const auto &root = renjuBlackRootTable();
    for (uint32_t key = 0; key < TERNARY_KEY_COUNT; ++key) {
        const auto &mode = MODES[modeIndex(RENJU, BLACK)];
        const Line line = decodeTernaryLine(key, mode.variableCells);
        const auto pattern = mode.ternaryTable[key];
        const bool over = countLine(line).realLen >= 6;
        // No forbidden-relevant pattern may be lost by the two-step filter.
        if (line.cells[3] != SELF && line.cells[4] != SELF &&
            line.cells[6] != SELF && line.cells[7] != SELF &&
            (pattern == F3 || pattern == F3S || pattern == B4 || pattern == F4 ||
             pattern == F5 || pattern == OL))
            return 12;
        if ((root[key] & ROOT_PATTERN_MASK) != pattern
            || bool(root[key] & ROOT_OVERLINE) != over
            || bool(root[key] & ROOT_SAME_LINE_DOUBLE_FOUR) != (pattern == OL && !over))
            return 9;
    }
    // Cross-check every method-0 rule/side, including arbitrary occupied
    // points, board edges and corners, against the unchanged canonical path.
    for (int trial = 0; trial < 1800; ++trial) {
        for (auto &cell : board) {
            state ^= state << 13; state ^= state >> 17; state ^= state << 5;
            cell = uint8_t(state % (trial % 3 == 0 ? 7 : 3));
            if (cell > WHITE) cell = EMPTY;
        }
        const int idx = trial % BOARD_CELLS;
        if (trial % 3 != 0) board[idx] = EMPTY;
        const auto before = board;
        for (int rule = FREESTYLE; rule <= RENJU; ++rule)
            for (int side : {BLACK, WHITE}) {
                ExportResult legacy {}, fast {};
                if (!vcfAnalyzePointLegacy(board.data(), idx, side, rule, 0, &legacy)
                    || !vcfAnalyzePoint(board.data(), idx, side, rule, 0, &fast)
                    || !equalExportOptimized(legacy, fast))
                    return 10;
                if (side == BLACK && rule == RENJU) {
                    ForbiddenExportResult actual {};
                    if (!vcfAnalyzeForbidden(board.data(), idx, rule, 0, &actual)
                        || (board[idx] == EMPTY &&
                            (vcfIsForbiddenForSearch(board.data(), idx) != legacy.forbidden ||
                             vcfIsForbiddenPrechecked(board.data(), idx) != legacy.forbidden))
                        || actual.forbidden != legacy.forbidden
                        || actual.forbiddenType != legacy.forbiddenType
                        || actual.realThreeDirections != legacy.realThreeDirections)
                        return 11;
                }
            }
        if (board != before)
            return 12;
    }
    return 0;
}

} // namespace

extern "C" int vcfIsForbiddenPrechecked(const uint8_t *board, int idx)
{
    if (!board || idx < 0 || idx >= BOARD_CELLS || board[idx] != EMPTY)
        return -1;
    ensureInitialized();
    return analyzeRenjuBlackForbidden(board, idx, false).forbidden ? 1 : 0;
}

bool vcfForbiddenOnFour(const uint8_t *board, int idx, int direction)
{
    ensureInitialized();
    return analyzeRenjuBlackForbidden<true>(board, idx, false, direction).forbidden;
}

// G and edge fallback retain the nearby-stone prefilter.
int vcfIsForbiddenForSearch(const uint8_t *board, int idx)
{
    if (!board || idx < 0 || idx >= BOARD_CELLS || board[idx] != EMPTY)
        return -1;
    if (!hasTwoNearbyBlack(board, idx))
        return 0;
    return vcfIsForbiddenPrechecked(board, idx);
}

extern "C" VCF_KEEPALIVE int vcfAnalyzeForbidden(const uint8_t *board,
                                                   int idx,
                                                   int rule,
                                                   int method,
                                                   ForbiddenExportResult *out)
{
    ensureInitialized();
    if (!board || !out || idx < 0 || idx >= BOARD_CELLS
        || rule < FREESTYLE || rule > RENJU
        || method < TERNARY_MAINTAINED || method > BINARY_TABLE)
        return 0;

    const ForbiddenResult forbidden = analyzeForbiddenFast(board, idx, rule, method);
    *out = ForbiddenExportResult {};
    out->forbidden = forbidden.forbidden ? 1 : 0;
    out->forbiddenType = forbidden.type;
    out->realThreeDirections = forbidden.realThreeDirections;
    return 1;
}

extern "C" VCF_KEEPALIVE int vcfAnalyzePoint(const uint8_t *board,
                                               int idx,
                                               int side,
                                               int rule,
                                               int method,
                                               ExportResult *out)
{
    ensureInitialized();
    if (!board || !out || idx < 0 || idx >= BOARD_CELLS
        || (side != BLACK && side != WHITE)
        || rule < FREESTYLE || rule > RENJU
        || method < TERNARY_MAINTAINED || method > BINARY_TABLE)
        return 0;

    const bool useFast = method == TERNARY_MAINTAINED;
    DirectionKeys keys;
    const bool keepKeys = useFast && rule == RENJU && side == BLACK;
    const PointResult point = useFast
        ? classifyPointFast(board, idx, side, rule, keepKeys ? &keys : nullptr)
        : classifyPoint(board, idx, side, rule, method);
    const ForbiddenResult forbidden = side == BLACK
        ? analyzeForbiddenFast(board, idx, rule, method, &point, keepKeys ? &keys : nullptr)
        : ForbiddenResult {false, FORBID_NOT_APPLICABLE, 0};

    *out = ExportResult {};
    for (int i = 0; i < 4; i++)
        out->directions[i] = point.directions[i];
    out->pattern4 = point.pattern4;
    out->forbidden = forbidden.forbidden ? 1 : 0;
    out->forbiddenType = forbidden.type;
    out->actualOverlineMask = point.actualOverlineMask;
    out->sameLineDoubleFourMask = point.sameLineDoubleFourMask;
    out->realThreeDirections = forbidden.realThreeDirections;
    return 1;
}

extern "C" VCF_KEEPALIVE double vcfLookupBenchmark(int rule,
                                                     int side,
                                                     int mode,
                                                     int iterations)
{
    return vcfLookupBenchmarkLegacy(rule, side, mode, iterations);
}

extern "C" VCF_KEEPALIVE int vcfPatternSelfTest()
{
    return optimizedSelfTestInternal();
}

#ifdef VCF_PATTERN_OPTIMIZED_TEST_MAIN
int main()
{
    const int result = vcfPatternSelfTest();
    std::printf("optimized pattern self-test: %d\n", result);
    return result == 0 ? 0 : 1;
}
#endif

#ifdef VCF_SMP_PATTERN
extern "C" void prepareSmpPatterns() {
    ensureInitialized();
    (void)renjuBlackRootTable();
    for (int i=0; i<TERNARY_KEY_COUNT; ++i) recursiveLineInfoForKey(i);
}
#endif
