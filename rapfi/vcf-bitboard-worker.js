"use strict";

let moduleInstance = null;
let readyPromise = null;
let currentRules = 2;

const BOARD_CELLS = 225;
const MAX_ROUTES = 64;
const MAX_ROUTE_PLY = 224;
const STATS_BYTES = 16;
const SINGLE_DIAG_WORDS = 8 + (MAX_ROUTE_PLY / 2 + 1) + BOARD_CELLS;

const EMPTY = 0;
const BLACK = 1;
const WHITE = 2;
const RENJU = 2;
const MAX = 14;
const MAX_FREE = 15;
const FOUL_MAX = 30;
const FOUL_MAX_FREE = 31;
const THREE_FREE = 7;
const FOUR_NOFREE = 8;
const FOUR_FREE = 9;
const LINE_DOUBLE_FOUR = 24;
const SIX = 28;
const DIRECTION_X = [1, 0, 1, 1];
const DIRECTION_Y = [0, 1, 1, -1];

function normalizeRules(rules) {
  const value = Number(rules);
  return value === 0 || value === 1 || value === 2 ? value : 2;
}

let ptr = {};
let api = {};

function post(id, ok, result, error) {
  self.postMessage({ id, ok, result, error });
}

function toBoard(input) {
  if (input instanceof Uint8Array && input.length === BOARD_CELLS) return input;
  const source = input instanceof Uint8Array ? input : Uint8Array.from(input || []);
  const board = new Uint8Array(BOARD_CELLS);
  board.set(source.subarray(0, BOARD_CELLS));
  return board;
}

function readStats() {
  const view = new DataView(moduleInstance.HEAPU8.buffer, ptr.stats, STATS_BYTES);
  const nodes = view.getUint32(0, true);
  const elapsedMicros = view.getUint32(4, true);
  return {
    nodeCount: nodes,
    elapsedMs: elapsedMicros / 1000,
    routeCount: view.getUint16(8, true),
    candidateCount: view.getUint16(10, true),
    maxPly: view.getUint16(12, true),
    aborted: Boolean(view.getUint8(14)),
    nodesPerSecond: elapsedMicros > 0 ? nodes * 1_000_000 / elapsedMicros : 0,
  };
}

function readSingleDiagnostics() {
  if (!api.getSingleDiagnostics || ptr.singleDiagnostics == null) return null;
  const length = api.getSingleDiagnostics(ptr.singleDiagnostics, SINGLE_DIAG_WORDS);
  if (length !== SINGLE_DIAG_WORDS) return null;
  return decodeSingleDiagnostics(ptr.singleDiagnostics);
}

function decodeSingleDiagnostics(address) {
  const words = moduleInstance.HEAPU32.subarray(
    address >>> 2, (address >>> 2) + SINGLE_DIAG_WORDS,
  );
  if (words[0] !== 1) return null;
  const depthNodes = [];
  const rootNodes = [];
  for (let depth = 0; depth <= MAX_ROUTE_PLY / 2; depth++) {
    if (words[8 + depth]) depthNodes.push({ attack: depth + 1, nodes: words[8 + depth] });
  }
  for (let point = 0; point < BOARD_CELLS; point++) {
    const nodes = words[8 + MAX_ROUTE_PLY / 2 + 1 + point];
    if (nodes) rootNodes.push({ point, nodes });
  }
  return {
    version: 1,
    countedNodes: words[1],
    probes: words[2],
    hits: words[3],
    writes: words[4],
    replacements: words[5],
    rootCandidates: words[6],
    maxPly: words[7],
    depthNodes,
    rootNodes,
  };
}

function writeBoard(board) {
  moduleInstance.HEAPU8.set(board, ptr.board);
}

function writeRoute(route) {
  const moves = Uint8Array.from(route || []).subarray(0, MAX_ROUTE_PLY);
  moduleInstance.HEAPU8.fill(0, ptr.route, ptr.route + MAX_ROUTE_PLY);
  moduleInstance.HEAPU8.set(moves, ptr.route);
  return moves.length;
}

function searchModeValue(mode, maxVCF = 1) {
  if (mode === "shortest" || Number(mode) === 2) return 2;
  if (mode === "multi" || Number(mode) === 1 || Number(maxVCF) > 1) return 1;
  return 0;
}

function pruningModeValue(pruning) {
  return pruning === "fast" || Number(pruning) === 1 ? 1 : 0;
}

