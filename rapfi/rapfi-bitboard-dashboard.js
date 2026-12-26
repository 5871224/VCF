"use strict";

(function initBitboardDashboard() {
  const simplifyCheck = document.getElementById("vcf-simplify-route");
  const distanceCheck = document.getElementById("vcf-distance-limited");
  const pruningSelect = document.getElementById("vcf-multi-pruning");
  const multiTimeInput = document.getElementById("vcf-multi-time-seconds");
  const multiNodeInput = document.getElementById("vcf-multi-node-millions");
  const singleTtExponentInput = document.getElementById("vcf-single-tt-exponent");
  const singleTtCapacity = document.getElementById("vcf-single-tt-capacity");
  const addModeSelect = document.getElementById("vcf-add-search-mode");

  const clampInteger = (value, min, max, fallback) => {
    if (value == null || String(value).trim() === "") return fallback;
    const parsed = Math.trunc(Number(value));
    return Number.isFinite(parsed) ? Math.max(min, Math.min(max, parsed)) : fallback;
  };

  try {
    simplifyCheck.checked = localStorage.getItem("vcf_simplify_route") === "1";
    distanceCheck.checked = localStorage.getItem("vcf_distance_limited") === "1";
    pruningSelect.value = localStorage.getItem("vcf_multi_pruning") === "strict" ? "strict" : "fast";
    const storedAddMode = localStorage.getItem("vcf_add_search_mode");
    addModeSelect.value = storedAddMode === "shortest" || storedAddMode === "shortest-one"
      ? "shortest-one"
      : "single";
    multiTimeInput.value = String(clampInteger(localStorage.getItem("vcf_multi_time_seconds"), 0, 2097151, 30));
    multiNodeInput.value = String(clampInteger(localStorage.getItem("vcf_multi_node_millions"), 0, 1023, 20));
    singleTtExponentInput.value = String(clampInteger(localStorage.getItem("vcf_single_tt_exponent"), 18, 23, 20));
  } catch (_) {
    multiTimeInput.value = "30";
    multiNodeInput.value = "20";
    singleTtExponentInput.value = "20";
  }

  simplifyCheck.addEventListener("change", () => {
    try { localStorage.setItem("vcf_simplify_route", simplifyCheck.checked ? "1" : "0"); } catch (_) {}
  });
  distanceCheck.addEventListener("change", () => {
    try { localStorage.setItem("vcf_distance_limited", distanceCheck.checked ? "1" : "0"); } catch (_) {}
  });
  pruningSelect.addEventListener("change", () => {
    try { localStorage.setItem("vcf_multi_pruning", pruningSelect.value); } catch (_) {}
  });
  addModeSelect.addEventListener("change", () => {
    try { localStorage.setItem("vcf_add_search_mode", addModeSelect.value); } catch (_) {}
  });

  const normalizeLimitInput = (input, key, max, fallback) => {
    const value = clampInteger(input.value, 0, max, fallback);
    input.value = String(value);
    try { localStorage.setItem(key, String(value)); } catch (_) {}
    return value;
  };
  multiTimeInput.addEventListener("change", () => normalizeLimitInput(multiTimeInput, "vcf_multi_time_seconds", 2097151, 30));
  multiNodeInput.addEventListener("change", () => normalizeLimitInput(multiNodeInput, "vcf_multi_node_millions", 1023, 20));

  const updateSingleTtCapacity = () => {
    const exponent = Number(singleTtExponentInput.value);
    if (!Number.isInteger(exponent) || exponent < 18 || exponent > 23) {
      singleTtCapacity.textContent = "（限 18～23）";
      return;
    }
    const entries = 2 ** exponent;
    const mib = entries * 20 / (1024 * 1024);
    singleTtCapacity.textContent = `＝ ${entries.toLocaleString("zh-TW")} 筆（約 ${mib.toLocaleString("zh-TW")} MiB；速找 VCF）`;
  };
  const selectedSingleTtExponent = () => clampInteger(singleTtExponentInput.value, 18, 23, 20);
  singleTtExponentInput.addEventListener("input", updateSingleTtCapacity);
  singleTtExponentInput.addEventListener("change", () => {
    const exponent = selectedSingleTtExponent();
    singleTtExponentInput.value = String(exponent);
    try { localStorage.setItem("vcf_single_tt_exponent", String(exponent)); } catch (_) {}
    updateSingleTtCapacity();
  });
  updateSingleTtCapacity();

  const selectedPruning = () => pruningSelect.value === "strict" ? "strict" : "fast";
  const pruningName = () => selectedPruning() === "fast" ? "高速剪枝" : "嚴格剪枝";
  const selectedTimeSeconds = () => normalizeLimitInput(multiTimeInput, "vcf_multi_time_seconds", 2097151, 30);
  const selectedNodeMillions = () => normalizeLimitInput(multiNodeInput, "vcf_multi_node_millions", 1023, 20);
  const calculationMaxDepth = 200;
  // Batch benchmarks use the same live calculation settings, captured once per run.
  window.VCFCalculationSettings = {
    getBenchmarkLimits() {
      const millions = selectedNodeMillions();
      return {
        maxNode: millions > 0 ? millions * 1000000 : 0xffffffff,
        maxDepth: calculationMaxDepth,
        ttExponent: selectedSingleTtExponent(),
      };
    },
  };
  const packMultiLimits = (timeSeconds, nodeMillions) => (
    0x80000000 + timeSeconds * 1024 + nodeMillions
  ) >>> 0;
  const limitSummary = (timeSeconds, nodeMillions) => {
    const timeText = timeSeconds > 0 ? `${timeSeconds} 秒` : "不限時間";
    const nodeText = nodeMillions > 0 ? `${nodeMillions} 百萬節點` : "不限節點";
    return `${timeText}／${nodeText}`;
  };

  const notifyVcfResultChanged = () => {
    const routeLength = lastVCFMoves && typeof lastVCFMoves.length === "number" ? lastVCFMoves.length : 0;
    const groupCount = Array.isArray(vcfGroups) ? vcfGroups.length : 0;
    window.dispatchEvent(new CustomEvent("vcf-result-changed", {
      detail: { hasResult: routeLength > 0, routeLength, groupCount },
    }));
  };

  window.vcfRegisterBusyHook?.("workbench-settings", value => {
    const busy = Boolean(value);
    for (const id of ["btn-fast-vcf-new","vcf-smp-threads"]) {
      const control = document.getElementById(id);
      if (control) control.disabled = busy;
    }
    simplifyCheck.disabled = busy;
    distanceCheck.disabled = busy;
    pruningSelect.disabled = busy;
    multiTimeInput.disabled = busy;
    multiNodeInput.disabled = busy;
    singleTtExponentInput.disabled = busy;
    addModeSelect.disabled = busy;
  });

  window.vcfRegisterEngineRequestProvider?.("workbench-settings", (cmd, param = {}) => {
    if (cmd === "findVCF") {
      const mode = param.mode || (Number(param.maxVCF || 1) > 1 ? "multi" : "single");
      return {
        mode,
        simplify: param.simplify ?? (mode === "multi" || mode === "shortest"),
        pruning: mode === "single" ? param.pruning : (param.pruning || selectedPruning()),
        ...(mode === "single" ? { ttExponent: selectedSingleTtExponent() } : {}),
      };
    }
    if (cmd === "getLevelPoints") {
      return { pruning: param.pruning || selectedPruning() };
    }
    return null;
  }, 50);

  if (typeof genRegisterFindRequestProvider === "function") {
    genRegisterFindRequestProvider("workbench-settings", request => {
      const options = { ...(request.options || {}) };
      const mode = options.mode || "shortest";
      return {
        ...request,
        options: {
          ...options,
          mode,
          simplify: options.simplify ?? true,
          pruning: options.pruning || selectedPruning(),
          maxDepth: Math.max(1, Number(options.maxDepth) || calculationMaxDepth),
          maxNode: Math.max(1, Number(options.maxNode) || 5000000),
        },
      };
    }, 50);
  }

  const diagnosticPanel = document.getElementById("vcf-search-diagnostics");
  const diagnosticText = document.getElementById("vcf-search-diagnostics-text");
  const diagnosticCopy = document.getElementById("vcf-search-diagnostics-copy");
  let currentDiagnosticText = "";
  diagnosticCopy?.addEventListener("click", async () => {
    if (!currentDiagnosticText) return;
    try {
      await navigator.clipboard.writeText(currentDiagnosticText);
      diagnosticCopy.textContent = "已複製";
    } catch (error) {
      diagnosticCopy.textContent = "複製失敗";
      console.error("VCF 搜尋統計複製失敗", error);
    }
  });
  function renderSingleSearchDiagnostics(info) {
    diagnosticPanel.hidden = true;
    diagnosticText.textContent = "";
    currentDiagnosticText = "";
    diagnosticCopy.textContent = "複製統計";
    const d = info?.searchDiagnostics;
    if (!d) return;
    const format = value => Math.round(Number(value) || 0).toLocaleString("zh-TW");
    const percentage = (n, total) => total ? (n / total * 100).toFixed(2) + "%" : "0%";
    const rootLabel = idx => String.fromCharCode(65 + idx % 15) + String(Math.floor(idx / 15) + 1) + "（左上起算）";
    const totalRoot = d.rootNodes.reduce((sum, item) => sum + item.nodes, 0);
    const lines = [
      "單組 VCF 搜尋診斷（原始座標，不旋轉棋盤）",
      "距離限制：" + (info.distanceLimited
        ? "啟用（快速分階段試探；失敗後完整搜尋）"
        : "未啟用（原始 DFS）"),
      ...(info.distanceLimited ? [
        ...((info.searchAttempts || []).map(attempt =>
          attempt.name + "：" + format(attempt.nodes) + " 節點、" +
          (attempt.elapsedMs / 1000).toFixed(3) + " 秒" +
          (attempt.paused ? "，已暫停" : attempt.found ? "，找到 VCF" : "，未找到"))),
      ] : []),
      "狀態：" + (info.paused ? "已暫停，可繼續搜尋" : info.manualStopped ? "手動中止，未完整搜尋" : info.aborted ? "達搜尋限制，未完整搜尋" : info.vcfCount ? "找到 VCF" : "完整搜尋，未找到 VCF"),
      "統計節點：" + format(d.countedNodes) + " / 引擎回報：" + format(info.nodeCount),
      "耗時：" + ((Number(info.elapsedMs) || 0) / 1000).toFixed(3) + " 秒；每秒節點：" + format(info.nodesPerSecond),
      "同型表容量：2^" + d.ttExponent + " = " + format(2 ** d.ttExponent) + " 筆",
      "同型表查詢：" + format(d.probes),
      "同型表命中：" + format(d.hits) + "（" + percentage(d.hits, d.probes) + "）",
      "同型表寫入：" + format(d.writes),
      "同型表覆蓋：" + format(d.replacements) + "（佔寫入 " + percentage(d.replacements, d.writes) + "）",
      "起始候選：" + format(d.rootCandidates) + "；已嘗試起始點：" + d.rootNodes.length,
      "已嘗試起始點累計節點：" + format(totalRoot),
      "",
      "各起始點耗用節點（由多至少）：",
      ...d.rootNodes.slice().sort((a, b) => b.nodes - a.nodes)
        .map(item => rootLabel(item.point) + "：" + format(item.nodes)),
      "",
      "各層進攻節點：",
      ...d.depthNodes.map(item => "第 " + item.attack + " 次進攻：" + format(item.nodes)),
    ];
    currentDiagnosticText = lines.join("\n");
    diagnosticText.textContent = currentDiagnosticText;
    diagnosticPanel.hidden = false;
    if (info.manualStopped) diagnosticPanel.open = true;
    if (info.paused) diagnosticPanel.open = true;
  }

  let singleSession = null;
  let nextSingleToken = 0;
  const singleFingerprint = arr => JSON.stringify([
    Array.from(arr || []).slice(0, 225), simplifyCheck.checked, distanceCheck.checked,
    selectedSingleTtExponent(), multiNodeInput.value,
    document.querySelector('input[name="rules"]:checked')?.value,
    document.querySelector('input[name="acolor"]:checked')?.value,
  ]);
  function discardPausedSearch(reason) {
    const session = singleSession;
    if (!session?.paused) return false;
    window.engineAPI?.discardPausedSingle?.(session.token);
    if (singleSession === session) singleSession = null;
    lastParam = null;
    diagnosticPanel.hidden = true;
    if (reason) setStatus(reason);
    return true;
  }
  window.addEventListener("vcf-single-paused", event => {
    const session = singleSession;
    if (!session || session.token !== event.detail?.token) return;
    session.paused = true;
    if (session.fingerprint !== singleFingerprint(window._getArr())) {
      discardPausedSearch("盤面或設定已變更，搜尋進度已清除");
      setBusy(false);
      return;
    }
    renderSingleSearchDiagnostics(event.detail.result);
    setBusy(false);
    setStatus("已暫停，可繼續搜尋（" + window.vcfFormatPureEngineStats(event.detail.result) + "）");
  });
  window.addEventListener("vcf-single-discarded", event => {
    if (singleSession?.token !== event.detail?.token) return;
    singleSession = null;
    lastParam = null;
    diagnosticPanel.hidden = true;
  });
  window.vcfResumePausedSearch = () => {
    const session = singleSession;
    if (!session?.paused) return false;
    if (session.fingerprint !== singleFingerprint(window._getArr())) {
      discardPausedSearch("盤面或設定已變更，請重新搜尋");
      return true;
    }
    if (!window.engineAPI?.resumeSingle?.(session.token)) {
      discardPausedSearch("搜尋進度已失效，請重新搜尋");
      return true;
    }
    session.paused = false;
    setBusy(true);
    setStatus("繼續搜尋 VCF...");
    return true;
  };
  for (const name of ["vcf-board-changed", "vcf-rule-changed"])
    window.addEventListener(name, () => {
      if (singleSession?.paused && singleSession.fingerprint !== singleFingerprint(window._getArr()))
        discardPausedSearch("盤面或設定已變更，搜尋進度已清除");
    });
  for (const input of [simplifyCheck, distanceCheck, multiNodeInput, singleTtExponentInput,
      ...document.querySelectorAll('input[name="rules"], input[name="acolor"]')])
    input.addEventListener("change", () => {
      if (singleSession?.paused && singleSession.fingerprint !== singleFingerprint(window._getArr()))
        discardPausedSearch("搜尋設定已變更，搜尋進度已清除");
    });

  document.getElementById("btn-fast-vcf-new")?.addEventListener("click", () => {
    const arr = window._getArr();
    if (!arr.slice(0,225).some(v => v>0)) return setStatus("請先擺子");
    runSingleSearch(arr, getAColor(), true);
  });
  async function runSingleSearch(arr, color, useSmp = false) {
      discardPausedSearch();
      const session = { token: ++nextSingleToken, paused: false, fingerprint: singleFingerprint(arr) };
      singleSession = session;
      lastParam = { arr, color };
      lastVCFMoves = null;
      lastVCFColor = color;
      setBusy(true);
      window._clearVCF();
      window._clearAnalysis();
      resetVcfGroups();
      notifyVcfResultChanged();
      diagnosticPanel.hidden = true;
      const simplify = Boolean(simplifyCheck.checked);
      const distanceLimited = Boolean(distanceCheck.checked);
      setStatus(`正在搜索 ${color===1?"黑子":"白子"} VCF${distanceLimited ? "（距離限制）" : ""}${simplify ? "並精簡手順" : ""}...`);
      try {
        const t0 = performance.now();
        const info = useSmp === true ? await window.VCFSmp.manual.search({
          arr, color, rules:Number(document.getElementById("vcf-rule-select").value),
          ttExponent:selectedSingleTtExponent(), simplify, distanceLimited,
          maxDepth:calculationMaxDepth, maxNode:5000000,
        }) : await engine.findVCF({
          arr,
          color,
          mode: "single",
          simplify,
          ttExponent: selectedSingleTtExponent(),
          distanceLimited,
          cooperativeStop: true,
          cooperativePause: true,
          pauseToken: session.token,
          maxVCF: 1,
          maxDepth: calculationMaxDepth,
          maxNode: 5000000,
        });
        if (singleSession !== session) return;
        if (distanceLimited && info?.distanceLimited !== true) {
          throw new Error("距離限制設定未生效，請重新整理頁面並確認新版引擎已載入");
        }
        if (info?.manualStopped && !info.searchDiagnostics) {
          throw new Error("已中止，但引擎沒有回傳搜尋統計，請重新整理頁面確認新版引擎已載入");
        }
        renderSingleSearchDiagnostics(info);
        if (info.threads) {
          currentDiagnosticText = ["速找VCF新 · Lazy SMP · " + info.threads + " 執行緒",
            window.vcfFormatPureEngineStats(info), "含啟動與通訊 " + (performance.now()-t0).toFixed(1) + " ms",
            ...info.searchAttempts.map(a=>a.name+" · "+a.nodes.toLocaleString()+" 節點")].join("\n");
          diagnosticText.textContent = currentDiagnosticText;
          diagnosticPanel.hidden = false;
        }
        if (info?.manualStopped) {
          setStatus(`已手動中止，未完整搜尋（${window.vcfFormatPureEngineStats(info)}）`);
        } else if (info && info.winMoves && info.winMoves[0] && info.winMoves[0].length) {
          lastVCFMoves = info.winMoves[0];
          window._showVCF(lastVCFMoves, color);
          const note = simplify ? "，已精簡手順" : "";
          setStatus(`${color===1?"黑子":"白子"} VCF 找到，共 ${lastVCFMoves.length} 手${note}（${window.vcfFormatPureEngineStats(info)}）`);
        } else {
          setStatus(`${color===1?"黑子":"白子"} VCF ${info?.aborted ? "達搜尋限制，尚未找到" : "未找到"}（${window.vcfFormatPureEngineStats(info)}）`);
        }
      } catch (e) {
        if (singleSession !== session) return;
        if (e.name === "AbortError") setStatus("新版搜尋已停止");
        else {
          console.error(e);
          setStatus("搜索失敗：" + (e && e.message || String(e)));
        }
      }
      if (singleSession !== session) return;
      singleSession = null;
      setBusy(false);
      notifyVcfResultChanged();
  }

  window.vcfRegisterSearchHandler?.("single", "workbench-single", runSingleSearch, 50);

  // 多組固定最多回傳 64 組；使用者只設定時間（秒）與節點（百萬）限制。
  // 時間與節點輸入 0 代表不限制。C++ 每 524,288 節點檢查一次時間。
  async function runMultiSearch({ arr, color }) {
  if (!arr.slice(0, 225).some(v => v > 0)) {
    setStatus("請先擺好棋型");
    return;
  }

  const cName = color === 1 ? "黑" : "白";
  const maxRoutes = 64;
  const maxDepth = calculationMaxDepth;
  const maxTimeSeconds = selectedTimeSeconds();
  const maxNodeMillions = selectedNodeMillions();
  const maxNodeCount = maxNodeMillions > 0 ? maxNodeMillions * 1000000 : 0;
  const encodedLimits = packMultiLimits(maxTimeSeconds, maxNodeMillions);
  const limitsText = limitSummary(maxTimeSeconds, maxNodeMillions);
  const modeName = pruningName();
  const t0 = performance.now();
  let progressTimer = 0;

  setBusy(true);
  window._clearVCF();
  window._clearAnalysis();
  resetVcfGroups();
  notifyVcfResultChanged();

  const updateProgress = () => {
    const seconds = ((performance.now() - t0) / 1000).toFixed(1);
    setStatus(`搜索 ${cName} 多組 VCF（${modeName}，先去重後精簡）……已執行 ${seconds} 秒；固定最多 ${maxRoutes} 組；限制 ${limitsText}`);
  };

  const buildLimitNotes = info => {
    const notes = [];
    const nodeCount = Number(info?.nodeCount || 0);
    const reachedNodes = Boolean(info?.aborted) && maxNodeCount > 0 && nodeCount >= maxNodeCount;
    const reachedTime = Boolean(info?.aborted) && !reachedNodes && maxTimeSeconds > 0;
    if ((info?.vcfCount || 0) >= maxRoutes) notes.push(`已達 ${maxRoutes} 組回傳上限，可能仍有其他路線`);
    if (reachedNodes) notes.push(`已達 ${maxNodeMillions} 百萬節點限制，搜尋未完整`);
    else if (reachedTime) notes.push(`已達 ${maxTimeSeconds} 秒限制，搜尋未完整`);
    else if (info?.aborted) notes.push("搜尋已中止，結果未完整");
    return notes;
  };

  try {
    updateProgress();
    progressTimer = window.setInterval(updateProgress, 250);
    const info = await engine.findVCF({
      arr,
      color,
      mode: "multi",
      simplify: true,
      pruning: selectedPruning(),
      maxVCF: maxRoutes,
      maxDepth,
      maxNode: encodedLimits,
    });
    window.clearInterval(progressTimer);
    progressTimer = 0;

    const rawGroups = (info?.winMoves || []).filter(moves => moves && moves.length);
    if (!rawGroups.length) {
      const limitNotes = buildLimitNotes(info);
      const warning = limitNotes.length ? `；${limitNotes.join("；")}` : "";
      setStatus(`${cName} VCF 未找到（${modeName}，${window.vcfFormatPureEngineStats(info)}${warning}）`);
      return;
    }

    setStatus(`後處理：${rawGroups.length} 組路線修剪活四尾步並去重……`);
    const groups = await engine.trimVCFGroups({ arr, groups: rawGroups, color });
    if (!groups) return;
    if (!groups.length) {
      setStatus(`${cName} VCF 後處理後無結果（${modeName}，${window.vcfFormatPureEngineStats(info)}）`);
      return;
    }

    vcfGroups = groups;
    vcfGroupColor = color;
    setVcfGroup(0);

    const uniqueStarts = new Set(groups.map(moves => moves[0])).size;
    const trimNote = rawGroups.length !== groups.length
      ? `，原 ${rawGroups.length} 組→修剪後 ${groups.length} 組`
      : `，共 ${groups.length} 組`;
    const limitNotes = buildLimitNotes(info);
    const warning = limitNotes.length ? `；${limitNotes.join("；")}` : "";
    setStatus(`${cName} VCF（${modeName}）：${uniqueStarts} 個起點，最短 ${groups[0].length} 手${trimNote}（${window.vcfFormatPureEngineStats(info)}${warning}）`);
  } catch (error) {
    console.error(error);
    setStatus(`多組 VCF 搜索失敗：${error?.message || error}`);
  } finally {
    if (progressTimer) window.clearInterval(progressTimer);
    setBusy(false);
    notifyVcfResultChanged();
  }
  }

  window.vcfRegisterSearchHandler?.("multi", "workbench-multi", runMultiSearch, 50);

  async function getShortestAddPoints(options) {
  const service = window.VCFBitboard;
  if (!service?.ensurePool || !service?.syncReady || !service?.syncApi) {
    throw new Error("Bitboard 最短 VCF 引擎尚未就緒");
  }

  const [workers] = await Promise.all([service.ensurePool(), service.syncReady]);
  const base = Array(225).fill(0);
  Array.from(options.arr || []).slice(0, 225).forEach((value, idx) => {
    base[idx] = Number(value) || 0;
  });
  const attacker = Number(options.color) || 1;
  const placeColor = Number(options.placeColor || options.color) || attacker;
  const maxDepth = Math.max(1, Math.min(224, Number(options.maxDepth) || 200));
  const maxNode = Math.max(1, Math.min(0xffffffff, Number(options.maxNode) || 5000000));
  const sourceIndices = Array.isArray(options.indices)
    ? options.indices.filter(idx => Number.isInteger(idx) && idx >= 0 && idx < 225 && base[idx] === 0)
    : Array.from({ length: 225 }, (_, idx) => idx).filter(idx => base[idx] === 0);
  const immediateItems = [];
  const pending = [];
  const checkBlackFoul = placeColor === 1 && service.rules === 2;
  if (checkBlackFoul) service.writeSyncBoard(base);

  for (const idx of sourceIndices) {
    if (checkBlackFoul) {
      if (service.syncApi.foul(service.syncBoardPtr, idx, service.rules)) continue;
    }

    const placed = base.slice();
    placed[idx] = placeColor;
    if (placeColor === attacker) {
      service.writeSyncBoard(placed);
      const level = service.syncApi.levelPoint(
        service.syncBoardPtr,
        idx,
        attacker,
        service.rules,
      ) & 0x0f;
      if (level >= 10) {
        immediateItems.push({ idx, label: "5", type: "five", shortestProven: true });
        continue;
      }
      if (level === 8 || level === 9) {
        immediateItems.push({ idx, label: "4", type: "four", shortestProven: true });
        continue;
      }
    }
    pending.push({ idx, board: placed });
  }

  const chunks = Array.from({ length: workers.length }, () => []);
  pending.forEach((item, index) => chunks[index % chunks.length].push(item));
  const results = await Promise.all(workers.map(async (worker, workerIndex) => {
    const items = [];
    let nodeCount = 0;
    let elapsedMs = 0;
    let aborted = false;
    let unprovenCount = 0;

    for (const candidate of chunks[workerIndex]) {
      const info = await worker.call("findShortestVCF", {
        arr: candidate.board,
        color: attacker,
        rules: service.rules,
        maxDepth,
        maxNode,
      });
      nodeCount += Number(info?.nodeCount || 0);
      elapsedMs += Number(info?.elapsedMs || 0);
      aborted = aborted || Boolean(info?.aborted);
      const route = info?.winMoves?.[0] || [];
      if (!route.length) continue;
      const shortestProven = Boolean(info?.shortestProven);
      if (!shortestProven) unprovenCount++;
      items.push({
        idx: candidate.idx,
        label: route.length,
        type: "vcf",
        shortestProven,
      });
    }

    return { items, nodeCount, elapsedMs, aborted, unprovenCount };
  }));

  const items = immediateItems
    .concat(results.flatMap(result => result.items))
    .sort((a, b) => a.idx - b.idx);
  return {
    items,
    nodeCount: results.reduce((sum, result) => sum + result.nodeCount, 0),
    elapsedMs: Math.max(0, ...results.map(result => Number(result.elapsedMs || 0))),
    aborted: results.some(result => result.aborted),
    unprovenCount: results.reduce((sum, result) => sum + result.unprovenCount, 0),
  };
}

async function runAddSearch(arr, placeColor) {
    const color = getAColor();
    const placeName = placeColor===1 ? "黑" : "白";
    const vcfName = color===1 ? "黑" : "白";
    const shortestMode = addModeSelect.value === "shortest-one";
    const modeName = shortestMode ? "最短" : "最速";
    const maxTimeSeconds = selectedTimeSeconds();
    const maxNodeMillions = selectedNodeMillions();
    const maxNode = shortestMode
      ? packMultiLimits(maxTimeSeconds, maxNodeMillions)
      : maxNodeMillions > 0 ? maxNodeMillions * 1000000 : 0xffffffff;
    const limitText = shortestMode
      ? `每點 ${limitSummary(maxTimeSeconds, maxNodeMillions)}`
      : maxNodeMillions > 0 ? `每點 ${maxNodeMillions} 百萬節點` : "每點不限節點";
    const incompleteReason = shortestMode
      ? "部分落點因限制中止，尚未完成最短證明"
      : maxNodeMillions > 0
        ? `部分落點已達每點 ${maxNodeMillions} 百萬節點限制`
        : "部分落點已達引擎最大節點上限";
    const lightColor = "#7799ee";
    const darkColor = "#001188";
    setBusy(true);
    window._clearAnalysis();
    try {
      const workerCount = window.engineAPI?.workerCount || pool.workerCount || 1;
      setStatus(`補${placeName}逐點試下，找${vcfName} VCF（${modeName}，${workerCount} 核並行，${limitText}）...`);
      const t0 = performance.now();
      const data = shortestMode
        ? await getShortestAddPoints({
            arr,
            color,
            placeColor,
            maxDepth: calculationMaxDepth,
            maxNode,
          })
        : await pool.getLevelPoints({
            arr,
            color,
            placeColor,
            searchMode: "single",
            simplify: false,
            maxDepth: calculationMaxDepth,
            maxNode,
          });
      if (!data) return;
      const { items: result, nodeCount, aborted } = data;
      const hasUnproven = shortestMode && result.some(item => item.type === "vcf" && !item.shortestProven);
      const incompleteNote = aborted || hasUnproven ? `；搜尋未完整：${incompleteReason}` : "";
      if (result.length) {
        const vcfLabels = result.filter(r => r.label !== "4" && r.label !== "5").map(r => Number(r.label));
        const minL = vcfLabels.length ? Math.min(...vcfLabels) : 0;
        const maxL = vcfLabels.length ? Math.max(...vcfLabels) : 0;
        window._showAnalysisLabels(result, item => {
          if (item.label === "5") return "#ff66aa";
          if (item.label === "4") return "#c05000";
          const t = maxL === minL ? 1 : (Number(item.label) - minL) / (maxL - minL);
          return lerpColor(lightColor, darkColor, t);
        }, "#fff");
        if (vcfLabels.length) {
          const targetLength = maxL;
          const ringIdx = result
            .filter(r => r.label !== "4" && r.label !== "5" && Number(r.label) === targetLength)
            .map(r => r.idx);
          window._showAnalysisRing(ringIdx, "#00ccff");
        }
        const n5 = result.filter(r => r.label === "5").length;
        const n4 = result.filter(r => r.label === "4").length;
        const nV = result.length - n5 - n4;
        const s5 = n5 ? `連五 ${n5} 個，` : "";
        const stepNote = shortestMode && vcfLabels.length
          ? aborted || hasUnproven ? `，已找到結果中最短 ${minL} 手` : `，最短 ${minL} 手`
          : "";
        setStatus(`補${placeName}找${vcfName} VCF（${modeName}）：${s5}四 ${n4} 個，VCF ${nV} 個${stepNote}（${window.vcfFormatPureEngineStats(data)}${incompleteNote}）`);
      } else {
        window._clearAnalysis();
        const resultText = aborted ? "目前未找到結果" : "無結果";
        setStatus(`補${placeName}找${vcfName} VCF（${modeName}）：${resultText}（${window.vcfFormatPureEngineStats(data)}${incompleteNote}）`);
      }
    } finally {
      setBusy(false);
    }
}

window.vcfRegisterSearchHandler?.("add", "workbench-add", runAddSearch, 50);

})();
