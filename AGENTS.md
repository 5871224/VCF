# VCF 專案開發規則

## AI 接手與同步維護

- 所有 AI 接手時，請先完整閱讀根目錄的 [BD1-HANDOFF.md](./BD1-HANDOFF.md)，再核對目前分支、相關原始碼與工作流程，才開始修改。
- 每次修改程式，必須在同一批提交或 PR 同步更新該交接文件。更新受影響的章節、實際驗證方法及注意事項。若架構與操作未變，仍須更新相關檢查要點或核對基準。
- 提交前比對程式與交接文件，移除過時資訊，禁止寫入密碼、金鑰、Cookie 值或個人棋譜。

## 1. 文件

- [`規格書.MD`](規格書.MD) 是工作台、搜尋核心與題目產生器的唯一正式產品規格。
- [`禁手判斷規格.MD`](禁手判斷規格.MD) 只保存棋型、長連與禁手遞迴的實作規格。
- [`檔案用途總覽.MD`](檔案用途總覽.MD) 保存所有追蹤檔案、載入關係與使用狀態，不複製產品行為規格。
- 本檔只保存開發流程與不可跨越的專案邊界，不複製產品功能規格。
- 每次修改功能、介面、搜尋邏輯、參數、預設值、資料格式或部署方式，必須在同一批變更更新 `規格書.MD`。
- 新增、刪除、重新命名檔案，或改變載入／建置關係時，必須在同一批變更更新 `檔案用途總覽.MD`。
- Markdown 只描述目前正式狀態；新規格取代舊規格時直接改寫或刪除舊內容，不保留版本沿革、淘汰方案或互相衝突的附註。
- 修改完成前，搜尋根目錄及相關子目錄的 Markdown 與 workflow，確認沒有殘留已刪除文件的連結或舊數值。

## 2. 對外正式頁與測試頁

