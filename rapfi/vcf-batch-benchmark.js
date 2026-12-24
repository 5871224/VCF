"use strict";
(function initVCFBatchBenchmark(global) {
  const panel = document.getElementById("vcf-tab-panel-benchmark");
  const batchScriptURL = document.currentScript?.src || "";
  if (!panel) return;
  const $ = id => document.getElementById(id);
  const COLS = "ABCDEFGHJKLMNOP";
  let items = [], selected = new Set(), busy = false, stopped = false, worker = null, workerId = 0;
  let pending = new Map();
  const results = new Map();
  let summaryRun = null;
  const variants = ["G", "L", "M"];
  const pair = ["舊","新"];
  const comparing = () => summaryRun?.versions.includes("新");
  const visibleVersions = () => comparing() ? pair : variants;
  const selectedVariants = () => $("vcf-batch-versions").value === "compare" ? pair : $("vcf-batch-versions").value === "all" ? variants : [$("vcf-batch-versions").value];
  const resultFor = (item, version) => results.get(item.key)?.[version];
  const firstResult = item => visibleVersions().map(v => resultFor(item, v)).find(Boolean);
  const comparable = entries => entries.length > 0 && entries.every(r => !r.error &&
    r.status === entries[0].status && r.phase === entries[0].phase &&
    r.nodes === entries[0].nodes && r.route === entries[0].route);
  function combined(item, field) {
    const entries=visibleVersions().map(v=>[v,resultFor(item,v)]).filter(([,r])=>r);
    if (!entries.length) return "";
    const format = value => field === "nodes" ? Number(value).toLocaleString("en-US") : String(value ?? "");
    if (entries.every(([,r])=>r[field]===entries[0][1][field])) return format(entries[0][1][field]);
    return entries.map(([v,r])=>v+"："+format(r[field])).join("／");
  }
  let cloudFolders = [];
  let cloudLoadPromise = null;
  let loadingRow = false;
  let sortField = "order";
  let descending = false;
  const collator = new Intl.Collator("zh-Hant", { numeric: true, sensitivity: "base" });

  const escapeHtml = value => String(value ?? "").replace(/[&<>"']/g, char =>
    ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[char]);
  function setStatus(value) {
    $("vcf-batch-status").textContent = value;
  }
  function descendants(folderId, parentId) {
    if (parentId === 0) return true;
    let current = folderId;
    const seen = new Set();
    while (current > 0 && !seen.has(current)) {
      if (current === parentId) return true;
      seen.add(current);
      const folder = cloudFolders.find(item => Number(item.id) === current);
      if (!folder) break;
      current = Number(folder.parent_id || 0);
    }
    return false;
  }
  function currentItems() {
    const chosen = Number($("vcf-batch-folder").value || -1);
    const withChildren = $("vcf-batch-include-subfolders").checked;
    return items.filter(item => {
      if (chosen >= 0) {
        const folder = Number(item.folderId || 0);
        if (folder !== chosen && !(withChildren && descendants(folder, chosen))) return false;
      }
      return true;
    }).sort((a, b) => {
      const av = sortField === "order" ? items.indexOf(a) : sortField === "folder" ? a.folderId
        : sortField === "status" ? combined(a, "status")
        : sortField === "phase" ? combined(a, "phase")
        : sortField.startsWith("ms") ? (resultFor(a, sortField.slice(2))?.ms ?? -1)
        : sortField === "nodes" ? (firstResult(a)?.nodes ?? -1)
        : a[sortField] ?? "";
      const bv = sortField === "order" ? items.indexOf(b) : sortField === "folder" ? b.folderId
        : sortField === "status" ? combined(b, "status")
        : sortField === "phase" ? combined(b, "phase")
        : sortField.startsWith("ms") ? (resultFor(b, sortField.slice(2))?.ms ?? -1)
        : sortField === "nodes" ? (firstResult(b)?.nodes ?? -1)
        : b[sortField] ?? "";
      const comparison = typeof av === "number" && typeof bv === "number"
        ? av - bv : collator.compare(String(av), String(bv));
      return (descending ? -1 : 1) * comparison;
    });
  }
  function updateFolderSelectors(folders) {
    cloudFolders = Array.isArray(folders) ? folders : [];
    const byParent = new Map();
    for (const folder of cloudFolders) {
      const parent = Number(folder.parent_id || 0);
      if (!byParent.has(parent)) byParent.set(parent, []);
      byParent.get(parent).push(folder);
    }
    const options = [{ id: 0, label: "根目錄" }];
    const walk = (id, depth, ancestors) => {
      const children = (byParent.get(id) || []).slice().sort((a, b) =>
        collator.compare(String(a.name), String(b.name)));
      for (const folder of children) {
        const nextId = Number(folder.id);
        if (ancestors.has(nextId)) continue;
        options.push({ id: nextId, label: "　".repeat(depth) + "📁 " + folder.name });
        walk(nextId, depth + 1, new Set([...ancestors, nextId]));
      }
    };
    walk(0, 1, new Set());
    const el = $("vcf-batch-folder"), previous = el.value;
    el.replaceChildren();
    const entries = [{ id: -1, label: "全部資料夾" }, ...options];
    for (const entry of entries) {
      const option = document.createElement("option");
      option.value = String(entry.id);
      option.textContent = entry.label;
      el.appendChild(option);
    }
    el.value = entries.some(entry => String(entry.id) === previous) ? previous : "-1";
  }
  async function loadFolders() {
    const cloud = global.VCFCloud5DB;
    if (!cloud?.listCatalog) throw new Error("雲端資料夾功能尚未載入，請重新整理頁面");
    await cloud.authMe();
    const catalog = await cloud.listCatalog();
    updateFolderSelectors(catalog.folders);
    return catalog;
  }
  function syncControls() {
    const visible = currentItems();
    const chosen = visible.filter(item => selected.has(item.key));
    $("vcf-batch-run").disabled = busy || chosen.length === 0;
    $("vcf-batch-stop").disabled = !busy;
    $("vcf-batch-versions").disabled = busy;
    $("vcf-batch-folder").disabled = busy;
    $("vcf-batch-include-subfolders").disabled = busy;
    const selectAll = $("vcf-batch-select-all");
    selectAll.checked = visible.length > 0 && chosen.length === visible.length;
    selectAll.indeterminate = chosen.length > 0 && chosen.length < visible.length;
    selectAll.disabled = busy || !visible.length;
    for (const checkbox of $("vcf-batch-table-body").querySelectorAll("input[data-batch-id]"))
      checkbox.disabled = busy;
    $("vcf-batch-selected").textContent = "選取 " + chosen.length + " / " + visible.length;
  }
  function benchmarkSummary(run, resultMap) {
    if (!run) return "";
    const compare = run.versions.includes("新");
    const totals = [];
    const lines = run.versions.map(variant=>{
      const entries=run.keys.map(key=>resultMap.get(key)?.[variant]).filter(Boolean);
      const valid=entries.filter(r=>!r.error && Number.isFinite(r.ms));
      const failures=entries.length-valid.length;
      const total=valid.reduce((sum,r)=>sum+r.ms,0);
      const state=entries.length===run.keys.length?"完成":run.finished?"未完成":"測速中";
      if (compare) {
        const solved = valid.filter(r=>r.status==="找到 VCF").length;
        const nodes = valid.reduce((sum,r)=>sum+r.nodes,0);
        totals.push(total);
        return variant+(variant==="新"?"（"+run.threads+" 執行緒）":"")+" "+state+
          "，解出 "+solved+"/"+run.keys.length+" 題，錯誤 "+failures+" 題，"+
          total.toFixed(1)+" ms，"+nodes.toLocaleString()+" 節點，"+
          Math.round(nodes*1000/Math.max(total,.001)).toLocaleString()+" 節點/秒";
      }
      return variant+" "+state+" "+entries.length+"/"+run.keys.length+" 題"+
        (failures?"（錯誤 "+failures+" 題）":"")+
        "：總耗時 "+total.toFixed(1)+" ms";
    }).join("／");
    if (compare && totals[1]>0 && run.keys.every(key=>pair.every(v=>resultMap.get(key)?.[v]?.status==="找到 VCF")))
      return lines+" · 舊版耗時 ÷ 新版耗時 "+(totals[0]/totals[1]).toFixed(2)+" 倍";
    return lines;
  }
  function render() {
    if (global.VCFSmp) {
      panel.querySelectorAll('th[data-sort^="ms"]').forEach((th,i)=>{
        const v=visibleVersions()[i];
        th.hidden=!v;
        th.dataset.sort="ms"+(v||"M");
        th.textContent=(v||"M")+" (ms)";
      });
    }
    const visible = currentItems();
    $("vcf-batch-table-body").innerHTML = visible.map((item, index) => {
      const entries=visibleVersions().map(v=>resultFor(item,v)).filter(Boolean);
      const ranked=(comparing()?entries.every(r=>r.status==="找到 VCF"):comparable(entries))?entries.map(r=>r.ms).sort((a,b)=>a-b):[];
      const timeCells=visibleVersions().map(v=>{
        const r=resultFor(item,v);
        const rank=r&&!r.error&&ranked.length>1?ranked.indexOf(r.ms)+1:0;
        const title=r? [r.status,r.phase,"測速次數："+(r.sampleCount||1),"節點："+r.nodes,"手順："+r.route].join("；"):"";
        return '<td data-rank="'+rank+'" title="'+escapeHtml(title)+'">'+escapeHtml(r&&!r.error?r.ms.toFixed(1):r?"錯誤":"")+"</td>";
      }).join("");
      return "<tr data-batch-row='" + escapeHtml(item.key) + "'><td><input type='checkbox' data-batch-id='" + escapeHtml(item.key) +
        "' " + (selected.has(item.key) ? "checked" : "") + "></td><td>" + (index + 1) +
        "</td><td>" + escapeHtml(item.fileName) + "</td><td><button type='button' class='vcf-batch-load-button' data-batch-load aria-label='載入棋譜' title='載入棋譜'><svg viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round' aria-hidden='true'><path d='M3 7h18v14H3zM7 7V3h10v4M12 10v7m-3-3 3 3 3-3'/></svg></button>" + escapeHtml(item.title) +
        "</td><td>" + escapeHtml(combined(item,"status")) +
        (entries.filter(r=>!r.error).length>1&&(comparing()?entries[0].status!==entries[1].status:!comparable(entries.filter(r=>!r.error)))?"（結果差異）":"") + "</td><td>" +
        escapeHtml(combined(item,"phase")) + "</td>" + timeCells + "<td>" +
        escapeHtml(combined(item,"nodes")) + "</td></tr>";
    }).join("");
    $("vcf-batch-summary").textContent=benchmarkSummary(summaryRun, results);
    for (const head of panel.querySelectorAll("th[data-sort]")) {
      const active = head.dataset.sort === sortField;
      head.setAttribute("aria-sort", active ? (descending ? "descending" : "ascending") : "none");
      head.title = active ? (descending ? "降冪，點擊切換升冪" : "升冪，點擊切換降冪") : "點擊排序";
    }
    syncControls();
  }
  function setItems(next) {
    if (busy) return;
    items = next;
    selected = new Set(items.map(item => item.key));
    results.clear();
    summaryRun = null;
    render();
    setStatus("");
    $("vcf-batch-progress").value = 0;
    $("vcf-batch-progress").max = Math.max(items.length, 1);
  }
  async function loadCloud() {
    const catalog = await loadFolders();
    const next = catalog.records.map(record => ({
      key: "cloud:" + record.id, cloudId: Number(record.id),
      title: String(record.title || ""), fileName: String(record.file_name || "棋譜-" + record.id),
      folderId: Number(record.folder_id || 0),
    }));
    setItems(next);
  }
  function loadCloudOnce() {
    if (!cloudLoadPromise) {
      cloudLoadPromise = loadCloud().finally(() => { cloudLoadPromise = null; });
    }
    return cloudLoadPromise;
  }
  function openBenchmarkTab() {
    // The cloud API is injected after this module on the production site.
    // On initial page load, defer until it has been installed.
    if (!busy && !items.length && global.VCFCloud5DB?.listCatalog) action(loadCloudOnce);
  }
  async function getDocument(item) {
    const cloud = global.VCFCloud5DB;
    if (!cloud?.fetchRecord) throw new Error("雲端讀取功能未就緒");
    const record = await cloud.fetchRecord(item.cloudId);
    const doc = global.FiveDB.decode(record.bytes);
    if (doc.width !== 15 || doc.height !== 15) throw new Error("批次 VCF 僅支援 15×15 棋盤");
    return doc;
  }

  async function loadRow(item) {
    if (loadingRow) return;
    loadingRow = true;
    try {
      if (!global.VCFCloud5DB?.load) throw new Error("雲端讀取功能未就緒");
      await global.VCFCloud5DB.load(item.cloudId);
      $("vcf-tab-calculation").click();
    } finally {
      loadingRow = false;
    }
  }

  function closeWorker() {
    global.VCFSmp?.batch.close();
    if (worker) worker.terminate();
    worker = null;
    for (const reject of pending.values()) reject(new Error("已停止測速"));
    pending.clear();
  }
  function callWorker(type, data) {
    if (!worker) return Promise.reject(new Error("Worker 未啟動"));
    return new Promise((resolve, reject) => {
      const id = ++workerId;
      pending.set(id, reject);
      const handler = event => {
        if (event.data?.id !== id) return;
        worker?.removeEventListener("message", handler);
        pending.delete(id);
        event.data.ok ? resolve(event.data.result) : reject(new Error(event.data.error || "Worker 搜尋失敗"));
      };
      worker.addEventListener("message", handler);
      worker.postMessage({ id, type, data });
    });
  }
  async function openWorker() {
    // Use the revision of this exact UI script, not a separately cached bridge.
    const rev = new URL(batchScriptURL || document.baseURI, document.baseURI).searchParams.get("v");
    const bridge = document.querySelector('script[src*="vcf-bitboard-main.js"]')?.src;
    if (!rev || !bridge || new URL(bridge, document.baseURI).searchParams.get("v") !== rev)
      throw new Error("測速資源版本不一致，請重新整理網頁");
    const asset = path => {
      const url = new URL(path, document.baseURI);
      if (rev) url.searchParams.set("v", rev);
      return url.href;
    };
    worker = new Worker(asset("rapfi/vcf-bitboard-worker.js"));
    worker.onerror = event => {
      for (const reject of pending.values()) reject(new Error(event.message || "Worker 失敗"));
      pending.clear();
      closeWorker();
    };
    const initialized = await callWorker("init", { moduleURL: asset("rapfi/engine/vcf-bitboard-engine.js"), runSmokeCheck: false });
    if (!initialized?.benchmarkCompact || !variants.every(v => initialized?.benchmarkVariants?.includes(v)))
      throw new Error("測速引擎版本不相容，請重新整理網頁");
  }
  async function searchVariant(data) {
    if (data.variant==="新") return global.VCFSmp.batch.search({...data,threads:summaryRun.threads});
    if (data.variant==="舊") data.variant="L";
    return await callWorker("benchmarkFindVCF",data);
  }
  async function runSelected() {
    const queue = currentItems().filter(item => selected.has(item.key));
    if (!queue.length) throw new Error("請先選擇題目");
    const sharedLimits = global.VCFCalculationSettings?.getBenchmarkLimits();
    if (!sharedLimits) throw new Error("VCF 計算設定尚未載入，請重新整理頁面");
    const settings = {
      rules: Number($("vcf-batch-rules").value),
      ...sharedLimits,
      distanceLimited: $("vcf-batch-distance").checked,
    };
    if (![0, 1, 2].includes(settings.rules) || !Number.isSafeInteger(settings.maxNode)
        || settings.maxNode < 1 || settings.maxNode > 0xffffffff
        || !Number.isInteger(settings.maxDepth) || settings.maxDepth < 1 || settings.maxDepth > 224
        || !Number.isInteger(settings.ttExponent) || settings.ttExponent < 18 || settings.ttExponent > 22)
      throw new Error("搜尋參數超出允許範圍");
    const chosenVersions=selectedVariants();
    const threads = chosenVersions.includes("新") ? global.VCFSmp.count() : 1;
    if (sortField.startsWith("ms") && comparing() !== chosenVersions.includes("新")) sortField="order";
    for (const item of queue) results.delete(item.key);
    summaryRun = {keys:queue.map(item=>item.key),versions:[...chosenVersions],threads,finished:false};
    busy = true; stopped = false; render();
    let done = 0, found = 0;
    // Every permutation balances both position and immediate predecessor.
    const orders = chosenVersions.length === 3
      ? ["GLM", "GML", "LGM", "LMG", "MGL", "MLG"].map(s=>s.split(""))
      : [chosenVersions];
    const total=queue.length*chosenVersions.length*orders.length;
    let warmed = false;
    $("vcf-batch-progress").max = total;
    $("vcf-batch-progress").value = 0;
    try {
      await openWorker();
      await callWorker("setGameRules", { rules: settings.rules });
      for (const [index,item] of queue.entries()) {
        if (stopped) break;
        const offset=index%orders.length;
        const order=orders.slice(offset).concat(orders.slice(0,offset)).flat();
        if (chosenVersions.length===2 && index%2) order.reverse();
        let arr, side, loadError;
        try {
          const doc=await getDocument(item);
          arr=Array.from(global.FiveDB.preview(doc).board,Number);
          side=doc.nextSide;
          if (doc.currentPath.length) {
            let node=doc.root;
            for (const childIndex of doc.currentPath) node=node.children[childIndex];
            side=3-node.stone;
          }
        } catch(error) { loadError=error; }
        if (stopped) break;
        if (!warmed && !loadError) {
          for (const variant of chosenVersions) {
            if (stopped) break;
            setStatus("測速暖機："+variant+"（不計成績）");
            await searchVariant({
              arr,color:side,...settings,mode:"single",maxVCF:1,
              maxNode:Math.min(settings.maxNode,1000000),
              totalNodeLimit:true,variant,benchmarkCompact:true,
            });
          }
          warmed=true;
        }
        const samples=[];
        for (const variant of order) {
          if (stopped) break;
          setStatus("正在搜尋 "+(done+1)+"/"+total+"："+item.title+"（"+variant+"）");
          const started=performance.now();
          let result;
          try {
            if (loadError) throw loadError;
            const info=await searchVariant({
              arr,color:side,...settings,mode:"single",maxVCF:1,
              totalNodeLimit:true,variant,benchmarkCompact:true,
            });
            const wallMs=performance.now()-started;
            const attempts=info.searchAttempts||[];
            const last=attempts.find(x=>x.found)||attempts.at(-1);
            const hit=info.vcfCount>0;
            result={variant,status:hit?"找到 VCF":info.aborted?"達節點上限":"指定範圍內未找到",
              phase:last?.name||"完整 DFS",ms:comparing()?wallMs:Number(info.elapsedMs||0),wallMs,
              nodes:Number(info.nodeCount||0),maxPly:Number(info.maxPly||0),
              route:hit?(info.winMoves?.[0]||[]).map(k=>COLS[k%15]+(15-Math.floor(k/15))).join(" "):""};
          } catch(error) {
            if (stopped) break;
            result={variant,status:"錯誤："+(error.message||error),phase:"",ms:0,
              wallMs:performance.now()-started,nodes:0,maxPly:0,route:"",error:true};
          }
          samples.push(result);
          done++;
          if (result.status==="找到 VCF") found++;
          $("vcf-batch-progress").value=done;
          setStatus("完成 "+done+"/"+total+" 次搜尋；找到 "+found+" 次 VCF。");
        }
        if (stopped) break;
        const averaged={};
        for (const variant of chosenVersions) {
          const runs=samples.filter(r=>r.variant===variant);
          if (runs.length!==orders.length) throw new Error("測速回傳次數不一致");
          const failed=runs.find(r=>r.error);
          const result=failed || (!comparable(runs)
            ? {...runs[0],error:true,status:"錯誤：重複搜尋結果不一致"}
            : {...runs[0],ms:runs.reduce((s,r)=>s+r.ms,0)/runs.length,
              wallMs:runs.reduce((s,r)=>s+r.wallMs,0)/runs.length,sampleCount:runs.length});
          averaged[variant]={...result,config:{...settings}};
        }
        results.set(item.key,averaged);
        render();
      }
    } catch (error) {
      if (!stopped) throw error;
    } finally {
      closeWorker();
      summaryRun.finished = true;
      $("vcf-batch-summary").textContent=benchmarkSummary(summaryRun, results);
      busy = false; syncControls();
      setStatus("測速" + (stopped ? "已停止" : "完成") + "；本次 " + done +
        " 次搜尋，找到 " + found + " 次 VCF。可更換參數重新測試。");
    }
  }
  function action(task) {
    task().catch(error => setStatus(error.message || String(error))).finally(syncControls);
  }
  $("vcf-batch-folder").addEventListener("change", render);
  $("vcf-batch-include-subfolders").addEventListener("change", render);
  panel.querySelector(".vcf-batch-table thead").addEventListener("click", event => {
    const header = event.target.closest("th[data-sort]");
    if (!header) return;
    const field = header.dataset.sort;
    if (field === sortField) descending = !descending;
    else { sortField = field; descending = false; }
    render();
  });
  $("vcf-batch-table-body").addEventListener("click", event => {
    const button = event.target.closest("button[data-batch-load]");
    if (!button) return;
    const row = button.closest("tr[data-batch-row]");
    if (!row) return;
    const item = currentItems().find(entry => entry.key === row.dataset.batchRow);
    if (item) action(() => loadRow(item));
  });
  $("vcf-batch-table-body").addEventListener("change", event => {
    const key = event.target.dataset.batchId;
    if (!key || busy) return;
    event.target.checked ? selected.add(key) : selected.delete(key);
    syncControls();
  });
  $("vcf-batch-select-all").addEventListener("change", event => {
    if (busy) return;
    for (const item of currentItems()) {
      if (event.target.checked) selected.add(item.key);
      else selected.delete(item.key);
    }
    render();
  });
  $("vcf-batch-run").addEventListener("click", () => action(runSelected));
  $("vcf-batch-stop").addEventListener("click", () => { stopped = true; closeWorker(); setStatus("正在停止……"); });
  global.addEventListener("vcf-workbench-tab-changed", event => {
    if (event.detail?.tab === "benchmark") openBenchmarkTab();
  });
  syncControls();
  if (document.documentElement.dataset.vcfTab === "benchmark") openBenchmarkTab();
  global.addEventListener("load", () => {
    if (document.documentElement.dataset.vcfTab === "benchmark") openBenchmarkTab();
  }, { once: true });
})(window);
