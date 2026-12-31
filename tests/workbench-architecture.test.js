"use strict";
const assert=require("node:assert/strict"),fs=require("node:fs"),path=require("node:path");
const read=n=>fs.readFileSync(path.join(__dirname,"..",n),"utf8").replace(/\r\n/g,"\n");
const files={
 html:read("index.html"),header:read("rapfi/rapfi-workbench-header.js"),
 recordTools:read("rapfi/vcf-record-tools.js"),
 layout:read("makevcf-layout.js"),codec:read("rapfi/5db-format.js"),
 googleReturn:read("api/google-login.php"), cloud:read("rapfi/vcf-5db-cloud.js"),marks:read("rapfi/vcf-static-annotations.js"),
 server:read("api/5db.php"),builder:read("tools/prepare-pages-site.py"),
 srvbuild:read("tools/prepare-server-site.py"),deploy:read(".github/workflows/deploy-bd1.yml"),
 dashboard:read("rapfi/rapfi-bitboard-dashboard.js"),
 bitboardMain:read("rapfi/vcf-bitboard-main.js"),
 bitboardWorker:read("rapfi/vcf-bitboard-worker.js"),
 pairSource:read("rapfi/vcf-bitboard-search-fast-part2.inc"),
 distanceSource:read("rapfi/vcf-bitboard-search-distance-v1.inc"),
};
function has(which, tokens) { for(const t of tokens) assert.ok(files[which].includes(t),which+": missing "+t); }
function lacks(which,tokens) {for(const t of tokens) assert.ok(!files[which].includes(t),which+": obsolete "+t);}
// The recognition module must work even when OpenCV arrives after page initialization.
const image = read("makevcf-generator-image-import-fix.js");
const win = {};
require("node:vm").runInNewContext(image, { window: win, document: { getElementById: () => null } });
const cv = { Mat: class { delete() {} }, HoughLinesP(_, lines) { lines.data32S = [1,2,3,4]; } };
const original = cv.HoughLinesP;
let calls = 0;
win.vcfRegisterHoughLineProvider("probe", values => { calls++; return values; }, -1);
for (let i = 0; i < 2; i++) {
  const values = win.vcfDetectGridLines(cv, { cols: 480, rows: 480 }, {}, 1, Math.PI/180, 35, 80, 18);
  assert.deepEqual(Array.from(values).slice(0, 4), [1,2,3,4]);
}
assert.equal(calls, 2);
assert.equal(cv.HoughLinesP, original);
assert.doesNotMatch(image + read("makevcf-optimized-search-v2.js"), /CanvasRenderingContext2D|stopImmediatePropagation/);
lacks("html", ['id="btn-black"', 'id="btn-white"', 'cv.HoughLinesP(']);
has("html", ["window.vcfDetectGridLines(", "window.vcfReadWarpedImage(", "VCFImageMoveOrder.applyImport("]);
const buttons = new Map(), searches = [];
require("node:vm").runInNewContext(read("makevcf-optimized-search-v2.js"), {
  document: { getElementById: id => ({ addEventListener(type, fn) {
    assert.equal(type, "click");
    assert.ok(!buttons.has(id));
    buttons.set(id, fn);
  } }) },
  window: { _getArr: () => [1], vcfRunSearch: (kind, arr, color) => searches.push([kind, color ?? arr.color]) },
  getAColor: () => 2,
});
for (const id of ["btn-fast-vcf", "btn-add-black", "btn-add-white", "btn-multi-vcf"]) buttons.get(id)();
assert.deepEqual(searches, [["single", 2], ["add", 1], ["add", 2], ["multi", 2]]);
assert.ok(!files.html.includes("vcf-record-navigation-heading") && !files.html.includes("使用棋盤下方的橘色橫條瀏覽 VCF 解答。"), "navigation toolbar has no redundant heading or explanation");
const navigationToolbar = files.html.match(/<div id="vcf-record-navigation-actions"[^>]*>([\s\S]*?)<\/div>/)?.[1] || "";
const settingsPanelStart = files.html.indexOf('<div id="vcf-record-settings-panel"');
const markerPanelStart = files.html.indexOf('<div id="vcf-static-marker-tools"');
assert.ok(settingsPanelStart > 0 && markerPanelStart > settingsPanelStart, "settings panel directly follows navigation toolbar");
const recordSettingsPanel = files.html.slice(settingsPanelStart, markerPanelStart);
assert.ok(/id="vcf-record-settings-panel"[^>]* hidden>/.test(recordSettingsPanel), "gear options are hidden by default");
for (const id of ["btn-record-title-toggle","btn-record-comment-toggle","btn-record-flip","btn-record-rotate","btn-record-forbidden","btn-record-number-reduce","btn-record-number-hide-first"]) {
  assert.ok(!navigationToolbar.includes('id="' + id + '"'), id + " must not appear in the main toolbar");
  for (const id of ["btn-vcf-step-prev","btn-vcf-step-next","btn-vcf-branch-prev","btn-vcf-branch-next","btn-record-copy"]) {
  for (const file of ["html", "layout", "recordTools"]) assert.ok(!files[file].includes(id), id + " removed from " + file);
}
has("html", ['record.navigateStep(direction)', '#vcf-record-navigation-actions > :not(#btn-record-photo)']);
has("recordTools", ['navigateStep?.(1)', 'navigateStep?.(-1)', 'board.cloneNode(true)', 'photoButton.addEventListener("click", screenshot)']);
assert.ok(recordSettingsPanel.includes('id="' + id + '"'), id + " must be inside the gear settings");
  assert.equal(files.html.split('id="' + id + '"').length, 2, id + " has a single markup source");
}
for (const id of ["btn-record-settings","btn-record-numbers","btn-record-edit","btn-record-marker","btn-record-photo","btn-record-delete-branch"]) {
  assert.ok(navigationToolbar.includes('id="' + id + '"'), id + " remains accessible in the main toolbar");
}
assert.ok(recordSettingsPanel.includes('id="vcf-record-number-reduce-value"') && recordSettingsPanel.includes('id="vcf-record-number-hide-value"'));
has("recordTools", ["function setRecordSettingsOpen(open)", 'settingsButton.setAttribute("aria-expanded", String(open))']);
const quickActionsStart = files.html.indexOf('<section id="bitboard-architecture-panel"');
assert.ok(quickActionsStart > files.html.indexOf('<header class="vcf-app-header">')
  && quickActionsStart < files.html.indexOf('<div id="vcf-workspace-mode-slot"'),
  "quick actions must be at the top, below the header and before workspace mode");
