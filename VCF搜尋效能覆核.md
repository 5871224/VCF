# BD1「速找 VCF／速找 VCF 新」效能覆核

## 1. 基準與範圍

- 第一版線上 `/BD1/deployment.json` 的 revision 為 `912319b331c6f6c52a7c90b87a19d038fc724a9d`；第二輪本機候選以這個已部署版本為基準，尚未推送或部署。
- 測試語料經使用者指定，只取 BD1 私人通道裡兩個 VCF 系列，共 1,081 筆。此語料留在本機忽略目錄，不提交到 Git。
- 1,081 筆依「攻方＋225 格完整盤面」去重，並以八個旋轉／鏡射檢查，共 656 個唯一盤面；重複列 425 筆（39.3%）。黑白不互換、不做平移。
- 從 656 個可解盤面依原版節點數分成 `<1k`、`1k～10k`、`10k～50k`、`50k～200k`、`200k+` 五層，每層以盤面 SHA-256 選 16 題，共 80 題；80 題兩兩不同。
- 預設參數：規則 2（有禁）、深度 200、節點無限、不精簡、距離限制關閉。第二輪恢復 256 MB 為安全預設，64 MB 為省記憶體選項；多緒版用 6 緒。
- 時間以引擎回報的搜尋毫秒為主，另記 Worker／JS 總時間；節點/秒只作輔助。每條輸出另用原版引擎重跑獨立路線驗證。

硬體：Intel i7-1360P（12 核 16 緒）、32 GB RAM、Windows；Node 22.20、Emscripten 3.1.74、WASI SDK 24。桌面同時有其他程式，因此在同一次工作階段先後重跑原版與修改版，取中位數。

## 2. 呼叫鏈逐檔覆核

