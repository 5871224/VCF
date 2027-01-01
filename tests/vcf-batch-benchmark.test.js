"use strict";
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const FiveDB = require("../rapfi/5db-format.js");
const source = fs.readFileSync(path.join(__dirname, "../rapfi/vcf-batch-benchmark.js"), "utf8");

const html = fs.readFileSync(path.join(__dirname, "../index.html"), "utf8");
for (const name of ["vcf-batch-run", "vcf-batch-select-all", "vcf-batch-folder"]) {
  assert.ok(html.includes('id="' + name + '"'));
}
for (const name of ["source", "cloud", "all", "none", "target-folder", "nodes", "depth", "tt", "upload", "folder-refresh", "csv"]) {
  assert.ok(!html.includes('id="vcf-batch-' + name + '"'));
  assert.ok(!source.includes('"vcf-batch-' + name + '"'));
}
assert.ok(!source.includes("normalizePuzzles") && !source.includes("uploadSelected"));
assert.ok(source.includes("global.VCFCalculationSettings?.getBenchmarkLimits()"));
assert.ok(html.includes('<label>測速題目 <select'));
assert.ok(html.includes('#vcf-batch-status:empty{display:none}'));
assert.ok(!source.includes("已讀取雲端"));
const dashboard = fs.readFileSync(path.join(__dirname, "../rapfi/rapfi-bitboard-dashboard.js"), "utf8");
const limitsStart = dashboard.indexOf("  const calculationMaxDepth = 200;");
const limitsEnd = dashboard.indexOf("  const unlimitedMulti", limitsStart);
assert.ok(limitsStart >= 0 && limitsEnd > limitsStart);
const win = {};
new Function("window", "selectedSingleTtExponent", dashboard.slice(limitsStart, limitsEnd))(win, () => 512);
assert.deepEqual(win.VCFCalculationSettings.getBenchmarkLimits(), {maxNode:0xffffffff,maxDepth:200,ttExponent:512});
assert.doesNotMatch(html,/vcf-multi-(time-seconds|node-millions)/);
assert.ok(source.includes('new Worker(asset("rapfi/vcf-bitboard-worker.js"))'), "batch uses independent worker");
const workerSource = fs.readFileSync(path.join(__dirname, "../rapfi/vcf-bitboard-worker.js"), "utf8");
assert.match(source,/totalNodeLimit:true,variant,benchmarkCompact:true/, "each request keeps cumulative cap and compact diagnostics");
assert.ok(source.includes('await callWorker("benchmarkFindVCF"'),"UI waits for each individual search");
assert.ok(!source.includes('callWorker("benchmarkBatch"'),"UI does not send batched searches");
assert.ok(workerSource.includes("param.benchmarkCompact !== true"),"normal diagnostics remain enabled");
assert.ok(source.includes('const variants = ["G", "L", "M"]'),"batch includes all three variants");
assert.ok(source.includes('if (data.variant==="舊") return callWorker("findVCF",data)'),
  "single vs SMP comparison must use the production search, not a prefilter benchmark");
// Verify the actual balanced-permutation schedule rather than the obsolete single rotation.
const scheduleStart = source.indexOf("    const orders = chosenVersions.length");
const scheduleEnd = source.indexOf("    const total=", scheduleStart);
const rotateStart = source.indexOf("        const offset=index%orders.length");
const rotateEnd = source.indexOf("        let arr, side, loadError;", rotateStart);
assert.ok(scheduleStart >= 0 && scheduleEnd > scheduleStart && rotateStart >= 0 && rotateEnd > rotateStart);
const schedule = new Function("chosenVersions", "index",
  source.slice(scheduleStart, scheduleEnd) + source.slice(rotateStart, rotateEnd) + "return order;");