assert.equal(files.html.match(/id="bitboard-architecture-panel"/g).length, 1);
has("html",["rapfi/5db-format.js","rapfi/rapfi-workbench-header.js","makevcf-layout.js",
  "rapfi/vcf-static-annotations.js",'accept=".5db,.db,.lib,application/octet-stream"']);
assert.ok(files.html.indexOf("rapfi/5db-format.js")<files.html.indexOf("rapfi/rapfi-workbench-header.js"));
has("html", ["vcf-tab-panel-benchmark", "vcf-batch-select-all", "vcf-batch-run", "rapfi/vcf-batch-benchmark.js"]);
has("cloud", ["async function saveDocument(doc, fileName = \"\", folderId = 0)", "saveDocument, fetchRecord, list"]);
has("builder", ["vcf-batch-benchmark.js"]);
has("server", ["function folderId5(", "function folderName5(", "folder_create", "folder_move", "folder_delete", "record_rename", "record_move", "folder_id"]);
lacks("server", ["FIVE_DB_MAX_RECORDS", "count($records) >=", "1000 份棋譜"]);
has("cloud", ["async function listCatalog()", "createFolder, renameFolder, renameRecord, moveFolder, deleteFolder, moveRecord", "renderFolderTree(dialog)", "renderFolderContents(dialog)", "selectedRecordIds", "vcf-cloud-detail-header"]);
has("html", ['id="vcf-batch-folder"', 'data-sort="fileName"', 'data-sort="title"', '>序號</th>']);
has("builder", ["vcf-batch-benchmark.js"]);
lacks("html",['value="vcfdb"','value="yxdb"',"vcf-cloud-annotation-codec.js"]);
has("html",['id="bb-export-file"','id="bb-export-dialog"','method="dialog"','value="5db"','value="db"','value="lib"',"rapfi/vcf-legacy-record-formats.js"]);
has("builder",["vcf-legacy-record-formats.js"]);
has("codec",["function validate(doc)","function encode(doc)","function decode(value)",
  "function checksum(bytes)","currentPath","nextSide","node.stone","node.marks",
  "function checkMark(mark, width, height)","MAX_NODES","MAX_MARKS", "function preview(doc)",
  'doc.phase === "setup"', "modeCode <= 2"]);
// Check for actual legacy implementation calls, not words in comments.
lacks("codec",["constructDBKey(", "canonicalPosition(", "YXDBStorage(", "parseYXDB("]);
has("header",["let fiveDBDoc = null","let fiveDBPath = []","const replay5DBPath = path =>",
  "const import5DBMarks = () =>","const capture5DBMarks = () =>","fiveDBNode(fiveDBPath)",
  "global.FiveDB.encode(doc)","async import5DBDocument(source, { preserveMarks = false } = {})",
  "export5DBDocument()","initialize5DB(","fiveDBDoc.currentPath",
  "setGeneratedPuzzleAnswer(moves, attacker)", 'doc.phase = PUZZLE_SETUP',
  'source.phase !== PUZZLE_SETUP',
  "fiveDBNode(fiveDBPath)?.children","fiveDBDoc = JSON.parse(JSON.stringify(source))",
  'global.FiveDB.encode(doc)','"record-transform"','"5db-import"',
  'downloadBytes(bytes, format + "-" + timestampName() + "." + format)',"global.VCFLegacyRecordFormats.encode(documentData, format, rule)"]);
has("layout",['async function loadRecordBytes(rawBytes, fileName = "棋譜.5db")',
  "window.FiveDB.decode(rawBytes)",'import5DBDocument?.(doc, { preserveMarks: true })',
  'return loadRecordBytes(bytes, file.name || "棋譜.5db");',"只接受 5DB、DB、LIB 棋譜","window.VCFLegacyRecordFormats.decode(rawBytes, format)"]);
