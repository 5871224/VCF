# 5DB 正式頁與 BD1 測試頁｜AI 開發交接手冊

核對日期 2027-01-02（台灣） · [5871224/VCF](https://github.com/5871224/VCF) · [程式核對基準](https://github.com/5871224/VCF/tree/3ebe4e95a25aef44453a9990f6db30c8606787b1)

對外正式頁 [5DB](https://www.renju.org.tw/5db/) · 測試頁 [BD1](https://www.renju.org.tw/BD1/) · [部署版本](https://www.renju.org.tw/BD1/deployment.json)

## 1. 接手第一步

BD1 供開發與測試，可包含實驗功能。新增測試功能預設只放在 BD1，經確認要對外開放後才加入 5DB。兩頁共用來源與資源，每次改動都要確認 5DB 的入口、功能與棋譜操作未受影響。

先查 tools/prepare-server-site.py 的 compact_workbench。5DB 使用 data-vcf-compact="1" 和指向 /BD1/ 的 base。5DB 排除 data-bd1-only 的產題與測速專用腳本。剪枝選項、設定保存、圖片辨識仍共用。部分控制項留在 DOM 供共用事件使用，新增按鈕、快捷鍵、分頁還原或背景工作不會自動隔離。測試專用功能需同時檢查可見性與初始化條件。修改 HTML 標記後跑 python tests/prepare-server-site.test.py，並分別開啟兩個入口確認。頁面隱藏不提供權限保護。

讀完本檔，先查 [AGENTS.md](AGENTS.md) 與最新 main、develop、未合併 PR 及部署 revision。上方基準指核對過的程式碼，線上實際版本須另外確認。用 git diff 檢查此後涉及的模組與文件，保留他人的未合併變更。

- [規格書.MD](規格書.MD) 是唯一產品規格。介面、搜尋參數、格式與預設行為到這裡查。
- [檔案用途總覽.MD](檔案用途總覽.MD) 負責載入關係、檔案清單與正式／實驗用途。
- [禁手判斷規格.MD](禁手判斷規格.MD) 負責禁手遞迴與棋型證明。[rapfi/SOURCE.md](rapfi/SOURCE.md) 說明來源與建置。
- 本檔負責維護實務。每次程式異動都在同一批更新受影響段落與驗收方式，保留現況，勿累積歷史補丁說明。依 AGENTS.md 同步其他規格。
- katagomo 是獨立的即時研棋服務。不要把它的 M2、SQLite、GPU、Rapfi S6 或勝負回推假定為 BD1 的功能。

## 2. 技術環境與啟動

| 層次 | 維護入口 | 檢查方式 |
|---|---|---|
| 網頁 | 根 index.html、一般 JavaScript、SVG、CSS | 檢查腳本順序、桌機與觸控操作、開發者工具第一個錯誤 |
| 搜尋 | C++、Emscripten 3.1.74、SIMD Wasm、Web Worker | 檢查 JS 與 Wasm 版本、MIME、ABI 及執行緒支援 |
| 棋譜 | 5DB 1.0、瀏覽器檔案讀寫、PHP、PDO、MySQL 相容資料庫 | 區分本機往返、登入、清單、二進位讀寫 |
| 工具 | Ubuntu Actions、Node.js、npm、Python、PHP CLI、g++、Bash | 依當前 workflow 安裝工具與建置，Native 僅供測試 |
| 發布 | GitHub Actions、production environment、FTPS | 比對遠端 revision 與本次 main SHA |

先看 index.html 的靜態載入次序。/5db/ 從同一來源產生並共用 /BD1/ 資源。只維護一份工作台 HTML。以 HTTP 服務測建置結果，直接開 file URL 無法代表 Worker、Wasm 下載與同源登入。純靜態服務不提供 PHP 或 Sched，測雲端要有對應後端。

## 3. 收到問題先找哪個檔案

| 症狀 | 優先閱讀 | 關鍵檢查 |
|---|---|---|
| 落子、前進、悔棋、切分支 | rapfi/rapfi-workbench-header.js | VCFWorkbenchRecord 當前節點及原始座標 |
| 匯入後方向錯、標記遺失 | rapfi/5db-format.js、rapfi/vcf-static-annotations.js、rapfi/vcf-record-tools.js | 編解碼前後比較原始資料，區分顯示變換 |
| 頁籤、展示計算、設定 | makevcf-layout.js、index.html | 控制項初始化一次，切頁後事件不重複 |
| 登入、資料夾、縮圖 | rapfi/vcf-5db-cloud.js、api/5db.php | Network 的狀態碼、使用者作用域、檔名與標題 |
| 計算無回應 | rapfi/vcf-bitboard-main.js、rapfi/vcf-bitboard-worker.js | RPC 參數、錯誤回傳、停止與忙碌鎖 |
| 多緒結果或速度異常 | rapfi/vcf-smp.js、tools/build-smp.sh、tests/smp.test.cjs | 實際緒數、共用記憶體、Wasm 版本與排序 |
| 搜尋或判禁錯誤 | rapfi/vcf-bitboard-engine.cpp、rapfi/vcf-bitboard-search-v2.cpp、rapfi/vcf-pattern-engine-optimized.cpp | 固定重現盤面、攻方、規則、深度與路線 |
| 產題卡住或回放錯誤 | makevcf-generator-core.js、搜尋政策與最終處理模組 | 專用 Worker、GenerationContext、事件順序 |

## 4. 棋盤與棋譜資料流

1. 以 5DB 初始盤面、棋譜樹和選取路線還原當前盤。SVG 是顯示層。旋轉鏡像時先分辨畫面座標與原始座標，禁止把標準化盤面寫回棋譜。
2. 落子呼叫 VCFWorkbenchRecord.playAt。圖片辨識與整盤置換使用 replacePosition，整段手順使用 replaceHistory，清空使用 clearPosition。不要直接改 SVG、_setBoardArr 或 _renderBoardArr。
3. 搜尋取目前 15×15 共 225 格快照。結果在計算展示層預覽，退出後核對原始節點、分支、註解、標記均未改動。不得把搜尋一路自動加入棋譜。
4. 匯出再匯入時，以含非交替棋色、分支、註解及靜態標記的測試檔比對。另測損壞檔，不可在解析失敗前先清空使用者工作。自動儲存與雲端維持原生 5DB 1.0。BD1 本機 DB、LIB 轉換另跑 node tests/legacy-record-formats.test.js。

跨模組透過 rapfi/vcf-bitboard-generator-compat.js 的 vcfSetRules、vcf-board-changed、vcfRegisterBusyHook、vcfRegisterStatusFormatter、vcfRegisterTrimGroupsProvider 與 vcfRegisterSearchHandler。新增行為應修改正式來源，避免攔截全域函式、輪詢 DOM、重複綁定或把覆寫腳本加到頁尾。

## 5. 雲端棋譜、會員與資料安全

共用 /Sched/api/index.php 的 Google／Email 登入與 sched_site_auth HttpOnly Cookie。前端在工作台中央顯示單層登入介面。伺服器由 api/5db.php 的 authenticate5 載入 Sched AuthTokenService 與設定。先確認同源、Cookie 是否送達與登入是否過期，勿把 Cookie 值貼進紀錄。

| 操作 | /BD1/api/5db.php 的 action | 驗收 |
|---|---|---|
| 列出、取回 | GET list、get | 清單與 payload 分開測，空清單須與未登入、伺服器錯誤區分 |
| 新增與更新 | save、update、record_rename | 檔名獨立於棋譜標題，重新整理再取回確認 |
| 整理資料 | folder_create、folder_rename、folder_move、record_move、records_move | 測多層目錄、同名衝突、批次搬移與權限隔離 |

正式資料由 PDO 存取 renjuorg_5DB 下的 VCF_5DB_ACCOUNTS、VCF_5DB_FOLDERS、VCF_5DB_RECORDS。追查順序為 loadDbManifest5、saveDbManifest5、putDbRecord5 與 verify5。核對 user_id、記錄 ID、revision、preview 和二進位 payload。清單可見不代表內容能讀取。

舊檔遷移另看 storage5、VCF_5DB_STORAGE_DIR、migrateLegacy5、migrated 與雜湊核對。資料目錄須在公開網站根目錄以外。遇到空資料先查帳號對應與遷移狀態，避免重設旗標或覆蓋原檔。資料遷移前先備份並驗證可還原。以測試帳號與合成棋譜測試，失敗時對話框應顯示原因並能重試。

## 6. 搜尋、候選點與多執行緒

規則代碼固定為 0 自由、1 無禁、2 有禁。避免用邏輯 OR 把 0 改成預設值。主程式、Worker、C++ 與產題器每層都核對規則、攻方、索引和搜尋限制。

- 速找 VCF 與速找VCF新分開驗收。前者檢查單緒暫停與續跑。後者使用 Lazy SMP，多緒在同盤採不同順序搜尋並共用 J8 同型表。檢查 K5 排序、距離階段與完整 DFS，不要把未完成的搜尋當成已證明無解。
- VCT 選點第一階段在原盤使用 Lazy SMP，直接完整 DFS，深度 200，距離、節點、時間不限。找到就展示，只有確定未找到才進第二階段依設定掃點。測停止與失敗時不可落入掃點。
- 補黑／補白的最速模式由 Worker 分配不同候選，先在完整盤判禁、四與五，再補子後按指定攻方搜尋。每點不再另開 Lazy SMP。比較 VCT 時須分清原盤、補子盤與攻方。
- rapfi/vcf-smp.js 讀取 vcf_smp_threads，選單上限取硬體緒數與 8 的較小值，自動最多 6。若無法多緒，檢查 crossOriginIsolated、SharedArrayBuffer、COOP／COEP、Worker 網址和 engine/vcf-bitboard-engine-smp.wasm 的下載回應。
- 同型表選單含 64、256、512、1024 MiB，預設 256 MiB；舊單組 ABI 仍接受指數 18～23。64 MiB 適合省記憶體，但 097 題在 6 緒分階段限制下曾跑到 2.4 億節點仍未解出，256 MiB 對高轉置局面是安全預設。新版共用表的世代不同即視為空槽，只有世代溢位才清表；修改槽位格式時同步檢查 127 次世代翻轉與多緒共用剪枝。
- 單組同型表以 64-byte bucket 存放四組完整雙 64-bit 雜湊，另用每桶 1-byte state 保存 5-bit 世代與 0～4 已用路數；世代溢位只清狀態陣列。`tryPair` 先在暫存值算出子局面雙雜湊，命中時不改寫 Board；未命中時以攻方一次分支更新兩色 bitboard，再補 cells 與增量棋型。成對撤子也使用單一 `undoPair`。改動此路徑須維持 80 題的 7,318,392 節點與 097 題的 25,693,773 節點、145 手。
- 單組候選在 64 筆以內使用等價的原地插入排序，超過才退回 `std::sort`；路線在 DFS 中使用固定緩衝，只有找到解答時才複製成向量。改排序或路線儲存時，必須維持原候選次序與 097 題的 25,693,773 節點、145 手。
- 三子窗口的空點遮罩與單組防點暫存見 rapfi/vcf-bitboard-search-fast-part2.inc。速找 VCF、速找VCF新各緒的距離試探與完整 DFS 都使用這段程式。修改後跑 Native、Wasm 的 vcfBbSearchV2SelfTest，確認 candidateHotPathSelfTest 在三種規則、黑白攻方、強制應手下與參考實作的候選及防點相符。重跑單緒 80 題，逐題核對完整手順與節點，並跑 Worker 暫停續跑及 SMP 測試。多緒另驗每條解答的合法性。單防衝四判禁共用 legalBlackFour 與 vcfForbiddenOnFour，須以 59,049 種單線排列比對單組、完整候選及四向參考結果。vcfPatternSelfTest 另以完整棋型表核對逐向兩格預篩，確保不漏活三、四、正五、長連與同線雙四。多防點必須保留同線雙四判斷。「速找 VCF 舊／新」使用正式單緒及多緒，G／L／M 獨立測速後應回復正式政策。
- vcfAnalyzePoint 與 vcfAnalyzeForbidden 的判型契約見禁手規格。測長連、連五、四四、真假三、邊界、黑白差異。勿為加速略過必要驗證或重算相同候選。

## 7. 題目產生器與圖片匯入

產題器使用獨立 Worker，不得中止主分析。每次執行共用一份 GenerationContext。驗證只經 makevcf-generator-search-policy.js，唯一化與補齊走 makevcf-generator-finalize.js。加成與狀態接 Registry，回放只訂閱具名事件。

產題至少測一般題、白方抓禁、較短或其他 VCF 補守、最終補齊、停止後解除鎖定及回放。圖片匯入另測拖曳、手機雙指縮放、滾輪、移動後四角定位、重新偵測與確認範圍。分開記錄 OpenCV 載入、辨識輸出與寫入棋譜三個階段。

兩頁都須在剛開頁及等待 22 秒後首次匯入合成圖。用缺邊或低對比圖觸發 Hough，確認 vcfDetectGridLines 執行，Canvas 原型與 cv.HoughLinesP 未被替換。核對一般辨識預覽、套用局面與記譜紙套用手順。以相同盤面核對黑白速找、多組、補黑與補白，makevcf-optimized-search-v2.js 直接呼叫 vcfRunSearch。5DB 保留圖片與計算設定，不建立 genEngine。用桌機與手機尺寸比對可見控制項和棋盤位置。

## 8. 可重現的驗證

在版本庫根目錄執行。先依 package.json 與 workflow 確認工具可用。

```bash
git status --short
git fetch origin
git log -1 origin/main
git diff --stat origin/main...origin/develop
node --version
python --version
php -l api/5db.php
npm test
```

npm test 串接 test:architecture 與 test:generator。要縮小範圍可分開跑。架構測試涵蓋 5DB、雲端、頁籤、靜態標記、伺服器產物與效能契約。搜尋核心另依 .github/workflows/vcf-native-ci.yml 編譯 Native、自測、LTO SIMD Wasm 及 ABI。以下為 Bash 指令，第一行需部署流程產出的普通引擎，後兩行需已啟用 Emscripten 環境。

```bash
VCF_BITBOARD_ENGINE_DIR=.cache/vcf-bitboard-engine npm run test:runtime
bash tools/build-smp.sh
node tests/smp.test.cjs
```

正式瀏覽器保留必要 ABI 冒煙檢查，完整自測留給 CI。同質 Worker Pool 避免重複自測。改 ABI 後必須同步修改 C++ 匯出、Wasm、Worker、主程式與相關產題請求。

## 9. 效能比較與回歸判讀

固定原始方向、棋色、規則、距離、同型表容量、執行緒、瀏覽器與建置選項。記錄冷啟動、暖機、搜尋與顯示各自耗時。可採同盤交替各跑五次取中位數，保留未完成題目。使用既有 389 題時先確認題庫來源、順序與可用性，切勿將私人題庫提交到 Git。

每題記錄是否完成、成功與否、首手、完整路線、節點、毫秒、每秒節點、同型表查詢與命中、峰值記憶體。單緒路線不同先查候選順序，多緒可能先找到另一合法解，要獨立驗證攻防。每秒節點增加仍需對照總節點及總耗時。

## 10. 發布、回復與上線判準

1. 先檢查 develop 是否含其他工作。同步 main 後集中提交，在 develop 跑 CI，再開 develop 到 main 的 PR。檢查 workbench-ci.yml、vcf-generator-ci.yml、vcf-native-ci.yml 的觸發條件與實際結果。
2. 測試通過後一次合併。main push 觸發 .github/workflows/deploy-bd1.yml，即使只改文件也要注意。不可中途取消 FTPS。
3. tools/prepare-pages-site.py 依 allowlist 組裝靜態資源，tools/prepare-server-site.py 加入伺服器設定、PHP 與精簡入口。不可整個複製原始碼目錄或改寫追蹤檔。檢查 production 的 FTP_SERVER、FTP_USERNAME、FTP_PASSWORD 是否已設定，勿輸出值。
4. Actions 成功後，以無快取方式取得 /BD1/deployment.json，比對 revision 和 main 合併 SHA。再檢查兩入口、腳本、Wasm、登入與讀檔。另開 /5db/ 確認對外介面，不能只看 BD1 的版本號。
5. 發布失敗先查第一個錯誤步驟。區分編譯、測試、上傳及遠端驗證。必要時在分支回復有問題的提交，重新走測試與 PR。程式回復不會自動回復資料庫。

## 11. 最小交付清單

- [ ] 用原始局面重現，記下預期與實際差異。檢查桌機、手機、兩個入口與切頁後狀態。
- [ ] 依影響範圍測試 5DB 往返、跨帳號隔離、規則 0、禁手、停止、未完成結果與 Worker 清理。
- [ ] 核對相關規格、檔案清單、AGENTS.md 與本檔。確認未提交私密設定、測試棋譜或建置暫存。
- [ ] 回報實際測試、未測項目、PR、提交與部署狀態，區分文件已提交、CI 已通過和站點已更新。

## 12. 給下一位 AI 的起始指令

> 請先讀根目錄 BD1-HANDOFF.md 與 AGENTS.md，再核對 GitHub 5871224/VCF 最新版本和指定功能的正式規格。指出此次涉及的資料流與回歸風險，直接修改正式來源，同批更新交接手冊及相關規格。保留現有棋譜與原始方向，依分支流程測試。完成後以繁體中文回報已驗證的結果及限制。
