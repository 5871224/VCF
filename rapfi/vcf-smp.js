"use strict";
(() => {
  const select = document.getElementById("vcf-smp-threads");
  if (!select) return;
  const base = new URL(document.currentScript.src);
  const asset = name => new URL(name + base.search, base);
  const limit = Math.min(8, navigator.hardwareConcurrency || 1);
  const auto = Math.min(6, limit);
  select.add(new Option("自動（" + auto + "）", "0"));
  for (let n=1; n<=limit; n++) select.add(new Option(n, n));
  try {
    select.value = localStorage.getItem("vcf_smp_threads") || "0";
    if (!select.value) select.value = "0";
  } catch {}
  select.onchange = () => {
    try { localStorage.setItem("vcf_smp_threads", select.value); } catch {}
  };
  let compiled;
  function moduleOnce() {
    return compiled ||= fetch(asset("engine/vcf-bitboard-engine-smp.wasm"))
      .then(r => {
        if (!r.ok) throw Error("新版引擎下載失敗 " + r.status);
        return r.arrayBuffer();
      }).then(bytes => WebAssembly.compile(bytes))
      .catch(e => { compiled = null; throw e; });
  }
  function pool() {
    let current;
    function close(error = new DOMException("已停止新版搜尋", "AbortError")) {
      if (!current) return false;
      const p = current;
      current = null;
      clearTimeout(p.timer);
      p.workers.forEach(w => w.terminate());
      p.reject?.(error);
      return !!p.reject;
    }
    function search(query) {
      return new Promise((resolve,reject) => {
        if (!window.crossOriginIsolated || typeof SharedArrayBuffer === "undefined")
          throw Error("瀏覽器未啟用共用記憶體，請改用原「速找 VCF」");
        if (current?.reject) throw Error("新版搜尋執行中");
        const threads = query.threads || Number(select.value) || auto;
        const exponent = query.ttExponent;
        const key = threads + "/" + exponent;
        if (current?.key !== key) close();
        const p = current ||= {key,workers:[]};
        Object.assign(p,{resolve,reject});
        const fail = e => { if (current===p) close(e); };
        if (p.workers.length) {
          try { p.workers[0].postMessage(query); } catch(e) { fail(e); }
          return;
        }
        p.timer = setTimeout(() => fail(Error("新版引擎啟動逾時")),30000);
        moduleOnce().then(mod => {
          if (current!==p) return;
          const memory = new WebAssembly.Memory({initial:3072,maximum:16384,shared:true});
          function spawn(extra) {
            const worker = new Worker(asset("vcf-smp-worker.js"));
            p.workers.push(worker);
            worker.onerror = e => fail(Error(e.message || "新版執行緒無法啟動"));
            worker.onmessageerror = () => fail(Error("新版執行緒通訊失敗"));
            worker.onmessage = ({data}) => {
              if (current!==p) return;
              try {
                if (data.error) throw Error(data.error);
                if (data.spawn) spawn(data);
                if (data.ready) { clearTimeout(p.timer); worker.postMessage(query); }
                if (data.result) {
                  clearTimeout(p.timer);
                  p.resolve(data.result);
                  p.resolve = p.reject = null;
                }
              } catch(e) { fail(e); }
            };
            worker.postMessage({mod,memory,threads,exponent,...extra});
          }
          spawn({});
        }).catch(fail);
      });
    }
    return {search,close};
  }
  window.VCFSmp = {manual:pool(),batch:pool(), count:()=>Number(select.value)||auto};
})();