lacks("layout",["window.VCFWorkbenchRecord?.importYXDB?.(",
  "window.VCFWorkbenchRecord?.importRoutes?.(", "function parseYXDB(", "function parseRenLib(", "function decompressLZ4Frame("]);
lacks("header",["importYXDB(", "importRoutes(", "exportYXDB()", "createRenLib(", "createYXDB(", "serializePuzzle(", "restoreYXDB(", "snapshotYXDB(", "vcf-puzzle-v1"]);
lacks("marks",["encode, decode"]);
lacks("header",["global.VCFRapfiFormats", "wrapLZ4Frame("]);
has("cloud",["global.VCFCloud5DB = api","FIVE_DB_API_URL","cloudFetch(", "controller.abort()", "雲端棋譜讀取失敗：", "重新讀取", "global.FiveDB.encode(doc)",
 "global.FiveDB?.decode?.(bytes)", "makeBoardThumbnail(snapshot)", "IntersectionObserver", "previewCache",
  "X-5DB-Preview", "record.import5DBDocument(global.FiveDB.decode(result.bytes), { preserveMarks: true })",
 'file_name: name', "record.export5DBDocument()", '檔案名稱（不影響棋譜標題）',
 "auth_me","/Sched/api/index.php","credentials: \"same-origin\"",
 "sched-email-auth-heading","auth_email_login","auth_email_register","auth_email_forgot",
 "global.google.accounts.id.renderButton", 'ux_mode: "redirect"', "postLoginAction("]);
has("googleReturn", ["auth_google", "hash_equals(", "page.origin === location.origin", "sessionStorage.removeItem(key)"]);
has("cloud", ["#vcf-shared-login-dialog{position:fixed;top:50%;left:50%;transform:translate(-50%,-50%);margin:0;"]);
lacks("cloud",["VCFCloudYXDB","createLZ4Frame","vcf_google_auth_token_v1",
 "admin_user_delete","admin_user_role","admin_user_status","bb-cloud-admin",
 "/Sched/rank-auth.html", "<iframe", "loginPollTimer"]);
has("server",["hash_equals($actual, $expected)", "FIVE_DB_MAX_FILE","verify5(","fnv1a32","FIVE_DB_MAX_ACCOUNT", "HTTP_X_5DB_PREVIEW", "file_name' => $fileName",
  "sched_site_auth","AuthTokenService.php","authCurrentUser(","flock(","storage5(","DOCUMENT_ROOT", "publicRoot", "privateBase","renjuorg_5DB.VCF_5DB_RECORDS","migrateLegacy5(","FOR UPDATE","SHA2(payload,256)",
  "realpath(","FILTER_VALIDATE_EMAIL","LOCK_SH","action === 'save'","action === 'get'"]);
has("builder",['"5db-format.js"']);
has("header",["const boardForPath = (path = fiveDBPath) =>", "const routeForPath = path =>",
  "fiveDBDoc.board[move] = normalized", 'positionBackend: recordActive ? "5db"',
  'global.dispatchEvent(new CustomEvent("vcf-workbench-ready"))']);
lacks("header",["VCFRapfiDB", "rapfiDbActive", "service.replayMove", "service.board()"]);
lacks("html",["VCFRapfiDB", "vcf-rapfi-db.js", "__vcfRapfiDbScheduled"]);
lacks("builder",["vcf-rapfi-db"]);
lacks("deploy",["vcf-rapfi-db", "Rapfi DB bridge"]);
has("recordTools",['board.addEventListener("pointerdown"',
  'board.addEventListener("contextmenu"', '!global.PointerEvent || event.pointerType === "touch"',
  'placeByMouse(point.index, 0)',
  'placeByMouse(point.index, 2)', 'placeByMouse(point.index, 1)']);
lacks("recordTools", ["passCorner", "appendPass", "左下角可 PASS"]);
lacks("header", ["appendPass"]);
has("srvbuild",['ROOT / "api" / "5db.php"','VCF_5DB_API_URL="/BD1/api/5db.php"']);
has("deploy",["php -l api/5db.php","test -s _site/api/5db.php","npm run test:architecture"]);
has("srvbuild",["window.VCF_CLOUD_API_URL=", "vcf-5db-cloud.js"]);
has("deploy",["--api-url /Sched/api/index.php"]);
has("deploy",["https://www.renju.org.tw/BD1/"]);
lacks("server",["https://www.renju.org.tw/BD/api/yxdb.php", "Authorization: Bearer"]);
lacks("deploy",["https://587.renju.org.tw/"]);
assert.ok(files.html.indexOf("棋盤操作") < files.html.indexOf('<h3 class="vcf-section-title">分析'), "board controls must appear first");
assert.ok(files.html.indexOf('id="vcf-calculation-navigation"') > files.html.indexOf('id="btn-multi-vcf"'), "playback must follow multi VCF");
assert.ok(files.html.indexOf('id="vcf-calculation-navigation"') < files.html.indexOf('id="btn-block-vcf"'), "playback belongs inside multi VCF");