async function findVCF(param) {
  const collectDiagnostics = param.benchmarkCompact !== true;
  const board = toBoard(param.arr);
  writeBoard(board);
  const maxVCF = Math.max(1, Math.min(MAX_ROUTES, Number(param.maxVCF) || 1));
  const maxDepth = Math.max(1, Math.min(MAX_ROUTE_PLY, Number(param.maxDepth) || 200));
  const maxNode = Math.max(1, Math.min(0xffffffff, Number(param.maxNode) || 5_000_000));
  const mode = searchModeValue(param.mode, maxVCF);
  const simplify = mode !== 0 || Boolean(param.simplify);
  const pruning = pruningModeValue(param.pruning);
  const requestedExponent = Number(param.ttExponent ?? 20);
  // This setting applies only to the single-VCF exact table; multi has its own table.
  if (mode === 0) {
    if (!Number.isInteger(requestedExponent) || requestedExponent < 18 || requestedExponent > 22
        || !api.setSingleTTExponent || api.setSingleTTExponent(requestedExponent) !== 1) {
      throw new RangeError("單組 VCF 同型表次方必須為 18～22");
    }
  }
  moduleInstance.HEAPU8.fill(0, ptr.moves, ptr.moves + MAX_ROUTES * MAX_ROUTE_PLY);
  moduleInstance.HEAPU16.fill(0, ptr.lengths >>> 1, (ptr.lengths >>> 1) + MAX_ROUTES);

  let count;
  let combinedStats = null;
  let combinedDiagnostics = null;
  let searchAttempts = null;
  const distanceLimited = mode === 0 && param.distanceLimited === true;
  const totalNodeLimit = distanceLimited && param.totalNodeLimit === true;
  const cooperativeStop = mode === 0 && param.cooperativeStop === true;
  const cooperativePause = cooperativeStop && param.cooperativePause === true;
  const findDistance = cooperativeStop ? api.findDistanceV1Async : api.findDistanceV1;
  const findModeV3 = cooperativeStop ? api.findModeV3Async : api.findModeV3;
  const stopRequested = () => cooperativeStop && moduleInstance["vcfSingleStopRequested"] === true;
  const byDepth = new Map();
  const byRoot = new Map();
  let stageName = "原始完整 DFS";
  function pauseSnapshot(current, elapsedMs, root = -1, activeRootNodes = 0) {
    const previous = combinedDiagnostics;
    const diag = {
      version: 1, ttExponent: requestedExponent,
      countedNodes: (previous?.countedNodes || 0) + (current?.countedNodes || 0),
      rootCandidates: Math.max(previous?.rootCandidates || 0, current?.rootCandidates || 0),
      maxPly: Math.max(previous?.maxPly || 0, current?.maxPly || 0),
    };
    for (const key of ["probes", "hits", "writes", "replacements"])
      diag[key] = (previous?.[key] || 0) + (current?.[key] || 0);
    const depths = new Map(byDepth);
    const roots = new Map(byRoot);
    for (const item of current?.depthNodes || [])
      depths.set(item.attack, (depths.get(item.attack) || 0) + item.nodes);
    for (const item of current?.rootNodes || [])
      roots.set(item.point, (roots.get(item.point) || 0) + item.nodes);
    if (root >= 0 && activeRootNodes)
      roots.set(root, (roots.get(root) || 0) + activeRootNodes);
    diag.depthNodes = Array.from(depths, ([attack, nodes]) => ({ attack, nodes })).sort((a,b) => a.attack-b.attack);
    diag.rootNodes = Array.from(roots, ([point, nodes]) => ({ point, nodes })).sort((a,b) => a.point-b.point);
    const totalElapsed = (combinedStats?.elapsedMs || 0) + elapsedMs;
    return {
      paused: true, aborted: true, vcfCount: 0, winMoves: [],
      nodeCount: diag.countedNodes, elapsedMs: totalElapsed,
      nodesPerSecond: totalElapsed > 0 ? diag.countedNodes * 1000 / totalElapsed : 0,
      searchMode: "single", searchDiagnostics: diag,
      ...(distanceLimited ? { distanceLimited: true, searchAttempts: [
        ...searchAttempts, ...(current ? [{ name: stageName, nodes: current.countedNodes,
          elapsedMs, found: false, paused: true }] : []),
      ] } : {}),
    };
  }
  if (cooperativePause) {
    moduleInstance["vcfSinglePause"] = (address, length, root, activeRootNodes, elapsedMs) => {
      const diag = length === SINGLE_DIAG_WORDS ? decodeSingleDiagnostics(address) : null;
      if (!diag) throw new Error("暫停時無法讀取搜尋統計");
      return waitForSingleResume(pauseSnapshot(diag, elapsedMs, root, activeRootNodes));
    };
  }
  const checkStageStop = async () => {
    if (!cooperativeStop) return false;
    await new Promise(resolve => setTimeout(resolve, 0));
    if (cooperativePause && !stopRequested() && moduleInstance["vcfSinglePauseRequested"])
      await waitForSingleResume(pauseSnapshot(null, 0));
    return stopRequested();
  };

  if (distanceLimited) {
    if (!findDistance || !findModeV3) {
      throw new Error("目前 VCF 引擎不支援距離限制搜尋");
    }

    // The standalone probes use their own DFS and their own per-search TT
    // generations. They are *not* negative proofs. The unchanged full search
    // uses its original maxNode budget unless a benchmark requests a cumulative cap.
    combinedStats = { nodeCount: 0, elapsedMs: 0, routeCount: 0,
      candidateCount: 0, maxPly: 0, aborted: false, nodesPerSecond: 0 };
    combinedDiagnostics = { version: 1, countedNodes: 0, probes: 0,
      hits: 0, writes: 0, replacements: 0, rootCandidates: 0,
      maxPly: 0, depthNodes: [], rootNodes: [] };
    searchAttempts = [];

    const accumulate = (name, found) => {
      const stats = readStats();
      const diag = collectDiagnostics ? readSingleDiagnostics() : null;
      combinedStats.nodeCount += stats.nodeCount;
      combinedStats.elapsedMs += stats.elapsedMs;
      combinedStats.routeCount = stats.routeCount;
      combinedStats.candidateCount = stats.candidateCount;
      combinedStats.maxPly = Math.max(combinedStats.maxPly, stats.maxPly);
      // Only the final attempted search determines whether the result is incomplete.
      combinedStats.aborted = stats.aborted;
      if (diag) {
        combinedDiagnostics.countedNodes += diag.countedNodes;
        combinedDiagnostics.probes += diag.probes;
        combinedDiagnostics.hits += diag.hits;
        combinedDiagnostics.writes += diag.writes;
        combinedDiagnostics.replacements += diag.replacements;
        combinedDiagnostics.rootCandidates = Math.max(combinedDiagnostics.rootCandidates, diag.rootCandidates);
        combinedDiagnostics.maxPly = Math.max(combinedDiagnostics.maxPly, diag.maxPly);
        for (const entry of diag.depthNodes) byDepth.set(entry.attack, (byDepth.get(entry.attack) || 0) + entry.nodes);
        for (const entry of diag.rootNodes) byRoot.set(entry.point, (byRoot.get(entry.point) || 0) + entry.nodes);
      }
      searchAttempts.push({ name, nodes: stats.nodeCount, elapsedMs: stats.elapsedMs, found: found > 0 });
    };

    const searchColor = Number(param.color) || 1;
    const searchRules = normalizeRules(param.rules ?? currentRules);
    const remainingNodes = () => totalNodeLimit ? Math.max(0, maxNode - combinedStats.nodeCount) : maxNode;
    for (const [phase, budget] of [[0, 10000000], [1, 20000000], [2, 40000000]]) {
      const stageBudget = totalNodeLimit ? Math.min(budget, remainingNodes()) : budget;
      if (!stageBudget) break;
      stageName = "距離試探 " + (phase + 1);
      count = await findDistance(
        ptr.board, searchColor, searchRules, simplify ? 1 : 0, phase,
        maxDepth, stageBudget, ptr.moves, ptr.lengths, MAX_ROUTE_PLY, ptr.stats,
      );
      accumulate("距離試探 " + (phase + 1), count);
      if (count > 0 || await checkStageStop()) break;
    }
    if (count === 0 && !stopRequested() && remainingNodes() > 0) {
      stageName = "原始完整 DFS";
      count = await findModeV3(
        ptr.board, searchColor, searchRules, 0, simplify ? 1 : 0,
        pruning, 1, maxDepth, remainingNodes(),
        ptr.moves, ptr.lengths, MAX_ROUTE_PLY, ptr.stats,
      );
      accumulate("原始完整 DFS", count);
    } else if (count === 0 && totalNodeLimit && remainingNodes() === 0) {
      // A distance-only probe is never an exhaustive negative proof.
      combinedStats.aborted = true;
    }
    if (collectDiagnostics) {
      combinedDiagnostics.depthNodes = Array.from(byDepth, ([attack, nodes]) => ({ attack, nodes }))
        .sort((a, b) => a.attack - b.attack);
      combinedDiagnostics.rootNodes = Array.from(byRoot, ([point, nodes]) => ({ point, nodes }))
        .sort((a, b) => a.point - b.point);
    }
    combinedStats.nodesPerSecond = combinedStats.elapsedMs > 0
      ? combinedStats.nodeCount * 1000 / combinedStats.elapsedMs : 0;
  } else if (findModeV3) {
    count = await findModeV3(
      ptr.board,
      Number(param.color) || 1,
      normalizeRules(param.rules ?? currentRules),
      mode,
      simplify ? 1 : 0,
      pruning,
      maxVCF,
      maxDepth,
      maxNode,
      ptr.moves,
      ptr.lengths,
      MAX_ROUTE_PLY,
      ptr.stats,
    );
  } else if (api.findMode) {
    count = api.findMode(
      ptr.board,
      Number(param.color) || 1,
      normalizeRules(param.rules ?? currentRules),
      mode,
      simplify ? 1 : 0,
      maxVCF,
      maxDepth,
      maxNode,
      ptr.moves,
      ptr.lengths,
      MAX_ROUTE_PLY,
      ptr.stats,
    );
  } else {
    count = api.find(
      ptr.board,
      Number(param.color) || 1,
      normalizeRules(param.rules ?? currentRules),
      maxVCF,
      maxDepth,
      maxNode,
      ptr.moves,
      ptr.lengths,
      MAX_ROUTE_PLY,
      ptr.stats,
    );
  }

  const lengths = moduleInstance.HEAPU16.subarray(ptr.lengths >>> 1, (ptr.lengths >>> 1) + count);
  const winMoves = [];
  for (let route = 0; route < count; route++) {
    const length = lengths[route];
    const start = ptr.moves + route * MAX_ROUTE_PLY;
    winMoves.push(Array.from(moduleInstance.HEAPU8.subarray(start, start + length)));
  }
  return {
    ...(combinedStats || readStats()),
    ...(count === 0 && stopRequested() ? { aborted: true, manualStopped: true } : {}),
    vcfCount: count,
    winMoves,
    searchMode: mode === 2 ? "shortest" : mode === 1 ? "multi" : "single",
    pruning: pruning ? "fast" : "strict",
    simplified: simplify,
    ...(distanceLimited ? { distanceLimited: true, searchAttempts } : {}),
    ...(mode === 0 && collectDiagnostics ? {
      searchDiagnostics: { ...(combinedDiagnostics || readSingleDiagnostics()), ttExponent: requestedExponent },
    } : {}),
  };
}


