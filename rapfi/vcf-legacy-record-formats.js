"use strict";
// External file adapters; the editable document and cloud format remain 5DB.
(function(global){
  const BOARD_SIZE=15, BOARD_CELLS=225, BLACK=1, WHITE=2, EMPTY=0, PASS=-1;
  const LZ4_FRAME_MAGIC=0x184d2204, LIMIT=64*1024*1024, MAX_NODES=100000;
  const enc=new TextEncoder(), opposite=s=>3-s;
  const check=(ok,msg)=>{if(!ok)throw new Error(msg)};
  const node=(move=-1,stone=0,text="",marks=[])=>({move,stone,text,marks,children:[]});
  const doc=(board,side,root)=>({width:15,height:15,mode:board.some(Boolean)?"puzzle":"record",nextSide:side,board:Array.from(board),title:"",currentPath:[],root});
  function validate(d){global.FiveDB.validate(d);check(d.width===15&&d.height===15,"DB / LIB 僅支援 15×15 棋盤");return d}
  class ByteWriter {
    constructor() { this.bytes = []; }
    u8(value) { this.bytes.push(Number(value) & 0xff); }
    u16(value) {
      const v = Number(value) & 0xffff;
      this.bytes.push(v & 0xff, (v >>> 8) & 0xff);
    }
    u32(value) {
      const v = Number(value) >>> 0;
      this.bytes.push(v & 0xff, (v >>> 8) & 0xff, (v >>> 16) & 0xff, (v >>> 24) & 0xff);
    }
    raw(values) {
      for (const value of values) this.u8(value);
    }
    finish() { return new Uint8Array(this.bytes); }
  }

  // Rapfi 預設以標準 LZ4 frame 保存 Yixin DB。使用合法的 uncompressed
  // LZ4 blocks 可避免額外壓縮相依，同時讓外部 Rapfi/Yixin reader 看到
  // 與一般交換檔相同的 LZ4 frame magic / descriptor。
  const LZ4_FRAME_MAGIC_BYTES = [0x04, 0x22, 0x4d, 0x18];
  const LZ4_FLG = 0x44; // version=01, dependent blocks, content checksum
  const LZ4_BD = 0x40;  // 64 KiB maximum block size
  const LZ4_BLOCK_MAX = 64 * 1024;
  const XXH32_P1 = 0x9e3779b1;
  const XXH32_P2 = 0x85ebca77;
  const XXH32_P3 = 0xc2b2ae3d;
  const XXH32_P4 = 0x27d4eb2f;
  const XXH32_P5 = 0x165667b1;

  function rotl32(value, shift) {
    return ((value << shift) | (value >>> (32 - shift))) >>> 0;
  }

  function readU32LE(bytes, offset) {
    return (bytes[offset]
      | (bytes[offset + 1] << 8)
      | (bytes[offset + 2] << 16)
      | (bytes[offset + 3] << 24)) >>> 0;
  }

  function xxhash32(value, seed = 0) {
    const bytes = value instanceof Uint8Array ? value : new Uint8Array(value || 0);
    const length = bytes.length;
    let offset = 0;
    let hash;
    const round = (acc, input) => {
      acc = (acc + Math.imul(input, XXH32_P2)) >>> 0;
      acc = rotl32(acc, 13);
      return Math.imul(acc, XXH32_P1) >>> 0;
    };

    if (length >= 16) {
      let v1 = (Number(seed) + XXH32_P1 + XXH32_P2) >>> 0;
      let v2 = (Number(seed) + XXH32_P2) >>> 0;
      let v3 = Number(seed) >>> 0;
      let v4 = (Number(seed) - XXH32_P1) >>> 0;
      const limit = length - 16;
      while (offset <= limit) {
        v1 = round(v1, readU32LE(bytes, offset)); offset += 4;
        v2 = round(v2, readU32LE(bytes, offset)); offset += 4;
        v3 = round(v3, readU32LE(bytes, offset)); offset += 4;
        v4 = round(v4, readU32LE(bytes, offset)); offset += 4;
      }
      hash = (rotl32(v1, 1) + rotl32(v2, 7) + rotl32(v3, 12) + rotl32(v4, 18)) >>> 0;
    } else {
      hash = (Number(seed) + XXH32_P5) >>> 0;
    }

    hash = (hash + length) >>> 0;
    while (offset + 4 <= length) {
      hash = (hash + Math.imul(readU32LE(bytes, offset), XXH32_P3)) >>> 0;
      hash = Math.imul(rotl32(hash, 17), XXH32_P4) >>> 0;
      offset += 4;
    }
    while (offset < length) {
      hash = (hash + Math.imul(bytes[offset++], XXH32_P5)) >>> 0;
      hash = Math.imul(rotl32(hash, 11), XXH32_P1) >>> 0;
    }
    hash ^= hash >>> 15;
    hash = Math.imul(hash, XXH32_P2) >>> 0;
    hash ^= hash >>> 13;
    hash = Math.imul(hash, XXH32_P3) >>> 0;
    hash ^= hash >>> 16;
    return hash >>> 0;
  }

  function wrapLZ4Frame(value) {
    const payload = value instanceof Uint8Array ? value : new Uint8Array(value || 0);
    const writer = new ByteWriter();
    writer.raw(LZ4_FRAME_MAGIC_BYTES);
    writer.u8(LZ4_FLG);
    writer.u8(LZ4_BD);
    writer.u8((xxhash32(new Uint8Array([LZ4_FLG, LZ4_BD])) >>> 8) & 0xff);
    for (let offset = 0; offset < payload.length; offset += LZ4_BLOCK_MAX) {
      const block = payload.subarray(offset, Math.min(payload.length, offset + LZ4_BLOCK_MAX));
      writer.u32((0x80000000 | block.length) >>> 0); // standard uncompressed block
      writer.raw(block);
    }
    writer.u32(0); // EndMark
    writer.u32(xxhash32(payload)); // content checksum (FLG bit 2)
    return writer.finish();
  }

  class BinaryReader {
    constructor(bytes) {
      this.bytes = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes || 0);
      this.offset = 0;
    }
    remaining() { return this.bytes.length - this.offset; }
    need(count) {
      if (this.offset + count > this.bytes.length) throw new Error("棋譜檔案已截斷或格式錯誤");
    }
    u8() { this.need(1); return this.bytes[this.offset++]; }
    u16() {
      this.need(2);
      const value = this.bytes[this.offset] | (this.bytes[this.offset + 1] << 8);
      this.offset += 2;
      return value >>> 0;
    }
    u32() {
      this.need(4);
      const b = this.bytes;
      const p = this.offset;
      const value = (b[p] | (b[p + 1] << 8) | (b[p + 2] << 16) | (b[p + 3] << 24)) >>> 0;
      this.offset += 4;
      return value;
    }
    take(count) { this.need(count); const result = this.bytes.slice(this.offset, this.offset + count); this.offset += count; return result; }
    skip(count) { this.need(count); this.offset += count; }
  }

  function readU32At(bytes, offset) {
    if (offset + 4 > bytes.length) throw new Error("LZ4 frame 已截斷");
    return (bytes[offset] | (bytes[offset + 1] << 8) | (bytes[offset + 2] << 16) | (bytes[offset + 3] << 24)) >>> 0;
  }

  function decompressLZ4Frame(source) {
    const bytes = source instanceof Uint8Array ? source : new Uint8Array(source || 0);
    if (bytes.length < 7 || readU32At(bytes, 0) !== LZ4_FRAME_MAGIC) return bytes;

    let input = 4;
    const flg = bytes[input++];
    input++; // BD
    if ((flg >>> 6) !== 1) throw new Error("不支援的 LZ4 frame 版本");
    const hasBlockChecksum = Boolean(flg & 0x10);
    const hasContentSize = Boolean(flg & 0x08);
    const hasContentChecksum = Boolean(flg & 0x04);
    const hasDictId = Boolean(flg & 0x01);
    if (hasContentSize) input += 8;
    if (hasDictId) input += 4;
    input += 1; // header checksum
    if (input > bytes.length) throw new Error("LZ4 frame header 已截斷");

    let output = new Uint8Array(Math.max(65536, bytes.length * 2));
    let outputLength = 0;
    const ensureOutput = extra => {
      const required = outputLength + extra;
      check(required <= LIMIT, 'LZ4 解壓縮超過 64 MB');
      if (required <= output.length) return;
      let nextLength = output.length;
      while (nextLength < required) nextLength *= 2;
      const next = new Uint8Array(nextLength);
      next.set(output.subarray(0, outputLength));
      output = next;
    };
    const appendByte = value => {
      ensureOutput(1);
      output[outputLength++] = value;
    };

    while (true) {
      if (input + 4 > bytes.length) throw new Error("LZ4 block header 已截斷");
      let blockSize = readU32At(bytes, input);
      input += 4;
      if (blockSize === 0) break;
      const uncompressed = Boolean(blockSize & 0x80000000);
      blockSize &= 0x7fffffff;
      if (input + blockSize > bytes.length) throw new Error("LZ4 block 已截斷");
      const blockEnd = input + blockSize;

      if (uncompressed) {
        ensureOutput(blockSize);
        output.set(bytes.subarray(input, blockEnd), outputLength);
        outputLength += blockSize;
        input = blockEnd;
      } else {
        while (input < blockEnd) {
          const token = bytes[input++];
          let literalLength = token >>> 4;
          if (literalLength === 15) {
            let extension;
            do {
              if (input >= blockEnd) throw new Error("LZ4 literal length 已截斷");
              extension = bytes[input++];
              literalLength += extension;
            } while (extension === 255);
          }
          if (input + literalLength > blockEnd) throw new Error("LZ4 literal 超出 block");
          ensureOutput(literalLength);
          output.set(bytes.subarray(input, input + literalLength), outputLength);
          outputLength += literalLength;
          input += literalLength;
          if (input >= blockEnd) break;

          if (input + 2 > blockEnd) throw new Error("LZ4 match offset 已截斷");
          const offset = bytes[input] | (bytes[input + 1] << 8);
          input += 2;
          if (!offset || offset > outputLength) throw new Error("LZ4 match offset 無效");
          let matchLength = (token & 0x0f) + 4;
          if ((token & 0x0f) === 15) {
            let extension;
            do {
              if (input >= blockEnd) throw new Error("LZ4 match length 已截斷");
              extension = bytes[input++];
              matchLength += extension;
            } while (extension === 255);
          }
          for (let i = 0; i < matchLength; i++) appendByte(output[outputLength - offset]);
        }
      }
      if (hasBlockChecksum) {
        if (input + 4 > bytes.length) throw new Error("LZ4 block checksum 已截斷");
        input += 4;
      }
    }

    if (hasContentChecksum) {
      if (input + 4 > bytes.length) throw new Error("LZ4 content checksum 已截斷");
      input += 4;
    }
    return output.slice(0, outputLength);
  }

  function transformXY(x, y, transform) {
    const m = BOARD_SIZE - 1;
    switch (transform) {
      case 0: return [x, y];
      case 1: return [m - y, x];
      case 2: return [m - x, m - y];
      case 3: return [y, m - x];
      case 4: return [m - x, y];
      case 5: return [m - y, m - x];
      case 6: return [x, m - y];
      case 7: return [y, x];
      default: return [x, y];
    }
  }

  function positionListForTransform(board, stone, transform) {
    const positions = [];
    for (let idx = 0; idx < BOARD_CELLS; idx++) {
      if (board[idx] !== stone) continue;
      const x = idx % BOARD_SIZE;
      const y = Math.floor(idx / BOARD_SIZE);
      positions.push(transformXY(x, y, transform));
    }
    positions.sort((a, b) => a[0] - b[0] || a[1] - b[1]);
    return positions;
  }

  function comparePositionLists(left, right) {
    const length = Math.min(left.length, right.length);
    for (let i = 0; i < length; i++) {
      const dx = left[i][0] - right[i][0];
      if (dx) return dx;
      const dy = left[i][1] - right[i][1];
      if (dy) return dy;
    }
    return left.length - right.length;
  }

  function canonicalPositionInfo(board) {
    let best = null;
    for (let transform = 0; transform < 8; transform++) {
      const black = positionListForTransform(board, BLACK, transform);
      const white = positionListForTransform(board, WHITE, transform);
      const candidate = { black, white, transform };
      if (!best) {
        best = candidate;
        continue;
      }
      const blackCmp = comparePositionLists(candidate.black, best.black);
      if (blackCmp < 0 || (blackCmp === 0 && comparePositionLists(candidate.white, best.white) < 0)) {
        best = candidate;
      }
    }
    return best;
  }

  function canonicalPosition(board) {
    const { black, white } = canonicalPositionInfo(board);
    return { black, white };
  }

  function transformBoard(source, transform) {
    const target = new Uint8Array(BOARD_CELLS);
    for (let idx = 0; idx < BOARD_CELLS; idx++) {
      const stone = source[idx];
      if (!stone) continue;
      const x = idx % BOARD_SIZE;
      const y = Math.floor(idx / BOARD_SIZE);
      const [tx, ty] = transformXY(x, y, transform);
      target[ty * BOARD_SIZE + tx] = stone;
    }
    return target;
  }

  function rapfiHexCoord(char) {
    if (/^[0-9]$/.test(char)) return char.charCodeAt(0) - 48;
    if (/^[A-F]$/i.test(char)) return char.toUpperCase().charCodeAt(0) - 55;
    return -1;
  }

  function parseRapfiRecordText(text) {
    const raw = String(text || "").replace(/\0+$/g, "");
    const boardTexts = [];
    let comment = raw;
    if (raw.startsWith("@BTXT@")) {
      const separator = raw.indexOf("\b");
      const segment = raw.slice(6, separator >= 0 ? separator : raw.length);
      comment = separator >= 0 ? raw.slice(separator + 1) : "";
      for (const line of segment.split("\n")) {
        if (line.length <= 2) continue;
        const x = rapfiHexCoord(line[0]);
        const y = rapfiHexCoord(line[1]);
        const label = markerText(line.slice(2));
        if (label && x >= 0 && x < BOARD_SIZE && y >= 0 && y < BOARD_SIZE) boardTexts.push({ x, y, text: label });
      }
    }
    return { comment: comment.replace(/\b/g, "\n").trim(), boardTexts };
  }


  const clean=s=>String(s||"").replace(/\0/g,"");
  // Older YXDB writers left NUL bytes at the ends of individual labels.
  function markerText(value) {
    const text=clean(value).replace(/[\x01-\x1f\x7f]/g,"");
    let result="",size=0;
    for(const ch of text){
      const bytes=enc.encode(ch).length;
      if(size+bytes>256)break;
      result+=ch;size+=bytes;
    }
    return result;
  }
  function readText(b){try{return new TextDecoder("utf-8",{fatal:true}).decode(b)}catch(_){return new TextDecoder("gb18030").decode(b)}}
  function readPair(r){
    const b=[];
    while(r.remaining()>=2){const a=r.u8(),c=r.u8();if(a)b.push(a);if(a&&c)b.push(c);if(!a||!c)return readText(Uint8Array.from(b))}
    throw new Error("LIB 文字資料截斷");
  }
  function importLIB(bytes){
    const r=new BinaryReader(bytes),root=node();let count=0;
    check(r.remaining()>=22&&[255,82,101,110,76,105,98,255].every((v,i)=>r.bytes[i]===v),"不是 RenLib 棋譜");
    r.skip(20);
    function parse(parent,side,depth,first=false){
      check(depth<=226,"LIB 棋譜深度超過 5DB 上限");
      let sibling;
      do{
        const b=r.u8(),f=r.u8();check(++count<=MAX_NODES,"LIB 節點數超過上限");
        if(f&1)r.skip(2);
        const comment=f&8?readPair(r).replace(/^\x08/,""):"",label=f&1?readPair(r):"";
        const x=(b&15)-1,y=b>>>4,m=b?y*15+x:-1;
        check(!b||(x>=0&&x<15&&y<15),"LIB 落點不合法");
        if(first&&!b&&!(f&128)){root.text=comment;if(!(f&64))parse(root,side,depth)}
        else{
          check(!parent.children.some(c=>c.move===m),"LIB 存在重複分支落點");
          const n=node(m,side,comment);parent.children.push(n);
          const text=markerText(label);
          if(m>=0&&text)parent.marks.push({type:"text",x,y,text,color:0});
          if(!(f&64))parse(n,opposite(side),depth+1);
        }
        sibling=Boolean(f&128);first=false;
      }while(sibling);
    }
    parse(root,BLACK,1,true);check(r.remaining()===0,"LIB 尾端資料異常");
    return validate(doc(new Uint8Array(225),BLACK,root));
  }
  // Build an alternating history for a setup board, retaining real stone colours.
  // For LIB, use PASS for explicit non-alternating colours; DB refuses these.
  function exportTree(d,allowPass){
    const root=node();let tail=root,side=BLACK;
    function append(parent,m,s,text="",marks=[]){
      let n=parent.children.find(c=>c.move===m);
      if(!n){n=node(m,s,text,marks);parent.children.push(n)}
      else check(n.stone===s,"無法轉換重複落點");
      return n;
    }
    function align(parent,expected,target){
      if(expected===target)return parent;
      check(allowPass,"DB 無法無損表示此黑白手順或 PASS；請改用 LIB 或 5DB");
      return append(parent,-1,expected);
    }
    const q=[null,[],[]],p=[0,0,0];d.board.forEach((s,i)=>{if(s)q[s].push(i)});
    while(p[1]<q[1].length||p[2]<q[2].length){
      if(p[side]===q[side].length){check(allowPass,"DB 無法無損表示此初始盤面；請改用 LIB 或 5DB");tail=append(tail,-1,side)}
      else tail=append(tail,q[side][p[side]++],side);
      side=opposite(side);
    }
    tail=align(tail,side,d.nextSide);tail.text=d.root.text||"";tail.marks=d.root.marks||[];
    function visit(from,to,expected,depth){
      check(depth<=226,"棋譜手順過長");
      for(const c of from.children){
        check(allowPass||c.move>=0,"DB 不支援此 PASS 手順；請改用 LIB 或 5DB");
        const parent=align(to,expected,c.stone);
        // A PASS inserted for a different-colour branch cannot merge with an existing explicit PASS branch.
        check(!parent.children.some(n=>n.move===c.move),"轉換後分支衝突，請使用 5DB");
        const n=append(parent,c.move,c.stone,c.text,c.marks);visit(c,n,opposite(c.stone),depth+1);
      }
    }
    visit(d.root,tail,d.nextSide,0);return root;
  }
  function writePair(w,s,comment=false){
    const b=enc.encode(clean(s));if(comment)w.u8(8);w.raw(b);w.u8(0);
    if((b.length+(comment?1:0))%2===0)w.u8(0);
  }
  function exportLIB(d){
    validate(d);const root=exportTree(d,true),w=new ByteWriter();
    w.raw([255,82,101,110,76,105,98,255,3,0,255,255,255,255,255,255,255,255,255,255]);
    function children(parent,depth){
      check(depth<=226,"LIB 手順（含 PASS）超過 5DB 可回讀深度");
      parent.children.forEach((n,i)=>{
        const label=n.move>=0?(parent.marks||[]).find(m=>m.type==="text"&&m.x===n.move%15&&m.y===Math.floor(n.move/15))?.text||"":"";
        const comment=clean(n.text);
        w.u8(n.move<0?0:((Math.floor(n.move/15)<<4)|(n.move%15+1)));
        w.u8((n.children.length?0:64)|(i+1<parent.children.length?128:0)|(label?1:0)|(comment?8:0));
        if(label)w.raw([0,1]);if(comment)writePair(w,comment,true);if(label)writePair(w,label);
        if(n.children.length)children(n,depth+1);
      });
    }
    if(root.children[0]?.move===-1||root.text){w.u8(0);w.u8((root.children.length?0:64)|(root.text?8:0));if(root.text)writePair(w,root.text,true)}
    else check(root.children.length,"空白棋盤無法匯出 LIB");
    children(root,1);return w.finish();
  }
  function positionID(board,side,rule){
    const c=canonicalPositionInfo(board);return rule+":"+side+":"+c.black.map(p=>p.join(",")).join(";")+":"+c.white.map(p=>p.join(",")).join(";");
  }
  // Match Rapfi DBRecord::displayLabel, using its default sigmoid scale 200.
  // Stored values are from the child's side-to-move perspective.
  const DB_WIN_RATE_SCALE = 200;
  function dbMoveLabel(value) {
    const byte=value[0];
    const score=value.length>=3 ? (value[1]|value[2]<<8)<<16>>16 : 0;
    const bound=value.length>=5 ? value[3]&3 : 0;
    const evalForMove=-score;
    if(byte>=33&&byte<=126){
      const label=String.fromCharCode(byte);
      if(label.toLowerCase()==="w"||label.toLowerCase()==="l"){
        const mate=label.toLowerCase()==="w" ? evalForMove>29500 : evalForMove< -29500;
        return label+(mate&&Math.abs(evalForMove)<=30000 ? String(30001-Math.abs(evalForMove)) : "*");
      }
      return label;
    }
    if(byte===255&&value.length>=5&&bound===3&&Math.abs(score)<=30000){
      const rate=evalForMove>=29500?1:evalForMove<=-29500?0:1/(1+Math.exp(-evalForMove/DB_WIN_RATE_SCALE));
      return Math.max(0,Math.min(99,Math.floor(rate*100)))+"%";
    }
    return "";
  }
  function addMoveLabel(parent,move,label) {
    if(move<0||!label)return;
    const x=move%BOARD_SIZE,y=Math.floor(move/BOARD_SIZE);
    // The explicit board text is more specific than a child's result/tag.
    if(!parent.marks.some(m=>m.type==="text"&&m.x===x&&m.y===y))
      parent.marks.push({type:"text",x,y,text:label,color:0});
  }
  function importDB(source){
    const bytes=decompressLZ4Frame(source),r=new BinaryReader(bytes);check(bytes.length<=LIMIT,"DB 超過 64 MB");
    const count=r.u32();check(count>0&&count<=MAX_NODES+1,"DB 局面數超過上限或格式錯誤");
    const records=new Map();
    for(let i=0;i<count;i++){
      const key=r.take(r.u16()),value=r.take(r.u16());
      check(key.length>=3&&(key.length-3)%2===0,"DB key 不合法");
      if(key[1]===0&&key[2]===0)continue;
      check(key[0]<=2&&key[1]===15&&key[2]===15,"DB 僅支援 15×15 棋盤");
      const slots=(key.length-3)/2,bs=Math.ceil(slots/2),side=slots%2?WHITE:BLACK,board=new Uint8Array(225);
      check(slots<=225,"DB 棋子數超過上限");
      for(let s=0;s<slots;s++){
        const x=key[3+s*2],y=key[4+s*2];if(x===255&&y===255)continue;
        check(x<15&&y<15&&!board[y*15+x],"DB 棋子座標不合法");board[y*15+x]=s<bs?BLACK:WHITE;
      }
      const rule=key[0],id=positionID(board,side,rule);
      check(!records.has(id),"DB 含重複局面");
      records.set(id,{board,side,rule,slots,label:dbMoveLabel(value),meta:parseRapfiRecordText(value.length>5?readText(value.subarray(5)):""),children:[],parents:0});
    }
    check(r.remaining()===0&&records.size>0,"DB 尾端資料異常或沒有棋譜");
    // Infer possible edges by looking up canonical parent positions; do not scan every record.
    for(const n of records.values()){
      const prior=opposite(n.side),ids=new Set();let stones=0;
      for(let i=0;i<225;i++){
        if(n.board[i])stones++;
        if(n.board[i]!==prior)continue;
        n.board[i]=0;ids.add(positionID(n.board,prior,n.rule));n.board[i]=prior;
      }
      if(n.slots>stones)ids.add(positionID(n.board,prior,n.rule));
      for(const id of ids){const p=records.get(id);if(p&&p.slots+1===n.slots){p.children.push(n);n.parents++}}
    }
    const roots=[...records.values()].filter(n=>!n.parents);
    check(roots.length===1,"DB 含多個獨立局面或規則，無法無損轉成單一 5DB 棋譜");
    const root=roots[0];let total=0;
    function unfold(n,board,transform,move,stone,depth){
      check(++total<=MAX_NODES&&depth<=226,"DB 展開分支超過 5DB 上限");
      const marks=n.meta.boardTexts.map(m=>{const [x,y]=transformXY(m.x,m.y,transform);return{type:"text",x,y,text:m.text,color:0}});
      const out=node(move,stone,n.meta.comment,marks);
      for(const child of n.children){
        let found=null;
        for(let t=0;t<8&&!found;t++){
          const next=transformBoard(child.board,t);let added=-1,ok=true;
          for(let i=0;i<225;i++){if(board[i]===next[i])continue;if(board[i]||next[i]!==n.side||added>=0){ok=false;break}added=i}
          if(ok)found={next,added,t};
        }
        check(found,"DB 分支無法還原");
        check(!out.children.some(c=>c.move===found.added),"DB 分支還原後落點衝突");
        addMoveLabel(out,found.added,child.label);
        out.children.push(unfold(child,found.next,found.t,found.added,n.side,depth+1));
      }
      return out;
    }
    // Some YXDB files omit the empty position (or the first two positions).
    // If the initial move sequence is uniquely determined, restore it as real
    // history rather than a puzzle setup. Otherwise keep the original setup:
    // YXDB is a position database and cannot recover unknown earlier move order.
    const black=[],white=[];
    for(let i=0;i<BOARD_CELLS;i++){
      if(root.board[i]===BLACK)black.push(i);
      if(root.board[i]===WHITE)white.push(i);
    }
    const knownPrefix = black.length===1 && root.slots===black.length+white.length &&
      ((white.length===0 && root.side===WHITE)||(white.length===1 && root.side===BLACK));
    if(knownPrefix){
      const emptyRoot=node();
      const originalRoot=unfold(root,root.board,0,-1,0,root.slots);
      if(white.length===0){
        originalRoot.move=black[0];originalRoot.stone=BLACK;
        addMoveLabel(emptyRoot,black[0],root.label);
        emptyRoot.children.push(originalRoot);
      }else{
        const first=node(black[0],BLACK);
        emptyRoot.children.push(first);
        originalRoot.move=white[0];originalRoot.stone=WHITE;
        addMoveLabel(first,white[0],root.label);
        first.children.push(originalRoot);
      }
      // Restore the missing opening as moves, not as a preselected path.
      // Opening a game must start at the empty board; navigation selects moves.
      return validate(doc(new Uint8Array(BOARD_CELLS),BLACK,emptyRoot));
    }
    return validate(doc(root.board,root.side,unfold(root,root.board,0,-1,0,0)));
  }
  function exportDB(d,rule){
    validate(d);const root=exportTree(d,false),records=new Map();
    function visit(n,board,side){
      const c=canonicalPositionInfo(board),key=[rule,15,15];for(const p of c.black)key.push(...p);for(const p of c.white)key.push(...p);
      const labels=(n.marks||[]).filter(m=>m.type==="text").map(m=>{const [x,y]=transformXY(m.x,m.y,c.transform);return x.toString(16).toUpperCase()+y.toString(16).toUpperCase()+clean(m.text)});
      const comment=clean(n.text).replace(/\r\n?|\n/g,"\b"),text=labels.length?"@BTXT@"+labels.join("\n")+(comment?"\b"+comment:""):comment,id=key.join(",");
      if(!records.has(id)||(!records.get(id).text&&text))records.set(id,{key,text});
      for(const child of n.children){check(child.move>=0&&child.stone===side,"DB 無法表示非交替手順");const next=board.slice();next[child.move]=side;visit(child,next,opposite(side))}
    }
    visit(root,new Uint8Array(225),BLACK);
    const w=new ByteWriter(),meta=enc.encode('charset="UTF-8"');
    w.u32(records.size+1);w.u16(3);w.raw([0,0,0]);w.u16(5+meta.length);w.raw([0,0,0,0,0]);w.raw(meta);
    for(const rec of [...records.values()].sort((a,b)=>a.key.length-b.key.length||a.key.join(",").localeCompare(b.key.join(",")))){
      const b=enc.encode(rec.text);check(b.length<=65530,"DB 單一局面註解太長");
      w.u16(rec.key.length);w.raw(rec.key);w.u16(5+b.length);w.raw([255,0,0,0,0]);w.raw(b);
    }
    return wrapLZ4Frame(w.finish());
  }
  const api=Object.freeze({
    decode(bytes,format){bytes=bytes instanceof Uint8Array?bytes:new Uint8Array(bytes);check(bytes.length<=LIMIT,"棋譜超過 64 MB");if(format==="lib")return importLIB(bytes);if(format==="db")return importDB(bytes);throw new Error("未知棋譜格式")},
    encode(d,format,rule=2){if(format==="lib")return exportLIB(d);if(format==="db")return exportDB(d,[0,1,2].includes(Number(rule))?Number(rule):2);throw new Error("未知棋譜格式")}
  });
  global.VCFLegacyRecordFormats=api;
  if(typeof module!=="undefined"&&module.exports)module.exports=api;
})(typeof window!=="undefined"?window:globalThis);
