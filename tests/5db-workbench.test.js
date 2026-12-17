"use strict";
const assert = require("node:assert/strict");
const fs = require("node:fs");
const vm = require("node:vm");
const FiveDB = require("../rapfi/5db-format.js");
const Legacy = require("../rapfi/vcf-legacy-record-formats.js");
const layoutScript = fs.readFileSync("makevcf-layout.js", "utf8");
const script = fs.readFileSync("rapfi/rapfi-workbench-header.js", "utf8");
function createWorkbench(savedDisk = null) {
  const disk = savedDisk || new Map(), routes = new Map();
  const title = { value: "", dispatchEvent() {}, addEventListener() {} };
  const win = {
    FiveDB, VCF_CLOUD_API_URL: "",
    localStorage: {
      getItem: k => disk.get(k) || null,
      setItem: (k,v) => disk.set(k,v),
      removeItem: k => disk.delete(k),
    },
    addEventListener() {},
    dispatchEvent() {},
    vcfNotifyBoardChanged() {},
    _renderBoardArr() {},
    _setBoardArr() {},
    VCFStaticAnnotations: {
      reset() { routes.clear(); },
      list() { return routes.get(win.VCFWorkbenchRecord?.annotationRoute()) || []; },
      count() { return [...routes.values()].reduce((n,v)=>n+v.length,0); },
      importData(data) { routes.clear(); for(const [k,v] of Object.entries(data)) routes.set(k,v); },
      setMark(mark) {
        const key = win.VCFWorkbenchRecord.annotationRoute();
        routes.set(key,[...(routes.get(key)||[]),mark]);
        return true;
      },
      transform() { return true; },
    },
  };
  const document = {
    getElementById: id => id === "vcf-record-title" ? title : null,
    querySelector: q => q === 'input[name="rules"]:checked' ? { value: "2" } : null,
  };
  vm.runInNewContext(script, {
    window: win, document, localStorage: win.localStorage, console, Uint8Array, TextEncoder, TextDecoder, URL,
    queueMicrotask, btoa, atob, setTimeout, clearTimeout,
    CustomEvent: class CustomEvent { constructor(type,options){ this.type=type; this.detail=options?.detail; }},
    Event: class Event { constructor(type){this.type=type;} },
  }, { filename: "rapfi-workbench-header.js" });
  return { win, title, disk };
}
(async () => {
  const { win, title } = createWorkbench();
  await new Promise(setImmediate);
  const record = win.VCFWorkbenchRecord;
  assert.equal(record.startWorkspace("record"), true);
  assert.equal(record.playAt(112),true);
  assert.equal(record.playAt(113),true);
  assert.equal(record.navigateStep(-1),true);
  assert.equal(record.playAt(97),true);
  assert.equal(record.navigateStep(-1),true);
  assert.equal(record.navigateStep(1),true);
  assert.equal(record.currentBoard()[97],2,"last selected branch must be restored");
  record.setCurrentRecordText("選定支線");
  win.VCFStaticAnnotations.setMark({type:"circle",x:6,y:6,color:1,filled:true});
  title.value="棋譜測試";
  const saved=record.export5DBDocument("另一個檔名");
  assert.equal(saved.title, "棋譜測試", "file name cannot overwrite embedded title");
  title.value = "";
  assert.equal(record.export5DBDocument().title, "", "blank title must remain blank");
  title.value = "棋譜測試";
  assert.equal(saved.root.children[0].children.length,2,"both branches must remain");
  assert.equal(saved.currentPath.length,2);
  const bytes=FiveDB.encode(saved);
  const reload=createWorkbench();
  await new Promise(setImmediate);
  assert.equal(reload.win.VCFWorkbenchRecord.startWorkspace("record"),true);
  reload.win.VCFStaticAnnotations.setMark({type:"text",x:0,y:0,color:0,text:"A"});
  assert.equal(await reload.win.VCFWorkbenchRecord.import5DBDocument(FiveDB.decode(bytes)),true);
  const next=reload.win.VCFWorkbenchRecord;
  assert.equal(next.currentBoard()[97],2,"loaded board must retain its original direction");
  assert.equal(next.currentBoard()[113],0);
  assert.equal(next.currentRecordText(),"選定支線");
  assert.equal(reload.win.VCFStaticAnnotations.count(),0,"explicit imports clear previous and imported marks");
  const pending = [next.export5DBDocument().root];
  while (pending.length) {
    const node = pending.pop();
    assert.equal(node.marks.length,0,"all branches must be cleared");
    pending.push(...node.children);
  }
  const legacy = JSON.parse(JSON.stringify(saved));
  legacy.root.text = "@BTXT@00A\b根盤面注釋";
  legacy.root.children[0].text = "@BTXT@12B";
  legacy.root.children[0].children[1].text = "@BTXT@34C\b分支注釋";
  assert.equal(await next.import5DBDocument(legacy), true);
  const clean = next.export5DBDocument();
  assert.equal(clean.root.text, "根盤面注釋");
  assert.equal(clean.root.children[0].text, "");
  assert.equal(clean.root.children[0].children[1].text, "分支注釋");
  assert.equal(legacy.root.text, "@BTXT@00A\b根盤面注釋", "loading does not mutate original file");
  assert.equal(await next.import5DBDocument(FiveDB.decode(bytes)), true);
  // Exercise the actual local import entry point, codec and workbench together.
  const importStart = layoutScript.indexOf("  async function loadRecordBytes(");
  const importEnd = layoutScript.indexOf("  async function loadRecordFile(", importStart);
  assert.ok(importStart >= 0 && importEnd > importStart);
  const imported = createWorkbench();
  await new Promise(setImmediate);
  imported.win.VCFLegacyRecordFormats = Legacy;
  const loadRecord = vm.runInNewContext(layoutScript.slice(importStart, importEnd) + "\nloadRecordBytes", {
    window: imported.win, reportRecordImport() {},
  });
  const annotated = {
    width:15,height:15,mode:"record",nextSide:1,board:Array(225).fill(0),title:"",currentPath:[],
    root:{move:-1,stone:0,text:"",marks:[{type:"text",x:7,y:7,text:"B",color:1}],children:[
      {move:112,stone:1,text:"",marks:[{type:"text",x:8,y:7,text:"C",color:2}],children:[
        {move:113,stone:2,text:"",marks:[],children:[]}
      ]}
    ]}
  };
  for (const format of ["db","lib"]) {
    imported.win.VCFWorkbenchRecord.startWorkspace("record");
    imported.win.VCFStaticAnnotations.setMark({type:"text",x:0,y:0,text:"X",color:0});
    await loadRecord(Legacy.encode(annotated,format), "test."+format);
    assert.equal(imported.win.VCFStaticAnnotations.list().map(m=>m.text).join(""),"B");
    assert.equal(imported.win.VCFWorkbenchRecord.navigateStep(1),true);
    assert.equal(imported.win.VCFStaticAnnotations.list().map(m=>m.text).join(""),"C");
    assert.equal(imported.win.VCFStaticAnnotations.count(),2,"previous record marks must not leak");
  }
  // DB can start with a single black position, without the empty root record.
  const keys=[[2,15,15,7,7],[2,15,15,7,7,8,7],[2,15,15,7,7,6,6,8,7],[2,15,15,7,7,6,6,8,7,7,8]];
  const raw=[keys.length,0,0,0];
  for(const key of keys) raw.push(key.length,0,...key,5,0,255,0,0,0,0);
  await loadRecord(Uint8Array.from(raw),"opening.db");
  const openingRecord=imported.win.VCFWorkbenchRecord;
  assert.equal(openingRecord.workspace().mode,"record");
  assert.equal(openingRecord.snapshot().basePly,0);
  assert.equal(openingRecord.snapshot().history.length,0);
  assert.equal(openingRecord.currentBoard().every(stone=>stone===0),true);
  for(let ply=1;ply<=4;ply++){
    assert.equal(openingRecord.navigateStep(1),true);
    const s=openingRecord.snapshot();
    assert.equal(s.history.length,ply);
    assert.equal(s.history[ply-1].stone,ply%2?1:2);
    assert.equal(ply-s.basePly,ply,"hand number must include the opening move");
  }
  // Left click in record mode requests black, but an existing white branch
  // must be navigated using its original color and without losing descendants.
  await loadRecord(Uint8Array.from(raw),"opening.db");
  assert.equal(openingRecord.playAt(112,"manual",1),true);
  const before=openingRecord.export5DBDocument();
  const white=before.root.children[0].children[0];
  assert.equal(white.stone,2);
  assert.ok(white.children.length>0);
  assert.equal(openingRecord.playAt(white.move,"manual",1),true);
  assert.equal(openingRecord.currentBoard()[white.move],2);
  assert.deepEqual(openingRecord.export5DBDocument().root,before.root,"clicking the recorded white move cannot alter its subtree");
  assert.equal(openingRecord.navigateStep(1),true);
  assert.equal(openingRecord.snapshot().history[2].stone,1);
  annotated.root.marks[0].text="B12攻";
  await loadRecord(FiveDB.encode(annotated),"test.5db");
  assert.equal(imported.win.VCFStaticAnnotations.count(),2,"native file retains its own marks, not previous marks");
  assert.equal(imported.win.VCFStaticAnnotations.list()[0].text,"B12攻");
  const restore = createWorkbench();
  await new Promise(setImmediate);
  assert.equal(await restore.win.VCFWorkbenchRecord.import5DBDocument(FiveDB.decode(bytes), {preserveMarks:true}),true);
  assert.equal(restore.win.VCFStaticAnnotations.count(),1,"restoring a draft retains saved marks");
  const refreshed = createWorkbench(restore.disk);
  await new Promise(setImmediate);
  assert.equal(refreshed.win.VCFStaticAnnotations.count(),1,"refreshing the page retains draft marks");
  assert.equal(next.navigateStep(-1),true);
  assert.equal(next.navigateStep(1),true);
  assert.equal(next.currentBoard()[97],2,"last selected route is restored after stepping back");
  assert.equal(next.navigateStep(-1),true);
  assert.equal(next.playAt(113),true);
  assert.equal(next.currentBoard()[113],2,"second branch is independently editable");
  assert.equal(next.currentRecordText(),"","branch notes must not be shared");
  const abnormal=Array(225).fill(0);
  for(const i of [10,11,12,13,14,15,16,17]) abnormal[i]=1;
  for(const i of [40,41,42]) abnormal[i]=2;
  const irregular={
    width:15,height:15,mode:"puzzle",nextSide:2,title:"不規則黑白子",board:abnormal,
    currentPath:[0],root:{move:-1,stone:0,text:"開始",marks:[],
      children:[{move:100,stone:2,text:"白先行",marks:[],children:[]}]},
  };
  const loaded=createWorkbench();
  await new Promise(setImmediate);
  assert.equal(await loaded.win.VCFWorkbenchRecord.import5DBDocument(irregular),true);
  assert.deepEqual(Array.from(loaded.win.VCFWorkbenchRecord.currentBoard()),(()=>{
    const x=abnormal.slice();x[100]=2;return x;})());
  assert.equal(loaded.win.VCFWorkbenchRecord.export5DBDocument().root.children[0].stone,2);

  // Starting either kind of workspace clears the old title, including the saved draft.
  const newWorkspace = createWorkbench();
  await new Promise(setImmediate);
  const newRecord = newWorkspace.win.VCFWorkbenchRecord;
  assert.equal(newRecord.startWorkspace("record"), true);
  for (const mode of ["puzzle", "puzzle", "record"]) {
    newWorkspace.title.value = "舊棋譜標題";
    assert.equal(newRecord.startWorkspace(mode), true);
    assert.equal(newWorkspace.title.value, "", "new workspace clears title input");
    assert.equal(newRecord.export5DBDocument().title, "", "new workspace exports blank title");
    const reloaded = createWorkbench(newWorkspace.disk);
    await new Promise(setImmediate);
    assert.equal(reloaded.title.value, "", "new workspace saves blank title");
    assert.equal(reloaded.win.VCFWorkbenchRecord.export5DBDocument().title, "");
  }

  // Puzzle setup must roundtrip both file export and the automatic local snapshot.
  const draft = createWorkbench();
  await new Promise(setImmediate);
  const puzzle = draft.win.VCFWorkbenchRecord;
  assert.equal(puzzle.startWorkspace("puzzle"), true);
  assert.equal(puzzle.placePuzzleSetupStone(85, 1), true);
  assert.equal(puzzle.placePuzzleSetupStone(86, 2), true);
  assert.equal(puzzle.setPuzzleAttacker(2), true);
  assert.equal(puzzle.workspace().puzzlePhase, "setup");
  const draftDoc = puzzle.export5DBDocument();
  assert.equal(draftDoc.phase, "setup");
  assert.equal(draftDoc.nextSide, 2);
  assert.equal(draftDoc.board[85], 1);
  const restoredDraft = createWorkbench();
  await new Promise(setImmediate);
  assert.equal(await restoredDraft.win.VCFWorkbenchRecord.import5DBDocument(
    FiveDB.decode(FiveDB.encode(draftDoc))), true);
  assert.equal(restoredDraft.win.VCFWorkbenchRecord.workspace().puzzlePhase, "setup");
  assert.equal(restoredDraft.win.VCFWorkbenchRecord.placePuzzleSetupStone(87, 1), true);

  const autosavedDraft = createWorkbench(draft.disk);
  await new Promise(setImmediate);
  assert.equal(autosavedDraft.win.VCFWorkbenchRecord.workspace().puzzlePhase, "setup");
  assert.equal(autosavedDraft.win.VCFWorkbenchRecord.currentBoard()[85], 1);
  assert.equal(autosavedDraft.win.VCFWorkbenchRecord.currentBoard()[86], 2);
  assert.equal(autosavedDraft.win.VCFWorkbenchRecord.workspace().attacker, 2);

  assert.equal(restoredDraft.win.VCFWorkbenchRecord.commitPuzzleSetup(), true);
  assert.equal(restoredDraft.win.VCFWorkbenchRecord.setGeneratedPuzzleAnswer([112, 113, 114], 2), true);
  const answer = restoredDraft.win.VCFWorkbenchRecord.export5DBDocument();
  assert.equal(answer.phase, undefined);
  assert.equal(answer.root.children[0].stone, 2);
  assert.equal(answer.root.children[0].children[0].stone, 1);
  assert.deepEqual(Array.from(answer.currentPath), []);
  assert.equal(restoredDraft.win.VCFWorkbenchRecord.currentBoard()[112], 0,
    "adding an answer must not place stones on the original puzzle board");
  assert.equal(restoredDraft.win.VCFWorkbenchRecord.setGeneratedPuzzleAnswer([112, 112], 2), false,
    "invalid answer must not replace the previous solution");
  const solved = createWorkbench();
  await new Promise(setImmediate);
  assert.equal(await solved.win.VCFWorkbenchRecord.import5DBDocument(
    FiveDB.decode(FiveDB.encode(answer))), true);
  assert.equal(solved.win.VCFWorkbenchRecord.workspace().puzzlePhase, "tree");
  assert.equal(solved.win.VCFWorkbenchRecord.navigateStep(1), true);
  assert.equal(solved.win.VCFWorkbenchRecord.currentBoard()[112], 2);

  // A left click in puzzle answer editing passes color 0 (automatic).
  // The first move follows the configured attacker, not the setup stone count.
  for (const attacker of [1, 2]) {
    const answerEdit = createWorkbench();
    await new Promise(setImmediate);
    const editor = answerEdit.win.VCFWorkbenchRecord;
    assert.equal(editor.startWorkspace("puzzle"), true);
    assert.equal(editor.placePuzzleSetupStone(80, 1), true);
    assert.equal(editor.setPuzzleAttacker(attacker), true);
    assert.equal(editor.commitPuzzleSetup(), true);
    assert.equal(editor.playAt(100, "manual", 0), true);
    assert.equal(editor.currentBoard()[100], attacker);
    assert.equal(editor.playAt(101, "manual", 0), true);
    assert.equal(editor.currentBoard()[101], 3 - attacker);
    assert.equal(editor.navigateStep(-1), true);
    assert.equal(editor.playAt(102, "manual", 0), true);
    assert.equal(editor.currentBoard()[102], 3 - attacker, "alternate correctly after branching");
    assert.equal(editor.playAt(103, "manual", 0), true);
    assert.equal(editor.currentBoard()[103], attacker);
    const restored = createWorkbench();
    await new Promise(setImmediate);
    assert.equal(await restored.win.VCFWorkbenchRecord.import5DBDocument(
      FiveDB.decode(FiveDB.encode(editor.export5DBDocument()))), true);
    assert.equal(restored.win.VCFWorkbenchRecord.playAt(104, "manual", 0), true);
    assert.equal(restored.win.VCFWorkbenchRecord.currentBoard()[104], 3 - attacker,
      "the next color follows the imported solution branch");
  }
  const explicit = createWorkbench();
  await new Promise(setImmediate);
  const boardEditor = explicit.win.VCFWorkbenchRecord;
  assert.equal(boardEditor.startWorkspace("record"), true);
  assert.equal(boardEditor.playAt(70, "manual", 2), true, "right-click must allow white as the first move");
  assert.equal(boardEditor.currentBoard()[70], 2);
  assert.equal(boardEditor.export5DBDocument().root.children[0].stone, 2, "5DB stores the explicit color, not internal PASS");
  assert.equal(boardEditor.playAt(71, "manual", 1), true, "left-click must allow black after white");
  assert.equal(boardEditor.currentBoard()[71], 1);
  assert.equal(boardEditor.removeStoneAt(70), true, "clicking a stone removes its recorded branch");
  assert.equal(boardEditor.currentBoard()[70], 0);
  assert.equal(boardEditor.currentBoard()[71], 0, "moves after the removed step are also cleared");
  assert.equal(boardEditor.export5DBDocument().root.children.length, 0);
  assert.equal(boardEditor.startWorkspace("puzzle"), true);
  assert.equal(boardEditor.placePuzzleSetupStone(80, 2), true, "white must be permitted without any black setup stones");
  assert.equal(boardEditor.currentBoard()[80], 2, "white-only puzzle setup must immediately render and persist a white stone");
  assert.equal(boardEditor.export5DBDocument().board[80], 2, "white-only puzzle setup must round-trip to 5DB");
  assert.equal(boardEditor.removeStoneAt(80), true);
  assert.equal(boardEditor.currentBoard()[80], 0);

  // Regression: setup right-click clears only its own white stone, even if the
  // other white stones greatly outnumber black stones; no Rapfi Board exists.
  const whitePositions = [6, 17, 34, 51, 68, 85, 102, 119, 136, 153, 170];
  for (const index of whitePositions) assert.equal(boardEditor.placePuzzleSetupStone(index, 2), true);
  assert.equal(boardEditor.placePuzzleSetupStone(112, 1), true);
  const oldBoard = Array.from(boardEditor.currentBoard());
  assert.equal(boardEditor.placePuzzleSetupStone(68, 0), true);
  const expectedBoard = oldBoard.slice();
  expectedBoard[68] = 0;
  assert.deepEqual(Array.from(boardEditor.currentBoard()), expectedBoard, "one right click must remove exactly one stone");
  assert.deepEqual(Array.from(boardEditor.export5DBDocument().board), expectedBoard, "5DB must own the displayed setup position");
  assert.equal(boardEditor.placePuzzleSetupStone(68, 2), true);
  assert.equal(boardEditor.placePuzzleSetupStone(68, 0), true);
  assert.deepEqual(Array.from(boardEditor.currentBoard()), expectedBoard, "repeated toggle must not remove neighboring whites");
  const afterReload = createWorkbench(explicit.disk);
  await new Promise(setImmediate);
  assert.deepEqual(Array.from(afterReload.win.VCFWorkbenchRecord.currentBoard()), expectedBoard,
    "reloaded 5DB setup must preserve every other white stone");
  console.log("5DB live workbench: branches, marks, irregular setup, saved drafts, explicit colors and delete-to-clear passed");
})().catch(err=>{console.error(err);process.exitCode=1;});
