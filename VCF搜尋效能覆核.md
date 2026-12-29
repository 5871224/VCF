# BD1「速找 VCF／速找 VCF 新」效能覆核

## 1. 基準與範圍

- 線上 `/BD1/deployment.json` 的 revision 為 `d0ababb48368a7090053d190bf947362fbe38011`，與本次工作分支起點 `main` 相同。
- 測試語料經使用者指定，只取 BD1 私人通道裡兩個 VCF 系列，共 1,081 筆。此語料留在本機忽略目錄，不提交到 Git。
- 1,081 筆依「攻方＋225 格完整盤面」去重，並以八個旋轉／鏡射檢查，共 656 個唯一盤面；重複列 425 筆（39.3%）。黑白不互換、不做平移。
- 從 656 個可解盤面依原版節點數分成 `<1k`、`1k～10k`、`10k～50k`、`50k～200k`、`200k+` 五層，每層以盤面 SHA-256 選 16 題，共 80 題；80 題兩兩不同。
- 預設參數：規則 2（有禁）、深度 200、節點無限、不精簡、距離限制關閉。舊版預設同型表 256 MB；新版改測 64 MB。多緒版用 6 緒。
- 時間以引擎回報的搜尋毫秒為主，另記 Worker／JS 總時間；節點/秒只作輔助。每條輸出另用原版引擎重跑獨立路線驗證。

硬體：Intel i7-1360P（12 核 16 緒）、32 GB RAM、Windows；Node 22.20、Emscripten 3.1.74、WASI SDK 24。桌面同時有其他程式，因此在同一次工作階段先後重跑原版與修改版，取中位數。

## 2. 呼叫鏈逐檔覆核

| 檔案 | 覆核行號／函式 | 結論 |
|---|---|---|
| `index.html` | 1340–1358、1595–1596、4815–4843 及工作台資料層 | 兩個按鈕、同型表選單、版本化載入與 5DB 盤面轉換；已將資產版本升為 `20261229-vcf-speed`，新增 64 MB 選項。 |
| `rapfi/rapfi-bitboard-dashboard.js` | 1–96、129–321 | 舊按鈕走 `engine.findVCF`；新按鈕走 `VCFSmp.manual.search`。兩者共用規則、分析色、精簡與距離選項；只改預設容量。 |
| `rapfi/vcf-bitboard-main.js` | 1–476 | RPC Worker、規則快取、`findVCF` 參數轉送、掃點表容量分配；補上 64 MB 與較小預設。 |
| `rapfi/vcf-bitboard-worker.js` | 1–340、892–1130 | 舊 Worker 的 `findVCF`、診斷、距離階段、停止／暫停與結果複製；移除每次固定清空 14 KB 輸出緩衝。 |
| `rapfi/vcf-smp.js`、`vcf-smp-worker.js` | 全檔 | 新版 Worker Pool、SharedArrayBuffer、階段預算、結果回傳；未改協議，沿用同一資源版本。 |
| `rapfi/vcf-smp.cpp` | 全檔 | 執行緒池、每 512 節點內停止檢查、預算分配、六階段中繼；新增 64 MB 容量。 |
| `rapfi/vcf-smp-table.inc` | 全檔 | 共享 J8 表、分片鎖、成長、世代槽位與 lane 排序；消除每題整表清除與重複排序，lane 權重改直接對應。 |
| `rapfi/vcf-bitboard-search-v2.cpp` | 全檔入口與自測 | ABI、距離／多組／最短分流、所有搜尋自測；新增容量 64、增量載入與候選排序參考比對。 |
| `rapfi/vcf-bitboard-search-fast-part1.inc` | Board、WindowTable、Position、PairTable、`load` | 建立盤面狀態；根盤面改由棋子反推窗口計數，不再逐窗掃五格。 |
| `rapfi/vcf-bitboard-search-fast-part2.inc` | `pairMove`、威脅、候選、排序、`scanCandidates` | 核心增量狀態與候選；安全重用類別、減少重複合法性判斷，候選緩衝不清零，小型候選改插入排序，單緒快取同分距離。 |
| `rapfi/vcf-bitboard-search-fast-part3.inc` | `LegacyTransTable`、`tryPair`、`SearchRunner::dfs` | 同型表、成對落子、DFS 與停止；重用探測槽位、單表取代百餘包裝物件、固定路線緩衝、新版略過無用診斷寫入。 |
| `rapfi/vcf-bitboard-search-fast-part4.inc` | 73–111 | `findModeImpl` 結果與統計；新版略過診斷清零。 |
| `rapfi/vcf-bitboard-search-distance-v1.inc` | 全檔 | 三階段距離試探；同步套用槽位重用與新版診斷省略。 |
| `rapfi/vcf-bitboard-search-single-tt-v5.inc` | 全檔 | 四路 J8 表與世代；拆出 `slotFor`／`findAt`／`insertAt`，查表與插入不重算混合雜湊；新增 64 MB。 |
| `rapfi/vcf-pattern-engine-optimized.cpp` | 1–499、739–757 | 禁手與活四驗證；補 MSVC bit intrinsic 對應，Wasm 路徑不變。 |
| `.github/workflows/deploy-bd1.yml`、`vcf-native-ci.yml`、`tools/build-smp.sh` | 引擎編譯段 | 加入 `-fno-exceptions -fno-rtti`（SMP 已有前者）與 `ASYNCIFY_IGNORE_INDIRECT=1`。 |
| `tests/bitboard-worker-runtime.test.js`、`smp.test.cjs` | 容量與多緒回歸 | 加入 64 MB、跨過 127 世代上限的重複搜尋。 |
| `tests/vcf-search-benchmark.js` | 全檔 | 無框架單／多緒基準、路線驗證、盤面去重與 JSON 輸出。 |

