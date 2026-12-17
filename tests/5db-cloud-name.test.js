"use strict";
const assert = require("node:assert/strict");
const fs = require("node:fs");
const vm = require("node:vm");
const FiveDB = require("../rapfi/5db-format.js");
const source = fs.readFileSync("rapfi/vcf-5db-cloud.js", "utf8");
const record = {
  width:15,height:15,mode:"record",nextSide:1,
  title:"棋盤內的標題",board:Array(225).fill(0),currentPath:[],
  root:{move:-1,stone:0,text:"",marks:[],children:[]},
};
const calls=[];
const listenerMap = new Map();
let imported = null;
const fetch=async (url,options={})=>{
  calls.push({url:String(url),options});
  if(String(url).includes("auth_me")) return {ok:true,status:200,json:async()=>({ok:true,logged_in:true,data:{user_id:5,email:"test@example.com"}})};
  if(String(url).includes("public_config")) return {ok:true,status:200,json:async()=>({ok:true,data:{google_client_id:""}})};
  if(String(url).includes("action=get")) {
    const bytes = FiveDB.encode(record);
    return {ok:true,status:200,headers:{get(name){
      return ({ "X-5DB-Title":encodeURIComponent(record.title), "X-5DB-File-Name":encodeURIComponent("原始檔名"),
        "X-5DB-Folder-Id":"7", "X-5DB-Revision":"a".repeat(64), "X-5DB-Record-Count":"1" })[name] || null;
    }},arrayBuffer:async()=>bytes.buffer.slice(bytes.byteOffset,bytes.byteOffset+bytes.byteLength)};
  }
  if(String(url).includes("action=record_rename")) return {ok:true,status:200,json:async()=>({ok:true,id:41,file_name:"新名稱"})};
  if(String(url).includes("action=update")) return {ok:true,status:200,json:async()=>({ok:true,id:41,revision:"b".repeat(64)})};
  if(String(url).includes("action=save")) return {ok:true,status:200,json:async()=>({ok:true,id:1,revision:"c".repeat(64)})};
  throw Error("unmocked "+url);
};
const window={
  VCFWorkbenchRecord:{workspace:()=>({mode:"record"}),import5DBDocument:async doc => {imported = doc; return true;},export5DBDocument:()=>{
    return structuredClone(record);
  }},
  FiveDB,
  addEventListener(type,fn){listenerMap.set(type,fn);},
};
const document={getElementById:()=>null,addEventListener(){}};
vm.runInNewContext(source,{window,document,fetch,URLSearchParams,AbortController,
 setTimeout,clearTimeout,TextEncoder,TextDecoder,Date,Uint8Array,Blob,console}, {filename:"vcf-5db-cloud.js"});
(async()=>{
  await window.VCFCloud5DB.authMe();
  await window.VCFCloud5DB.saveCurrent("下載檔案名稱");
  const call=calls.find(x=>x.url.includes("action=save"));
  assert.ok(call,"save endpoint called");
  const url=new URL(call.url,"https://example.test");
  assert.equal(url.searchParams.get("file_name"),"下載檔案名稱");
  assert.equal(url.searchParams.get("title"),"棋盤內的標題");
  assert.equal(FiveDB.decode(call.options.body).title,"棋盤內的標題");
  assert.equal(call.options.headers["X-5DB-Preview"], "15x15:"+"0".repeat(225),
    "save sends a tiny precomputed position instead of requiring a full file download");
  assert.equal(call.options.credentials, "same-origin", "5DB must use the shared Sched session cookie");
  assert.ok(calls.find(x => x.url.includes("/Sched/api/index.php?action=auth_me")));
  assert.equal(record.title,"棋盤內的標題","no mutation");
  await window.VCFCloud5DB.saveCurrent("另一名稱.5db");
  const next=new URL(calls.at(-1).url,"https://example.test");
  assert.equal(next.searchParams.get("file_name"),"另一名稱");
  assert.equal(next.searchParams.get("title"),"棋盤內的標題");
  const loaded = await window.VCFCloud5DB.load(41);
  assert.equal(loaded.meta.fileName, "原始檔名");
  assert.equal(imported.title, "棋盤內的標題", "cloud get imports into editable 5DB workbench");
  assert.equal(window.VCFCloud5DB.currentMeta.id, 41);
  await window.VCFCloud5DB.renameRecord(41, "新名稱.5db");
  const renamed = new URL(calls.at(-1).url,"https://example.test");
  assert.equal(renamed.searchParams.get("action"),"record_rename");
  assert.equal(renamed.searchParams.get("id"),"41");
  assert.equal(renamed.searchParams.get("file_name"),"新名稱");
  assert.equal(calls.at(-1).options.body,undefined,"rename sends no 5DB payload");
  assert.equal(window.VCFCloud5DB.currentMeta.fileName,"新名稱");
  assert.equal(window.VCFCloud5DB.currentMeta.revision,"a".repeat(64));
  assert.equal(imported.title,"棋盤內的標題");
  record.title = "修改後標題";
  const updated = await window.VCFCloud5DB.saveCurrent();
  assert.equal(updated.updated, true);
  const updateUrl = new URL(calls.at(-1).url, "https://example.test");
  assert.equal(updateUrl.searchParams.get("action"), "update");
  assert.equal(updateUrl.searchParams.get("id"), "41");
  assert.equal(updateUrl.searchParams.get("revision"), "a".repeat(64));
  assert.equal(updateUrl.searchParams.get("title"), "修改後標題");
  assert.equal(updateUrl.searchParams.has("file_name"), false, "in-place save keeps file name");
  assert.equal(updateUrl.searchParams.has("folder_id"), false, "in-place save keeps folder");
  assert.equal(window.VCFCloud5DB.currentMeta.revision, "b".repeat(64));
  await window.VCFCloud5DB.saveCurrent();
  assert.equal(new URL(calls.at(-1).url, "https://example.test").searchParams.get("revision"), "b".repeat(64),
    "subsequent update uses server revision");
  listenerMap.get("vcf-workspace-mode-changed")({detail:{source:"new-workspace"}});
  assert.equal(window.VCFCloud5DB.currentMeta, null, "new workbench unlinks old cloud record");
  await window.VCFCloud5DB.saveCurrent("新棋譜");
  assert.equal(new URL(calls.at(-1).url, "https://example.test").searchParams.get("action"), "save");
  console.log("5DB cloud editable loading, revision-safe overwrite and Save As passed");
})().catch(error=>{console.error(error);process.exitCode=1});