for (let i = 0; i < 6; i++) {
  const order = schedule(["G", "L", "M"], i);
  assert.equal(order.length, 18);
  const groups = Array.from({length: 6}, (_, j) => order.slice(j*3,j*3+3).join(""));
  assert.equal(new Set(groups).size, 6, "all six permutations appear exactly once");
  for (const v of ["G","L","M"])
    for (let slot = 0; slot < 3; slot++)
      assert.equal(groups.filter(g => g[slot] === v).length, 2);
}
assert.deepEqual(schedule(["G"], 0), ["G"]);
assert.ok(!source.includes("cloud.saveDocument"), "benchmark never writes to the cloud");
assert.ok(source.includes("descending = !descending"), "repeated table-heading clicks toggle sort order");
assert.ok(source.includes("index + 1"), "folder-selected rows show sequential ordinals");
const benchmarkHtml = fs.readFileSync(path.join(__dirname, "../index.html"), "utf8");
const versionedScripts = ["vcf-bitboard-main.js","vcf-bitboard-engine.js","vcf-batch-benchmark.js"];
const revisions = versionedScripts.map(name => {
  const marker = name + "?v=";
  const index = benchmarkHtml.indexOf(marker);
  assert.ok(index >= 0, name + " must have a resource version");
  return benchmarkHtml.slice(index + marker.length).split('"')[0];
});
assert.ok(revisions.every(v => v && v === revisions[0]), "benchmark UI, bridge and engine share a single revision");
assert.ok(source.includes("initialized?.benchmarkVariants?.includes(v)"), "reject stale Worker/Wasm before running any puzzle");
assert.ok(source.includes("new URL(batchScriptURL || document.baseURI"), "worker assets use the exact batch UI revision");
assert.ok(!benchmarkHtml.includes('id="vcf-batch-filter"'), "batch UI has no unused search field");
assert.ok(!source.includes("vcf-batch-filter"), "batch logic never reads or binds an obsolete search input");
assert.ok(source.includes('$("vcf-batch-folder").disabled = busy;'),
  "cloud folder selector is available before manually choosing the cloud source");
assert.ok(source.includes('global.addEventListener("load"'),
  "cloud folders load once the injected member API is ready");
assert.ok(!source.includes("puzzles: ["), "never bundle source book puzzles");

// The real folder filter and sorter determine both visible sequence and batch queue.
const filterStart = source.indexOf("  const COLS = ");
const filterEnd = source.indexOf("  function syncControls()", filterStart);
assert.ok(filterEnd > filterStart, "folder and sorting functions are in the batch module");
const inputs = {
  "vcf-batch-folder": {value: "1"},
  "vcf-batch-include-subfolders": {checked: true},
};
const filter = new Function("$", "global", source.slice(filterStart, filterEnd) + "\n" +
  "return { setData(data,folders){items=data;cloudFolders=folders;}," +
  "setSort(field,reverse){sortField=field;descending=reverse;}," +
  "currentItems };"
)(id => inputs[id], {FiveDB});
const folderItems = [
  {fileName:"D",title:"根",folderId:0},
  {fileName:"C",title:"子",folderId:1},
  {fileName:"B",title:"孫",folderId:2},
  {fileName:"A",title:"另一",folderId:3},
];
filter.setData(folderItems, [
  {id:1,parent_id:0,name:"題庫"},
  {id:2,parent_id:1,name:"進階"},
  {id:3,parent_id:0,name:"其他"},
]);
assert.deepEqual(filter.currentItems().map(x=>x.fileName), ["C","B"], "folder contains direct and descendant files");
inputs["vcf-batch-include-subfolders"].checked = false;
assert.deepEqual(filter.currentItems().map(x=>x.fileName), ["C"], "child files can be excluded");
inputs["vcf-batch-include-subfolders"].checked = true;
filter.setSort("fileName",false);
assert.deepEqual(filter.currentItems().map(x=>x.fileName), ["B","C"], "file name ascending");
filter.setSort("fileName",true);
assert.deepEqual(filter.currentItems().map(x=>x.fileName), ["C","B"], "file name descending");
inputs["vcf-batch-folder"].value = "0";
assert.equal(filter.currentItems().length, 4, "root includes all descendants when checked");
inputs["vcf-batch-include-subfolders"].checked = false;
assert.deepEqual(filter.currentItems().map(x=>x.fileName), ["D"], "root without descendants");

console.log("Cloud-only batch, shared limits and isolated benchmark passed");

