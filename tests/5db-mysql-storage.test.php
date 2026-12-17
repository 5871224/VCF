<?php
declare(strict_types=1);
define('VCF_5DB_STORAGE_TEST', true);
require __DIR__.'/../api/5db.php';

function check5(bool $ok, string $message): void {
    if (!$ok) throw new RuntimeException($message);
}
$db5 = new PDO('mysql:host=127.0.0.1;port=33306;charset=utf8mb4','root','test-only-password',[
    PDO::ATTR_ERRMODE=>PDO::ERRMODE_EXCEPTION,
    PDO::ATTR_DEFAULT_FETCH_MODE=>PDO::FETCH_ASSOC,
    PDO::ATTR_EMULATE_PREPARES=>false,
]);
foreach (explode(';', file_get_contents(__DIR__.'/fixtures/5db-mysql-schema.sql')) as $sql) {
    if (trim($sql)!=='') $db5->exec($sql);
}
$base=sys_get_temp_dir().'/vcf-5db-ci-'.bin2hex(random_bytes(8));
mkdir($base.'/public_html',0700,true);
mkdir($base.'/private',0700);
$_SERVER['DOCUMENT_ROOT']=$base.'/public_html';
putenv('VCF_5DB_STORAGE_DIR='.$base.'/private');
$key=hash('sha256','ci@example.invalid');
$dir=$base.'/private/'.$key;
mkdir($dir,0700);
// Storage-boundary fixtures: valid 5DB header, checksum and embedded binary bytes.
function fixture5(string $bytes): string {
    return '5DB1'.chr(15).chr(15).chr(0).chr(1).
        pack('V3',strlen($bytes),(int)hexdec(hash('fnv1a32',$bytes)),1).$bytes;
}
$p1=fixture5("\x00\xff\x01\x02\x00");
$p2=fixture5("\x00\xfe\x02\x03\x00");
$stamp='2026-12-17T00:00:00Z';
$item=['id'=>7,'file_name'=>'棋譜甲','title'=>'題目甲','record_count'=>1,'compressed_size'=>strlen($p1),
    'created_at'=>$stamp,'updated_at'=>$stamp,'preview'=>'15x15:'.str_repeat('0',225),'folder_id'=>3];
$source=['next_id'=>10,'next_folder_id'=>5,'folders'=>[2=>['id'=>2,'name'=>'上層','parent_id'=>0],
    3=>['id'=>3,'name'=>'下層','parent_id'=>2]],'records'=>[7=>$item]];
file_put_contents($dir.'/7.5db',$p1);
file_put_contents($dir.'/index.json',json_encode($source,JSON_UNESCAPED_UNICODE|JSON_THROW_ON_ERROR));
$legacyIndex=file_get_contents($dir.'/index.json');

$doc=loadDbManifest5(101,$key);
check5($doc['next_id']===10 && $doc['next_folder_id']===5,'original counters');
check5($doc['folders']==$source['folders'],'folder hierarchy');
check5($doc['records'][7]===$item+['revision'=>hash('sha256',$p1)],'record metadata');
check5(queryDb5('SELECT payload FROM renjuorg_5DB.VCF_5DB_RECORDS WHERE user_id=? AND id=?',[101,7])->fetchColumn()===$p1,'binary migration');
finishDb5();
// Other members cannot access the first member's ID.
$other=loadDbManifest5(102,hash('sha256','other@example.invalid'));
check5($other['records']===[],'account isolation');
finishDb5();
$doc=loadDbManifest5(101,$key);
$before=$doc;
$doc['records'][7]['folder_id']=2;
$doc['records'][7]['file_name']='更名棋譜';
saveDbManifest5(101,$doc,$before);
finishDb5();
$doc=loadDbManifest5(101,$key);
check5($doc['records'][7]['folder_id']===2,'metadata-only move');
check5($doc['records'][7]['file_name']==='更名棋譜','metadata-only rename');
check5($doc['records'][7]['title']===$item['title'] && $doc['records'][7]['revision']===hash('sha256',$p1) && $doc['records'][7]['updated_at']===$stamp,'rename preserves title, revision and modification time');
check5(queryDb5('SELECT payload FROM renjuorg_5DB.VCF_5DB_RECORDS WHERE user_id=? AND id=?',[101,7])->fetchColumn()===$p1,'move retains payload');
$before=$doc;
$updated=$doc['records'][7];
$updated['compressed_size']=strlen($p2);
putDbRecord5(101,$updated,$p2,true);
finishDb5();
$doc=loadDbManifest5(101,$key);
check5($doc['records'][7]['revision']===hash('sha256',$p2),'revision updated');
$before=$doc;
$new=$item;
$new['id']=$doc['next_id']++;
putDbRecord5(101,$new,$p1,false);
$doc['records'][$new['id']]=$new;
saveDbManifest5(101,$doc,$before);
finishDb5();
$doc=loadDbManifest5(101,$key);
check5(isset($doc['records'][10]) && $doc['next_id']===11,'new record and ID counter');
$before=$doc;
unset($doc['records'][7]);
saveDbManifest5(101,$doc,$before);
finishDb5();
$doc=loadDbManifest5(101,$key);
check5(!isset($doc['records'][7]) && isset($doc['records'][10]),'deletion not resurrected by migration');
finishDb5();
check5(file_get_contents($dir.'/7.5db')===$p1 && file_get_contents($dir.'/index.json')===$legacyIndex,'original backup unchanged');
echo "5DB MySQL integration passed\n";