| 檔案 | 覆核行號／函式 | 結論 |
|---|---|---|
| `index.html` | 1340–1358、1595–1596、4815–4843 及工作台資料層 | 兩個按鈕、同型表選單、版本化載入與 5DB 盤面轉換；資產版本為 `20261229-vcf-bucket`，保留 64 MB 並以 256 MB 為預設。 |
| `rapfi/rapfi-bitboard-dashboard.js` | 1–96、129–321 | 舊按鈕走 `engine.findVCF`；新按鈕走 `VCFSmp.manual.search`。兩者共用規則、分析色、精簡與距離選項；未存設定時預設 256 MB。 |
| `rapfi/vcf-bitboard-main.js` | 1–476 | RPC Worker、規則快取、`findVCF` 參數轉送、掃點表容量分配；未指定時預設 256 MB，容量估算同步 16.25 Bytes／筆。 |
| `rapfi/vcf-bitboard-worker.js` | 1–340、892–1130 | 舊 Worker 的 `findVCF`、診斷、距離階段、停止／暫停與結果複製；移除每次固定清空 14 KB 輸出緩衝。 |
| `rapfi/vcf-smp.js`、`vcf-smp-worker.js` | 全檔 | 新版 Worker Pool、SharedArrayBuffer、階段預算、結果回傳；未改協議，沿用同一資源版本。 |
| `rapfi/vcf-smp.cpp` | 全檔 | 執行緒池、每 512 節點內停止檢查、預算分配、六階段中繼；保留 64 MB 至 1 GB 容量。 |
| `rapfi/vcf-smp-table.inc` | 全檔 | 共享 J8 表、分片鎖、成長、世代槽位與 lane 排序；子局面以暫存雙雜湊查表，命中時不修改 Board。 |
| `rapfi/vcf-bitboard-search-v2.cpp` | 全檔入口與自測 | ABI、距離／多組／最短分流、所有搜尋自測；新增容量 64、增量載入、候選排序與 9000 次同型表世代翻轉比對。 |
| `rapfi/vcf-bitboard-search-fast-part1.inc` | Board、WindowTable、Position、PairTable、`load`、`undoPair` | 建立盤面狀態；根盤面增量建立，成對撤子一次清除兩色 bitboard、cells 與雙雜湊。 |
| `rapfi/vcf-bitboard-search-fast-part2.inc` | `pairMove`、威脅、候選、排序、`scanCandidates` | 核心增量狀態與候選；安全重用類別、減少重複合法性判斷，候選緩衝不清零，小型候選改插入排序，單緒快取同分距離。 |
| `rapfi/vcf-bitboard-search-fast-part3.inc` | `LegacyTransTable`、`tryPair`、`SearchRunner::dfs` | 同型表、成對落子、DFS 與停止；以 `J8Key` 直接查表，命中不寫回 Board，固定路線緩衝，新版略過無用診斷寫入。 |
| `rapfi/vcf-bitboard-search-fast-part4.inc` | 73–111 | `findModeImpl` 結果與統計；新版略過診斷清零。 |
| `rapfi/vcf-bitboard-search-distance-v1.inc` | 全檔 | 三階段距離試探；同步套用槽位重用與新版診斷省略。 |
| `rapfi/vcf-bitboard-search-single-tt-v5.inc` | 全檔 | 四路 J8 表；64-byte bucket 儲存完整雙雜湊，1-byte 狀態存世代與已用路數，尚未使用的 stale bucket 只需讀 state 即判定 miss。 |
| `rapfi/vcf-pattern-engine-optimized.cpp` | 1–499、739–757 | 禁手與活四驗證；補 MSVC bit intrinsic 對應，Wasm 路徑不變。 |
| `.github/workflows/deploy-bd1.yml`、`vcf-native-ci.yml`、`tools/build-smp.sh` | 引擎編譯段 | 加入 `-fno-exceptions -fno-rtti`（SMP 已有前者）與 `ASYNCIFY_IGNORE_INDIRECT=1`。 |
| `tests/bitboard-worker-runtime.test.js`、`smp.test.cjs` | 容量與多緒回歸 | 加入 64 MB、跨過 127 世代上限的重複搜尋。 |
| `tests/vcf-search-benchmark.js` | 全檔 | 無框架單／多緒基準、路線驗證、盤面去重、同型表統計與 JSON 輸出。 |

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
10. **容量選單**：保留 64、256、512、1024 MiB。80 題上 64 MB 通常略快，但 097 在 6 緒分階段限制下會退化成 2.4 億節點仍未完成，因此正式預設恢復 256 MB。
11. **Wasm 建置**：無例外／RTTI 與忽略不可能 Asyncify 的間接呼叫；舊版暫停／續跑仍以精確節點數驗證。
12. **小型候選排序**：單組候選通常只有數筆，64 筆以內改用原地插入排序，密集盤面才退回 `std::sort`；比較順序仍以勝利、權重、同分分數、距離、座標形成完整次序，所以 097 題節點與路線不變。
13. **固定路線緩衝**：DFS 不再每個子節點 `push_back/resize` 向量，改用固定 225 格緩衝與長度；只有找到解答時才建立輸出向量。
14. **單緒同分距離快取與 lane 直查**：單緒只在排序真的需要時計算並記住距離；SMP 保留較小堆疊與直接四則運算，lane 排序權重改直接對應，不增加每次節點的搜尋迴圈。
15. **單緒桶級世代**：四路完整雙 64-bit 雜湊集中於相鄰 64 Bytes，另以 1 Byte／桶存 5-bit 世代與 0～4 已用路數；未碰過的 bucket 只需讀狀態即可 miss，搜尋開始也不清除主表。
16. **暫存雙雜湊查表**：`tryPair` 先計算子局面 `J8Key`；命中只回報重複，不再把 hash 寫回 Board 再還原，未命中才提交新盤面狀態。
17. **合併成對撤子**：使用 `undoPair` 一次清除攻守兩手、bitboard 與雙雜湊，取代兩次帶分支的 `Board::undo`。
18. **安全預設恢復 256 MB**：256 MB 在 80 題仍比 64 MB 慢約數個百分點，但可避免 097 的容量懸崖；保留 64 MB 給記憶體受限或簡單題。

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
- 以小型 Bloom filter 先篩同型表查詢：實際主表 probes 由 7,318,392 降到 3,696,346，但兩次 Bloom 隨機讀取使中位時間 1,938→2,259 ms，撤回。
- 預配置固定容量的 SMP 無鎖讀取表：80 題 6 緒中位時間 1,121.3→1,123.4 ms，每秒節點反而下降，且多緒排程波動達兩成，撤回。
- 以 `quintet` WASM 直接取代：相同 80 題雖 80/80 解出，但約 13.1～13.6 秒、1,767 萬節點，比目前引擎慢約一個數量級，不採用整顆替換。

## 5. 實測結果

第二輪將已部署 `912319b` 與本機候選都固定在同一 256 MB、無節點限制，使用交替 1-run 共 5 輪。80 題皆找到 VCF，原版引擎獨立驗證 80/80 通過；輸出盤面 80/80 唯一。