async function verifyLiveFolderSelector() {
  const vm = require("node:vm");
  class Element {
    constructor(id = "") {
      this.id = id;
      this.value = "";
      this.checked = false;
      this.disabled = false;
      this.children = [];
      this.listeners = {};
      this.dataset = {};
      this.attributes = {};
      this.innerHTML = "";
      this.textContent = "";
    }
    addEventListener(type, handler) { (this.listeners[type] ||= []).push(handler); }
    dispatch(type, target = this) {
      for (const handler of this.listeners[type] || []) handler({ target, type });
    }
    click() { this.dispatch("click"); }
    appendChild(child) { this.children.push(child); }
    replaceChildren(...children) { this.children = children; }
    setAttribute(name, value) { this.attributes[name] = String(value); }
    querySelector() { return new Element(); }
    querySelectorAll() { return []; }
  }
  const elements = new Map();
  const getElementById = id => {
    if (!elements.has(id)) elements.set(id, new Element(id));
    return elements.get(id);
  };
  const mockCatalog = {
    folders: [{ id: 1, parent_id: 0, name: "題庫" },
      { id: 2, parent_id: 1, name: "第二層" }],
    records: [{ id: 10, folder_id: 0, title: "根棋譜", file_name: "ROOT" },
      { id: 11, folder_id: 1, title: "第一層棋譜", file_name: "CHILD" },
      { id: 12, folder_id: 2, title: "第二層棋譜", file_name: "GRANDCHILD" }],
  };
  let cloudRequests = 0;
  const loadedIds = [];
  const cloud = {
    load: async id => { loadedIds.push(id); return { imported: true }; },
    authMe: async () => ({ id: 1 }),
    listCatalog: async () => { cloudRequests++; return mockCatalog; },
  };
  const events = new Map();
  const global = {
    addEventListener(type, listener) { (events.get(type) || events.set(type, []).get(type)).push(listener); },
    emit(type, detail) {
      for (const listener of events.get(type) || []) listener({ type, detail });
    },
    FiveDB,
    // Production member API is injected after the batch script.
    VCFCloud5DB: undefined,
  };
  const document = {
    getElementById,
    createElement: () => new Element(),
    documentElement: { dataset: { vcfTab: "benchmark" } },
  };
  const context = { window: global, document, console };
  getElementById("vcf-batch-folder").value = "-1";
  getElementById("vcf-batch-include-subfolders").checked = true;
  vm.runInNewContext(source, context, { filename: "vcf-batch-benchmark.js" });
  const folder = getElementById("vcf-batch-folder");
  assert.equal(folder.disabled, false, "folder is immediately selectable, even before cloud import");
  assert.equal(cloudRequests, 0, "cloud API is not called before its script has loaded");
  global.VCFCloud5DB = cloud;
  global.emit("load");
  const flush = () => new Promise(resolve => setImmediate(resolve));
  await flush();
  assert.equal(cloudRequests, 1, "opening benchmark loads the cloud catalog without pressing read");
  assert.deepEqual(folder.children.map(x => x.value), ["-1", "0", "1", "2"],
    "folder choices include nested cloud folders");
  assert.match(getElementById("vcf-batch-table-body").innerHTML, /GRANDCHILD/,
    "records are displayed after automatic cloud loading");
  assert.equal(getElementById("vcf-batch-status").textContent, "", "successful loading has no status text");
  assert.equal(getElementById("vcf-batch-selected").textContent, "選取 3 / 3");
  folder.value = "1";
  folder.dispatch("change");
  assert.equal(getElementById("vcf-batch-selected").textContent, "選取 2 / 2", "folder changes update selection count immediately");
  const table = () => getElementById("vcf-batch-table-body").innerHTML;
  assert.ok(table().includes("CHILD") && table().includes("GRANDCHILD") && !table().includes("ROOT"),
    "selecting a folder filters cloud records with descendants");
  getElementById("vcf-batch-include-subfolders").checked = false;
  getElementById("vcf-batch-include-subfolders").dispatch("change");
  assert.ok(table().includes("CHILD") && !table().includes("GRANDCHILD"),
    "unchecking descendant folders keeps only directly contained records");
  assert.equal(getElementById("vcf-batch-selected").textContent, "選取 1 / 1", "subfolder toggle updates selection count immediately");
  assert.equal(cloudRequests, 1, "folder filters require no new cloud request");
  const all = getElementById("vcf-batch-select-all");
  assert.equal(all.checked, true);
  all.checked = false;
  all.dispatch("change");
  assert.equal(getElementById("vcf-batch-selected").textContent, "選取 0 / 1");
  assert.equal(all.checked, false);
  getElementById("vcf-batch-include-subfolders").checked = true;
  getElementById("vcf-batch-include-subfolders").dispatch("change");
  assert.equal(all.indeterminate, true, "other folder selection remains");
  all.checked = true;
  all.dispatch("change");
  assert.equal(all.checked, true);
  assert.equal(all.indeterminate, false);
  getElementById("vcf-batch-include-subfolders").checked = false;
  getElementById("vcf-batch-include-subfolders").dispatch("change");
  const body = getElementById("vcf-batch-table-body");
  const row = { dataset: { batchRow: "cloud:11" } };
  let tabClicks = 0;
  getElementById("vcf-tab-calculation").addEventListener("click", () => { tabClicks++; });
  const checkedBefore = getElementById("vcf-batch-selected").textContent;
  body.dispatch("click", { closest: selector => selector === "input[type=checkbox]" ? {} : null });
  await flush();
  assert.deepEqual(loadedIds, [], "checkbox clicks do not load records");
  body.dispatch("click", { closest: selector => selector === "tr[data-batch-row]" ? row : null });
  await flush();
  assert.deepEqual(loadedIds, [], "non-title row clicks do not load records");
  assert.match(table(), /data-batch-load[^>]*>[\s\S]*?<svg/, "load control contains SVG");
  assert.ok(!table().includes("data-batch-load-title"), "title is plain text");
  const button = { closest: selector => selector === "tr[data-batch-row]" ? row : null };
  body.dispatch("click", { closest: selector => selector === "button[data-batch-load]" ? button : null });
  await flush();
  assert.deepEqual(loadedIds, [11], "SVG button loads the record by stable cloud ID");
  assert.equal(tabClicks, 1, "successful load opens calculation tab");
  assert.equal(getElementById("vcf-batch-selected").textContent, checkedBefore, "SVG button leaves batch selection unchanged");
  document.documentElement.dataset.vcfTab = "calculation";
  global.emit("vcf-workbench-tab-changed", { tab: "calculation" });
  document.documentElement.dataset.vcfTab = "benchmark";
  global.emit("vcf-workbench-tab-changed", { tab: "benchmark" });
  await flush();
  assert.equal(cloudRequests, 1, "returning to populated benchmark does not refetch cloud data");
}
verifyLiveFolderSelector().then(() =>
  console.log("VCF batch automatically loads nested cloud folders and no longer has a search field")
).catch(error => { console.error(error); process.exitCode = 1; });

// The current run totals use every valid result, independent of cross-version agreement.
const summaryStart=source.indexOf("  function benchmarkSummary(");
const summaryEnd=source.indexOf("  function render()",summaryStart);
const summarize=new Function(source.slice(summaryStart,summaryEnd)+"return benchmarkSummary;")();
const summaryResults=new Map([
  ["a",{G:{ms:1.24},L:{ms:2.26}}],
  ["b",{G:{ms:3.25},L:{error:true,ms:900}}],
  ["old",{G:{ms:999}}],
]);
assert.equal(summarize({keys:["a","b"],versions:["G","L"],finished:true},summaryResults),
  "G 完成 2/2 題：總耗時 4.5 ms／L 完成 2/2 題（錯誤 1 題）：總耗時 2.3 ms");
assert.equal(summarize({keys:["a","b","c"],versions:["G"],finished:true},summaryResults),
  "G 未完成 2/3 題：總耗時 4.5 ms");
assert.equal(summarize(null,summaryResults),"");
assert.ok(!source.includes("exportCsv") && !source.includes("匯出 CSV"));