has("html", ['id="vcf-calculation-navigation" class="vcf-calculation-navigation" hidden', "makevcf-layout.js?v=20261231-controls"]);
lacks("html", ['id="vcf-calculation-badge"', 'id="vcf-calculation-navigation-state"', 'class="vcf-calculation-navigation-heading"', 'btn-import-camera-live', 'live-camera', 'LiveCamera', '手機拍照1']);
has("html", ['id="btn-import-camera">手機拍照', 'btnImportCamera.addEventListener("click", () => openCameraPreview());', 'function captureCameraPreview()']);
lacks("layout", ['getElementById("vcf-calculation-badge")', 'getElementById("vcf-calculation-navigation-state")']);
// Execute the actual playback visibility and option synchronization function.
const playbackStart = files.layout.indexOf("  function syncCalculationNavigation() {");
const playbackEnd = files.layout.indexOf("  function renderCalculationDisplay(", playbackStart);
assert.ok(playbackStart >= 0 && playbackEnd > playbackStart);
const playback = {groups: [], groupIndex: 0, ply: 0};
const panel = {hidden: true, classList: {toggle() {}}};
const groupSelect = {options: [], replaceChildren() { this.options = []; }, appendChild(option) { this.options.push(option); }};
const syncPlayback = new Function("calculationDisplay", "currentCalculationRoute", "calculationNavigation", "calcGroupSelect", "calcPrevGroupButton", "calcNextGroupButton", "calcPrevStepButton", "calcNextStepButton", "document", files.layout.slice(playbackStart, playbackEnd) + "\nreturn syncCalculationNavigation;")(
  playback, () => playback.groups[playback.groupIndex] || [], panel, groupSelect, {}, {}, {}, {}, {createElement() { return {}; }});
syncPlayback();
assert.equal(panel.hidden, true);
playback.groups = [[1, 2, 3], [4]];
syncPlayback();
assert.equal(panel.hidden, false);
assert.deepEqual(groupSelect.options.map(o => o.textContent), ["共 2 組｜第 1 組（3 手）", "共 2 組｜第 2 組（1 手）"]);
playback.groups = [[1], [2, 3]];
syncPlayback();
assert.equal(groupSelect.options[0].textContent, "共 2 組｜第 1 組（1 手）");
playback.groups = [];
syncPlayback();
assert.equal(panel.hidden, true);

lacks("html", ['id="btn-rapfi-vcf-benchmark"', "vcf-rapfi-vcf-benchmark.js", "Rapfi VCF 計算"]);
lacks("builder", ["vcf-rapfi-vcf-worker.js", "vcf-rapfi-vcf-benchmark.js", "rapfi-vcf-standalone"]);
lacks("deploy", ["rapfi-vcf-cache", "Build standalone Rapfi VCF benchmark", "RapfiVCFStandaloneModule", "_rapfiStandaloneVCF", "test -s _site/rapfi/vcf-rapfi-vcf"]);
has("deploy", ["ftp.delete(rel)", "check_absent rapfi/vcf-rapfi-vcf-benchmark.js", "check_absent rapfi/engine/rapfi-vcf-standalone.wasm"]);
for (const name of ["rapfi/vcf-rapfi-vcf-benchmark.js", "rapfi/vcf-rapfi-vcf-worker.js", "rapfi/vcf-rapfi-vcf-standalone.cpp", ".github/workflows/rapfi-vcf-benchmark-ci.yml"]) {
  assert.ok(!fs.existsSync(path.join(__dirname, "..", name)), "obsolete standalone Rapfi VCF file: " + name);
}
assert.ok(files.layout.includes('board.addEventListener("wheel"'), "VCF playback must support board wheel");
assert.ok(files.layout.includes("window.VCFOverlayPlayback.step(delta)"), "single VCF must use native SVG playback");
assert.ok(files.html.includes("window.VCFOverlayPlayback = {"), "SVG renderer must own current route and step position");
assert.ok(files.html.includes("rapfi/rapfi-workbench-header.js?v=20261218-export-dialog")
  && files.html.includes("rapfi/vcf-record-tools.js?v=20261227-grouped-hand"),
  "editor updates must invalidate cached scripts");
has("html", ["function clearVCFAnalysisState()", 'if (event.detail?.source === "5db-import") {', 'lastParam = null;\n    clearVCFAnalysisState();']);
has("header", ['node.text.startsWith("@BTXT@")', 'node.text = separator < 0 ? "" : node.text.slice(separator + 1);']);
// Navigation can be hidden without hiding its restore control.
has("html", ['id="vcf-show-record-navigation" type="checkbox" checked',
  'html[data-vcf-record-navigation="0"] #vcf-record-navigation',
  'view.vcfRecordNavigation = record?.showNavigation === false ? "0" : "1";']);
assert.ok(files.html.indexOf('id="vcf-show-record-navigation"') <
  files.html.indexOf('id="vcf-record-navigation"'), "visibility toggle must remain reachable");
has("recordTools", ["showNavigation: true",
  "state.showNavigation = state.showNavigation !== false;",
  "navigationCheckbox.checked = state.showNavigation;",
  'document.documentElement.dataset.vcfRecordNavigation = state.showNavigation ? "1" : "0";',
  'navigationCheckbox.addEventListener("change"',
  "state.showNavigation = navigationCheckbox.checked;"]);