未將題目產生器、圖片匯入、雲端登入／儲存、PHP 後端或無關頁面納入本輪逐行覆核；兩個按鈕不經過那些分支。`vcf-pattern-engine-optimized.cpp` 500–738 的完整輸出型禁手只覆核到與搜尋 ABI 相接的介面。

## 3. 已保留的優化

1. **根盤面增量載入**：原本每個盤面固定讀 572×5 格；改為每顆棋子只更新所含的 ≤20 視窗，再刷新一次類別。盤面、計數與 bitset 必須完全相同。
2. **候選緩衝不清零**：`scanCandidates` 一律先寫 `[0,count)` 再讀；移除每層 225 筆清零。
3. **移除不可能成立的檢查**：候選點來自空的三格窗，不再重查 `empty`；只有黑方有禁才呼叫完整禁手判定。
4. **單防反擊直接讀四格窗**：類別已保證四攻子、零守子，只留長連判定與找唯一空點。
5. **J8 桶位重用**：查表與失敗寫入共用混合雜湊後的桶位；插入仍完整核對雙 64-bit 鍵。
6. **單表取代 ply 包裝**：實際所有 ply 共用同一 J8 表，移除每次搜尋建立百餘包裝物件。
7. **新版共享表世代**：每筆 32-bit 欄位改為 11-bit tag＋7-bit generation＋14-bit record id；新題只換世代，溢位才清表。
8. **新版排序不重複**：6 緒全 DFS 原本 lane 0、3 用同一組 B 權重；改為每個 lane 不同排序，單緒 lane 0 行為不變。
9. **新版不維護無用診斷**：新版結果沒有逐根點／逐深度欄位；停止、總節點、最大深度、預算與結果不變。
10. **64 MB 預設表**：實測比 256 MB 少觸碰記憶體且不增加節點；仍保留 256、512、1024 MB。
11. **Wasm 建置**：無例外／RTTI 與忽略不可能 Asyncify 的間接呼叫；舊版暫停／續跑仍以精確節點數驗證。
12. **小型候選排序**：單組候選通常只有數筆，64 筆以內改用原地插入排序，密集盤面才退回 `std::sort`；比較順序仍以勝利、權重、同分分數、距離、座標形成完整次序，所以 097 題節點與路線不變。
13. **固定路線緩衝**：DFS 不再每個子節點 `push_back/resize` 向量，改用固定 225 格緩衝與長度；只有找到解答時才建立輸出向量。
14. **單緒同分距離快取與 lane 直查**：單緒只在排序真的需要時計算並記住距離；SMP 保留較小堆疊與直接四則運算，lane 排序權重改直接對應，不增加每次節點的搜尋迴圈。

## 4. 已否決的實驗

均未留在成品：

- 在 `pairMove` 同步收集防守四：探索語料 80 題由 2.685 秒變 3.863 秒（慢約 30%），撤回。
- 起始點原子派工：6 緒 1.426→1.418 秒，2 緒 1.49→1.93 秒，收益不足且退步，撤回。
- 每 lane 私有表：總節點增至 3.4 倍、1.426→2.436 秒，撤回。
- 完全不共用同型表：多題無法在 60 秒內完成，撤回。
- 「只剪已完成失敗」二次加鎖版：1.426→1.490 秒，撤回。
- 用 failed bitset 取代二次加鎖：首輪 0.917 秒，但後續特定排程單題超過 60 秒，尾端風險不可接受，撤回。
- 單緒同型表 SIMD 四路探測：多數查詢為 miss，固定讀三組欄位反而變慢，撤回。
- 單緒完全不維護 bitboard：僅約 1.5% 中位差異，保留會增加雙引擎複雜度，撤回。
- 預先計算攻防權重差：節點完全相同但僅約 1.5% 中位差異，且交錯試驗不穩定，撤回。
- 快取 lane 排序指標：3/4 次比直接排序慢，撤回。
- 根候選依 lane 取模分片：80 題仍 80/80 正確，但中位時間由 1,565 ms 退到 1,792 ms；候選少的盤面會閒置 lane，撤回。
- 用座標查表取代座標除法：單緒中位時間由 2,075 ms 增至 2,290 ms；Wasm 常數除法已夠快，額外記憶體讀取得不償失，撤回。
- 緊湊候選也一律使用插入排序：中位時間 2,126→2,254 ms；保留 64 筆門檻，密集盤面仍用 `std::sort`。

