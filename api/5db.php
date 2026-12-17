<?php
/**
 * 5DB 1.0 authenticated private storage.
 *
 * Identity is verified through the shared Sched HttpOnly login cookie and
 * AuthTokenService; Google and Email users have the same private storage.
 * This API never parses legacy YXDB, LIB or VCFDB files.
 * Database storage is isolated in renjuorg_5DB. Legacy files are read only for migration.
 */
declare(strict_types=1);
header('Content-Type: application/json; charset=utf-8');
header('Cache-Control: no-store, private');
header('X-Content-Type-Options: nosniff');

const FIVE_DB_MAX_FILE = 67108864;
const FIVE_DB_MAX_ACCOUNT = 134217728;
// Limit request bytes for reliable parsing, not the number of chess records.
const FIVE_DB_MOVE_REQUEST_BYTES = 262144;

function fail5(string $message, int $code = 400): never {
    $pdo = $GLOBALS['db5'] ?? null;
    if ($pdo instanceof PDO && $pdo->inTransaction()) $pdo->rollBack();
    http_response_code($code);
    echo json_encode(['ok' => false, 'error' => $message], JSON_UNESCAPED_UNICODE | JSON_INVALID_UTF8_SUBSTITUTE);
    exit;
}
function reply5(array $data): never {
    finishDb5();
    echo json_encode(['ok' => true] + $data, JSON_UNESCAPED_UNICODE | JSON_INVALID_UTF8_SUBSTITUTE);
    exit;
}
function authenticate5(): array {
    if (empty($_COOKIE['sched_site_auth']) && empty($_COOKIE['sched_auth']))
        fail5('請先登入協會會員帳號', 401);

    // Both applications are deployed under the same website root.
    $schedApi = realpath(dirname(__DIR__, 2).'/Sched/api');
    if (!$schedApi || !is_file($schedApi.'/AuthTokenService.php') || !is_file($schedApi.'/config.php'))
        fail5('共用會員驗證服務尚未部署', 503);

    try {
        require_once $schedApi.'/AuthTokenService.php';
        $config = require $schedApi.'/config.php';
        $db = $config['db'] ?? [];
        $dsn = sprintf('mysql:host=%s;dbname=%s;charset=%s',
            $db['host'] ?? '', $db['dbname'] ?? '', $db['charset'] ?? 'utf8mb4');
        $pdo = new PDO($dsn, (string)($db['user'] ?? ''), (string)($db['pass'] ?? ''), [
            PDO::ATTR_ERRMODE => PDO::ERRMODE_EXCEPTION,
            PDO::ATTR_DEFAULT_FETCH_MODE => PDO::FETCH_ASSOC,
        ]);
        $user = authCurrentUser($pdo, $config);
    } catch (Throwable $error) {
        error_log('5DB Sched authentication failed: '.$error->getMessage());
        fail5('共用會員驗證服務目前無法使用', 503);
    }
    if (!$user) fail5('會員登入已失效，請重新登入', 401);
    $email = strtolower(trim((string)($user['email'] ?? '')));
    if (!filter_var($email, FILTER_VALIDATE_EMAIL)) fail5('會員帳號缺少有效 Email', 403);
    // Preserve the existing private directory for users who already saved 5DB.
    // Sched authUserPayload() exposes the validated member ID as user_id.
    $id = filter_var($user['user_id'] ?? null, FILTER_VALIDATE_INT, ['options' => ['min_range' => 1]]);
    if (!$id) fail5('會員帳號識別碼無效', 403);
    $pdo->setAttribute(PDO::ATTR_EMULATE_PREPARES, false);
    return [$pdo, $id, hash('sha256', $email)];
}
function storage5(): string {
    $root = realpath((string)($_SERVER['DOCUMENT_ROOT'] ?? ''));
    if (!$root || !is_dir($root)) fail5('私有儲存根目錄未設定', 503);
    $configured = getenv('VCF_5DB_STORAGE_DIR');
    $parent = realpath(dirname($root));
    if (!$parent) fail5('無法定位站台私有目錄', 503);
    // Shared hosts often place a subdomain DOCUMENT_ROOT inside public_html.
    // The sibling of DOCUMENT_ROOT could then itself be publicly reachable.
    // Walk up to the public web-root folder and use its parent instead.
    $privateBase = $parent;
    $publicRoot = null;
    $cursor = $root;
    while ($cursor !== dirname($cursor)) {
        if (preg_match('/^(public_html|www|htdocs|httpdocs|wwwroot|html)$/i', basename($cursor))) {
            $publicRoot = $cursor;
            $privateBase = dirname($cursor);
            break;
        }
        $cursor = dirname($cursor);
    }
    $path = is_string($configured) && trim($configured) !== ''
        ? rtrim(trim($configured), DIRECTORY_SEPARATOR)
        : $privateBase.DIRECTORY_SEPARATOR.'vcf-5db-private';
    if (!str_starts_with($path, DIRECTORY_SEPARATOR)) fail5('私有目錄必須是絕對路徑', 503);
    if (!is_dir($path) && !@mkdir($path, 0700, true) && !is_dir($path))
        fail5('無法建立 5DB 私有儲存目錄，請設定 VCF_5DB_STORAGE_DIR', 503);
    $real = realpath($path);
    if (!$real || $real === $root || str_starts_with($real, $root.DIRECTORY_SEPARATOR)
        || ($publicRoot !== null
            && ($real === $publicRoot || str_starts_with($real, $publicRoot.DIRECTORY_SEPARATOR))))
        fail5('私有儲存目錄不能位於公開網站內', 503);
    return $real;
}
function manifest5($fp): array {
    rewind($fp);
    $raw = stream_get_contents($fp);
    if ($raw === false || $raw === '') return ['next_id' => 1, 'records' => [], 'next_folder_id' => 1, 'folders' => []];
    $doc = json_decode($raw, true);
    if (!is_array($doc) || !isset($doc['records']) || !is_array($doc['records']))
        fail5('雲端索引資料損壞，已停止寫入以保護現有資料', 503);
    if (!isset($doc['folders'])) $doc['folders'] = [];
    if (!is_array($doc['folders'])) fail5('雲端資料夾索引損壞，已停止寫入以保護現有資料', 503);
    if (!isset($doc['next_folder_id'])) $doc['next_folder_id'] = 1;
    return $doc;
}
// Only the authenticated account's metadata and payloads are queried.
function queryDb5(string $sql, array $params = []): PDOStatement {
    $stmt = $GLOBALS['db5']->prepare($sql);
    $stmt->execute($params);
    return $stmt;
}
function finishDb5(): void {
    $pdo = $GLOBALS['db5'] ?? null;
    if ($pdo instanceof PDO && $pdo->inTransaction()) $pdo->commit();
    if (is_resource($GLOBALS['legacyMigrationLock5'] ?? null)) {
        fclose($GLOBALS['legacyMigrationLock5']);
        unset($GLOBALS['legacyMigrationLock5']);
    }
}
function putDbRecord5(int $user, array $item, string $payload, bool $update): void {
    $revision = hash('sha256', $payload);
    $params = [
        (int)$item['folder_id'], (string)$item['file_name'], (string)$item['title'],
        (int)$item['record_count'], (int)$item['compressed_size'], (string)$item['created_at'],
        (string)$item['updated_at'], (string)$item['preview'], $revision, $payload, $user, (int)$item['id'],
    ];
    if ($update) {
        queryDb5('UPDATE renjuorg_5DB.VCF_5DB_RECORDS SET folder_id=?,file_name=?,title=?,record_count=?,compressed_size=?,created_at=?,updated_at=?,preview=?,revision=?,payload=? WHERE user_id=? AND id=?', $params);
    } else {
        queryDb5('INSERT INTO renjuorg_5DB.VCF_5DB_RECORDS (folder_id,file_name,title,record_count,compressed_size,created_at,updated_at,preview,revision,payload,user_id,id) VALUES (?,?,?,?,?,?,?,?,?,?,?,?)', $params);
    }
}
function putDbFolder5(int $user, array $folder, bool $update): void {
    $params = [(int)$folder['parent_id'], (string)$folder['name'], $user, (int)$folder['id']];
    queryDb5($update
        ? 'UPDATE renjuorg_5DB.VCF_5DB_FOLDERS SET parent_id=?,name=? WHERE user_id=? AND id=?'
        : 'INSERT INTO renjuorg_5DB.VCF_5DB_FOLDERS (parent_id,name,user_id,id) VALUES (?,?,?,?)', $params);
}
function legacyRecordMetadata5(array $record, int $id): array {
    return [
        'id'=>$id, 'file_name'=>(string)($record['file_name'] ?? $record['title'] ?? '棋譜-'.$id),
        'title'=>(string)($record['title'] ?? ''), 'record_count'=>(int)($record['record_count'] ?? 0),
        'compressed_size'=>(int)($record['compressed_size'] ?? 0),
        'created_at'=>(string)($record['created_at'] ?? $record['updated_at'] ?? ''),
        'updated_at'=>(string)($record['updated_at'] ?? $record['created_at'] ?? ''),
        'preview'=>(string)($record['preview'] ?? ''), 'folder_id'=>(int)($record['folder_id'] ?? 0),
    ];
}
function migrateLegacy5(int $user, string $legacyKey): void {
    // The account row is locked and all inserts remain in a single transaction.
    // Do not create, change, or delete any of the old files.
    $dir = storage5().DIRECTORY_SEPARATOR.$legacyKey;
    $path = $dir.DIRECTORY_SEPARATOR.'index.json';
    $legacy = ['next_id'=>1, 'next_folder_id'=>1, 'folders'=>[], 'records'=>[]];
    $fp = null;
    if (is_dir($dir)) {
        if (!is_file($path)) {
            if (glob($dir.DIRECTORY_SEPARATOR.'*.5db')) fail5('舊棋譜索引遺失，已停止遷移', 503);
        } else {
            $fp = @fopen($path, 'rb');
            if (!$fp || !flock($fp, LOCK_SH)) fail5('舊棋譜索引無法讀取', 503);
            $legacy = manifest5($fp);
        }
    }
    $folders = $legacy['folders'];
    $records = $legacy['records'];
    foreach (glob($dir.DIRECTORY_SEPARATOR.'*.5db') ?: [] as $legacyFile) {
        $id = basename($legacyFile, '.5db');
        if (!isset($records[$id])) fail5('發現未列入索引的舊棋譜，已停止遷移以保護資料',503);
    }
    $nextFolder = max(1, (int)($legacy['next_folder_id'] ?? 1));
    $nextRecord = max(1, (int)($legacy['next_id'] ?? 1));
    foreach ($folders as $key => $folder) {
        $id = (int)$key;
        $parent = (int)($folder['parent_id'] ?? 0);
        if ($id < 1 || $id >= 2147483647 || $id !== (int)($folder['id'] ?? 0) ||
            ($parent !== 0 && !isset($folders[(string)$parent]))) fail5('舊資料夾索引不合法', 503);
        $seen = [$id=>true];
        for ($cursor=$parent; $cursor!==0; $cursor=(int)$folders[(string)$cursor]['parent_id']) {
            if (isset($seen[$cursor]) || !isset($folders[(string)$cursor])) fail5('舊資料夾階層不合法', 503);
            $seen[$cursor]=true;
        }
        putDbFolder5($user, ['id'=>$id,'parent_id'=>$parent,'name'=>(string)$folder['name']], false);
        $nextFolder = max($nextFolder, $id+1);
    }
    $expected = [];
    foreach ($records as $key => $record) {
        $id=(int)$key;
        if ($id < 1 || $id >= 2147483647 || $id !== (int)($record['id'] ?? 0)) fail5('舊棋譜編號不合法', 503);
        $item=legacyRecordMetadata5($record,$id);
        if ($item['folder_id'] !== 0 && !isset($folders[(string)$item['folder_id']])) fail5('舊棋譜資料夾不存在',503);
        $payload=@file_get_contents($dir.DIRECTORY_SEPARATOR.$id.'.5db');
        if (!is_string($payload) || strlen($payload) !== $item['compressed_size'] ||
            verify5($payload) !== $item['record_count']) fail5('舊棋譜內容校驗失敗，已停止遷移',503);
        putDbRecord5($user,$item,$payload,false);
        $expected[$id]=hash('sha256',$payload);
        $nextRecord=max($nextRecord,$id+1);
    }
    $actual=queryDb5('SELECT id,revision,SHA2(payload,256) AS actual_hash FROM renjuorg_5DB.VCF_5DB_RECORDS WHERE user_id=?',[$user])->fetchAll();
    if (count($actual)!==count($expected)) fail5('棋譜遷移數量不符',503);
    foreach ($actual as $row) {
        if (!isset($expected[(int)$row['id']]) || !hash_equals($expected[(int)$row['id']],$row['actual_hash']) ||
            !hash_equals($row['revision'],$row['actual_hash'])) fail5('棋譜遷移 SHA-256 不符',503);
    }
    $folderCount=(int)queryDb5('SELECT COUNT(*) FROM renjuorg_5DB.VCF_5DB_FOLDERS WHERE user_id=?',[$user])->fetchColumn();
    if ($folderCount!==count($folders)) fail5('資料夾遷移數量不符',503);
    queryDb5('UPDATE renjuorg_5DB.VCF_5DB_ACCOUNTS SET next_id=?,next_folder_id=?,migrated=1 WHERE user_id=?',[$nextRecord,$nextFolder,$user]);
    // Retain the read lock until the database transaction commits.
    $GLOBALS['legacyMigrationLock5']=$fp;
}
function loadDbManifest5(int $user, string $legacyKey): array {
    $GLOBALS['db5']->beginTransaction();
    queryDb5('INSERT INTO renjuorg_5DB.VCF_5DB_ACCOUNTS (user_id) VALUES (?) ON DUPLICATE KEY UPDATE user_id=user_id',[$user]);
    $account=queryDb5('SELECT next_id,next_folder_id,migrated FROM renjuorg_5DB.VCF_5DB_ACCOUNTS WHERE user_id=? FOR UPDATE',[$user])->fetch();
    if (!(int)$account['migrated']) {
        migrateLegacy5($user,$legacyKey);
        $account=queryDb5('SELECT next_id,next_folder_id,migrated FROM renjuorg_5DB.VCF_5DB_ACCOUNTS WHERE user_id=?',[$user])->fetch();
    }
    $doc=['next_id'=>(int)$account['next_id'],'next_folder_id'=>(int)$account['next_folder_id'],'records'=>[],'folders'=>[]];
    foreach (queryDb5('SELECT id,parent_id,name FROM renjuorg_5DB.VCF_5DB_FOLDERS WHERE user_id=? ORDER BY id',[$user])->fetchAll() as $r) {
        $id=(int)$r['id']; $doc['folders'][$id]=['id'=>$id,'parent_id'=>(int)$r['parent_id'],'name'=>$r['name']];
    }
    foreach (queryDb5('SELECT id,file_name,title,record_count,compressed_size,created_at,updated_at,preview,folder_id,revision FROM renjuorg_5DB.VCF_5DB_RECORDS WHERE user_id=? ORDER BY id',[$user])->fetchAll() as $r) {
        $id=(int)$r['id']; $doc['records'][$id]=legacyRecordMetadata5($r,$id)+['revision'=>$r['revision']];
    }
    return $doc;
}
function saveDbManifest5(int $user, array $doc, array $before): void {
    // Metadata-only operations must never rewrite binary payloads.
    foreach ($doc['folders'] as $id=>$folder) {
        if (!isset($before['folders'][$id])) putDbFolder5($user,$folder,false);
        elseif ($folder!==$before['folders'][$id]) putDbFolder5($user,$folder,true);
    }
    foreach ($before['folders'] as $id=>$folder) {
        if (!isset($doc['folders'][$id])) queryDb5('DELETE FROM renjuorg_5DB.VCF_5DB_FOLDERS WHERE user_id=? AND id=?',[$user,$id]);
    }
    $moved=[];
    foreach ($before['records'] as $id=>$record) {
        if (!isset($doc['records'][$id])) queryDb5('DELETE FROM renjuorg_5DB.VCF_5DB_RECORDS WHERE user_id=? AND id=?',[$user,$id]);
        else {
            $next=$doc['records'][$id];
            if ($record['folder_id']!==$next['folder_id']) $moved[$next['folder_id']][]=$id;
            if ($record['file_name']!==$next['file_name'])
                queryDb5('UPDATE renjuorg_5DB.VCF_5DB_RECORDS SET file_name=? WHERE user_id=? AND id=?',[$next['file_name'],$user,$id]);
        }
    }
    foreach ($moved as $folder=>$ids) {
        foreach (array_chunk($ids,1000) as $chunk) {
            $marks=implode(',',array_fill(0,count($chunk),'?'));
            queryDb5('UPDATE renjuorg_5DB.VCF_5DB_RECORDS SET folder_id=? WHERE user_id=? AND id IN ('.$marks.')',array_merge([$folder,$user],$chunk));
        }
    }
    if ($doc['next_id']!==$before['next_id'] || $doc['next_folder_id']!==$before['next_folder_id'])
        queryDb5('UPDATE renjuorg_5DB.VCF_5DB_ACCOUNTS SET next_id=?,next_folder_id=? WHERE user_id=?',[$doc['next_id'],$doc['next_folder_id'],$user]);
}