// A newly deployed checkbox cannot work if the browser reuses an older
// calculation script, Worker or Wasm. All Bitboard assets share one revision.
const cacheVersion = asset => {
  const marker = asset + "?v=";
  const start = files.html.indexOf(marker);
  assert.ok(start >= 0, "missing cache-busting version for " + asset);
  const version = files.html.slice(start + marker.length).match(/^[a-zA-Z0-9.-]+/)?.[0];
  assert.ok(version, "invalid cache-busting version for " + asset);
  return version;
};
const engineRevision = cacheVersion("rapfi/engine/vcf-bitboard-engine.js");
assert.equal(cacheVersion("rapfi/vcf-smp.js"), engineRevision);
has("html", ['id="btn-fast-vcf"', 'id="btn-fast-vcf-new"', 'id="vcf-smp-threads"', 'value="compare"']);
has("html", ['<option value="256" selected>256 MB</option>', '<option value="64">64 MB</option>']);
has("builder", ["vcf-smp-worker.js", "vcf-bitboard-engine-smp.wasm"]);
assert.equal(cacheVersion("rapfi/vcf-bitboard-main.js"), engineRevision);
assert.equal(cacheVersion("rapfi/rapfi-bitboard-dashboard.js"), engineRevision);
assert.equal(cacheVersion("makevcf-generator-core.js"), engineRevision);
assert.equal(cacheVersion("eval/EvaluatorCore.js"), engineRevision);
has("bitboardMain", [
  'document.currentScript?.src', 'searchParams.get("v")',
  'url.searchParams.set("v", assetRevision)',
  'const workerURL = versionedAssetURL("rapfi/vcf-bitboard-worker.js")',
  'normalized.scanBudgetMiB : 256', '1048576 / 16.25',
]);
has("bitboardWorker", [
  'const assetRevision = moduleURL.searchParams.get("v")',
  'assetURL.searchParams.set("v", assetRevision)',
]);
has("pairSource", [
  "int8_t gain[2][64]", "int8_t loss[2][64]",
  "orderG({1, 4, 16, 64, 0})",
  "orderC({0, 1, 4, 16, 0})",
  "orderB({0, 1, 2, 4, 0})",
  "candidateCount > 20 ? 2 : candidateCount > 2 ? 4 : 5",
  "distanceRadiusV1(phase, moves.count)",
  "wins(move) || distanceAllowedV1(move.idx, center, radius)",
  "distancePhase >= 0 && forcedPoint == NIL",
  "filterByDistance(candidates, center, distancePhase)",
  "if (delta[a.idx] != delta[b.idx])",
  "tieScore(a.idx)",
]);
assert.ok(files.pairSource.indexOf("filterByDistance(candidates, center, distancePhase)") <
          files.pairSource.indexOf("delta[c.idx] = pairOrderDelta"));
assert.ok(files.pairSource.indexOf("if (delta[a.idx] != delta[b.idx])") <
          files.pairSource.indexOf("tieScore(a.idx)"));
has("distanceSource", [
  "phase == 0 ? orderG : phase == 1 ? orderC : orderB",
  "ply == 0 ? -1 : phase",
]);
has("dashboard", [
  "距離限制：", "未啟用（原始 DFS）",
  "distanceLimited && info?.distanceLimited !== true",
  "if (info.manualStopped) diagnosticPanel.open = true",
]);
has("dashboard", [
  '? localStorage.getItem("vcf_tt_mib") : "256"',
  'ttSizeSelect.value = "256"',
]);

// Image import: DOM alignment, drag/drop, pointer zoom and mouse-only white stones.
has("html", ['id="import-image-viewport"', 'id="import-image-transform"',
  'imageViewport.addEventListener("drop"', 'imageViewport.addEventListener("wheel"',
  'imageViewport.addEventListener("pointerdown"', 'imageViewport.addEventListener("pointermove"',
  'imageViewport.addEventListener("pointerup", finishImageTouch, true)',
  'imageTouches', 'imageTouches.size > 1', 'resetImageView()',
  'imageTransform.style.transform', 'const color = evt.button === 2 ? 2 : 1',
  'imageViewport.addEventListener("contextmenu"']);
const mobilePresentation = read("makevcf-mobile.js");
assert.ok(mobilePresentation.includes("canvasWrap.getBoundingClientRect().height"),
  "move-order table height must use unzoomed viewport");
assert.ok(mobilePresentation.includes('event.pointerType === "touch" && !event.isPrimary'),
  "second finger must cancel touch hold when pinching");

// Execute the actual preview edit handler with a 15x15 synthetic grid.
// Desktop mouse: left=black/clear, right=white/clear. Touch: existing cycle.
const editStart = files.html.indexOf("  function editPreviewPoint(evt) {");
const editEnd = files.html.indexOf("  function renderNotationPaperPreview()", editStart);
assert.ok(editStart >= 0 && editEnd > editStart, "image editor must be present");
const factory = new Function("importState", "getCanvasPoint", "sourceCanvas",
  "WARP_SIZE", "nearestGridIndex", "getRefinedGridStep", "renderRecognitionPreview",
  "setImportStatus", "SIZE",
  files.html.slice(editStart, editEnd) + "\nreturn editPreviewPoint;");
const board = Array(225).fill(0);
const grid = Array.from({length:15}, (_, i) => 30 + i * 60);
const state = {mode:"recognized", recognizedBoard:board, confidenceMap:Array(225).fill(0),
  gridXs:grid, gridYs:grid};
