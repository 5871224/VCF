"use strict";

for (const [id, kind, color] of [
  ["btn-fast-vcf", "single"],
  ["btn-add-black", "add", 1],
  ["btn-add-white", "add", 2],
]) {
  document.getElementById(id).addEventListener("click", () => {
    const arr = window._getArr();
    if (!arr.slice(0, 225).some(v => v > 0)) return setStatus("請先擺好棋型");
    window.vcfRunSearch(kind, arr, color ?? getAColor());
  });
}

document.getElementById("btn-multi-vcf").addEventListener("click", event => {
  window.vcfRunSearch("multi", { event, arr: window._getArr(), color: getAColor() });
});
