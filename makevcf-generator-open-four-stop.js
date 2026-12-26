"use strict";

// 統一多組型搜尋的使用者時間／節點限制，並提供可選的節點內支配剪枝：
// 同一盤面若已有直接五或活四勝法，只搜尋全部終局候選，
// 不再展開後面的單防死四分支。快速、嚴格模式共同適用。
(function initOpenFourStopOption(global) {
  if (global.__openFourStopOptionLoaded) return;
  global.__openFourStopOptionLoaded = true;

  const STORAGE_KEY = "vcf_stop_after_open_four";
  const CONTROL_ID = "vcf-stop-after-open-four";
  const PACKED_FLAG = 0x80000000;
  const OPEN_FOUR_FLAG = 0x40000000;
  const NODE_MASK = 0x000003ff;
  const LEGACY_UNLIMITED_NODES = 0xffffffff;

  function storageGet(key) {
    try {
      return global.localStorage?.getItem(key) ?? null;
    } catch (_) {
      return null;
    }
  }

  function storedEnabled() {
    return storageGet(STORAGE_KEY) === "1";
  }

  function control() {
    return global.document?.getElementById(CONTROL_ID) || null;
  }

  function enabled() {
    const input = control();
    return input ? input.checked : storedEnabled();
  }

  function selectedSearchLimits() {
    return {timeSeconds:0, nodeMillions:0};
  }

  function installControl() {
    const input = control();
    if (!input) return false;
    input.checked = storedEnabled();
    input.addEventListener("change", () => {
      try { global.localStorage?.setItem(STORAGE_KEY, input.checked ? "1" : "0"); } catch (_) {}
    });
    return true;
  }

  function isMultiSearch(param) {
    const mode = param?.mode ?? param?.searchMode;
    if (mode === "single" || Number(mode) === 0) return false;
    if (mode === "multi" || mode === "shortest" || Number(mode) > 0) return true;
    return Number(param?.maxVCF || 1) > 1;
  }

  function encodeLimits(value, useOpenFourFlag) {
    const encoded = control() || value === LEGACY_UNLIMITED_NODES ? PACKED_FLAG
      : (value & PACKED_FLAG) ? value : PACKED_FLAG | Math.min(NODE_MASK, Math.ceil((value || 0)/1000000));
    return ((encoded & ~OPEN_FOUR_FLAG) | (useOpenFourFlag ? OPEN_FOUR_FLAG : 0)) >>> 0;
  }

  function withOpenFourSetting(param) {
    if (!isMultiSearch(param)) return param;
    return { ...param, maxNode: encodeLimits(param?.maxNode, enabled()) };
  }

  if (typeof global.vcfRegisterEngineRequestProvider === "function") {
    global.vcfRegisterEngineRequestProvider("open-four-stop", (cmd, param) => (
      cmd === "findVCF" || cmd === "getLevelPoints"
        ? withOpenFourSetting(param || {})
        : param
    ), 40);
  }

  if (typeof global.vcfRegisterBusyHook === "function") {
    global.vcfRegisterBusyHook("open-four-stop", value => {
      const input = control();
      if (input) input.disabled = Boolean(value);
    });
  }

  if (typeof genRegisterFindRequestProvider === "function") {
    genRegisterFindRequestProvider("open-four-stop", request => {
      const options = request.options || {};
      if (!isMultiSearch({ ...options, maxVCF: request.maxVCF })) return request;
      return {
        ...request,
        options: {
          ...options,
          maxNode: encodeLimits(options.maxNode, enabled()),
        },
      };
    }, 40);
  }

  if (typeof genRegisterBusyHook === "function") {
    genRegisterBusyHook("open-four-stop", {
      after(value) {
        const input = control();
        if (input) input.disabled = Boolean(value);
      },
    });
  }

  global.vcfStopAfterOpenFourEnabled = enabled;
  global.vcfGetSearchLimitSnapshot = selectedSearchLimits;
  global.vcfEncodeCurrentMultiLimits = value => encodeLimits(value, enabled());

  installControl();
})(window);