const nearest = (values, coordinate) => {
  let bestIndex = 0, bestDistance = Infinity;
  values.forEach((value, index) => {
    const distance = Math.abs(value - coordinate);
    if (distance < bestDistance) {bestIndex=index; bestDistance=distance;}
  });
  return {index:bestIndex, distance:bestDistance};
};
const edit = factory(state, () => ({x:30,y:30}), {width:900,height:900}, 900, nearest,
  () => 60, () => {}, () => {}, 15);
const pointer = (pointerType, button) => ({pointerType,button,preventDefault() {}});
edit(pointer("mouse",0)); assert.equal(board[0],1);
edit(pointer("mouse",0)); assert.equal(board[0],0);
edit(pointer("mouse",2)); assert.equal(board[0],2);
edit(pointer("mouse",2)); assert.equal(board[0],0);
edit(pointer("mouse",2)); assert.equal(board[0],2);
edit(pointer("mouse",0)); assert.equal(board[0],1);
edit(pointer("touch",0)); assert.equal(board[0],2);
edit(pointer("touch",0)); assert.equal(board[0],0);

// Zoomed corner editing must select the quadrant of the fixed visible frame,
// not the image source rect or the transformed canvas coordinates.
const cornerStart = files.html.indexOf("  function isTouchCornerEvent(evt) {");
const cornerEnd = files.html.indexOf("  function endCornerDrag()", cornerStart);
assert.ok(cornerStart >= 0 && cornerEnd > cornerStart, "corner editor methods must exist");
const cornerState = {
  mode:"cornersEditing", dragCorner:-1, dragOffset:null,
  sourceRect:{x:0,y:0,w:900,h:900},
  boardCorners:[{x:100,y:100},{x:800,y:100},{x:800,y:800},{x:100,y:800}]
};
const viewport = {getBoundingClientRect:()=>({left:100,top:200,width:400,height:400})};
const movedCanvasPoint = evt => {
  const t = evt.touches[0];
  // A translated and zoomed canvas: NOT the same coordinates as the viewport.
  return {x:(t.clientX + 200) * 900 / 800, y:(t.clientY + 100) * 900 / 800};
};
const corners = new Function(
  "imageViewport","getCanvasPoint","sourceCanvas","importState",
  "imageTouches","consumedGesture","isPreviewMode","pickCorner","drawSource","clamp",
  files.html.slice(cornerStart,cornerEnd) +
  "\nreturn {pickCornerByQuadrant, beginCornerDrag, moveCornerDrag};"
)(viewport,movedCanvasPoint,{},cornerState,new Map(),false,()=>false,()=>0,()=>{},
  (value,min,max)=>Math.max(min,Math.min(max,value)));
const touchAt = (x,y) => ({
  touches:[{clientX:x,clientY:y}], preventDefault() {}
});
assert.equal(corners.pickCornerByQuadrant(touchAt(150,250)),0,"upper-left visible quadrant");
assert.equal(corners.pickCornerByQuadrant(touchAt(450,250)),1,"upper-right visible quadrant");
assert.equal(corners.pickCornerByQuadrant(touchAt(450,550)),2,"lower-right visible quadrant");
assert.equal(corners.pickCornerByQuadrant(touchAt(150,550)),3,"lower-left visible quadrant");
corners.beginCornerDrag(touchAt(450,550));
assert.equal(cornerState.dragCorner,2,"zoomed touch must drag bottom-right corner");
const prior = cornerState.boardCorners[2].x;
corners.moveCornerDrag(touchAt(470,550));
assert.ok(cornerState.boardCorners[2].x > prior,
  "dragging right while zoomed must move the same image corner right");
const handleStart = files.html.indexOf("      // Transparent corner handles:");
const handleEnd = files.html.indexOf("  async function normalizeImage",handleStart);
assert.ok(handleStart>=0 && handleEnd>handleStart,"transparent corner handles exist");
const handleCode = files.html.slice(handleStart,handleEnd);
assert.ok(handleCode.includes("srcCtx.arc(") && handleCode.includes("srcCtx.lineTo("),
  "corner handles include hollow circles and two connected guide arms");
assert.ok(!handleCode.includes("srcCtx.fill()"),"corner markers must not obscure the photo");


// Re-detection must crop the original pixels to what is visible in the fixed
// viewport, then add the crop offset back to detected image-space corners.
has("html", [
  "function getVisibleSourceImageRect()",
  "const imageRegion = visibleOnly ? getVisibleSourceImageRect() :",
  "autoDetectBoard({ visibleOnly: true });",
  "tempCanvas.width = imageRegion.width;",
  "tempCanvas.height = imageRegion.height;",
  "imageRegion.x, imageRegion.y, imageRegion.width, imageRegion.height,",
  "x: point.x + imageRegion.x,",
  "y: point.y + imageRegion.y,",
  "setDefaultCorners(imageRegion);",
]);
const cropStart = files.html.indexOf("  function getVisibleSourceImageRect() {");
const cropEnd = files.html.indexOf("  function setDefaultCorners(", cropStart);
assert.ok(cropStart >= 0 && cropEnd > cropStart, "visible crop helper must exist");
const cropCode = files.html.slice(cropStart, cropEnd);
const cropFactory = new Function("importState", "imageViewport", "sourceCanvas", "clamp",
  cropCode + "\nreturn getVisibleSourceImageRect;");
