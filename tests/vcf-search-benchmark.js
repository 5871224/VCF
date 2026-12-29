"use strict";

// Repro benchmark for the two BD1 VCF search engines. Corpus rows are
// {id, attacker, board}; private problem-bank exports must stay outside Git.
const crypto = require("node:crypto");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");
const { performance } = require("node:perf_hooks");
const { isMainThread, parentPort, Worker, workerData } = require("node:worker_threads");
const { pathToFileURL, fileURLToPath } = require("node:url");

function parseArgs(argv) {
  const result = {};
  for (let i = 0; i < argv.length; i++) {
    if (!argv[i].startsWith("--")) continue;
    const key = argv[i].slice(2);
    const next = argv[i + 1];
    result[key] = next == null || next.startsWith("--") ? "true" : next;
    if (result[key] === next) i++;
  }
  return result;
}

if (!isMainThread && workerData?.smpChild) {
  const { wasmModule, memory, tid, arg } = workerData;
  const imports = {
    env: { memory },
    wasi: { "thread-spawn": () => { throw new Error("nested thread spawn"); } },
    wasi_snapshot_preview1: {
      clock_time_get(clock, precision, address) {
        new DataView(memory.buffer).setBigUint64(
          address, BigInt(Math.floor(performance.now() * 1e6)), true,
        );
        return 0;
      },
      random_get(address, length) {
        crypto.randomFillSync(new Uint8Array(memory.buffer, address, length));
        return 0;
      },
      sched_yield: () => 0,
      proc_exit(code) { throw new Error("WASI exit " + code); },
      fd_close: () => 8,
      fd_seek: () => 8,
      fd_write: () => 8,
    },
  };
  new WebAssembly.Instance(wasmModule, imports).exports.wasi_thread_start(tid, arg);
} else {
  const root = path.resolve(__dirname, "..");
  const args = parseArgs(process.argv.slice(2));
  const corpusPath = path.resolve(args.corpus || "");
  const corpus = JSON.parse(fs.readFileSync(corpusPath, "utf8"));
  const ttExponent = Number(args.tt || 256);
  const maxNode = Number(args["max-node"] || 0xffffffff);
  const maxDepth = Number(args["max-depth"] || 200);
  const distanceLimited = args["distance-limited"] === "true";
  const runs = Math.max(1, Number(args.runs || 1));
  const threads = Math.max(1, Number(args.threads || 6));
  const mode = args.mode || (args.wasm ? "smp" : "single");

  const median = values => values.slice().sort((a, b) => a - b)[Math.floor(values.length / 2)];
  const boardArray = item => Array.from(item.board, Number);
  const canonicalBoard = board => {
    const rows = Array.from({length: 15}, (_, y) =>
      Array.from({length: 15}, (_, x) => board[y * 15 + x]));
    const variants = [];
    for (let rotation = 0; rotation < 4; rotation++) {
      const rotated = rows[0].map((_, x) => rows.map(row => row[x]).reverse());
      rows.splice(0, 15, ...rotated);
      variants.push(rows.flat().join(""));
      variants.push(rows.map(row => row.slice().reverse()).flat().join(""));
    }
    return variants.sort()[0];
  };
  const outputBoard = (item, route) => {
    const board = boardArray(item);
    let side = Number(item.attacker);
    for (const index of route) {
      if (!Number.isInteger(index) || index < 0 || index >= 225 || board[index] !== 0)
        return null;
      board[index] = side;
      side = 3 - side;
    }
    return `${Number(item.attacker)}:2:${canonicalBoard(board)}`;
  };

  function createSingleClient(engineDir) {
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
    async function call(type, data) {
      const id = nextId++;
      const response = new Promise(resolve => callbacks.set(id, resolve));
      context.self.onmessage({ data: { id, type, data } });
      const message = await response;
      callbacks.delete(id);
      if (!message.ok) throw new Error(message.error || `${type} failed`);
      return message.result;
    }
    return {
      call,
      async init() {
        await call("init", {
          moduleURL: pathToFileURL(path.join(path.resolve(engineDir), "vcf-bitboard-engine.js")).href,
          runSmokeCheck: false,
        });
        await call("setGameRules", { rules: 2 });
      },
    };
  }

  async function runSingle(engineDir) {
    const client = createSingleClient(engineDir);
    await client.init();
    const request = item => ({
      arr: boardArray(item),
      color: Number(item.attacker),
      rules: 2,
      mode: "single",
      simplify: false,
      pruning: "strict",
      ttExponent,
      distanceLimited,
      maxVCF: 1,
      maxDepth,
      maxNode,
    });
    for (let i = 0; i < 3; i++) await client.call("findVCF", request(corpus[0]));
    const measured = [];
    for (let run = 0; run < runs; run++) {
      const rows = [];
      for (const item of corpus) {
        const started = performance.now();
        const result = await client.call("findVCF", request(item));
        const wallMs = performance.now() - started;
        const route = result.winMoves?.[0] || [];
        let valid = false;
        if (route.length) {
          valid = (await client.call("isVCF", {
            arr: boardArray(item), color: Number(item.attacker), rules: 2,
            moves: route, maxNode: 500000,
          })).valid;
        }
        rows.push({
          id: item.id, found: Boolean(result.vcfCount), aborted: Boolean(result.aborted),
          valid, nodeCount: result.nodeCount, engineMs: result.elapsedMs, wallMs,
          ttProbes: Number(result.searchDiagnostics?.probes || 0),
          ttHits: Number(result.searchDiagnostics?.hits || 0),
          ttWrites: Number(result.searchDiagnostics?.writes || 0),
          ttReplacements: Number(result.searchDiagnostics?.replacements || 0),
          output: route.length ? outputBoard(item, route) : null,
        });
      }
      measured.push(rows);
    }
    return { client, measured };
  }

  async function runSmp(wasmPath, validatorDir) {
    const wasmModule = new WebAssembly.Module(fs.readFileSync(path.resolve(wasmPath)));
    const memory = new WebAssembly.Memory({initial: 3072, maximum: 32768, shared: true});
    const workers = [];
    let nextId = 1;
    const imports = {
      env: { memory },
      wasi: {
        "thread-spawn": start => {
          const tid = ++nextId;
          workers.push(new Worker(__filename, {
            workerData: {smpChild: true, wasmModule, memory, tid, arg: start},
          }));
          return tid;
        },
      },
      wasi_snapshot_preview1: {
        clock_time_get(clock, precision, address) {
          new DataView(memory.buffer).setBigUint64(
            address, BigInt(Math.floor(performance.now() * 1e6)), true,
          );
          return 0;
        },
        random_get(address, length) {
          crypto.randomFillSync(new Uint8Array(memory.buffer, address, length));
          return 0;
        },
        sched_yield: () => 0,
        proc_exit(code) { throw new Error("WASI exit " + code); },
        fd_close: () => 8,
        fd_seek: () => 8,
        fd_write: () => 8,
      },
    };
    const instance = new WebAssembly.Instance(wasmModule, imports);
    const engine = instance.exports;
    engine._initialize();
    const boardAddress = engine.initPool(threads, ttExponent);
    if (!boardAddress) throw new Error("initPool failed");
    const cells = new Uint8Array(memory.buffer, boardAddress, 225);
    const solve = (item, cap, phase) => {
      cells.set(boardArray(item));
      const started = performance.now();
      const address = engine.solve(Number(item.attacker), 2, phase, 0, maxDepth, cap >>> 0);
      const elapsedMs = performance.now() - started;
      const words = new Uint32Array(memory.buffer, address, 5);
      const route = words[3] && words[4]
        ? Array.from(new Uint8Array(memory.buffer, words[3], words[4])) : [];
      return {found: Boolean(route.length), aborted: Boolean(words[2]),
        nodeCount: words[0], elapsedMs, route};
    };
    for (let i = 0; i < 3; i++) solve(corpus[0], maxNode, distanceLimited ? 0 : 3);
    const validator = validatorDir ? createSingleClient(validatorDir) : null;
    if (validator) await validator.init();
    const measured = [];
    for (let run = 0; run < runs; run++) {
      const rows = [];
      for (const item of corpus) {
        let nodeCount = 0, engineMs = 0, wallMs = 0, aborted = false, route = [];
        for (let phase = distanceLimited ? 0 : 3; phase <= 3; phase++) {
          const cap = distanceLimited && maxNode !== 0xffffffff
            ? [10000000, 20000000, 60000000, 160000000][phase] : maxNode;
          const result = solve(item, cap, phase);
          nodeCount += result.nodeCount;
          engineMs += result.elapsedMs;
          wallMs += result.elapsedMs;
          aborted = result.aborted;
          if (result.found) { route = result.route; break; }
        }
        let valid = null;
        if (route.length && validator) {
          valid = (await validator.call("isVCF", {
            arr: boardArray(item), color: Number(item.attacker), rules: 2,
            moves: route, maxNode: 500000,
          })).valid;
        }
        rows.push({
          id: item.id, found: Boolean(route.length), aborted, valid,
          nodeCount, engineMs, wallMs, output: route.length ? outputBoard(item, route) : null,
        });
      }
      measured.push(rows);
    }
    return {
      validator,
      measured,
      async close() { await Promise.all(workers.map(worker => worker.terminate())); },
    };
  }

  (async () => {
    const result = mode === "smp"
      ? await runSmp(args.wasm, args["validator-engine-dir"])
      : await runSingle(args["engine-dir"]);
    const summaries = result.measured.map(rows => {
      const outputs = rows.map(row => row.output).filter(Boolean);
      const uniqueOutputs = new Set(outputs).size;
      const nodes = rows.reduce((sum, row) => sum + row.nodeCount, 0);
      const engineMs = rows.reduce((sum, row) => sum + row.engineMs, 0);
      const wallMs = rows.reduce((sum, row) => sum + row.wallMs, 0);
      return {
        positions: rows.length,
        found: rows.filter(row => row.found).length,
        aborted: rows.filter(row => row.aborted).length,
        invalidRoutes: rows.filter(row => row.found && row.valid === false).length,
        uniqueOutputBoards: uniqueOutputs,
        duplicateOutputBoards: outputs.length - uniqueOutputs,
        nodeCount: nodes,
        ttProbes: rows.reduce((total, row) => total + row.ttProbes, 0),
        ttHits: rows.reduce((total, row) => total + row.ttHits, 0),
        ttWrites: rows.reduce((total, row) => total + row.ttWrites, 0),
        ttReplacements: rows.reduce((total, row) => total + row.ttReplacements, 0),
        engineMs,
        wallMs,
        nodesPerSecond: engineMs > 0 ? nodes * 1000 / engineMs : 0,
        uniqueBoardsPerSecond: wallMs > 0 ? uniqueOutputs * 1000 / wallMs : 0,
        rssBytes: process.memoryUsage().rss,
      };
    });
    const payload = {
      mode, corpus: corpusPath, ttExponent, maxNode, maxDepth, distanceLimited, threads, runs,
      runtime: { node: process.version, platform: process.platform, arch: process.arch },
      summaries,
      median: {
        engineMs: median(summaries.map(row => row.engineMs)),
        wallMs: median(summaries.map(row => row.wallMs)),
        nodesPerSecond: median(summaries.map(row => row.nodesPerSecond)),
        uniqueBoardsPerSecond: median(summaries.map(row => row.uniqueBoardsPerSecond)),
      },
    };
    if (args.output) fs.writeFileSync(path.resolve(args.output), JSON.stringify(payload, null, 2) + "\n");
    else process.stdout.write(JSON.stringify(payload, null, 2) + "\n");
    await result.close?.();
  })().catch(error => {
    console.error(error);
    process.exitCode = 1;
  });
}
