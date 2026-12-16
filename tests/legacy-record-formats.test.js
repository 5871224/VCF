"use strict";
const assert=require("node:assert/strict");
const FiveDB=require("../rapfi/5db-format.js");
const Legacy=require("../rapfi/vcf-legacy-record-formats.js");
const node=(move=-1,stone=0,text="",marks=[],children=[])=>({move,stone,text,marks,children});
const doc={width:15,height:15,mode:"record",nextSide:1,title:"題目",board:Array(225).fill(0),currentPath:[0],root:node(-1,0,"",[],[node(112,1,"黑棋",[{type:"text",x:8,y:7,text:"A",color:2},{type:"circle",x:4,y:4,color:1,filled:true}],[node(113,2,"分支一"),node(98,2,"分支二")])])};
const snapshot=JSON.stringify(doc);
for(const format of ["db","lib"]){
  const data=Legacy.encode(doc,format,2),out=Legacy.decode(data,format);
  FiveDB.validate(out);
  assert.equal(out.root.children.length,1);
  assert.equal(out.root.children[0].text,"黑棋");
  assert.equal(out.root.children[0].children.length,2);
  assert.equal(out.root.children[0].marks.some(m=>m.type==="circle"),false);
  assert.equal(out.root.children[0].marks.some(m=>m.type==="text"&&m.text==="A"),true);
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
console.log("Legacy record formats passed");
