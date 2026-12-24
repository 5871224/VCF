const { Worker, isMainThread, parentPort } = require("node:worker_threads");
const fs = require("node:fs");
const assert = require("node:assert/strict");
if (!isMainThread) {
  global.crypto ||= require("node:crypto").webcrypto;
  global.self = {postMessage:m=>parentPort.postMessage(m)};
  require("../rapfi/vcf-smp-worker.js");
  parentPort.on("message",data=>self.onmessage({data}));
} else {
  const mod = new WebAssembly.Module(fs.readFileSync(".cache/vcf-bitboard-engine/vcf-bitboard-engine-smp.wasm"));
  const memory = new WebAssembly.Memory({initial:3072,maximum:16384,shared:true});
  const threads = 6, exponent = 20;
  const workers = [];
  function spawn(extra) {
    const w = new Worker(__filename);
    workers.push(w);
    w.on("message",m=>{
      if(m.error) throw Error(m.error);
      if(m.spawn) spawn(m);
      if(m.ready) next();
      if(m.result) receive(m.result);
    });
    w.postMessage({mod,memory,threads,exponent,...extra});
  }
  const arr=Array(225).fill(0);
  for (let i=109;i<113;i++)arr[i]=1;
  const cases = process.argv[2] ? fs.readFileSync(process.argv[2],"utf8").trim().split("\n").map(l=>{
    const [id,color,b]=l.split(/\s+/);return {id,color:+color,arr:[...b].map(Number),distanceLimited:true};
  }) : [{arr,color:1,distanceLimited:true},{arr,color:1,distanceLimited:false},
    {arr:Array(225).fill(0),color:2,distanceLimited:true,empty:true}];
  let index=0;
  function next(){
    workers[0].postMessage({rules:2,maxDepth:200,maxNode:20000000,...cases[index]});
  }
  function receive(r){
    const c=cases[index++];
    assert.equal(r.threads,threads);
    assert.equal(r.vcfCount,c.empty?0:1);
    if(c.empty)assert.equal(r.searchAttempts.length,4);
    else if(!c.id)assert.ok([108,113].includes(r.winMoves[0][0]));
    else console.log(0,c.id,r.nodeCount,r.searchAttempts.length,r.winMoves[0].length,r.winMoves[0].join(","),r.elapsedMs);
    if(index<cases.length)next();
    else workers.forEach(w=>w.terminate());
  }
  spawn({});
}