function verify5(string $body): int {
    $len = strlen($body);
    if ($len < 25 || $len > FIVE_DB_MAX_FILE || substr($body, 0, 4) !== '5DB1') fail5('只接受 5DB 1.0 二進位檔案');
    $width = ord($body[4]); $height = ord($body[5]);
    $mode = ord($body[6]); $side = ord($body[7]);
    if (!$width || !$height || $mode > 2 || ($side !== 1 && $side !== 2)) fail5('5DB 標頭錯誤');
    $declared = unpack('V', substr($body, 8, 4))[1];
    $sum = unpack('V', substr($body, 12, 4))[1];
    $nodes = unpack('V', substr($body, 16, 4))[1];
    if ($declared !== $len - 20 || $nodes < 1 || $nodes > 100000) fail5('5DB 長度或節點數不合法');
    if ((int)hexdec(hash('fnv1a32', substr($body, 20))) !== $sum) fail5('5DB 檔案校驗失敗');
    return $nodes;
}
function positiveId5(): int {
    $id = filter_input(INPUT_GET, 'id', FILTER_VALIDATE_INT, ['options' => ['min_range' => 1]]);
    if (!$id) fail5('棋譜編號不合法');
    return (int)$id;
}
function folderId5(array $manifest, string $field): int {
    $value = (string)($_GET[$field] ?? '0');
    if (!preg_match('/^(0|[1-9][0-9]*)$/D', $value) || strlen($value) > 10) fail5('資料夾編號不合法');
    $id = (int)$value;
    if ($id > 2147483647 || ($id > 0 && !isset($manifest['folders'][(string)$id])))
        fail5('資料夾不存在', 404);
    return $id;
}
function recordFileName5(): string {
    $fileName = trim((string)($_GET['file_name'] ?? ''));
    if (preg_match('/\.5db$/i', $fileName)) $fileName = substr($fileName, 0, -4);
    if ($fileName === '' || strlen($fileName) > 1000
        || preg_match('~[\\\\/:*?"<>|\\x00-\\x1f]~', $fileName)
        || preg_match_all('/./us', $fileName, $fileChars) === false
        || count($fileChars[0]) > 250) fail5('檔案名稱不合法');
    if ($fileName === '.' || $fileName === '..') fail5('檔案名稱不合法');
    return $fileName;
}
function folderName5(): string {
    $name = trim((string)($_GET['name'] ?? ''));
    if ($name === '' || strlen($name) > 512 || (preg_match_all('/./us', $name, $characters) === false || count($characters[0]) > 80)
        || preg_match('~[\\\\/:*?"<>|\\x00-\\x1f]~', $name))
        fail5('資料夾名稱不合法（最多 80 字，不能包含路徑符號）');
    return $name;
}
function uniqueSibling5(array $folders, int $parentId, string $name, int $except = 0): void {
    foreach ($folders as $folder) {
        if ((int)$folder['id'] !== $except && (int)$folder['parent_id'] === $parentId
            && $folder['name'] === $name) fail5('同一層已有相同名稱的資料夾');
    }
}
if (PHP_SAPI === 'cli' && defined('VCF_5DB_STORAGE_TEST')) return;
if ($_SERVER['REQUEST_METHOD'] === 'OPTIONS') { http_response_code(204); exit; }
$origin = (string)($_SERVER['HTTP_ORIGIN'] ?? '');
$expectedOrigin = ((isset($_SERVER['HTTPS']) && $_SERVER['HTTPS'] !== 'off') ||
    (strtolower((string)($_SERVER['HTTP_X_FORWARDED_PROTO'] ?? '')) === 'https')
    ? 'https://' : 'http://') . (string)($_SERVER['HTTP_HOST'] ?? '');
