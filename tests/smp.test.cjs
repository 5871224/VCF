const { Worker, isMainThread, parentPort } = require("node:worker_threads");
const fs = require("node:fs");
const assert = require("node:assert/strict");
if (!isMainThread) {
  global.crypto ||= require("node:crypto").webcrypto;
  global.self = {postMessage:m=>parentPort.postMessage(m)};
  require("../rapfi/vcf-smp-worker.js");
  parentPort.on("message",data=>self.onmessage({data}));
} else {
  // Exercise real worker scheduling (mock the ABI to avoid expensive cap-sized searches).
  const vm = require("node:vm");
  const context = vm.createContext({ performance, self: { postMessage() {} } });
  vm.runInContext(fs.readFileSync("rapfi/vcf-smp-worker.js", "utf8"), context);
  const caps = [];
  context.mockMemory = new WebAssembly.Memory({initial: 1});
  context.mockEngine = { solve(color, rules, phase, simplify, depth, cap) {
    caps.push([phase, cap]);
    new Uint32Array(context.mockMemory.buffer, 256, 5).set([cap, 1, 1, 0, 0]);
    return 256;
  }};
  vm.runInContext("engine=mockEngine; memory=mockMemory; board=0; threads=6",context);
  for (const [distanceLimited, totalNodeLimit, maxNode, expected] of [
    [true,true,0xffffffff,[[0,0xffffffff],[1,0xffffffff],[2,0xffffffff],[3,0xffffffff]]],
    [true,false,5000000,[[0,10000000],[1,20000000],[2,80000000],[3,160000000]]],
    [true,true,100000000,[[0,10000000],[1,20000000],[2,70000000]]],
    [true,true,200000000,[[0,10000000],[1,20000000],[2,80000000],[3,90000000]]],
    [false,false,5000000,[[3,5000000]]],
  ]) {
    caps.length=0;
    context.query={arr:Array(225).fill(0),color:1,rules:2,maxDepth:200,distanceLimited,totalNodeLimit,maxNode};
    vm.runInContext("search(query)",context);
    assert.deepEqual(caps,expected);
  }
  const mod = new WebAssembly.Module(fs.readFileSync(".cache/vcf-bitboard-engine/vcf-bitboard-engine-smp.wasm"));
  const memory = new WebAssembly.Memory({initial:3072,maximum:32768,shared:true});
  // Check the SIMD probe chain, resizing, stage resets and complete route in Wasm.
  const regression = process.argv[2] === "--single-097";
  if (!process.argv[2]) {
    require("node:child_process").execFileSync(process.execPath, [__filename, "--single-097"],
      {stdio:"inherit"});
  }
  const threads = regression ? 1 : 6, exponent = regression ? 256 : 1024;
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
  const pair = Array(225).fill(0);
  for (const i of [109,110,111,82,97]) pair[i]=1;
  pair[108]=2;
  const cases = regression ? [{
    arr: [..."001010120010101210000021020010200000000200101200000000200000110010000000001000020002000000020202000000000000000010200200100000200001000001222102100000000000010002121010000000001020100002212200000022100000200002011102000100002"].map(Number),
    color:1, distanceLimited:true
  }] : process.argv[2] ? fs.readFileSync(process.argv[2],"utf8").trim().split("\n").map(l=>{
    const [id,color,b]=l.split(/\s+/);return {id,color:+color,arr:[...b].map(Number),distanceLimited:true};
  }) : [{arr:pair,color:1,distanceLimited:false,pair:true},
    {arr:pair,color:1,distanceLimited:true,pair:true},{arr,color:1,distanceLimited:true},{arr,color:1,distanceLimited:false},
    {arr:Array(225).fill(0),color:2,distanceLimited:true,empty:true},
    ...Array.from({length:130},()=>({arr:pair,color:1,distanceLimited:false,pair:true}))];
  let index=0;
  function next(){
    workers[0].postMessage({rules:2,maxDepth:200,maxNode:20000000,...cases[index]});
  }
  function receive(r){
    const c=cases[index++];
    assert.equal(r.threads,threads);
    assert.equal(r.vcfCount,c.empty?0:1);
    if (regression) {
      assert.equal(r.nodeCount, 25693773);
      assert.equal(r.searchAttempts.length, 3);
      assert.deepEqual(r.winMoves[0], [58,26,59,29,56,70,57,55,72,27,86,100,214,210,87,102,3,5,1,0,46,31,150,182,32,18,62,63,47,17,92,77,78,106,36,50,104,89,88,40,85,84,73,43,101,115,11,13,48,80,34,20,90,76,35,33,37,38,165,135,105,75,19,49,51,67,66,21,69,53,81,96,118,103,65,9,71,41,113,99,110,94,97,129,109,111,127,142,169,155,121,153,123,151,122,124,152,107,168,167,125,173,184,136,199,154,200,216,202,201,172,217,156,170,160,128,158,159,192,208,130,116,132,146,134,133,149,119,194,179,190,148,193,191,177,147,175,145,222,207,220,205,206,174,221]);
      console.log("097 verified: 25,693,773 nodes, 145 moves");
    } else if(c.empty)assert.equal(r.searchAttempts.length,4);
    else if(c.pair) {
      assert.deepEqual(r.winMoves[0].slice(0,2),[112,113]);
      assert.ok([67,127].includes(r.winMoves[0][2]));
    } else if(!c.id)assert.ok([108,113].includes(r.winMoves[0][0]));
    else console.log(0,c.id,r.nodeCount,r.searchAttempts.length,r.winMoves[0].length,r.winMoves[0].join(","),r.elapsedMs);
    if(index<cases.length)next();
    else workers.forEach(w=>w.terminate());
  }
  spawn({});
}
