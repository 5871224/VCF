"use strict";
const assert=require("node:assert/strict");
const FiveDB=require("../rapfi/5db-format.js");
const Legacy=require("../rapfi/vcf-legacy-record-formats.js");
const node=(move=-1,stone=0,text="",marks=[],children=[])=>({move,stone,text,marks,children});
const doc={width:15,height:15,mode:"record",nextSide:1,title:"題目",board:Array(225).fill(0),currentPath:[0],root:node(-1,0,"",[],[node(112,1,"黑棋",[{type:"text",x:8,y:7,text:"A12攻",color:2},{type:"circle",x:4,y:4,color:1,filled:true}],[node(113,2,"分支一"),node(98,2,"分支二")])])};
const snapshot=JSON.stringify(doc);
for(const format of ["db","lib"]){
  const data=Legacy.encode(doc,format,2),out=Legacy.decode(data,format);
  FiveDB.validate(out);
  assert.equal(out.root.children.length,1);
  assert.equal(out.root.children[0].text,"黑棋");
  assert.equal(out.root.children[0].children.length,2);
  assert.equal(out.root.children[0].marks.some(m=>m.type==="circle"),false);
  assert.equal(out.root.children[0].marks.some(m=>m.type==="text"&&m.text==="A12攻"),true);
  assert.throws(()=>Legacy.decode(data.slice(0,10),format));
}
assert.equal(JSON.stringify(doc),snapshot);
const puzzle={...doc,mode:"puzzle",nextSide:2,board:Array(225).fill(0),currentPath:[],root:node()};
puzzle.board[0]=2;puzzle.board[1]=2;
const lib=Legacy.decode(Legacy.encode(puzzle,"lib"),"lib");
let board=Array(225).fill(0),n=lib.root;
while(n.children.length){n=n.children[0];if(n.move>=0)board[n.move]=n.stone}
assert.deepEqual(board,puzzle.board);
assert.throws(()=>Legacy.encode(puzzle,"db"),/LIB/);

// A raw external-style DB whose records start at ply 1, 2 or 3 instead of empty.
function openingDB(firstPly) {
  const rows=[
    [2,15,15,7,7],
    [2,15,15,7,7,8,7],
    [2,15,15,7,7,6,6,8,7],
    [2,15,15,7,7,6,6,8,7,7,8],
  ].slice(firstPly-1);
  const bytes=[rows.length,0,0,0];
  for(let i=0;i<rows.length;i++){
    const key=rows[i],text=i===0?new TextEncoder().encode("@BTXT@99A\0\n88攻守12\0\b起始注釋"):new Uint8Array(0);
    bytes.push(key.length,0,...key,5+text.length,0,255,0,0,0,0,...text);
  }
  return Uint8Array.from(bytes);
}
for(const firstPly of [1,2]){
  const d=Legacy.decode(openingDB(firstPly),"db");
  assert.equal(d.mode,"record");
  assert.equal(d.board.some(Boolean),false);
  assert.equal(d.nextSide,1);
  assert.equal(d.currentPath.length,0,"open at the empty board, not the first stored position");
  const moves=[];let n=d.root;
  while(n.children.length){n=n.children[0];moves.push(n); }
  assert.equal(moves.length,4);
  assert.deepEqual(moves.map(m=>m.stone),[1,2,1,2]);
  assert.equal(moves[firstPly-1].marks[0].text,"A");
  assert.equal(moves[firstPly-1].marks[1].text,"攻守12");
  assert.equal(moves[firstPly-1].text,"起始注釋");
  const round=FiveDB.decode(FiveDB.encode(d));
  assert.deepEqual(round.currentPath,d.currentPath);
}
const unknownOpening=Legacy.decode(openingDB(3),"db");
assert.equal(unknownOpening.mode,"puzzle");
assert.equal(unknownOpening.board.filter(Boolean).length,3);
assert.equal(unknownOpening.currentPath.length,0);

// External YXDB layout: labels may be stored in the child's DBLabel byte
// rather than an @BTXT@ string. Explicit text takes precedence.
const labelRows=[
  {key:[2,15,15],label:255},
  {key:[2,15,15,7,7],label:65},
  {key:[2,15,15,7,7,8,7],label:66},
  {key:[2,15,15,7,7,6,6,8,7],label:67},
];
const labelRaw=[labelRows.length,0,0,0];
for(const {key,label} of labelRows)labelRaw.push(key.length,0,...key,5,0,label,0,0,0,0);
const labelDoc=Legacy.decode(Uint8Array.from(labelRaw),"db");
assert.equal(labelDoc.root.marks[0].text,"A");
assert.equal(labelDoc.root.marks[0].x,7);
assert.equal(labelDoc.root.children[0].marks[0].text,"B");
assert.equal(labelDoc.root.children[0].children[0].marks[0].text,"C");
assert.equal(FiveDB.validate(labelDoc).markCount,3);
const explicitRows=[
  {key:[2,15,15],label:255,text:"@BTXT@77攻"},
  {key:[2,15,15,7,7],label:65,text:""},
];
const explicitRaw=[2,0,0,0];
for(const {key,label,text} of explicitRows){
  const v=new TextEncoder().encode(text);
  explicitRaw.push(key.length,0,...key,5+v.length,0,label,0,0,0,0,...v);
}
const explicit=Legacy.decode(Uint8Array.from(explicitRaw),"db");
assert.equal(explicit.root.marks.length,1);
assert.equal(explicit.root.marks[0].text,"攻");
// Actual YXDB eval fields: signed value, depth/bound (low two bits).
// These first two scores are present in Taraguchi.db.
function evalDB(rows){
  const raw=[rows.length,0,0,0];
  for(const {key,label=255,score=0,bound=3,text=""} of rows){
    const bytes=new TextEncoder().encode(text);
    raw.push(key.length,0,...key,5+bytes.length,0,label,score&255,(score>>8)&255,bound,0,...bytes);
  }
  return Legacy.decode(Uint8Array.from(raw),"db");
}
const scored=evalDB([
  {key:[2,15,15,7,7],score:-1059},
  {key:[2,15,15,7,7,6,6],score:837},
  {key:[2,15,15,7,7,6,7],score:837},
]);
assert.equal(scored.root.marks[0].text,"99%");
assert.equal(scored.root.children[0].marks.length,2);
assert.equal(scored.root.children[0].marks.every(m=>m.text==="1%"),true);
const preferred=evalDB([
  {key:[2,15,15],text:"@BTXT@77自訂"},
  {key:[2,15,15,7,7],score:-1059},
]);
assert.equal(preferred.root.marks.length,1);
assert.equal(preferred.root.marks[0].text,"自訂");
const inexact=evalDB([{key:[2,15,15]},{key:[2,15,15,7,7],score:800,bound:2}]);
assert.equal(inexact.root.marks.length,0);
const mate=evalDB([{key:[2,15,15]},{key:[2,15,15,7,7],label:119,score:-29996}]);
assert.equal(mate.root.marks[0].text,"w5");
const equal=evalDB([{key:[2,15,15]},{key:[2,15,15,7,7],score:0}]);
assert.equal(equal.root.marks[0].text,"50%");
assert.equal(FiveDB.decode(FiveDB.encode(scored)).root.children[0].marks[0].text,"1%");
console.log("Legacy record formats passed");
