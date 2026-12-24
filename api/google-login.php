<?php
declare(strict_types=1);
// Google Identity Services redirect POST. Shared pages use Sched. The legacy BD button has its own verifier.
header('Cache-Control: no-store, private');
header('Referrer-Policy: no-referrer');
header('X-Content-Type-Options: nosniff');
header('Content-Type: text/html; charset=utf-8');
$nonce = base64_encode(random_bytes(24));
header("Content-Security-Policy: default-src 'none'; script-src 'nonce-$nonce'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'");
if ($_SERVER['REQUEST_METHOD'] !== 'POST') {
    header('Allow: POST');
    http_response_code(405);
    exit('請從 BD1 開始登入。');
}
$cookie = $_COOKIE['g_csrf_token'] ?? null;
$csrf = $_POST['g_csrf_token'] ?? null;
$credential = $_POST['credential'] ?? null;
if (!is_string($cookie) || $cookie === '' || !is_string($csrf) || !hash_equals($cookie, $csrf)
    || !is_string($credential) || strlen($credential) > 16384
    || !preg_match('/^[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+$/D', $credential)) {
    http_response_code(403);
    exit('登入驗證資料缺少或已失效。<a href="/BD1/">返回 BD1</a>');
}
// Preserve the POST body for the separate legacy BD account system only.
if (($_POST['state'] ?? '') === 'renju-legacy-bd') {
    header('Location: /BD/api/gis-return.php', true, 307);
    exit;
}
?>
<!doctype html><html lang="zh-Hant"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>連珠協會會員登入</title>
<p id="status">正在確認 Google 登入…</p>
<a href="/BD1/">返回 BD1</a>
<script nonce="<?= $nonce ?>">
(async () => {
  try {
    const response = await fetch('/Sched/api/index.php?action=auth_google', {
      method: 'POST', credentials: 'same-origin', redirect: 'error', cache: 'no-store',
      signal: AbortSignal.timeout(20000),
      headers: {'Content-Type': 'application/json'},
      body: JSON.stringify({id_token: <?= json_encode($credential, JSON_HEX_TAG) ?>})
    });
    if (!response.ok || !(await response.json()).ok) throw new Error();
    let destination = '/BD1/';
    try {
      const key = 'renju.google.return';
      const raw = sessionStorage.getItem(key);
      sessionStorage.removeItem(key);
      if (raw) {
        const {url, time} = JSON.parse(raw);
        const page = new URL(url);
        const age = Date.now() - time;
        if (page.origin === location.origin && !page.username && !page.password &&
            age >= 0 && age < 1800000 &&
            /^\/(?:BD1|5db|Sched|rank)\/(?:[a-zA-Z0-9_-]+\.(?:html?|php))?$/.test(page.pathname)) {
          destination = page.href;
        }
      }
    } catch { /* Fall back to BD1 when storage is unavailable. */ }
    location.replace(destination);
  } catch {
    document.getElementById('status').textContent = 'Google 登入未完成，請返回 BD1 改用 Email 或外部瀏覽器。';
  }
})();
</script></html>