function findShortestVCF(param) {
  if (!api.findShortestOne) throw new Error("目前 Wasm 不支援最短單組 VCF");
  const board = toBoard(param.arr);
  writeBoard(board);
  const maxDepth = Math.max(1, Math.min(MAX_ROUTE_PLY, Number(param.maxDepth) || 200));
  const maxNode = Math.max(1, Math.min(0xffffffff, Number(param.maxNode) || 5_000_000));
  moduleInstance.HEAPU8.fill(0, ptr.moves, ptr.moves + MAX_ROUTE_PLY);
  moduleInstance.HEAPU16[ptr.lengths >>> 1] = 0;

  const status = api.findShortestOne(
    ptr.board,
    Number(param.color) || 1,
    normalizeRules(param.rules ?? currentRules),
    maxDepth,
    maxNode,
    ptr.moves,
    ptr.lengths,
    MAX_ROUTE_PLY,
    ptr.stats,
  );
  const length = moduleInstance.HEAPU16[ptr.lengths >>> 1];
  const route = length
    ? Array.from(moduleInstance.HEAPU8.subarray(ptr.moves, ptr.moves + length))
    : [];
  return {
    ...readStats(),
    vcfCount: route.length ? 1 : 0,
    winMoves: route.length ? [route] : [],
    searchMode: "shortest-one",
    shortestProven: status === 2,
    bestKnown: status >= 1,
  };
}

function validateRoute(param) {
  const board = toBoard(param.arr);
  writeBoard(board);
  const routeLen = writeRoute(param.moves);
  const valid = api.validate(
    ptr.board,
    Number(param.color) || 1,
    normalizeRules(param.rules ?? currentRules),
    ptr.route,
    routeLen,
    Math.max(1, Number(param.maxNode) || 5_000_000),
    ptr.stats,
  );
  return { ...readStats(), valid: Boolean(valid) };
}

function moveIndex(idx, offset, direction) {
  if (idx < 0 || idx >= BOARD_CELLS || direction < 0 || direction > 3) return BOARD_CELLS;
  const x = idx % 15 + DIRECTION_X[direction] * offset;
  const y = Math.floor(idx / 15) + DIRECTION_Y[direction] * offset;
  return x >= 0 && x < 15 && y >= 0 && y < 15 ? y * 15 + x : BOARD_CELLS;
}

function legacyLineFour(board, idx, direction, side, rules) {
  writeBoard(board);
  return api.lineFourCompat(ptr.board, idx, direction, side, rules);
}

function legacyBlockFourPoint(board, idx, direction, side, rules, lineInfo = 0) {
  const encoded = (Number(lineInfo) >>> 8) & 0xff;
  if (encoded < BOARD_CELLS) return encoded;
  writeBoard(board);
  return api.blockFour(ptr.board, idx, direction, side, rules);
}