| 功能 | 版本 | 中位總引擎時間 | 節點 | 節點/秒 | 唯一盤面/秒 |
|---|---|---:|---:|---:|---:|
| 速找 VCF | 已部署單緒 256 MB | 3,984.0 ms | 7,318,392 | 1.837 M | 20.08 |
| 速找 VCF | 第二輪候選單緒 256 MB | 3,475.5 ms | 7,318,392 | 2.106 M | 23.02 |
| 速找VCF新 | 已部署 6 緒 256 MB | 2,007.7 ms | 9,067,360 | 4.646 M | 39.85 |
| 速找VCF新 | 第二輪候選 6 緒 256 MB | 1,812.2 ms | 8,730,078 | 4.711 M | 44.14 |

- 第二輪「速找 VCF」同容量中位時間下降 **12.8%**，節點完全相同。
- 第二輪 6 緒中位時間下降約 **9.7%**，但每秒節點只提高約 1.4%，總節點與時間受排程影響大，不把一次最快值當保證。
- 本機當次負載使絕對毫秒明顯高於前次低負載量測；同一段時間內舊版單緒約 3.8～4.0 秒、候選約 3.4～3.5 秒，主要證據是交替比較與相同節點。
- 首輪從原始 `d0ababb` 到已部署 `912319b` 已有另一組結果：兩功能各約 20%，跨功能約 2.15 倍。兩輪不可直接相乘成保證倍率。

容量安全測試使用同一份 097 題與相同規則：

| 引擎／容量 | 結果 | 節點 | 時間 |
|---|---|---:|---:|
| 速找 VCF 單緒 64 MB（部署版表） | 解出並驗證 | 38,416,385 | 13,433.5 ms |
| 速找 VCF 單緒 256 MB（部署版表） | 解出並驗證 | 25,910,057 | 9,550.1 ms |
| 速找VCF新 1 緒 64 MB | 階段上限前未解出 | 240,051,003 | 44,263.2 ms |
| 速找VCF新 1 緒 256 MB | 解出 | 25,693,773 | 9,777.0 ms |
| 第二輪速找 VCF 單緒 256 MB | 解出並驗證 | 25,809,003 | 16,238.3 ms |

這證明 64 MB 在一般題可省時間與記憶體，但在高轉置局面的代價會突然放大，因此不能當一般預設。本輪 80 題仍未達 10 倍；目前累積成果是穩定改善，而不是數量級跳躍。

## 6. 驗證與重現

已通過：

- Native MSVC `vcfBbSelfTest`、`vcfBbSearchV2SelfTest`。
- Emscripten `vcfBbSelfTest=0`、`vcfBbSearchV2SelfTest=0`。
- `tests/bitboard-worker-runtime.test.js`：完整 Worker／Wasm 回歸，暫停／續跑 2,000,001 節點一致。
- `tests/smp.test.cjs`：097 題維持 25,693,773 節點、145 手；新增 130 次重複求解，跨過 7-bit 世代上限並覆核清表後結果不變。
- `vcfBbSearchV2SelfTest`：包含 256 組候選排序隨機比對，以及 9000 次單緒同型表世代翻轉插入／查詢。
- 80 題正式基準：路線 80/80 由原版引擎驗證，輸出盤面 80/80 唯一。

重建引擎後可重現單緒基準：

```powershell
node tests\vcf-search-benchmark.js --mode single `
  --engine-dir .cache\vcf-bitboard-engine `
  --corpus .cache\vcf-confirmed-benchmark-80.json `
  --tt 256 --runs 5 --output .cache\result-single.json
```

多緒基準：

```powershell
node tests\vcf-search-benchmark.js --mode smp `
  --wasm .cache\vcf-bitboard-engine\vcf-bitboard-engine-smp.wasm `
  --validator-engine-dir .cache\vcf-baseline\.cache\vcf-bitboard-engine `
  --corpus .cache\vcf-confirmed-benchmark-80.json `
  --threads 6 --tt 256 --runs 5 --output .cache\result-smp.json
```

私人 corpus 不會提交；需由已授權的 BD1 通道匯出成 `{id, attacker, board}`，`board` 為 225 位 `0/1/2` 字串。

## 7. 限制

- 80 題選自指定兩個 VCF 系列且全部有解；未解題與更長局面需另用正確性集合驗證，不能只看 80 題時間。
- 64 MB 會讓 097 等高轉置題產生大量重複節點，6 緒分階段限制下甚至無法完成；正式預設維持 256 MB。
- 時間受共用桌面的 CPU 負載影響，絕對毫秒僅代表本機；交錯中位數與節點數較可比較。
- 未量瀏覽器首次下載、Wasm 編譯、Worker 冷啟動與畫面繪製；本表是引擎邏輯與現有 Worker 路徑。
- 第二輪尚未部署、未合併、未推送；變更只在本機分支。
