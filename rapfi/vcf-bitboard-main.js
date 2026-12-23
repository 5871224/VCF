"use strict";

(function initVCFBitboardBridge(global) {
  // Keep the Worker, engine script and Wasm on the same deployed asset revision.
  // Otherwise a new checkbox can be handled by an older cached Worker.
  const assetRevision = new URL(document.currentScript?.src || document.baseURI)
    .searchParams.get("v");
  const versionedAssetURL = path => {
    const url = new URL(path, document.baseURI);
    if (assetRevision) url.searchParams.set("v", assetRevision);
    return url.href;
  };
  const moduleURL = versionedAssetURL("rapfi/engine/vcf-bitboard-engine.js");
  const workerURL = versionedAssetURL("rapfi/vcf-bitboard-worker.js");
  const desiredWorkers = Math.max(1, Math.min(navigator.hardwareConcurrency || 4, 8));
  const LEGACY_DEFAULT_MAX_NODES = 5_000_000;
  const ENGINE_MAX_NODES = 0xffffffff;
  const DEFAULT_NODE_MILLIONS = 20;
  const ENGINE_INIT_TIMEOUT_MS = 15000;
  const DIRECTION_X = [1, 0, 1, 1];

  const withTimeout = (promise, timeoutMs, message) => new Promise((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error(message)), timeoutMs);
    Promise.resolve(promise).then(
      value => { clearTimeout(timer); resolve(value); },
      error => { clearTimeout(timer); reject(error); },
    );
  });
  const DIRECTION_Y = [0, 1, 1, -1];

  const normalizeRules = rules => {
    const value = Number(rules);
    return value === 0 || value === 1 || value === 2 ? value : 2;
  };

  function configuredMaxNodes() {
    let raw = null;
    try {
      raw = global.document?.getElementById("vcf-multi-node-millions")?.value;
      if (raw == null || String(raw).trim() === "") {
        raw = global.localStorage?.getItem("vcf_multi_node_millions");
      }
    } catch (_) {}

    const hasConfiguredValue = raw != null && String(raw).trim() !== "";
    const parsed = hasConfiguredValue ? Math.trunc(Number(raw)) : NaN;
    const millions = Number.isFinite(parsed)
      ? Math.max(0, Math.min(1023, parsed))
      : DEFAULT_NODE_MILLIONS;
    return millions > 0
      ? Math.min(ENGINE_MAX_NODES, millions * 1_000_000)
      : ENGINE_MAX_NODES;
  }

  function withConfiguredMaxNode(param = {}) {
    const normalized = { ...param };
    const current = Number(normalized.maxNode);
    if (normalized.maxNode == null
        || !Number.isFinite(current)
        || current <= 0
        || current === LEGACY_DEFAULT_MAX_NODES) {
      normalized.maxNode = configuredMaxNodes();
    }
    return normalized;
  }


  const requestProviders = [];
  global.vcfRegisterEngineRequestProvider = (name, provider, priority = 0) => {
    if (!name || typeof provider !== "function") {
      throw new TypeError("VCF 引擎請求提供者需要名稱與函式");
    }
    const entry = { name: String(name), provider, priority: Number(priority) || 0 };
    const index = requestProviders.findIndex(item => item.name === entry.name);
    if (index >= 0) requestProviders[index] = entry;
    else requestProviders.push(entry);
    requestProviders.sort((a, b) => a.priority - b.priority || a.name.localeCompare(b.name));
  };

  function resolveRequest(cmd, param = {}) {
    let result = { ...param };
    for (const entry of requestProviders) {
      const next = entry.provider(cmd, result);
      if (next && typeof next === "object") result = { ...result, ...next };
    }
    return result;
  }

  class RpcWorker {
    constructor({ runSmokeCheck = true } = {}) {
      this.runSmokeCheck = Boolean(runSmokeCheck);
      this.worker = null;
      this.nextId = 1;
      this.pending = new Map();
      this.appliedRules = 2;
      this.ruleChain = Promise.resolve(true);
      this.ready = this.start();
    }

    async start() {
      this.terminate();
      this.ruleChain = Promise.resolve(true);
      this.worker = new Worker(workerURL);
      this.appliedRules = 2;
      this.worker.onmessage = event => {
        const { id, ok, result, error, progress } = event.data || {};
        const pending = this.pending.get(id);
        if (!pending) return;
        if (progress === "paused") {
          if (pending.pauseState !== "discarded") {
            pending.pauseState = "paused";
            global.dispatchEvent(new CustomEvent("vcf-single-paused", {
              detail: { token: pending.pauseToken, result },
            }));
          }
          return;
        }
        this.pending.delete(id);
        ok ? pending.resolve(result) : pending.reject(new Error(error || "Bitboard Worker 失敗"));
      };
      this.worker.onerror = event => {
        const error = new Error(event.message || "Bitboard Worker 發生錯誤");
        for (const pending of this.pending.values()) pending.reject(error);
        this.pending.clear();
      };
      return this.callRaw("init", { moduleURL, runSmokeCheck: this.runSmokeCheck }, ENGINE_INIT_TIMEOUT_MS);
    }

    callRaw(type, data, timeoutMs = 0) {
      this.discardPausedSingle();
      return new Promise((resolve, reject) => {
        const id = this.nextId++;
        let timer = null;
        const finish = callback => value => {
          if (timer) clearTimeout(timer);
          this.pending.delete(id);
          callback(value);
        };
        const pending = {
          resolve: finish(resolve),
          reject: finish(reject),
          cooperativeStop: type === "findVCF" && data?.cooperativeStop === true,
          cooperativePause: type === "findVCF" && data?.cooperativePause === true,
          pauseToken: data?.pauseToken,
          pauseState: "running",
        };
        this.pending.set(id, pending);
        if (timeoutMs > 0) {
          timer = setTimeout(() => {
            if (!this.pending.has(id)) return;
            this.pending.delete(id);
            reject(new Error(type === "init"
              ? "Bitboard Worker 初始化逾時"
              : "Bitboard Worker 回應逾時"));
          }, timeoutMs);
        }
        this.worker.postMessage({ id, type, data });
      });
    }

    async call(type, data) {
      await this.ready;
      return this.callRaw(type, data);
    }

    setRules(rules) {
      const normalized = normalizeRules(rules);
      this.ruleChain = this.ruleChain.catch(() => true).then(async () => {
        await this.ready;
        if (this.appliedRules === normalized) return true;
        const result = await this.callRaw("setGameRules", { rules: normalized });
        this.appliedRules = normalized;
        return result;
      });
      return this.ruleChain;
    }

    controlPause(type, token) {
      for (const [id, pending] of this.pending) {
        if (!pending.cooperativePause || (token != null && pending.pauseToken !== token)) continue;
        const state = pending.pauseState;
        if (type === "pauseSingle" && state !== "running") continue;
        if (type === "resumeSingle" && state !== "paused") continue;
        if (type === "discardSingle" && state !== "paused" && state !== "requested") continue;
        pending.pauseState = type === "pauseSingle" ? "requested" :
          type === "resumeSingle" ? "running" : "discarded";
        this.worker.postMessage({ type, data: { requestId: id } });
        if (type === "discardSingle") global.dispatchEvent(new CustomEvent("vcf-single-discarded", {
          detail: { token: pending.pauseToken },
        }));
        return true;
      }
      return false;
    }

    discardPausedSingle(token) {
      return this.controlPause("discardSingle", token);
    }

    requestStopSingle() {
      for (const [id, pending] of this.pending) {
        if (!pending.cooperativeStop) continue;
        this.worker.postMessage({ type: "stopSingle", data: { requestId: id } });
        return true;
      }
      return false;
    }

    terminate() {
      if (this.worker) this.worker.terminate();
      this.worker = null;
      for (const pending of this.pending.values()) pending.reject(new Error("計算已中止"));
      this.pending.clear();
    }
  }

  class BitboardEngineService {
    constructor() {
      this.rules = normalizeRules(2);
      this.main = new RpcWorker();
      this.helpers = [];
      // 批次掃點第一次呼叫時才建立 Worker 池，
      // 避免頁面啟動時無條件載入最多 8 份 Wasm 引擎。
      this.pool = [];
      this.poolReady = null;
      this.syncModule = null;
      this.syncBoardPtr = 0;
      this.cancelPromise = null;
      this.syncApi = null;
      this.syncReady = this.initSyncModule();
    }

    async initSyncModule() {
      if (typeof global.VCFBitboardModule !== "function") {
        throw new Error("找不到 VCFBitboardModule 工廠");
      }
      const base = new URL("./", moduleURL).href;
      this.syncModule = await withTimeout(
        global.VCFBitboardModule({
          locateFile: file => {
            const url = new URL(file, base);
            if (assetRevision) url.searchParams.set("v", assetRevision);
            return url.href;
          },
        }),
        ENGINE_INIT_TIMEOUT_MS,
        "主執行緒 Bitboard Wasm 初始化逾時",
      );
      this.syncApi = {
        levelPoint: this.syncModule.cwrap(
          this.syncModule._vcfBbLegacyGetLevelPointCompat
            ? "vcfBbLegacyGetLevelPointCompat"
            : "vcfBbLegacyGetLevelPoint",
          "number",
          ["number", "number", "number", "number"],
        ),
        lineFour: this.syncModule.cwrap(
          this.syncModule._vcfBbLegacyTestLineFourCompat
            ? "vcfBbLegacyTestLineFourCompat"
            : "vcfBbLegacyTestLineFour",
          "number",
          ["number", "number", "number", "number", "number"],
        ),
        blockFour: this.syncModule.cwrap("vcfBbLegacyGetBlockFourPoint", "number", ["number", "number", "number", "number", "number"]),
        foul: this.syncModule.cwrap("vcfBbLegacyIsFoul", "number", ["number", "number", "number"]),
      };
      this.syncBoardPtr = this.syncModule._malloc(225);
      this.syncModule.HEAPU8.fill(0, this.syncBoardPtr, this.syncBoardPtr + 225);
      for (const x of [3, 4, 5]) this.syncModule.HEAPU8[this.syncBoardPtr + 7 * 15 + x] = 1;
      const smokeLevel = this.syncApi.levelPoint(this.syncBoardPtr, 7 * 15 + 6, 1, 2) & 0x0f;
      if (smokeLevel !== 9) throw new Error("主執行緒 Bitboard Wasm 啟動檢查失敗");
      this.syncModule.HEAPU8.fill(0, this.syncBoardPtr, this.syncBoardPtr + 225);
      this.installLegacyGlobals();
      return true;
    }

    writeSyncBoard(arr) {
      if (!this.syncModule || !this.syncBoardPtr) throw new Error("Bitboard Wasm 尚未就緒");
      const heap = this.syncModule.HEAPU8;
      if (arr instanceof Uint8Array) {
        if (arr.length < 225) heap.fill(0, this.syncBoardPtr, this.syncBoardPtr + 225);
        heap.set(arr.subarray(0, 225), this.syncBoardPtr);
        return;
      }
      for (let idx = 0; idx < 225; idx++) heap[this.syncBoardPtr + idx] = Number(arr?.[idx]) || 0;
    }

    installLegacyGlobals() {
      const service = this;
      global.setGameRules = rules => { service.rules = normalizeRules(rules); };
      global.getLevelPoint = (idx, color, arr) => {
        service.writeSyncBoard(arr);
        return service.syncApi.levelPoint(service.syncBoardPtr, idx, color, service.rules);
      };
      global.isFoul = (idx, arr) => {
        service.writeSyncBoard(arr);
        return Boolean(service.syncApi.foul(service.syncBoardPtr, idx, service.rules));
      };
      global.testLineFour = (idx, direction, color, arr) => {
        service.writeSyncBoard(arr);
        return service.syncApi.lineFour(service.syncBoardPtr, idx, direction, color, service.rules);
      };
      global.testLine = global.testLineFour;
      global.testLineThree = global.testLineFour;
      global.getBlockFourPoint = (idx, arr, lineInfo) => {
        const encoded = (Number(lineInfo) >>> 8) & 0xff;
        if (encoded < 225) return encoded;
        service.writeSyncBoard(arr);
        for (let direction = 0; direction < 4; direction++) {
          const point = service.syncApi.blockFour(service.syncBoardPtr, idx, direction, arr?.[idx] || 1, service.rules);
          if (point >= 0 && point < 225) return point;
        }
        return 225;
      };
      global.getLevel = (arr, color) => {
        service.writeSyncBoard(arr);
        let best = 0;
        for (let idx = 0; idx < 225; idx++) {
          if ((arr[idx] || 0) !== 0) continue;
          best = Math.max(
            best,
            service.syncApi.levelPoint(service.syncBoardPtr, idx, color, service.rules) & 0x1f,
          );
        }
        return best;
      };
      global.moveIdx = (idx, offset, direction) => {
        const dx = DIRECTION_X[direction] || 0;
        const dy = DIRECTION_Y[direction] || 0;
        const x = idx % 15 + dx * offset;
        const y = Math.floor(idx / 15) + dy * offset;
        return x >= 0 && x < 15 && y >= 0 && y < 15 ? y * 15 + x : 225;
      };
    }

    classifyAddPointItem(item, arr, attacker, placeColor) {
      const labelText = String(item?.label ?? "");
      let type = "vcf";

      if (placeColor === attacker && (labelText === "4" || labelText === "5")) {
        const idx = Number(item?.idx);
        if (Number.isInteger(idx) && idx >= 0 && idx < 225 && (arr[idx] || 0) === 0) {
          const previous = arr[idx];
          arr[idx] = placeColor;
          try {
            this.writeSyncBoard(arr);
          } finally {
            arr[idx] = previous;
          }
          const level = this.syncApi.levelPoint(this.syncBoardPtr, idx, attacker, this.rules) & 0x0f;
          if (labelText === "5" && level >= 10) type = "five";
          else if (labelText === "4" && (level === 8 || level === 9)) type = "four";
        }
      }

      // 既有介面以嚴格字串 "4"／"5" 判斷落子棋型。VCF 恰好為 4／5 手時改用
      // 數值 label，畫面仍顯示相同數字，但會走 VCF 的藍色與手數統計。
      const label = type === "vcf" && (labelText === "4" || labelText === "5")
        ? Number(labelText)
        : labelText;
      return { ...item, label, type };
    }

    async ensurePool() {
      if (this.pool.length === desiredWorkers && !this.poolReady) return this.pool;
      if (!this.poolReady) {
        this.pool = Array.from({ length: desiredWorkers }, () => new RpcWorker({ runSmokeCheck: false }));
        this.poolReady = Promise.all(
          this.pool.map(worker => worker.setRules(this.rules)),
        ).then(() => {
          this.poolReady = null;
          return this.pool;
        }).catch(error => {
          this.pool.forEach(worker => worker.terminate());
          this.pool = [];
          this.poolReady = null;
          throw error;
        });
      }
      return this.poolReady;
    }

    async broadcastRules(rules) {
      this.rules = normalizeRules(rules);
      await Promise.all([
        this.main.setRules(this.rules),
        ...this.pool.map(worker => worker.setRules(this.rules)),
      ]);
      await this.syncReady;
      return true;
    }

    async fastSingle(data) {
      const available = Math.max(1, Math.floor(Number(navigator.hardwareConcurrency) || 1));
      const limit = Math.min(available, 6);
      if (limit === 1 || this.race || data.totalNodeLimit)
        return this.main.call("findVCF", data);
      const race = this.race = { active: true, count: 1 };
      clearTimeout(this.retire);
      let shared = null;
      if (global.crossOriginIsolated && typeof SharedArrayBuffer === "function") {
        try {
          const words = 78 * (1 << ((data.ttExponent || 20) - 2));
          if (this.shared?.length !== words) this.shared = new Int32Array(new SharedArrayBuffer(words * 4));
          this.sequence = (this.sequence || 0) + 4;
          if (this.sequence >= 0x7ffffffc) { this.shared.fill(0); this.sequence = 4; }
          shared = this.shared;
        } catch (_) { this.shared = null; }
      }
      const args = { ...data, lazyTable: shared, lazyEpoch: this.sequence };
      const primary = this.main.call("findVCF", args);
      const tasks = [primary];
      try {
        for (let i = 1; i < limit; i++) {
          let helper;
          try { helper = this.helpers[i] ||= new RpcWorker({ runSmokeCheck: false }); }
          catch (_) { break; }
          tasks.push(helper.ready.then(() => {
            if (!race.active || helper.pending.size) return null;
            race.count++;
            return helper.callRaw("findVCF", {
              ...args, lazyLane: i, cooperativePause: false, pauseToken: null,
              ttExponent: shared ? data.ttExponent : 18,
            });
          }).then(result => race.active && result?.winMoves?.length ? result : primary,
            () => {
              if (this.helpers[i] === helper) {
                helper.terminate();
                delete this.helpers[i];
              }
              return primary;
            }));
        }
        const result = await Promise.race(tasks);
        if (result?.lazyLane) this.main.requestStopSingle();
        return { ...result, lazyWorkers: race.count, lazyShared: Boolean(shared) };
      } finally {
        this.stopHelpers();
        this.race = null;
        this.retire = setTimeout(() => {
          this.helpers.forEach(worker => worker.terminate());
          this.helpers = [];
          this.shared = null;
        }, 60000);
      }
    }

    stopHelpers() {
      if (!this.race) return;
      this.race.active = false;
      this.helpers.forEach(worker => worker.requestStopSingle());
    }

    async send(cmd, param = {}) {
      const requested = resolveRequest(cmd, param);
      const normalized = cmd === "setGameRules" ? requested : withConfiguredMaxNode(requested);
      switch (cmd) {
        case "setGameRules": return this.broadcastRules(normalizeRules(normalized.rules));
        case "findVCF": {
          const data = { ...normalized, rules: this.rules };
          if (data.mode === "single" && data.cooperativePause && data.distanceLimited)
            return this.fastSingle(data);
          return this.main.call("findVCF", data);
        }
        case "isVCF": {
          const result = await this.main.call("isVCF", {
            arr: normalized.arr,
            color: normalized.color,
            moves: normalized.moves,
            maxNode: normalized.maxNode,
            rules: this.rules,
          });
          return result.valid;
        }
        case "getBlockVCF": {
          const result = await this.main.call("getBlockVCF", { ...normalized, rules: this.rules });
          return normalized.includeStats ? result : result.points;
        }
        case "getLevelPoints": return this.main.call("getLevelPoints", { ...normalized, rules: this.rules });
        case "trimVCFGroups": return this.main.call("trimVCFGroups", { ...normalized, rules: this.rules });
        default: throw new Error(`不支援的 C++ Wasm 指令：${cmd}`);
      }
    }

    async poolGetLevelPoints(param) {
      const normalized = withConfiguredMaxNode(resolveRequest("getLevelPoints", param));
      const [pool] = await Promise.all([this.ensurePool(), this.syncReady]);
      const arr = Array.from(normalized.arr || []).slice(0, 225);
      const attacker = Number(normalized.color) || 1;
      const placeColor = Number(normalized.placeColor || normalized.color) || attacker;
      const sourceIndices = Array.isArray(normalized.indices)
        ? normalized.indices.filter(idx => arr[idx] === 0)
        : Array.from({ length: 225 }, (_, idx) => idx).filter(idx => arr[idx] === 0);
      const chunks = Array.from({ length: pool.length }, () => []);
      sourceIndices.forEach((idx, i) => chunks[i % chunks.length].push(idx));
      const results = await Promise.all(pool.map((worker, i) => {
        if (!chunks[i].length) return Promise.resolve({ items: [], nodeCount: 0, elapsedMs: 0, aborted: false });
        return worker.call("getLevelPoints", {
          ...normalized,
          arr,
          indices: chunks[i],
          rules: this.rules,
        });
      }));
      const items = results
        .flatMap(result => result.items || [])
        .map(item => this.classifyAddPointItem(item, arr, attacker, placeColor));
      const nodeCount = results.reduce((sum, result) => sum + (result.nodeCount || 0), 0);
const elapsedMs = Math.max(0, ...results.map(result => result.elapsedMs || 0));
return {
  items,
  nodeCount,
  elapsedMs,
  nodesPerSecond: elapsedMs > 0 ? nodeCount * 1000 / elapsedMs : 0,
  aborted: results.some(result => result.aborted),
};
    }

    async cancel() {
      if (this.cancelPromise) return this.cancelPromise;
      this.cancelPromise = (async () => {
        this.stopHelpers();
        this.helpers.forEach(worker => worker.terminate());
        this.helpers = [];
        this.main.terminate();
        this.pool.forEach(worker => worker.terminate());
        this.main = new RpcWorker();
        this.pool = [];
        this.poolReady = null;
        await this.broadcastRules(this.rules);
        return true;
      })();
      try {
        return await this.cancelPromise;
      } finally {
        this.cancelPromise = null;
      }
    }
  }

  global.vcfNormalizeRules = normalizeRules;

  const service = new BitboardEngineService();
  global.VCFBitboard = service;
  global.engineAPI = {
    workerCount: desiredWorkers,
    send: (cmd, param) => service.send(cmd, param),
    cancel: () => service.cancel(),
    stopSingle: () => (service.stopHelpers(), service.main.requestStopSingle()),
    pauseSingle: () => (service.stopHelpers(), service.main.controlPause("pauseSingle")),
    resumeSingle: token => service.main.controlPause("resumeSingle", token),
    discardPausedSingle: token => service.main.discardPausedSingle(token),
    poolGetLevelPoints: param => service.poolGetLevelPoints(param),
    poolCancel: () => service.cancel(),
    poolSetRules: rules => service.broadcastRules(rules),
  };

})(window);