function legacyIsFoul(board, idx, rules) {
  if (rules !== RENJU || idx < 0 || idx >= BOARD_CELLS) return false;
  const previous = board[idx];
  if (previous !== EMPTY && previous !== BLACK) return false;
  board[idx] = EMPTY;
  writeBoard(board);
  const result = Boolean(api.foul(ptr.board, idx, rules));
  board[idx] = previous;
  return result;
}

function legacyIsOverline(board, idx) {
  if (idx < 0 || idx >= BOARD_CELLS) return false;
  const previous = board[idx];
  if (previous !== EMPTY && previous !== BLACK) return false;

  board[idx] = BLACK;
  let overline = false;
  for (let direction = 0; direction < 4 && !overline; direction++) {
    let count = 1;
    for (const sign of [-1, 1]) {
      for (let distance = 1; distance < 15; distance++) {
        const next = moveIndex(idx, distance * sign, direction);
        if (next >= BOARD_CELLS || board[next] !== BLACK) break;
        count++;
      }
    }
    if (count > 5) overline = true;
  }
  board[idx] = previous;
  return overline;
}

function scanInitialCounterFours(board, defender, rules) {
  const result = new Uint8Array(BOARD_CELLS);
  writeBoard(board);
  for (let idx = 0; idx < BOARD_CELLS; idx++) {
    if (board[idx] !== EMPTY) continue;
    const level = api.levelPointCompat(ptr.board, idx, defender, rules);
    if ((level & FOUL_MAX) === FOUR_NOFREE) result[idx] = 1;
  }
  return result;
}

function addLineCounterFours(blockMask, board, center, direction, defender, rules) {
  const mask = defender === BLACK && rules === RENJU ? FOUL_MAX : MAX;
  writeBoard(board);
  for (let offset = -4; offset <= 4; offset++) {
    const idx = moveIndex(center, offset, direction);
    if (idx >= BOARD_CELLS || board[idx] !== EMPTY) continue;
    const lineInfo = api.lineFourCompat(ptr.board, idx, direction, defender, rules);
    if ((lineInfo & mask) === FOUR_NOFREE) blockMask[idx] = 1;
  }
}

function validateDefensePoint(baseBoard, attacker, rules, routeLen, idx, maxNode) {
  const defender = 3 - attacker;
  if (idx < 0 || idx >= BOARD_CELLS || baseBoard[idx] !== EMPTY) {
    return { blocks: false, stats: null };
  }
  if (defender === BLACK && rules === RENJU && legacyIsOverline(baseBoard, idx)) {
    return { blocks: false, stats: null };
  }
  writeBoard(baseBoard);
  moduleInstance.HEAPU8[ptr.board + idx] = defender;
  const stillWins = api.validate(
    ptr.board,
    attacker,
    rules,
    ptr.route,
    routeLen,
    maxNode,
    ptr.stats,
  );
  moduleInstance.HEAPU8[ptr.board + idx] = EMPTY;
  const stats = readStats();
  return { blocks: !stillWins && !stats.aborted, stats };
}