## 5. 實測結果

80 題皆找到 VCF，原版引擎獨立驗證 80/80 通過；每題輸出一個完成盤面，去重後 80/80，重複 0。

| 功能 | 版本 | 中位總引擎時間 | 節點 | 節點/秒 | 唯一盤面/秒 |
|---|---|---:|---:|---:|---:|
| 速找 VCF | 原版單緒 256 MB | 2,460.1 ms | 7,318,392 | 2.975 M | 32.40 |
| 速找 VCF | 修改後單緒 64 MB | 2,044.6 ms | 7,318,392 | 3.579 M | 38.96 |
| 速找VCF新 | 原版 6 緒 256 MB | 1,382.9 ms | 7,953,652 | 5.851 M | 57.85 |
| 速找VCF新 | 修改後 6 緒 64 MB | 1,142.0 ms | 8,822,886 | 7.700 M | 70.05 |

- 舊「速找 VCF」快約 **20.3%**，節點完全相同。
- 新「速找VCF新」快約 **21.1%**；總節點因各 lane 排序不同而略增，但總時間下降。
- 原版舊單緒到修改後新 6 緒：2,460.1→1,142.0 ms，約 **2.15 倍**。
- 同一組硬體上多次重跑波動很大：原版／修改版單緒曾分別落到 4,341／3,865 ms，6 緒曾分別落到 1,974／1,603 ms，配對增益約 11～23%；因此表格固定採用一組完整 5 次中位數，不拿最低單次當成果。
- Node 行程 RSS：舊單緒 256 MB 版約 303 MB，修改後 64 MB 版約 111 MB；新 6 緒版約 119 MB（原版約 136 MB）。
- 距離限制開啟時，修改後 80/80 解得且全數驗證通過：單緒 1,572.2 ms、新 6 緒 1,016.9 ms。

10～100 倍沒有達成。原程式已做 K5、J8、四路同型表、增量五格窗與 Lazy SMP；本輪沒有用縮深、減答案或改規則換速度。安全且可重現的增益是目前兩個功能各約 20%，整體最多約 2.15 倍；共享桌面負載會讓絕對毫秒再變動約兩成。

## 6. 驗證與重現

已通過：

- Native MSVC `vcfBbSelfTest`、`vcfBbSearchV2SelfTest`。
- Emscripten `vcfBbSelfTest=0`、`vcfBbSearchV2SelfTest=0`。
- `tests/bitboard-worker-runtime.test.js`：完整 Worker／Wasm 回歸，暫停／續跑 2,000,001 節點一致。
- `tests/smp.test.cjs`：097 題維持 25,693,773 節點、145 手；新增 130 次重複求解，跨過 7-bit 世代上限並覆核清表後結果不變。
- `vcfBbSearchV2SelfTest`：新增 256 組候選排序隨機比對，涵蓋插入排序與超過 64 筆的退回路徑。
- 80 題正式基準：路線 80/80 由原版引擎驗證，輸出盤面 80/80 唯一。

重建引擎後可重現單緒基準：

```powershell
node tests\vcf-search-benchmark.js --mode single `
  --engine-dir .cache\vcf-bitboard-engine `
  --corpus .cache\vcf-confirmed-benchmark-80.json `
  --tt 64 --runs 5 --output .cache\result-single.json
```

多緒基準：

```powershell
node tests\vcf-search-benchmark.js --mode smp `
  --wasm .cache\vcf-bitboard-engine\vcf-bitboard-engine-smp.wasm `
  --validator-engine-dir .cache\vcf-baseline\.cache\vcf-bitboard-engine `
  --corpus .cache\vcf-confirmed-benchmark-80.json `
  --threads 6 --tt 64 --runs 5 --output .cache\result-smp.json
```

私人 corpus 不會提交；需由已授權的 BD1 通道匯出成 `{id, attacker, board}`，`board` 為 225 位 `0/1/2` 字串。

## 7. 限制

- 80 題選自本輪兩個 VCF 系列；其他系列、長局面或超過 3 百萬節點的題目，64 MB 可能較易碰撞，仍可改回 256 MB 或 1 GB。
- 時間受共用桌面的 CPU 負載影響，絕對毫秒僅代表本機；交錯中位數與節點數較可比較。
- 未量瀏覽器首次下載、Wasm 編譯、Worker 冷啟動與畫面繪製；本表是引擎邏輯與現有 Worker 路徑。
- 未部署、未合併、未推送；變更只在本機分支。
