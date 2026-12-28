# VCF Analyzer

15×15 連珠／五子棋 VCF 局面分析與題目產生工具。

對外正式頁 [5DB](https://www.renju.org.tw/5db/) · 測試頁 [BD1](https://www.renju.org.tw/BD1/)

BD1 供開發與測試，可包含實驗功能。新增測試功能預設只放在 BD1，經確認要對外開放後才加入 5DB。兩頁共用來源與資源，每次改動都要確認 5DB 的入口、功能與棋譜操作未受影響。

根目錄 `index.html` 是唯一工作台來源；`/5db/` 正式頁共用 `/BD1/` 資源。`/rapfi/` 只保存引擎、Worker、介面模組與明確命名的實驗室資源，不提供 `index.html` 入口。專案只維護瀏覽器版，不再包含 Electron、WebView2 或 Native 桌面包裝。

## 主要功能

- 黑方／白方單組、多組與最短 VCF。
- 單一路線及全部 VCF 防守。
- VCT 候選點與補黑／補白搜尋。
- 有禁、無禁、自由三種規則及黑棋禁手顯示。
- 圖片、截圖與手機相機棋盤匯入。
- 指定 1～10 步的 VCF 題目產生器。
- 5DB 1.0 原生二進位棋譜：原始方向、任意初始黑白子、樹狀分支、註解與十色標記。
- 5DB 本機匯入／匯出及登入帳號隔離的雲端儲存；不提供舊版 VCFDB／LIB／YXDB 檔案匯入。
- 題目答案、N 點與逐顆補子回放。

## 正式架構

```text
/BD1/（測試頁與共用資源，index.html）
  → rapfi/engine/vcf-bitboard-engine.js / .wasm
  → rapfi/vcf-bitboard-main.js
  → rapfi/vcf-bitboard-worker.js
```

主工作台透過單一生命週期介面管理規則切換、忙碌狀態、盤面變更與擴充搜尋；功能模組不得互相覆寫全域函式。5DB 格式本身可記錄不同棋盤尺寸，但目前工作台與計算引擎仍固定為 15×15。

題目產生器使用獨立 Worker：

```text
makevcf-generator-core.js
  → rapfi/vcf-bitboard-worker.js
  → rapfi/engine/vcf-bitboard-engine.js / .wasm
```

## 開發與發布

先將同一批修改集中在 `develop`，推送時只會進行 CI 測試，不上傳 BD1。
確認測試通過後，經 `develop → main` Pull Request 一次合併，才由 `main` 自動部署正式網站。
進行中的 FTPS 部署不會被新提交中途取消；最終以 GitHub Actions 成功與 `/BD1/deployment.json` 版本一致為準。

## 文件

接手請先閱讀 [BD1 開發交接手冊](BD1-HANDOFF.md)，每次修改程式須同步更新。

- [VCF 分析工具正式規格](規格書.MD)：工作台、搜尋與題目產生器的唯一產品規格。
- [專案開發規則](AGENTS.md)：開發、文件維護、驗證與部署規則。
- [禁手判斷規格](禁手判斷規格.MD)：棋型、長連與禁手遞迴的專門實作規格。
- [檔案用途總覽](檔案用途總覽.MD)：所有追蹤檔案、載入關係與使用狀態。

Markdown 只保留目前正式狀態。功能、參數、介面、資料格式或部署方式變更時，必須同步更新 `規格書.MD`，不得另建重複規格文件。