function oldGetBlockCandidates(baseBoard, attacker, rules, route, includeFour, maxNode) {
  const defender = 3 - attacker;
  const blockMask = new Uint8Array(BOARD_CELLS);
  const initialCounterFours = scanInitialCounterFours(baseBoard, defender, rules);
  const board = baseBoard.slice();
  let fast = true;
  let fourCount = 0;
  const lineInfoList = [];
  let fFourCount = 0;
  const fLineInfoList = [];
  let validatedCandidates = null;
  let end = 0;
  const len = route.length;
  const endIdx = route[len - 1];

  if (attacker === BLACK && rules === RENJU) {
    for (let i = 0; i < len; i += 2) {
      const attack = route[end++];
      if (attack >= BOARD_CELLS || board[attack] !== EMPTY) {
        fast = false;
        break;
      }
      board[attack] = BLACK;

      let threeCount = 0;
      for (let direction = 0; direction < 4; direction++) {
        const lineInfo = legacyLineFour(board, attack, direction, BLACK, rules);
        const value = lineInfo & MAX_FREE;
        if (value === THREE_FREE) threeCount++;
        if (end === len && value === FOUR_FREE) {
          fourCount += 2;
          lineInfoList.push({ lineInfo, direction });
        }
      }
      if (threeCount > 1) {
        fast = false;
        break;
      }

      if (end < len) {
        const defense = route[end++];
        if (defense >= BOARD_CELLS || board[defense] !== EMPTY) {
          fast = false;
          break;
        }
        board[defense] = WHITE;
      }
    }
  } else {
    for (let i = 0; i < len; i++) {
      const idx = route[end++];
      if (idx >= BOARD_CELLS || board[idx] !== EMPTY) {
        fast = false;
        break;
      }
      board[idx] = (i & 1) ? defender : attacker;
    }

    if (end === len) {
      for (let direction = 0; direction < 4; direction++) {
        const lineInfo = legacyLineFour(board, endIdx, direction, attacker, rules);
        switch (lineInfo & FOUL_MAX_FREE) {
          case FOUR_FREE:
          case LINE_DOUBLE_FOUR:
            fourCount += 2;
            lineInfoList.push({ lineInfo, direction });
            break;
          case FOUR_NOFREE:
            fourCount += 1;
            lineInfoList.push({ lineInfo, direction });
            break;
        }
      }

      if (fourCount === 1 && lineInfoList.length) {
        const finalLine = lineInfoList[0];
        const foulIdx = legacyBlockFourPoint(
          board,
          endIdx,
          finalLine.direction,
          attacker,
          rules,
          finalLine.lineInfo,
        );
        if (foulIdx < BOARD_CELLS && board[foulIdx] === EMPTY) {
          blockMask[foulIdx] = 1;
          board[foulIdx] = BLACK;
          for (let direction = 0; direction < 4; direction++) {
            const lineInfo = legacyLineFour(board, foulIdx, direction, BLACK, rules);
            switch (lineInfo & FOUL_MAX_FREE) {
              case SIX:
                fFourCount += 3;
                break;
              case LINE_DOUBLE_FOUR:
                fFourCount += 2;
                fLineInfoList.push({ lineInfo, direction });
                break;
              case FOUR_FREE:
                fFourCount += 1;
                break;
              case FOUR_NOFREE:
                fFourCount += 1;
                fLineInfoList.push({ lineInfo, direction });
                break;
            }
          }
          board[foulIdx] = EMPTY;
          if (fFourCount < 2) fast = false;
        } else {
          fast = false;
        }
      }
    }
  }

  if (fast) {
    if (fourCount === 1 && fFourCount === 2 && lineInfoList.length) {
      const finalLine = lineInfoList[0];
      const foulIdx = legacyBlockFourPoint(
        board,
        endIdx,
        finalLine.direction,
        attacker,
        rules,
        finalLine.lineInfo,
      );
      if (foulIdx < BOARD_CELLS) {
        for (const foulLine of fLineInfoList) {
          const bIdx = legacyBlockFourPoint(
            board,
            foulIdx,
            foulLine.direction,
            BLACK,
            rules,
            foulLine.lineInfo,
          );
          const lineDoubleFour = (foulLine.lineInfo & FOUL_MAX_FREE) === LINE_DOUBLE_FOUR;
          if (!lineDoubleFour && bIdx < BOARD_CELLS) board[bIdx] = BLACK;
          for (const sign of [-1, 1]) {
            let state = lineDoubleFour ? -1 : 0;
            for (let distance = 1; distance <= 5; distance++) {
              const idx = moveIndex(foulIdx, distance * sign, foulLine.direction);
              if (idx >= BOARD_CELLS || board[idx] === WHITE) break;
              if (board[idx] !== EMPTY) continue;
              state++;
              if (state) {
                const previous = bIdx < BOARD_CELLS ? board[bIdx] : EMPTY;
                if (bIdx < BOARD_CELLS) board[bIdx] = EMPTY;
                board[idx] = BLACK;
                if (!legacyIsFoul(board, foulIdx, rules)) blockMask[idx] = 1;
                board[idx] = EMPTY;
                if (bIdx < BOARD_CELLS) board[bIdx] = previous;
                break;
              }
            }
          }
          if (bIdx < BOARD_CELLS) board[bIdx] = EMPTY;
        }
      }
    } else if (fourCount === 2) {
      if (lineInfoList.length === 1) {
        const finalLine = lineInfoList[0];
        const blockPoints = [BOARD_CELLS, BOARD_CELLS];
        for (const sign of [-1, 1]) {
          for (let distance = 1; distance <= 4; distance++) {
            const idx = moveIndex(endIdx, distance * sign, finalLine.direction);
            if (idx >= BOARD_CELLS) break;
            if (board[idx] === EMPTY) {
              blockMask[idx] = 1;
              blockPoints[(sign + 1) / 2] = idx;
              break;
            }
          }
        }

        if ((finalLine.lineInfo & FOUL_MAX_FREE) === FOUR_FREE) {
          board[endIdx] = EMPTY;
          for (let i = 0; i < 2; i++) {
            const point = blockPoints[i];
            if (point >= BOARD_CELLS) continue;
            board[point] = attacker;
            const lineInfo = legacyLineFour(board, point, finalLine.direction, attacker, rules);
            const legal = rules !== RENJU || attacker !== BLACK || !legacyIsFoul(board, point, rules);
            if ((lineInfo & FOUL_MAX_FREE) === FOUR_FREE && legal) {
              const redundant = blockPoints[(i + 1) % 2];
              if (redundant < BOARD_CELLS) blockMask[redundant] = 0;
              board[point] = EMPTY;
              break;
            }
            board[point] = EMPTY;
          }
          board[endIdx] = attacker;
        }
      } else if (lineInfoList.length >= 2) {
        for (let i = 0; i < 2; i++) {
          const item = lineInfoList[i];
          const idx = legacyBlockFourPoint(board, endIdx, item.direction, attacker, rules, item.lineInfo);
          if (idx < BOARD_CELLS) blockMask[idx] = 1;
        }
      }
    }

    if (end > 0) {
      board[route[--end]] = EMPTY;
      blockMask[route[end]] = 1;
      for (let i = end - 1; i >= 0; i -= 2) {
        end--;
        const defenseMove = route[end];
        for (let direction = 0; direction < 4; direction++) {
          addLineCounterFours(blockMask, board, defenseMove, direction, defender, rules);
        }
        board[defenseMove] = EMPTY;
        blockMask[defenseMove] = 1;
        if (end <= 0) break;
        board[route[--end]] = EMPTY;
        blockMask[route[end]] = 1;
      }
    }

    for (let idx = 0; idx < BOARD_CELLS; idx++) {
      if (initialCounterFours[idx]) blockMask[idx] = includeFour ? 1 : 0;
    }
  } else {
    for (let i = 0; i < end; i++) board[route[i]] = EMPTY;
    validatedCandidates = new Map();
    for (let idx = 0; idx < BOARD_CELLS; idx++) {
      if (!includeFour && initialCounterFours[idx]) continue;
      if (baseBoard[idx] !== EMPTY) continue;
      const checked = validateDefensePoint(baseBoard, attacker, rules, len, idx, maxNode);
      if (!checked.blocks) continue;
      blockMask[idx] = 1;
      validatedCandidates.set(idx, checked.stats);
    }
  }

  const candidates = [];
  for (let idx = 0; idx < BOARD_CELLS; idx++) {
    if (!blockMask[idx] || baseBoard[idx] !== EMPTY) continue;
    if (defender === BLACK && rules === RENJU && legacyIsOverline(baseBoard, idx)) continue;
    candidates.push(idx);
  }
  return { candidates, fast, validatedCandidates };
}

