"use strict";
// A single WASI reactor, shared by all lanes. Only the coordinator handles searches.
let engine, memory, board, threads, nextId = 1;
function initialize(msg) {
  const { mod, tid, arg } = msg;
  memory = msg.memory;
  const imports = {
    env: { memory },
    wasi: { "thread-spawn": start => {
      const id = ++nextId;
      self.postMessage({ spawn: true, arg: start, tid: id });
      return id;
    }},
    wasi_snapshot_preview1: {
      clock_time_get(clock, precision, address) {
        new DataView(memory.buffer).setBigUint64(address, BigInt(Math.floor(performance.now()*1e6)), true);
        return 0;
      },
      random_get(address, length) {
        new Uint8Array(memory.buffer, address, length).set(globalThis.crypto.getRandomValues(new Uint8Array(length)));
        return 0;
      },
      sched_yield: () => 0,
      proc_exit(code) { throw Error("WASI exit " + code); },
      fd_close: () => 8, fd_seek: () => 8, fd_write: () => 8,
    },
  };
  engine = new WebAssembly.Instance(mod, imports).exports;
  if (tid) return engine.wasi_thread_start(tid, arg);
  engine._initialize();
  threads = msg.threads;
  board = engine.initPool(threads, msg.exponent);
  if (!board) throw Error("平行引擎初始化失敗");
  self.postMessage({ ready: true });
}
function search(q) {
  const start = performance.now();
  if (q.arr?.length < 225 || !Array.from(q.arr.slice(0,225)).every(v=>Number.isInteger(v) && v>=0 && v<=2) ||
      ![1,2].includes(q.color) || ![0,1,2].includes(q.rules) ||
      !Number.isInteger(q.maxNode) || q.maxNode<1 || q.maxNode>0xffffffff) throw Error("無效的搜尋資料");
  new Uint8Array(memory.buffer, board, 225).set(q.arr.slice(0,225));
  const searchAttempts = [];
  let nodeCount = 0, maxPly = 0, aborted = false, winMoves = [];
  for (let phase = q.distanceLimited ? 0 : 3; phase <= 3; phase++) {
    const unlimited = q.maxNode === 0xffffffff;
    let cap = !unlimited && q.distanceLimited ? [10000000, 20000000, 80000000, 160000000][phase] : q.maxNode;
    if (!unlimited && q.totalNodeLimit) cap = Math.min(cap, q.maxNode - nodeCount);
    if (cap <= 0) { aborted = true; break; }
    const address = engine.solve(q.color, q.rules, phase, +!!q.simplify, q.maxDepth, cap);
    if (!address) throw Error("平行搜尋參數無效");
    const [nodes, ply, limited, route, length] = new Uint32Array(memory.buffer, address, 5);
    nodeCount += nodes;
    maxPly = Math.max(maxPly, ply);
    aborted = !!limited;
    searchAttempts.push({name:phase===3?"原始完整 DFS":"距離試探 "+(phase+1),nodes,found:!!length});
    if (length) {
      winMoves = [Array.from(new Uint8Array(memory.buffer, route, length))];
      break;
    }
  }
  const elapsedMs = performance.now()-start;
  self.postMessage({result:{nodeCount,elapsedMs,nodesPerSecond:nodeCount*1000/Math.max(.001,elapsedMs),
    aborted,threads,winMoves,maxPly,vcfCount:winMoves.length,searchAttempts,distanceLimited:q.distanceLimited}});
}
self.onmessage = ({data}) => {
  try { if (data.mod) initialize(data); else search(data); }
  catch (e) { self.postMessage({error:String(e.message||e)}); }
};