const cropState = {
  sourceImage: {width:1200,height:1200},
  displayScale:0.75,
  sourceRect:{x:0,y:0,w:900,h:900},
};
const fixedView = {getBoundingClientRect:()=>({left:100,top:200,right:500,bottom:600,
  width:400,height:400})};
let transformedCanvasRect = {left:100,top:200,right:500,bottom:600,width:400,height:400};
const scaledCanvas = {width:900,height:900,
  getBoundingClientRect:()=>transformedCanvasRect};
const roi = cropFactory(cropState, fixedView, scaledCanvas,
  (v,lo,hi)=>Math.max(lo,Math.min(v,hi)));
assert.deepEqual(roi(),{x:0,y:0,width:1200,height:1200},
  "normal view must detect the whole image");
transformedCanvasRect = {left:-100,top:0,right:700,bottom:800,width:800,height:800};
assert.deepEqual(roi(),{x:300,y:300,width:600,height:600},
  "2x image zoom with pan must detect only the center visible quarter");
transformedCanvasRect = {left:300,top:400,right:1100,bottom:1200,width:800,height:800};
assert.deepEqual(roi(),{x:0,y:0,width:300,height:300},
  "image translated offscreen must crop to original image bounds");
cropState.sourceImage = {width:1200,height:600};
cropState.sourceRect = {x:0,y:225,w:900,h:450};
transformedCanvasRect = {left:100,top:200,right:500,bottom:600,width:400,height:400};
assert.deepEqual(roi(),{x:0,y:0,width:1200,height:600},
  "letterboxing must not be included as detectable photo pixels");
cropState.sourceImage = null;
assert.equal(roi(),null,"without an image re-detection must do nothing");

const confirmStart = files.html.indexOf("  async function confirmBoardArea() {");
const confirmEnd = files.html.indexOf("  function backToBoardArea()", confirmStart);
assert.ok(confirmStart >= 0 && confirmEnd > confirmStart, "confirmation function exists");
const confirmation = files.html.slice(confirmStart,confirmEnd);
assert.ok(
  confirmation.indexOf("cv.imshow(warpedCanvas, dst);") <
  confirmation.indexOf("resetImageView();") &&
  confirmation.indexOf("resetImageView();") <
  confirmation.indexOf("renderNotationPaperPreview();"),
  "confirm must clear previous zoom after warping, before drawing full-board preview"
);
assert.ok(confirmation.includes('importState.mode = "cornersEditing";') &&
  confirmation.indexOf('importState.mode = "cornersEditing";') >
  confirmation.indexOf("resetImageView();"),
  "failed confirmation keeps prior zoom and returns to corner editing"
);

// Image import descriptions are removed from the source, not hidden by
// late-loading CSS or extra DOM patches. Keep the real status callbacks.
for(const obsolete of [
  'id="source-hint"', 'id="preview-edit-hint"', 'id="import-actions"',
  '辨識預覽（可手動修正）',
  '一般棋盤請辨識黑白子；若圖片是記譜紙',
  '先從下表點選要開始的手順',
  '電腦左鍵放黑子、右鍵放白子，點同色可清除',
  'const sourceHintEl =', 'const previewEditHintEl ='
]) assert.ok(!files.html.includes(obsolete), "old image-import explanation remains: " + obsolete);
has("html", [
  'id="import-view-title">原圖與棋盤框',
  '? "辨識預覽"', '? "記譜紙手順"',
  'id="import-status" role="status" aria-live="polite"',
  'id="vcf-image-order-status" role="status" aria-live="polite"',
  '#import-status:empty,#vcf-image-order-status:empty{display:none}',
  'setImportStatus("辨識完成：黑 "',
  'setImportStatus("");',
]);
assert.ok(!files.html.includes('id="import-status">匯入圖片後'),
  "initial instructional status must not appear");

// All reusable instructional copy is inside the image's empty-state surface.
// It is shown only before an image is loaded (and after reset).
has("html", [
  'id="import-image-empty-hint" role="note" hidden',
  '請匯入圖片、貼上截圖或拖曳圖片到此',
  '電腦可用滾輪縮放，手機可雙指縮放',
  '棋盤框不準時，可拖曳四角修正',
  '#import-image-empty-hint[hidden]{display:none!important}',
  'const imageEmptyHintEl = document.getElementById("import-image-empty-hint");',
  'imageEmptyHintEl.hidden = hasImage;',
  'setImportStatus("");',
]);
assert.equal(files.html.match(/id="import-image-empty-hint"/g)?.length, 1,
  "instructional empty state must be one node inside the image frame");
const frameStart = files.html.indexOf('id="import-image-viewport"');
const emptyHintStart = files.html.indexOf('id="import-image-empty-hint"');
const frameEnd = files.html.indexOf('<div class="vcf-image-order-table-wrap"', frameStart);
assert.ok(frameStart >= 0 && emptyHintStart > frameStart && emptyHintStart < frameEnd,
  "consolidated instructions must be children of the image frame");
assert.ok(!files.html.includes('srcCtx.fillText("請匯入圖片或貼上截圖"'),
  "canvas must not separately paint another instructional message");