function getBlockVCF(param) {
  const startedAt = performance.now();
  const baseBoard = toBoard(param.arr);
  const attacker = Number(param.color) || BLACK;
  const rules = normalizeRules(param.rules ?? currentRules);
  const route = Array.from(param.vcfMoves || [])
    .filter(idx => Number.isInteger(idx) && idx >= 0 && idx < BOARD_CELLS)
    .slice(0, MAX_ROUTE_PLY);
  const routeLen = writeRoute(route);
  const maxNode = Math.max(1, Number(param.maxNode) || 5_000_000);
  const includeFour = param.includeFour !== false;

  if (!routeLen || (routeLen & 1) === 0) {
    return {
      nodeCount: 0,
      elapsedMs: performance.now() - startedAt,
      routeCount: 0,
      candidateCount: 0,
      maxPly: 0,
      aborted: false,
      nodesPerSecond: 0,
      points: [],
      candidateMode: "legacy-getBlockVCF",
    };
  }

  // 防點成立的前提是原始盤面上的指定手順本來確實獲勝。
  // 若攻方顏色、盤面或手順不相符，不能因每個預補點都驗證失敗而把全盤誤報為防點。
  writeBoard(baseBoard);
  const baselineValid = api.validate(
    ptr.board,
    attacker,
    rules,
    ptr.route,
    routeLen,
    maxNode,
    ptr.stats,
  );
  const baselineStats = readStats();
  if (!baselineValid || baselineStats.aborted) {
    return {
      ...baselineStats,
      elapsedMs: performance.now() - startedAt,
      routeCount: 0,
      candidateCount: 0,
      points: [],
      candidateMode: baselineStats.aborted ? "baseline-aborted" : "invalid-route",
    };
  }

  const generated = oldGetBlockCandidates(baseBoard, attacker, rules, route, includeFour, maxNode);
  const points = [];
  let totalNodes = baselineStats.nodeCount || 0;
  let maxPly = baselineStats.maxPly || 0;
  let aborted = false;
  if (generated.fast) {
    for (const idx of generated.candidates) {
      const checked = validateDefensePoint(baseBoard, attacker, rules, routeLen, idx, maxNode);
      if (checked.stats) {
        totalNodes += checked.stats.nodeCount || 0;
        maxPly = Math.max(maxPly, checked.stats.maxPly || 0);
        aborted = aborted || Boolean(checked.stats.aborted);
      }
      if (checked.blocks) points.push(idx);
    }
  } else {
    for (const idx of generated.candidates) {
      const stats = generated.validatedCandidates?.get(idx);
      if (stats) {
        totalNodes += stats.nodeCount || 0;
        maxPly = Math.max(maxPly, stats.maxPly || 0);
        aborted = aborted || Boolean(stats.aborted);
      }
      points.push(idx);
    }
  }

  const elapsedMs = performance.now() - startedAt;
  return {
    nodeCount: totalNodes,
    elapsedMs,
    routeCount: points.length,
    candidateCount: generated.candidates.length,
    maxPly,
    aborted,
    nodesPerSecond: elapsedMs > 0 ? totalNodes * 1000 / elapsedMs : 0,
    points,
    candidateMode: generated.fast ? "legacy-fast" : "legacy-bruteforce",
  };
}

function getLevelPoints(param) {
  const board = toBoard(param.arr);
  writeBoard(board);
  const rawIndices = Array.isArray(param.indices) || ArrayBuffer.isView(param.indices)
    ? Array.from(param.indices).filter(idx => Number.isInteger(idx) && idx >= 0 && idx < BOARD_CELLS)
    : [];
  const indices = Uint16Array.from(rawIndices);
  if (indices.length) moduleInstance.HEAPU16.set(indices, ptr.indices >>> 1);
  moduleInstance.HEAPU16.fill(0, ptr.outIndices >>> 1, (ptr.outIndices >>> 1) + BOARD_CELLS);
  moduleInstance.HEAPU16.fill(0, ptr.labels >>> 1, (ptr.labels >>> 1) + BOARD_CELLS);

  const maxDepth = Math.max(1, Math.min(MAX_ROUTE_PLY, Number(param.maxDepth) || 200));
  const maxNode = Math.max(1, Number(param.maxNode) || 5_000_000);
  const mode = searchModeValue(param.searchMode, 1);
  const simplify = mode !== 0 || Boolean(param.simplify);
  const pruning = pruningModeValue(param.pruning);
  let count;
  if (api.scanModeV3) {
    count = api.scanModeV3(
      ptr.board,
      Number(param.color) || 1,
      Number(param.placeColor || param.color) || 1,
      normalizeRules(param.rules ?? currentRules),
      mode,
      simplify ? 1 : 0,
      pruning,
      indices.length ? ptr.indices : 0,
      indices.length,
      maxDepth,
      maxNode,
      ptr.outIndices,
      ptr.labels,
      BOARD_CELLS,
      ptr.stats,
    );
  } else {
    count = api.scanMode(
      ptr.board,
      Number(param.color) || 1,
      Number(param.placeColor || param.color) || 1,
      normalizeRules(param.rules ?? currentRules),
      mode,
      simplify ? 1 : 0,
      indices.length ? ptr.indices : 0,
      indices.length,
      maxDepth,
      maxNode,
      ptr.outIndices,
      ptr.labels,
      BOARD_CELLS,
      ptr.stats,
    );
  }

  const outIdx = moduleInstance.HEAPU16.subarray(ptr.outIndices >>> 1, (ptr.outIndices >>> 1) + count);
  const labels = moduleInstance.HEAPU16.subarray(ptr.labels >>> 1, (ptr.labels >>> 1) + count);
  const items = [];
  for (let i = 0; i < count; i++) items.push({ idx: outIdx[i], label: String(labels[i]) });
  return {
    ...readStats(),
    items,
    searchMode: mode === 2 ? "shortest" : mode === 1 ? "multi" : "single",
    pruning: pruning ? "fast" : "strict",
  };
}

function trimVCFGroups(param) {
  const base = toBoard(param.arr);
  const attacker = Number(param.color) || 1;
  const defender = 3 - attacker;
  const rules = normalizeRules(param.rules ?? currentRules);
  const groups = Array.isArray(param.groups) ? param.groups : [];
  const seen = new Set();
  const processed = [];

  for (const source of groups) {
    const moves = Array.from(source || []).filter(idx => Number.isInteger(idx) && idx >= 0 && idx < BOARD_CELLS);
    if (!moves.length) continue;
    const board = base.slice();
    for (let i = 0; i < moves.length - 1; i++) {
      if (board[moves[i]] !== 0) break;
      board[moves[i]] = (i & 1) ? defender : attacker;
    }
    writeBoard(board);
    const finalIndex = moves[moves.length - 1];
    const finalSide = ((moves.length - 1) & 1) ? defender : attacker;
    const rawLevel = api.levelPoint(ptr.board, finalIndex, finalSide, rules);
    const level = rawLevel & 0x0f;
    const normalized = level === 9 ? moves.slice(0, -1) : moves;
    const key = normalized
      .map((idx, i) => `${idx}:${(i & 1) ? defender : attacker}`)
      .sort()
      .join(",");
    if (!seen.has(key)) {
      seen.add(key);
      processed.push(moves);
    }
  }
  processed.sort((a, b) => a.length - b.length);
  return processed;
}

