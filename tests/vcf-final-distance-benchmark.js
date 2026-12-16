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
 const names=["production","C","P23","P5","P6","P5T1","P6T1","P5T12","P6T12","P23T12"];
 const instances={};
 // Separate builds, no runtime feature switch. Do not include initialization.
 for(const version of names){
  const h=createHarness(path.resolve(version),path.resolve("built",version));
  await h.call("init",{moduleURL:pathToFileURL(path.resolve("built",version,"vcf-bitboard-engine.js")).href,runSmokeCheck:false});
  await h.call("setGameRules",{rules:2});
  instances[version]=h;
 }

 // Prioritize distance-limited search, use four board orientations and
 // G/L/M, both TT sizes; exhaustive DFS is a secondary regression check.
 const cases=[];
 for(const variant of ["G","L","M"]) for(const ttExponent of [18,20])
   for(const orientation of [0,1,2,3])
     cases.push({label:"distance-"+variant+"-tt"+ttExponent+"-o"+orientation,orientation,mode:"distance",variant,names,ttExponent});
 for(const variant of ["G","L","M"])
   cases.push({label:"full-"+variant+"-tt20",orientation:0,mode:"full",variant,names,ttExponent:20});
 const summary={};
 const transform=(board,o)=> {
   const out=new Array(225).fill(0);
   for(let y=0;y<15;y++) for(let x=0;x<15;x++) {
     const [a,b]=o===0?[x,y]:o===1?[14-x,y]:o===2?[y,14-x]:[14-y,14-x];
     out[b*15+a]=board[y*15+x];
   }
   return out;
 };
 for(const c of cases){
   const request={arr:transform(makeHardBoard(false),c.orientation),color:1,rules:2,mode:"single",maxVCF:1,maxDepth:200,maxNode:2000001,ttExponent:c.ttExponent,distanceLimited:c.mode==="distance",totalNodeLimit:true};
   const times={},walls={};let proof;
   const warmups=1, trials=5;
   for(let trial=0;trial<warmups+trials;trial++){
     const off=(trial+cases.indexOf(c))%c.names.length;
     for(const version of c.names.slice(off).concat(c.names.slice(0,off))){
       const started=performance.now();
       const result=await instances[version].call("benchmarkFindVCF",{...request,variant:c.variant});
       const wall=performance.now()-started;
       const current=JSON.stringify([result.vcfCount,result.aborted,result.nodeCount,result.winMoves,result.maxPly,
         (result.searchAttempts||[]).map(x=>[x.name,x.nodes,x.found]),result.searchDiagnostics]);
       if(proof===undefined)proof=current;
       if(current!==proof)throw Error("proof or TT diagnostics differ: "+c.label+" "+version+" "+current+" "+proof);
       if(trial>=warmups){(times[version]??=[]).push(result.elapsedMs);(walls[version]??=[]).push(wall);}
       console.log("TRIAL",c.label,trial,version,result.nodeCount,result.elapsedMs,wall.toFixed(3));
     }
   }
   const med=arr=>{const v=arr.slice().sort((a,b)=>a-b);return (v[Math.floor((v.length-1)/2)]+v[Math.floor(v.length/2)])/2};
   const result=Object.fromEntries(c.names.map(v=>[v,{ms:med(times[v]),wall:med(walls[v]),samples:times[v]}]));
   console.log("MEDIAN",c.label,JSON.stringify(result));
   for(const [v,entry] of Object.entries(result)) { const s=summary[v]??={distance:0,full:0};s[c.mode]+=entry.ms; }
 }
 const ranking=Object.entries(summary).map(([v,s])=>({v,...s,distanceGain:100*(1-s.distance/summary.production.distance),fullGain:100*(1-s.full/summary.production.full)})).sort((a,b)=>a.distance-b.distance);
 console.log("FINAL_DISTANCE_RANKING",JSON.stringify(ranking));
 console.log("ALL_MATCHED_SEARCHES_IDENTICAL");
})().catch(e=>{console.error(e);process.exitCode=1});