const buttonStart = files.html.indexOf("  function setImportButtons() {");
const buttonEnd = files.html.indexOf("  function resetWarpedView()", buttonStart);
const buttonBlock = files.html.slice(buttonStart,buttonEnd);
assert.ok(buttonBlock.includes("imageEmptyHintEl.hidden = hasImage;"),
  "empty-state visibility must track whether an image exists");
// Exercise the same assignment as the production button-state function.
const emptyHint = {hidden:true};
for(const [hasImage,expectedHidden] of [[false,false],[true,true],[false,false]]) {
  new Function("imageEmptyHintEl","hasImage",
    buttonBlock.slice(buttonBlock.indexOf("    imageEmptyHintEl.hidden = hasImage;"),
      buttonBlock.indexOf("    imageEmptyHintEl.hidden = hasImage;") + "    imageEmptyHintEl.hidden = hasImage;".length)
  )(emptyHint,hasImage);
  assert.equal(emptyHint.hidden,expectedHidden,"empty hints on load/reset");
}

// Exercise the toolbar's actual workflow logic, including first paint.
const importButtonNames = ["Image", "Camera", "Redetect", "Confirm", "Back", "MoveOrder", "Apply", "Reset"];
const importButtonIds = ["image", "camera", "redetect", "confirm", "back", "move-order", "apply", "reset"];
const importButtons = Object.fromEntries(importButtonNames.map(name => [name, {hidden: false, disabled: false}]));
for (const name of importButtonIds.slice(2)) {
  const markup = files.html.match(new RegExp('<button id="btn-import-' + name + '"[^>]*>'))?.[0];
  assert.ok(markup && /\bhidden\b/.test(markup), "unused button must be hidden before script initialization: " + name);
}
assert.ok(files.html.includes("repeat(auto-fit,minmax(min(100%,120px),1fr))"), "visible buttons should fill the available width");
const stagedImport = {mode: "idle", sourceImage: null, boardCorners: []};
const stagePreview = () => ["boardConfirmed", "recognized", "notationOrder"].includes(stagedImport.mode);
const stagedSync = new Function("importState", "imageEmptyHintEl", "isPreviewMode", "updateImportView",
  ...importButtonNames.map(name => "btnImport" + name), buttonBlock + "\nreturn setImportButtons;")(
  stagedImport, emptyHint, stagePreview, () => {}, ...importButtonNames.map(name => importButtons[name]));
for (const [mode, corners, visible] of [
  ["idle", 0, ["Image", "Camera"]],
  ["imageLoaded", 0, ["Reset"]],
  ["cornersEditing", 0, ["Redetect", "Reset"]],
  ["cornersEditing", 4, ["Redetect", "Confirm", "Reset"]],
  ["boardConfirmed", 4, ["Back", "Reset"]],
  ["recognized", 4, ["Back", "MoveOrder", "Apply", "Reset"]],
  ["notationOrder", 4, ["Back", "MoveOrder", "Apply", "Reset"]],
  ["cornersEditing", 4, ["Redetect", "Confirm", "Reset"]],
  ["idle", 0, ["Image", "Camera"]],
]) {
  stagedImport.mode = mode;
  stagedImport.sourceImage = mode === "idle" ? null : {};
  stagedImport.boardCorners = Array(corners).fill({});
  stagedSync();
  assert.deepEqual(importButtonNames.filter(name => !importButtons[name].hidden), visible, mode);
  assert.ok(visible.every(name => !importButtons[name].disabled), mode + " must enable applicable toolbar operations");
}

console.log("5DB workbench and deployment integration contract passed");

has("html", ['id="move-strip"', 'id="answer-group"', 'id="answer-exit"', 'id="mode-switch"', 'stone-bounce', 'pan-y pinch-zoom', 'window.VCFOverlayPlayback.step(direction)']);
has("recordTools", ['if (occupied && workspace.mode === "record") return;', 'workspace.mode === "puzzle" && point.index >= 0']);

has("html", ['function animateStone(index)', 'stoneEls[index]?.classList.add("stone-placed")',
  'data-stone-index', 'animateStone(history.at(-1).index)',
  'animateStone(index);',
  'if (animateLast && i === displayPly - 1) g.classList.add("stone-placed");',
  'renderVCFRoute(true);']);
has("recordTools", ['text.setAttribute("font-weight", "400")', 'handLayer.querySelector(`[data-stone-index=\"${move}\"]`)?.appendChild(text)']);
lacks("recordTools", ['queueMicrotask(renderHandNumbers)']);
const boardApply = files.header.match(/const applyCurrentBoard = [\s\S]*?\n    };/)?.[0] || "";
assert.ok(boardApply.indexOf("setMainBoard(") >= 0 &&
  boardApply.indexOf("setMainBoard(") < boardApply.indexOf("notify();") &&
  boardApply.indexOf("notify();") < boardApply.indexOf("emitBoardChanged(source);"),
  "number layer must render before the stone animation event");
const answerRender = files.html.match(/function renderVCFRoute\(animateLast = false\) \{[\s\S]*?\n  }/)?.[0] || "";
assert.ok(answerRender.includes('t.setAttribute("font-weight", "400")') &&
  answerRender.includes('g.appendChild(t);'), "answer stones and regular-weight numbers animate as one SVG group");