對外正式頁 [5DB](https://www.renju.org.tw/5db/) · 測試頁 [BD1](https://www.renju.org.tw/BD1/)

BD1 供開發與測試，可包含實驗功能。新增測試功能預設只放在 BD1，經確認要對外開放後才加入 5DB。兩頁共用來源與資源，每次改動都要確認 5DB 的入口、功能與棋譜操作未受影響。

修改前檢查 `tools/prepare-server-site.py` 的 `compact_workbench`，驗證兩頁的顯示與功能隔離。以下為共用搜尋引擎路徑。

```text
/BD1/（測試頁與共用資源，index.html）
  → rapfi/engine/vcf-bitboard-engine.js / .wasm
  → rapfi/vcf-bitboard-main.js
  → rapfi/vcf-bitboard-worker.js
```

題目產生器使用獨立 Worker：

```text
makevcf-generator-core.js
  → rapfi/vcf-bitboard-worker.js
  → rapfi/engine/vcf-bitboard-engine.js / .wasm
```

- `/BD1/` 只以根 `index.html` 作為工作台入口；VCF repository 不再發布 GitHub Pages。
- 根目錄 `index.html` 是唯一工作台 HTML 來源；既有 `/5db/` 精簡入口由同一伺服器 artifact 產生並共用 `/BD1/` 資源，不得建立第二套追蹤 HTML 或其他公開別名。
- `/rapfi/` 只作為引擎、Worker、UI 模組及明確命名的實驗室資源，不得建立另一份工作台 `index.html`。
- 題目產生器不得共用或中止主分析 Worker。
- 專案只維護瀏覽器版；不得重新加入 `app/`、`cpp/`、Electron、WebView2、Native executable 或桌面打包流程。

## 3. 規則值

規則值固定為：

- `0 = 自由`
- `1 = 無禁`
- `2 = 有禁`

不得使用會把 `0` 當成預設值的真假值回退。每個 Worker 搜尋、防守與棋型請求都要明確附帶規則值。

## 4. 變更原則

- 優先修改正式來源，不以額外修補層長期保留兩套互相覆蓋的邏輯。
- 工作台跨模組行為統一使用 `rapfi/vcf-bitboard-generator-compat.js` 提供的具名 Registry／事件：`vcfSetRules`、`vcf-board-changed`、`vcfRegisterBusyHook`、`vcfRegisterStatusFormatter`、`vcfRegisterTrimGroupsProvider`、`vcfRegisterSearchHandler`。
- `VCFWorkbenchRecord` 以原始座標的 5DB 初始盤面與棋譜樹作為唯一執行期資料來源；SVG board 只負責顯示，不得另存可操作盤面。分支、註解、標記與當前路線皆由 5DB 管理，不依賴 Rapfi canonical position 反推。
- `_renderBoardArr` 與相容 `_setBoardArr` 只允許 5DB 工作台資料層用來重畫；題目產生器、圖片匯入、搜尋 UI 等功能模組必須用 `VCFWorkbenchRecord.playAt/replacePosition/replaceHistory/clearPosition`。
- Bitboard 搜尋引擎是唯讀計算服務；搜尋前由目前 5DB 盤面轉成 225 格／引擎格式，搜尋結果只能進計算展示 overlay，不得自動寫入 5DB 分支。
- 功能模組不得重新指派 `setBusy`、`setStatus`、`doSearch`、`doAddVCF`、`engine.findVCF`、`engine.trimVCFGroups`、`pool.getLevelPoints`、`_setBoardArr` 或 `_clearBoard`；只有工作台 runtime 可建立一次正式 dispatcher。
- 題目產生器一次執行共用單一 `GenerationContext`；新增設定或控制項鎖定行為應使用具名提供者／Hook，不得覆寫 `genOptions` 或核心 `genSetBusy`。
- 題目產生器回放只可訂閱核心具名事件；不得覆寫驗證、搜尋、結果或忙碌函式，也不得操作舊回放按鈕、讀取已渲染盤面或用延遲排程合併時間軸。
- 題目產生器的搜尋驗證只有 `makevcf-generator-search-policy.js` 一套正式政策，最終唯一化與補齊只有 `makevcf-generator-finalize.js` 一套流程；不得再新增平行版本或包裝舊函式。
- 候選加成、設定、材料來源、狀態文字與結果摘要必須使用核心 Registry；功能模組不得重新指派全域 `gen*` 函式。
- 固定載入的介面模組必須一次初始化；除等待 OpenCV 等外部非同步資源外，不得用全頁 `MutationObserver`、輪詢或延遲重試拼裝介面。
- 建置腳本不得注入已淘汰的舊流程；程式重構後同步更新建置驗證。
- `index.html` 必須明確列出正式腳本順序；`makevcf-mobile.js`、加成、相容、狀態或回放模組不得動態載入其他正式功能檔。
- BD1 與 CI 建置驗證不得使用 `writeFileSync`、字串替換或其他方式改寫 Git 追蹤來源。
- BD1 基礎靜態 artifact 必須使用明確 allowlist 組裝，不得以 `cp -R` 將整個相容、原型、測試或 C++ 來源目錄部署到公開網站。
- 搜尋限制、中止與部分結果必須可區分；不得把未完整結果描述為已證明。
- C++、Wasm、Worker、主執行緒與題目產生器若共用資料格式或 ABI，必須在同一批變更更新並驗證。
- 本機與雲端棋譜僅使用 5DB 1.0；不得新增舊版 VCFDB／YXDB／LIB 匯入支援。登入與瑞士制賽程共用 `/Sched/api/index.php` 的 Google／Email 會員及 `sched_site_auth` HttpOnly Cookie；BD1 直接在頁面中央呈現與 Sched `EmailAuthDialog` 相同的單層登入介面，不使用 `/Sched/rank-auth.html` iframe，也不放會員管理按鈕；不得再自建 Google token 或呼叫 `/BD/api/yxdb.php`。雲端使用 `/BD1/api/5db.php`，透過 Sched `AuthTokenService` 驗證同一使用者；檔案不得落在任何公開網站根目錄內，失敗必須在對話框顯示原因及重試，不得留下無限讀取畫面。
- 介面名稱、按鈕文字、選單值與文件用語必須一致。

## 5. 開發分支、測試與整批部署

- **所有功能修改先在 `develop` 分支**完成，同一批程式、介面、測試、規格與建置設定集中整理，不得逐檔直接推送 `main`。
- `develop` 的 push **只觸發 CI，不部署 BD1**。測試紅燈要在開發分支修正，不得跳過驗證。
- 完成整批修改後開立 `develop → main` Pull Request；確定工作台測試、題目產生器、Native／Wasm 等相關 CI 全部通過，再以**一次 PR 合併**進入 `main`。
- `main` push 才執行正式部署，部署內再次驗證必要測試、上傳 FTPS、驗證 `/BD1/deployment.json`。新的 `main` 提交不得中途取消正在進行的 FTPS 上傳。
- 只有 GitHub Actions `Success` 且遠端 revision 等於部署 SHA，才能宣告上線。失敗時先看 GitHub Actions job logs，修正測試後重新驗證，不在 `main` 連續猜測式提交。
- 開始新一批修改前要將 `develop` 同步到最新 `main`；緊急修復也須在分支先測試並透過單次 PR 合併。避免大量取消的部署紀錄。

## 6. 驗證

搜尋核心變更至少執行：

- Native C++ 編譯與自我測試。
- LTO SIMD Wasm 編譯。
- Wasm ABI 測試。
- JavaScript 語法檢查。
- 相同盤面與相同限制下的結果、節點與耗時比較。

題目產生器變更至少執行：

- 所有 `makevcf-generator-*.js` 語法檢查。
- 專用 Worker、規則傳遞、搜尋限制與剪枝選擇測試。
- 一般題、白方抓禁題、較短／其他 VCF 補守、最終補齊與回放測試。
- 桌機與手機瀏覽器版面檢查。
- `規格書.MD` 同步更新。

部署變更後：

- 確認 BD1 基礎 artifact 只有 allowlist 內的正式網頁資源，沒有 `rapfi/index.html`、桌面版、C++ 原始碼、測試原型或已刪除工具頁。
- 確認 `develop` push 與 `main` PR 只執行測試；通過後集中合併到 `main`，才以一次部署建置、FTPS 上傳與遠端雜湊驗證，且不中途取消部署。
- 確認 `/BD1/deployment.json` 的 revision 等於該次 VCF `github.sha`。

## 執行期驗證與熱路徑效能
- `vcfBbSelfTest`、`vcfBbSearchV2SelfTest` 與完整棋型表自測只在 Native／Wasm CI 執行；正式瀏覽器執行個體只做固定盤面的 ABI 冒煙檢查。
- 主搜尋 Worker 與主執行緒同步 Wasm 各保留一次環境檢查；同質 Worker Pool 不得重複完整或冒煙自測。
- Worker RPC 邊界、C++ 匯出 ABI、規則／顏色／索引範圍及指定 VCF 基準路線驗證必須保留；同一候選在同一盤面、同一限制下的成功驗證結果不得再次重算。
- 熱路徑避免為 225 格盤面建立短命陣列或重複寫入 Wasm heap；任何調整都必須以相同盤面比較結果、節點與耗時，不能用改變候選順序或放寬驗證換取速度。
- 同一驗證契約只保留一個正式測試檔與命令入口；workflow 應呼叫正式測試，不得內嵌或平行維護同義驗證。