async function init(url, runSmokeCheck = true) {
  if (readyPromise) return readyPromise;
  readyPromise = (async () => {
    const moduleURL = new URL(url);
    const base = new URL("./", moduleURL).href;
    const assetRevision = moduleURL.searchParams.get("v");
    self.importScripts(url);
    if (typeof self.VCFBitboardModule !== "function") throw new Error("找不到 VCFBitboardModule");
    moduleInstance = await self.VCFBitboardModule({
      locateFile: file => {
        const assetURL = new URL(file, base);
        if (assetRevision) assetURL.searchParams.set("v", assetRevision);
        return assetURL.href;
      },
    });
    api = {
      find: moduleInstance.cwrap("vcfBbFind", "number", Array(10).fill("number")),
      findMode: moduleInstance.cwrap("vcfBbFindMode", "number", Array(12).fill("number")),
      setForbiddenBenchmarkVariant: moduleInstance._vcfBbSetForbiddenBenchmarkVariant
        ? moduleInstance.cwrap("vcfBbSetForbiddenBenchmarkVariant", "number", ["number"])
        : null,
      setSingleTTExponent: moduleInstance._vcfBbSetSingleTTExponent
        ? moduleInstance.cwrap("vcfBbSetSingleTTExponent", "number", ["number"])
        : null,
      findDistanceV1: moduleInstance._vcfBbFindDistanceV1
        ? moduleInstance.cwrap("vcfBbFindDistanceV1", "number", Array(11).fill("number"))
        : null,
      findDistanceV1Async: moduleInstance._vcfBbFindDistanceV1
        ? moduleInstance.cwrap("vcfBbFindDistanceV1", "number", Array(11).fill("number"), { async: true })
        : null,
      findModeV3Async: moduleInstance._vcfBbFindModeV3
        ? moduleInstance.cwrap("vcfBbFindModeV3", "number", Array(13).fill("number"), { async: true })
        : null,
      getSingleDiagnostics: moduleInstance._vcfBbGetSingleSearchDiagnostics
        ? moduleInstance.cwrap("vcfBbGetSingleSearchDiagnostics", "number", ["number", "number"])
        : null,
      findModeV3: moduleInstance._vcfBbFindModeV3
        ? moduleInstance.cwrap("vcfBbFindModeV3", "number", Array(13).fill("number"))
        : null,
      findShortestOne: moduleInstance._vcfBbFindShortestOne
        ? moduleInstance.cwrap("vcfBbFindShortestOne", "number", Array(9).fill("number"))
        : null,
      validate: moduleInstance.cwrap("vcfBbValidateRoute", "number", Array(7).fill("number")),
      scanMode: moduleInstance.cwrap("vcfBbScanPointsMode", "number", Array(14).fill("number")),
      scanModeV3: moduleInstance._vcfBbScanPointsModeV3
        ? moduleInstance.cwrap("vcfBbScanPointsModeV3", "number", Array(15).fill("number"))
        : null,
      levelPoint: moduleInstance.cwrap("vcfBbLegacyGetLevelPoint", "number", Array(4).fill("number")),
      levelPointCompat: moduleInstance.cwrap("vcfBbLegacyGetLevelPointCompat", "number", Array(4).fill("number")),
      lineFourCompat: moduleInstance.cwrap("vcfBbLegacyTestLineFourCompat", "number", Array(5).fill("number")),
      blockFour: moduleInstance.cwrap("vcfBbLegacyGetBlockFourPoint", "number", Array(5).fill("number")),
      foul: moduleInstance.cwrap("vcfBbLegacyIsFoul", "number", Array(3).fill("number")),
    };
    ptr.board = moduleInstance._malloc(BOARD_CELLS);
    ptr.moves = moduleInstance._malloc(MAX_ROUTES * MAX_ROUTE_PLY);
    ptr.lengths = moduleInstance._malloc(MAX_ROUTES * 2);
    ptr.stats = moduleInstance._malloc(STATS_BYTES);
    ptr.singleDiagnostics = moduleInstance._malloc(SINGLE_DIAG_WORDS * 4);
    ptr.route = moduleInstance._malloc(MAX_ROUTE_PLY);
    ptr.indices = moduleInstance._malloc(BOARD_CELLS * 2);
    ptr.outIndices = moduleInstance._malloc(BOARD_CELLS * 2);
    ptr.labels = moduleInstance._malloc(BOARD_CELLS * 2);

    if (runSmokeCheck) {
      moduleInstance.HEAPU8.fill(0, ptr.board, ptr.board + BOARD_CELLS);
      for (const x of [3, 4, 5]) moduleInstance.HEAPU8[ptr.board + 7 * 15 + x] = BLACK;
      moduleInstance.HEAPU16.fill(0, ptr.lengths >>> 1, (ptr.lengths >>> 1) + MAX_ROUTES);
      const count = api.findModeV3
        ? api.findModeV3(
            ptr.board, BLACK, RENJU, 0, 0, 0, 1, 20, 100_000,
            ptr.moves, ptr.lengths, MAX_ROUTE_PLY, ptr.stats,
          )
        : api.find(
            ptr.board, BLACK, RENJU, 1, 20, 100_000,
            ptr.moves, ptr.lengths, MAX_ROUTE_PLY, ptr.stats,
          );
      if (count < 1 || moduleInstance.HEAPU16[ptr.lengths >>> 1] < 1) {
        throw new Error("Bitboard Wasm 啟動檢查失敗");
      }
    }
    return {
      selfTest: runSmokeCheck ? 0 : null,
      selfTestMode: runSmokeCheck ? "smoke" : "skipped",
      searchV2SelfTest: "ci-only",
      optimizedV3: Boolean(api.findModeV3),
      benchmarkVariants: api.setForbiddenBenchmarkVariant ? ["G", "L", "M"] : [],
      benchmarkBatch: Boolean(api.setForbiddenBenchmarkVariant),
    };
  })();
  return readyPromise;
}

// Asyncify suspends the Wasm stack; ordinary requests must not reenter it.
// Only the dedicated stop message bypasses this serialized request queue.
let requestChain = Promise.resolve();
let activeSingleRequest = null;
const queuedSingleRequests = new Set();
const requestedStops = new Set();
const requestedPauses = new Set();
let pausedSingle = null;