if (($origin !== '' && $origin !== $expectedOrigin) ||
    ($origin === '' && ($_SERVER['HTTP_SEC_FETCH_SITE'] ?? '') === 'cross-site'))
    fail5('不允許的請求來源', 403);
$action = (string)($_GET['action'] ?? '');
$method = (string)($_SERVER['REQUEST_METHOD'] ?? '');
if (!in_array($action, ['list','get','save','update','delete','folder_create','folder_rename','folder_move','folder_delete','record_rename','record_move','records_move'], true)) fail5('不支援的 5DB 操作', 404);
if (($action === 'list' || $action === 'get') && $method !== 'GET') fail5('HTTP 方法錯誤', 405);
if (!in_array($action, ['list','get'], true) && $method !== 'POST') fail5('HTTP 方法錯誤', 405);
set_exception_handler(static function (Throwable $error): void {
    error_log('5DB MySQL operation failed: '.$error->getMessage());
    fail5('棋譜資料庫操作失敗，原有資料未變更',503);
});
[$db5,$user,$legacyKey]=authenticate5();
$manifest=loadDbManifest5($user,$legacyKey);
$before=$manifest;
$records = $manifest['records'];
if ($action === 'list') {
    $items = array_values($records);
    usort($items, static fn($a, $b) => strcmp((string)$b['updated_at'], (string)$a['updated_at']));
    foreach ($items as &$item) unset($item['filename'], $item['revision']);
    finishDb5();
    reply5(['records' => $items, 'folders' => array_values($manifest['folders'])]);
}
if ($action === 'get') {
    $id = positiveId5();
    $record = $records[(string)$id] ?? null;
    if (!$record) fail5('找不到該帳號的 5DB 棋譜', 404);
    $payload = queryDb5('SELECT payload FROM renjuorg_5DB.VCF_5DB_RECORDS WHERE user_id=? AND id=?',[$user,$id])->fetchColumn();
    if (!is_string($payload)) fail5('5DB 雲端檔案不存在', 503);
    verify5($payload);
    if (!hash_equals($record['revision'],hash('sha256',$payload))) fail5('棋譜資料校驗失敗',503);
    finishDb5();
    header_remove('Content-Type');
    header('Content-Type: application/octet-stream');
    header('Content-Disposition: attachment; filename="cloud-'.$id.'.5db"');
    header('X-5DB-Id: '.$id);
    header('X-5DB-Title: '.rawurlencode((string)($record['title'] ?? '')));
    header('X-5DB-File-Name: '.rawurlencode((string)($record['file_name'] ?? $record['title'] ?? '')));
    header('X-5DB-Record-Count: '.(int)$record['record_count']);
    header('X-5DB-Size: '.strlen($payload));
    header('X-5DB-Folder-Id: '.(int)($record['folder_id'] ?? 0));
    header('X-5DB-Revision: '.hash('sha256', $payload));
    header('Content-Length: '.strlen($payload));
    echo $payload;
    exit;
}
if ($action === 'save' || $action === 'update') {
    $updating = $action === 'update';
    $id = $updating ? positiveId5() : (int)($manifest['next_id'] ?? 1);
    if ($id <= 0 || $id >= 2147483647) fail5('棋譜編號已達上限');
    $prior = $updating ? ($records[(string)$id] ?? null) : null;
    if ($updating && !$prior) fail5('找不到要更新的雲端棋譜', 404);
    if ($updating) {
        // Avoid losing changes from another browser tab or device.
        $expected = (string)($_GET['revision'] ?? '');
        if (!preg_match('/^[a-f0-9]{64}$/D', $expected)) fail5('缺少原棋譜版本資訊');
        $actual = $prior['revision'];
        if (!is_string($actual)) fail5('原雲端棋譜檔案不存在', 503);
        if (!hash_equals($actual, $expected))
            fail5('棋譜已由其他視窗更新，請重新載入後再儲存（原檔未覆寫）', 409);
    }
    $size = (int)($_SERVER['CONTENT_LENGTH'] ?? 0);
    if ($size > FIVE_DB_MAX_FILE) fail5('5DB 超過 64 MB 上限', 413);
    $payload = file_get_contents('php://input');
    if (!is_string($payload)) fail5('無法讀取 5DB 檔案');
    $nodeCount = verify5($payload);
    // The small list-only preview is derived from the validated document.
    $preview = (string)($_SERVER['HTTP_X_5DB_PREVIEW'] ?? '');
    if ($preview !== '') {
        if (strlen($preview) > 700
            || !preg_match('/^([0-9]{1,3})x([0-9]{1,3}):([012]+)$/D', $preview, $parts)
            || (int)$parts[1] !== ord($payload[4])
            || (int)$parts[2] !== ord($payload[5])
            || strlen($parts[3]) !== (int)$parts[1] * (int)$parts[2])
            fail5('5DB 棋盤縮圖資料不合法');
    }
    $total = array_sum(array_map(static fn($r) => (int)($r['compressed_size'] ?? 0), $records));
    $replacedSize = $updating ? (int)($prior['compressed_size'] ?? 0) : 0;
    if ($total - $replacedSize + strlen($payload) > FIVE_DB_MAX_ACCOUNT)
        fail5('雲端已達 128 MB 容量上限', 413);
    $title = trim((string)($_GET['title'] ?? ''));
    if (strlen($title) > 1000 || preg_match_all('/./us', $title, $matches) === false
        || count($matches[0]) > 250) fail5('棋譜標題過長');
    if ($updating) {
        // Updating keeps the record ID, file name, folder and creation time.
        $fileName = (string)($prior['file_name'] ?? $prior['title'] ?? '棋譜-'.$id);
        $folderId = (int)($prior['folder_id'] ?? 0);
    } else {
        $fileName = recordFileName5();
        $folderId = folderId5($manifest, 'folder_id');
    }
    $now = gmdate('Y-m-d\TH:i:s\Z');
    $item = array_merge($prior ?? [], [
        'id' => $id, 'file_name' => $fileName, 'title' => $title, 'record_count' => $nodeCount,
        'compressed_size' => strlen($payload),
        'created_at' => $updating ? ($prior['created_at'] ?? $now) : $now,
        'updated_at' => $now, 'preview' => $preview, 'folder_id' => $folderId,
    ]);
    if (!$updating) $manifest['next_id'] = $id + 1;
    putDbRecord5($user,$item,$payload,$updating);
    $manifest['records'][(string)$id] = $item;
    saveDbManifest5($user,$manifest,$before);
    finishDb5();
    reply5(['id' => $id, 'record_count' => $nodeCount,
        'compressed_size' => strlen($payload), 'revision' => hash('sha256', $payload)]);
}
if ($action === 'record_rename') {
    $id = positiveId5();
    if (!isset($records[(string)$id])) fail5('找不到該帳號的棋譜', 404);
    $fileName = recordFileName5();
    $manifest['records'][(string)$id]['file_name'] = $fileName;
    saveDbManifest5($user,$manifest,$before);
    reply5(['id'=>$id, 'file_name'=>$fileName]);
}
if (str_starts_with($action, 'folder_') || $action === 'record_move' || $action === 'records_move') {
    $folders = $manifest['folders'];
    if ($action === 'folder_create') {
        $parentId = folderId5($manifest, 'parent_id');
        $name = folderName5();
        uniqueSibling5($folders, $parentId, $name);
        $id = (int)$manifest['next_folder_id'];
        if ($id < 1 || $id >= 2147483647) fail5('資料夾編號已達上限');
        $manifest['next_folder_id'] = $id + 1;
        $folder = ['id' => $id, 'name' => $name, 'parent_id' => $parentId];
        $manifest['folders'][(string)$id] = $folder;
        saveDbManifest5($user,$manifest,$before);
        reply5(['folder' => $folder]);
    }
    if ($action === 'records_move') {
        // Move multiple records by folder_id only. Never read or rewrite .5db binaries.
        // Validate all IDs before the single manifest write: no partial server-side move.
        $folderId = folderId5($manifest, 'folder_id');
        if ((int)($_SERVER['CONTENT_LENGTH'] ?? 0) > FIVE_DB_MOVE_REQUEST_BYTES)
            fail5('批次移動請求過大，請由網頁自動分批', 413);
        $raw = file_get_contents('php://input');
        if (!is_string($raw) || strlen($raw) > FIVE_DB_MOVE_REQUEST_BYTES)
            fail5('批次移動請求過大，請由網頁自動分批', 413);
        $body = json_decode($raw, true);
        $ids = is_array($body) ? ($body['ids'] ?? null) : null;
        if (!is_array($ids) || !array_is_list($ids) || !$ids)
            fail5('批次移動資料格式不合法');
        $unique = [];
        foreach ($ids as $id) {
            if (!is_int($id) || $id <= 0 || $id >= 2147483647
                || !isset($records[(string)$id])) fail5('批次移動包含無效或不存在的棋譜編號', 400);
            $unique[(string)$id] = $id;
        }
        $changed = 0;
        foreach ($unique as $id) {
            if ((int)($records[(string)$id]['folder_id'] ?? 0) !== $folderId) {
                $manifest['records'][(string)$id]['folder_id'] = $folderId;
                $changed++;
            }
        }
        if ($changed > 0) saveDbManifest5($user,$manifest,$before);
        finishDb5();
        reply5(['folder_id' => $folderId, 'moved' => $changed, 'ids' => array_values($unique)]);
    }
    if ($action === 'record_move') {
        $id = positiveId5();
        if (!isset($records[(string)$id])) fail5('找不到該帳號的棋譜', 404);
        $folderId = folderId5($manifest, 'folder_id');
        $manifest['records'][(string)$id]['folder_id'] = $folderId;
        saveDbManifest5($user,$manifest,$before);
        reply5(['id' => $id, 'folder_id' => $folderId]);
    }
    $id = positiveId5();
    if (!isset($folders[(string)$id])) fail5('找不到資料夾', 404);
    if ($action === 'folder_rename') {
        $name = folderName5();
        uniqueSibling5($folders, (int)$folders[(string)$id]['parent_id'], $name, $id);
        $manifest['folders'][(string)$id]['name'] = $name;
        saveDbManifest5($user,$manifest,$before);
        reply5(['folder' => $manifest['folders'][(string)$id]]);
    }
    if ($action === 'folder_move') {
        $parentId = folderId5($manifest, 'parent_id');
        $cursor = $parentId;
        while ($cursor !== 0) {
            if ($cursor === $id) fail5('不能將資料夾移到自己或下層資料夾');
            $cursor = (int)$folders[(string)$cursor]['parent_id'];
        }
        uniqueSibling5($folders, $parentId, (string)$folders[(string)$id]['name'], $id);
        if ((int)$manifest['folders'][(string)$id]['parent_id'] !== $parentId) {
            $manifest['folders'][(string)$id]['parent_id'] = $parentId;
            saveDbManifest5($user,$manifest,$before);
        }
        finishDb5();
        reply5(['folder' => $manifest['folders'][(string)$id]]);
    }
    foreach ($folders as $folder) {
        if ((int)$folder['parent_id'] === $id) fail5('資料夾仍有子資料夾，請先移動或刪除子資料夾');
    }
    foreach ($records as $record) {
        if ((int)($record['folder_id'] ?? 0) === $id) fail5('資料夾仍有棋譜，請先移動棋譜');
    }
    unset($manifest['folders'][(string)$id]);
    saveDbManifest5($user,$manifest,$before);
    reply5(['id' => $id]);
}
$id = positiveId5();
if (!isset($records[(string)$id])) fail5('找不到該帳號的 5DB 棋譜', 404);
unset($manifest['records'][(string)$id]);
saveDbManifest5($user,$manifest,$before);
finishDb5();
reply5(['id' => $id]);
