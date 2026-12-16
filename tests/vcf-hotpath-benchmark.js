"use strict";

const fs = require("fs");
const path = require("path");
const vm = require("vm");
const { performance } = require("perf_hooks");
const { pathToFileURL, fileURLToPath } = require("url");

function createHarness(root,engineDir) {
const engineScript=path.join(engineDir,"vcf-bitboard-engine.js");
const callbacks = new Map();
const context = {
  console, performance, URL, Uint8Array, Uint16Array, Uint32Array, DataView,
  ArrayBuffer, Math, Number, Boolean, String, Set, Map, Promise, Error, Object,
  Array, parseInt, setTimeout, clearTimeout,
};
context.self = context;
context.self.postMessage = message => callbacks.get(message.id)?.(message);
context.self.importScripts = url => {
  context.self.VCFBitboardModule = require(fileURLToPath(url));
};
vm.createContext(context);
vm.runInContext(
  fs.readFileSync(path.join(root, "rapfi/vcf-bitboard-worker.js"), "utf8"),
  context,
  { filename: "vcf-bitboard-worker.js" },
);

let nextId = 1;
async function call(type, data, onProgress) {
  const id = nextId++;
  const response = new Promise(resolve => callbacks.set(id, message => {
    if (message.progress === "paused") {
      onProgress?.(message.result, id);
      return;
    }
    resolve(message);
  }));
  context.self.onmessage({ data: { id, type, data } });
  const message = await response;
  callbacks.delete(id);
  if (!message.ok) throw new Error(message.error || `${type} failed`);
  return message.result;
}

return {call, context};
}
const hardBlack = "G15 J15 O15 B14 F14 L14 M14 A13 G13 J12 M12 O12 P12 P11 C10 H10 P9 A8 C8 H8 N8 F7 P7 A6 L6 L5 A4 C4 K4 O4 F3 B2 C2 F2 L2 N2 O2 E1 G1 J1 O1".split(" ");
const hardWhite = "A15 D15 F15 M15 N15 A14 C14 E14 H14 K14 C13 D13 L13 A12 A11 K11 A10 K10 A9 G8 K8 L7 M7 B6 C6 F6 H6 K6 B5 M5 G4 P4 D3 J3 K3 H2 J2 P2 B1 M1 N1".split(" ");
function makeHardBoard(mirror) {
  const hardBoard = new Array(225).fill(0);
  for (const [color, stones] of [[1, hardBlack], [2, hardWhite]]) {
    for (const point of stones) {
      const x = "ABCDEFGHJKLMNOP".indexOf(point[0]);
      const y = 15 - Number(point.slice(1));
      hardBoard[y * 15 + (mirror ? 14 - x : x)] = color;
    }
  }
  return hardBoard;
}

(async()=>{
 const instances={};
 for(const version of ["old","new"]){
  const h=createHarness(path.resolve(version),path.resolve("built",version));
  await h.call("init",{moduleURL:pathToFileURL(path.resolve("built",version,"vcf-bitboard-engine.js")).href,runSmokeCheck:false});
  await h.call("setGameRules",{rules:2});
  const selfTest=vm.runInContext("moduleInstance.cwrap(\"vcfBbSearchV2SelfTest\", \"number\", [])()", h.context);
  if(selfTest!==0) throw Error(version+" search self-test: "+selfTest);
  instances[version]=h;
 }
 for(const mirror of [false,true]){
  for(const mode of ["distance","full"]){
   const request={arr:makeHardBoard(mirror),color:1,rules:2,mode:"single",maxVCF:1,maxDepth:200,maxNode:2000001,ttExponent:18,distanceLimited:mode==="distance",totalNodeLimit:true};
   const pairs=[["old","G"],["new","G"],["old","L"],["new","L"],["old","M"],["new","M"]];
   let proof;const times={};
   for(let trial=0;trial<8;trial++){
    const off=trial%pairs.length;
    for(const [version,variant] of pairs.slice(off).concat(pairs.slice(0,off))){
      const result=await instances[version].call("benchmarkFindVCF",{...request,variant});
      const key=version+"-"+variant;
      const current=JSON.stringify([result.vcfCount,result.aborted,result.nodeCount,result.winMoves,result.maxPly]);
      if(proof===undefined)proof=current;
      if(current!==proof)throw Error("proof differs "+key+" "+current+" "+proof);
      if(trial>0)(times[key]??=[]).push(result.elapsedMs);
      console.log("REG_TRIAL",mirror,mode,trial,key,result.nodeCount,result.elapsedMs);
    }
   }
   const med=arr=>arr.sort((a,b)=>a-b)[3];
   console.log("REG_MEDIAN",mirror,mode,JSON.stringify(Object.fromEntries(Object.entries(times).map(([k,v])=>[k,med(v)]))));
  }
 }
})().catch(e=>{console.error(e);process.exitCode=1});