function waitForSingleResume(snapshot) {
  const id = activeSingleRequest;
  const started = performance.now();
  return new Promise(resolve => {
    pausedSingle = { id, resolve: discard => {
      pausedSingle = null;
      requestedPauses.delete(id);
      moduleInstance["vcfSinglePauseRequested"] = false;
      const elapsed = Math.max(0.001, performance.now() - started);
      resolve(discard ? -elapsed : elapsed);
    } };
    self.postMessage({ id, progress: "paused", result: snapshot });
  });
}

self.onmessage = event => {
  const { id, type, data } = event.data || {};
  if (["stopSingle", "pauseSingle", "resumeSingle", "discardSingle"].includes(type)) {
    const target = data?.requestId;
    if (!queuedSingleRequests.has(target)) return;
    if (type === "pauseSingle") {
      requestedPauses.add(target);
      if (activeSingleRequest === target && moduleInstance && moduleInstance["vcfSinglePause"])
        moduleInstance["vcfSinglePauseRequested"] = true;
    } else if (type === "resumeSingle") {
      if (pausedSingle?.id === target) pausedSingle.resolve(false);
    } else {
      requestedStops.add(target);
      if (activeSingleRequest === target && moduleInstance)
        moduleInstance["vcfSingleStopRequested"] = true;
      if (pausedSingle?.id === target) pausedSingle.resolve(true);
    }
    return;
  }
  if (type === "findVCF" && data?.cooperativeStop === true)
    queuedSingleRequests.add(id);
  requestChain = requestChain.then(() => handleRequest(id, type, data));
};

async function benchmarkBatch(id, data) {
  const versions = data.versions;
  if (!Array.isArray(versions) || !versions.length || versions.some(v=>!["G","L","M"].includes(v)))
    throw new Error("測速版本不支援");
  const run = async (item, variant, warmup = false) => {
    const started = performance.now();
    try {
      if (item.error) throw new Error(item.error);
      const code = {G:0,L:1,M:2}[variant];
      if (!api.setForbiddenBenchmarkVariant || api.setForbiddenBenchmarkVariant(code) !== 1)
        throw new Error("測速引擎版本不支援");
      const info = await findVCF({
        ...data.settings, arr:item.arr, color:item.color, mode:"single", maxVCF:1,
        maxNode:warmup ? Math.min(data.settings.maxNode,1000000) : data.settings.maxNode,
        totalNodeLimit:true, cooperativeStop:false, benchmarkCompact:true,
      });
      const attempts = info.searchAttempts || [];
      const last = attempts.find(x=>x.found) || attempts.at(-1);
      const hit = info.vcfCount > 0;
      return {
        variant, status:hit?"找到 VCF":info.aborted?"達節點上限":"指定範圍內未找到",
        phase:last?.name||"完整 DFS", ms:Number(info.elapsedMs||0),
        nodes:Number(info.nodeCount||0), maxPly:Number(info.maxPly||0),
        route:hit?(info.winMoves?.[0]||[]).map(k=>"ABCDEFGHJKLMNOP"[k%15]+(15-Math.floor(k/15))).join(" "):"",
        wallMs:performance.now()-started,
      };
    } catch (error) {
      return {variant,status:"錯誤："+(error.message||error),phase:"",ms:0,
        nodes:0,maxPly:0,route:"",wallMs:performance.now()-started,error:true};
    } finally {
      api.setForbiddenBenchmarkVariant?.(0);
    }
  };
  let warmed = Boolean(data.warmed);
  for (const item of data.items) {
    if (!warmed && !item.error) {
      for (const variant of versions) {
        self.postMessage({id,progress:"benchmarkWarmup",variant});
        const result = await run(item,variant,true);
        if (result.error) throw new Error(result.status);
      }
      warmed = true;
    }
    const samples = [];
    for (const variant of item.order) samples.push(await run(item,variant));
    self.postMessage({id,progress:"benchmarkItem",index:item.index,samples});
  }
  return {warmed};
}

async function handleRequest(id, type, data) {
  try {
    if (type === "init") {
      post(id, true, await init(data.moduleURL, data.runSmokeCheck !== false));
      return;
    }
    await readyPromise;
    let result;
    switch (type) {
      case "setGameRules":
        currentRules = normalizeRules(data?.rules);
        result = true;
        break;
      case "benchmarkBatch": result = await benchmarkBatch(id, data); break;
      case "benchmarkFindVCF": {
        const variant = {G: 0, L: 1, M: 2}[data?.variant];
        if (!Number.isInteger(variant) || !api.setForbiddenBenchmarkVariant ||
            api.setForbiddenBenchmarkVariant(variant) !== 1)
          throw new Error("測速引擎版本不支援");
        try {
          result = await findVCF({ ...data, mode: "single", maxVCF: 1, cooperativeStop: false });
        } finally {
          api.setForbiddenBenchmarkVariant(0);
        }
        break;
      }
      case "findVCF":
        if (queuedSingleRequests.has(id)) {
          activeSingleRequest = id;
          moduleInstance["vcfSingleStopEnabled"] = true;
          moduleInstance["vcfSingleStopRequested"] = requestedStops.has(id);
          moduleInstance["vcfSinglePauseRequested"] = data?.cooperativePause === true && requestedPauses.has(id);
        }
        try {
          result = await findVCF(data || {});
        } finally {
          if (activeSingleRequest === id) {
            activeSingleRequest = null;
            moduleInstance["vcfSingleStopEnabled"] = false;
            moduleInstance["vcfSingleStopRequested"] = false;
            moduleInstance["vcfSinglePauseRequested"] = false;
            delete moduleInstance["vcfSinglePause"];
          }
          queuedSingleRequests.delete(id);
          requestedStops.delete(id);
          requestedPauses.delete(id);
        }
        break;
      case "findShortestVCF": result = findShortestVCF(data || {}); break;
      case "isVCF": result = validateRoute(data || {}); break;
      case "getBlockVCF": result = getBlockVCF(data || {}); break;
      case "getLevelPoints": result = getLevelPoints(data || {}); break;
      case "trimVCFGroups": result = trimVCFGroups(data || {}); break;
      default: throw new Error(`未知 Bitboard 指令：${type}`);
    }
    post(id, true, result);
  } catch (error) {
    post(id, false, null, error?.stack || error?.message || String(error));
  }
}