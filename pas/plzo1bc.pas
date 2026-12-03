{ plzo - LZO1B / LZO1C compatible compressors (levels 1..9, 99, 999) and
  LZO1C-999; native FreePascal port of c/plzo_1bc_c.c and c/plzo_1c_999.c.
  Output is byte-identical to the C code (see doc/COMPRESSOR-1B-1C.md and
  doc/COMPRESSOR-1C-2A.md for which levels match liblzo2).
  SPDX-License-Identifier: MIT }
unit plzo1bc;

{$mode objfpc}{$H+}{$goto on}{$pointermath on}{$R-}{$Q-}

interface

uses plzo1x;

{ level: 1..9, 99 (both) and 999 (1B only, like the C code: for LZO1C-999
  use Lzo1c999Compress; Lzo1cCompress(999) returns PLZO_E_INVALID_ARGUMENT).
  wrk: optional work memory for levels 1..9 / 99 (at most 262144 bytes are
  used; nil = allocated internally). dst needs room for
  slen + slen div 16 + 64 bytes in the worst case; dlen is output only. }
function Lzo1bCompress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  level: Integer; wrk: Pointer = nil): Integer;
function Lzo1cCompress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  level: Integer; wrk: Pointer = nil): Integer;
{ byte-exact equivalent of plzo_1c_999_compress }
function Lzo1c999Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;

implementation

const
  M2_MAX_OFF = 8192;
  NIL_POS    = $ffffffff;
  NO_NEXT    = High(SizeUInt);

type
  PLongWordArr = PLongWord;

{ ------------------------------------------------------------------ }
{ literal runs: chunks of 256 << k (k = 7..1), one 280-byte chunk, then
  a short run }
function PutLits(op, s: PByte; n: SizeUInt): PByte;
var
  c: SizeUInt;
  k: Integer;
begin
  while n > 0 do
  begin
    if n < 32 then begin op^ := Byte(n); Inc(op); c := n; end
    else
    begin
      k := 7;
      while k >= 1 do
      begin
        if n >= (SizeUInt(256) shl k) then break;
        Dec(k);
      end;
      if k >= 1 then
      begin
        op^ := 0; Inc(op); op^ := Byte(248 + k); Inc(op); c := SizeUInt(256) shl k;
      end
      else if n >= 280 then
      begin
        op^ := 0; Inc(op); op^ := 248; Inc(op); c := 280;
      end
      else
      begin
        op^ := 0; Inc(op); op^ := Byte(n - 32); Inc(op); c := n;
      end;
    end;
    Move(s^, op^, c); Inc(op, c); Inc(s, c); Dec(n, c);
  end;
  Result := op;
end;

{ ------------------------------------------------------------------ }
{ encoder: matches are emitted one step late }
type
  TEnc = record
    inp: PByte; n: SizeUInt;
    op: PByte;
    c: Boolean;
    ip: SizeUInt;
    stL: Boolean;
    has: Boolean; mp, L, off: SizeUInt;
  end;

procedure EncFlush(var e: TEnc; next: SizeUInt);
var
  mp, L, off, nl, k, t: SizeUInt;
  inp, op: PByte;
  more: Boolean;
begin
  if not e.has then exit;
  mp := e.mp; L := e.L; off := e.off; inp := e.inp; op := e.op;
  more := next <> NO_NEXT;
  e.has := False;
  if mp > e.ip then
  begin
    op := PutLits(op, inp + e.ip, mp - e.ip); e.stL := mp - e.ip < 280;
  end;
  if more then nl := next - (mp + L) else nl := e.n - (mp + L);
  if (L = 3) and e.stL and (off <= M2_MAX_OFF) and (nl = 1) and more then
  begin                                                     { M1 }
    Dec(off);
    op[0] := Byte(off and 31); op[1] := Byte(off shr 5); op[2] := inp[mp + 3]; Inc(op, 3);
    e.ip := mp + 4; e.op := op; exit;                       { stays L }
  end;
  if (L <= 8) and (off <= M2_MAX_OFF) then
  begin                                                     { M2 }
    Dec(off);
    op[0] := Byte(((L - 1) shl 5) or (off and 31)); op[1] := Byte(off shr 5); Inc(op, 2);
    e.ip := mp + L; e.stL := False; e.op := op; exit;
  end;
  if e.c and (nl >= 1) and (nl <= 3) and more then k := nl else k := 0;   { M3 }
  if L - 3 <= 31 then begin op^ := Byte(32 or (L - 3)); Inc(op); end
  else
  begin
    t := L - 34;
    op^ := 32; Inc(op);
    while t > 255 do begin op^ := 0; Inc(op); Dec(t, 255); end;
    op^ := Byte(t); Inc(op);
  end;
  if e.c then
  begin
    op[0] := Byte((off and 63) or (k shl 6)); op[1] := Byte(off shr 6); Inc(op, 2);
  end
  else
  begin
    op[0] := Byte(off); op[1] := Byte(off shr 8); Inc(op, 2);
  end;
  Move(inp[mp + L], op^, k); Inc(op, k);
  e.ip := mp + L + k; e.stL := k <> 0; e.op := op;
end;

procedure EncMatch(var e: TEnc; mp, L, off: SizeUInt);
begin
  EncFlush(e, mp);
  e.has := True; e.mp := mp; e.L := L; e.off := off;
end;

function EncFinish(var e: TEnc; dst: PByte): SizeUInt;
begin
  EncFlush(e, NO_NEXT);
  if e.ip < e.n then e.op := PutLits(e.op, e.inp + e.ip, e.n - e.ip);
  e.op[0] := $21; e.op[1] := 0; e.op[2] := 0; Inc(e.op, 3);
  Result := SizeUInt(e.op - dst);
end;

procedure EncInit(out e: TEnc; inp: PByte; n: SizeUInt; dst: PByte; c: Boolean);
begin
  FillChar(e, SizeOf(e), 0);
  e.inp := inp; e.n := n; e.op := dst; e.c := c;
end;

function MatchLen(a, b: PByte; lim: SizeUInt): SizeUInt; inline;
begin
  Result := 0;
  while (Result < lim) and (a[Result] = b[Result]) do Inc(Result);
end;

{ ------------------------------------------------------------------ }
{ fast levels 1..3 }
function Hash4(p: PByte): LongWord; inline;
var
  x: LongWord;
begin
  x := LongWord(p[0]) xor (LongWord(p[1]) shl 5) xor (LongWord(p[2]) shl 10) xor (LongWord(p[3]) shl 16);
  Result := (LongWord(x * LongWord(33)) shr 5) and $3fff;
end;

function SecSlot(h: LongWord): LongWord; inline;
begin
  Result := (h and $7ff) xor $201f;
end;

function CompressFast(inp: PByte; n: SizeUInt; dst: PByte; var dlen: SizeUInt;
  dict: PLongWordArr; c: Boolean; nins: LongWord): Integer;
var
  e: TEnc;
  ip, maxoff, L, off, i: SizeUInt;
  h, slot, cc, c2, k: LongWord;
begin
  if c then maxoff := 16383 else maxoff := 65535;
  EncInit(e, inp, n, dst, c);
  for i := 0 to 16383 do dict[i] := NIL_POS;
  ip := 1;
  while ip + 10 <= n do
  begin
    h := Hash4(inp + ip); slot := h; cc := dict[h];
    L := 0; off := 0;
    if (cc <> NIL_POS) and (ip - cc <= maxoff) then
    begin
      off := ip - cc;
      if (off <= M2_MAX_OFF) or (inp[cc + 3] = inp[ip + 3]) then
      begin
        if (inp[cc] = inp[ip]) and (inp[cc + 1] = inp[ip + 1]) and (inp[cc + 2] = inp[ip + 2]) then
          L := 3 + MatchLen(inp + cc + 3, inp + ip + 3, n - ip - 3);
      end
      else
      begin
        slot := SecSlot(h); c2 := dict[slot];
        if (c2 <> NIL_POS) and (ip - c2 <= maxoff) then
        begin
          off := ip - c2;
          if ((off <= M2_MAX_OFF) or (inp[c2 + 3] = inp[ip + 3])) and
             (inp[c2] = inp[ip]) and (inp[c2 + 1] = inp[ip + 1]) and (inp[c2 + 2] = inp[ip + 2]) then
            L := 3 + MatchLen(inp + c2 + 3, inp + ip + 3, n - ip - 3);
        end;
      end;
      if (L = 3) and (off > M2_MAX_OFF) then L := 0;
    end;
    dict[slot] := LongWord(ip);
    if L <> 0 then
    begin
      EncMatch(e, ip, L, off);
      k := 1;
      while (k <= nins) and (k < L) do
      begin
        dict[Hash4(inp + ip + k)] := LongWord(ip + k);
        Inc(k);
      end;
      Inc(ip, L);
    end
    else Inc(ip);
  end;
  dlen := EncFinish(e, dst);
  Result := PLZO_OK;
end;

{ ------------------------------------------------------------------ }
{ bucket levels 4..9 / 99 }
function Hash3(p: PByte; bits: LongWord): LongWord; inline;
var
  x: LongWord;
begin
  x := (((LongWord(p[0]) shl 5) xor p[1]) shl 5) xor p[2];
  Result := (LongWord(QWord($9f5f) * x) shr 5) and ((LongWord(1) shl bits) - 1);
end;

{ the three families and the search rules are described in c/plzo_1bc_c.c
  and doc/COMPRESSOR-1B-1C.md }
type
  TDdMode = (ddPlain, ddShort, ddFill);
  TDdSel = (selNice, selLongest, selNear10);
  TDdPar = record
    bits, dd: LongWord;
    mode: TDdMode;
    sel: TDdSel;
    nice: SizeUInt;
    nins: LongWord;
    ins: array[0..3] of Byte;
    k: LongWord;
  end;

const
  DdTab: array[0..6] of TDdPar = (
    (bits: 13; dd: 2; mode: ddPlain; sel: selNice;    nice: 9; nins: 1; ins: (1, 0, 0, 0); k: 0),   { 4 }
    (bits: 13; dd: 2; mode: ddPlain; sel: selNice;    nice: 9; nins: 2; ins: (1, 2, 0, 0); k: 0),   { 5 }
    (bits: 13; dd: 2; mode: ddShort; sel: selNice;    nice: 9; nins: 0; ins: (0, 0, 0, 0); k: 4),   { 6 }
    (bits: 12; dd: 4; mode: ddPlain; sel: selNice;    nice: 9; nins: 2; ins: (1, 2, 0, 0); k: 0),   { 7 }
    (bits: 12; dd: 4; mode: ddShort; sel: selNice;    nice: 9; nins: 0; ins: (0, 0, 0, 0); k: 8),   { 8 }
    (bits: 12; dd: 4; mode: ddFill;  sel: selNear10;  nice: 0; nins: 0; ins: (0, 0, 0, 0); k: 0),   { 9 }
    (bits: 13; dd: 8; mode: ddFill;  sel: selLongest; nice: 0; nins: 0; ins: (0, 0, 0, 0); k: 0));  { 99 }

function CompressDd(inp: PByte; n: SizeUInt; dst: PByte; var dlen: SizeUInt;
  dict: PLongWordArr; const P: TDdPar; c: Boolean): Integer;
var
  e: TEnc;
  ip, maxoff, nent, i, bestL, bestoff, L, off, q, l10, b10, k: SizeUInt;
  g, dd, msk, j, cc: LongWord;
  b: PLongWord;
begin
  if c then maxoff := 16383 else maxoff := 65535;
  g := 0; dd := P.dd; msk := dd - 1;
  nent := SizeUInt(dd) shl P.bits;
  EncInit(e, inp, n, dst, c);
  for i := 0 to nent - 1 do dict[i] := NIL_POS;
  ip := 0;
  while ip + 10 <= n do
  begin
    b := dict + SizeUInt(Hash3(inp + ip, P.bits)) * dd;
    bestL := 0; bestoff := 0;
    for j := 0 to dd - 1 do
    begin
      cc := b[j];
      if (cc = NIL_POS) or (ip - cc > maxoff) then continue;
      if (inp[cc] <> inp[ip]) or (inp[cc + 1] <> inp[ip + 1]) or (inp[cc + 2] <> inp[ip + 2]) then continue;
      off := ip - cc;
      L := 3 + MatchLen(inp + cc + 3, inp + ip + 3, n - ip - 3);
      if (P.sel = selNear10) and (bestL >= 9) then
      begin
        if L < 10 then l10 := L else l10 := 10;
        if bestL < 10 then b10 := bestL else b10 := 10;
        if (off < bestoff) and ((l10 > b10) or (l10 = 10)) then begin bestL := L; bestoff := off; end;
      end
      else if L > bestL then
      begin
        bestL := L; bestoff := off;
        if (P.sel = selNice) and (L >= P.nice) then break;
      end;
    end;
    if (bestL = 3) and (bestoff > M2_MAX_OFF) then bestL := 0;
    if (P.mode = ddFill) and (ip <> 0) then
      for j := 0 to dd - 1 do
        if (b[j] = NIL_POS) or (ip - b[j] > maxoff) then b[j] := LongWord(ip);
    b[g and msk] := LongWord(ip); Inc(g);
    if bestL <> 0 then
    begin
      EncMatch(e, ip, bestL, bestoff);
      case P.mode of
        ddPlain:
          for j := 0 to P.nins - 1 do
          begin
            q := ip + P.ins[j];
            if (P.ins[j] >= bestL) or (q + 3 > n) then continue;
            dict[SizeUInt(Hash3(inp + q, P.bits)) * dd + (g and msk)] := LongWord(q); Inc(g);
          end;
        ddShort:
          if bestL > 8 then
          begin
            k := 1;
            while (k <= P.k) and (ip + k + 3 <= n) do
            begin
              dict[SizeUInt(Hash3(inp + ip + k, P.bits)) * dd + (g and msk)] := LongWord(ip + k); Inc(g);
              Inc(k);
            end;
          end
          else
          begin
            k := 1;
            while (k < bestL) and (ip + k + 3 <= n) do
            begin
              dict[SizeUInt(Hash3(inp + ip + k, P.bits)) * dd] := LongWord(ip + k);
              Inc(k);
            end;
          end;
        ddFill:
          begin
            k := 1;
            while (k < bestL) and (ip + k + 3 <= n) do
            begin
              dict[SizeUInt(Hash3(inp + ip + k, P.bits)) * dd] := LongWord(ip + k);
              Inc(k);
            end;
          end;
      end;
      Inc(ip, bestL);
    end
    else Inc(ip);
  end;
  dlen := EncFinish(e, dst);
  Result := PLZO_OK;
end;

{ ------------------------------------------------------------------ }
{ hash-chain match finder shared by lzo1b_999 and lzo1c_999 }
type
  TChainMf = record
    inp: PByte; n, inserted: SizeUInt;
    head, prev: PLongInt;
    wmask, maxoff: SizeUInt;
  end;

const
  X_MAX_LEN = 2048;
  X_CHAIN   = 2048;
  X_H3BITS  = 14;

function XH3(p: PByte): LongWord; inline;
var
  a, b, c: LongWord;
begin
  a := p[0]; b := p[1]; c := p[2];
  Result := (LongWord(QWord($9f5f) * ((((a shl 5) xor b) shl 5) xor c)) shr 5) and ((1 shl X_H3BITS) - 1);
end;

procedure XInsertUpto(var m: TChainMf; upto: SizeUInt);
var
  p: SizeUInt;
  h: LongWord;
begin
  while m.inserted < upto do
  begin
    p := m.inserted; Inc(m.inserted);
    if p + 3 <= m.n then
    begin
      h := XH3(m.inp + p);
      m.prev[p and m.wmask] := m.head[h];
      m.head[h] := LongInt(p);
    end;
  end;
end;

function XFind(var m: TChainMf; p: SizeUInt; out off: SizeUInt): SizeUInt;
var
  inp, cur, s: PByte;
  lim, best, l: SizeUInt;
  chain: LongWord;
  q: LongInt;
begin
  inp := m.inp; cur := inp + p;
  lim := m.n - p; best := 0; chain := X_CHAIN;
  off := 0;
  if lim > X_MAX_LEN then lim := X_MAX_LEN;
  if lim < 3 then exit(0);
  q := m.head[XH3(cur)];
  while (q >= 0) and (p - SizeUInt(q) <= m.maxoff) do
  begin
    if chain = 0 then break;
    Dec(chain);
    s := inp + q;
    if (s[0] = cur[0]) and (s[1] = cur[1]) and (s[2] = cur[2]) then
    begin
      l := 3 + MatchLen(s + 3, cur + 3, lim - 3);
      if l > best then
      begin
        best := l; off := p - SizeUInt(q);
        if l = lim then break;
      end;
    end;
    q := m.prev[SizeUInt(q) and m.wmask];
  end;
  Result := best;
end;

function XCodable(L, off: SizeUInt): Boolean; inline;
begin
  Result := (L >= 4) or ((L = 3) and (off <= M2_MAX_OFF));
end;

function XIsM2(L, off: SizeUInt): Boolean; inline;
begin
  Result := (L <= 8) and (off <= M2_MAX_OFF);
end;

{ the 1B-999 / 1C-999 parser. For 1B (items = nil) matches go to the
  streaming encoder; for 1C they are collected in items. }
type
  TCItem = record pos, len, off: LongWord; end;
  PCItem = ^TCItem;

function Parse999(src: PByte; slen: SizeUInt; wsize, maxoff: SizeUInt; isC: Boolean;
  var e: TEnc; items: PCItem; out nit: SizeUInt): Integer;
var
  m: TChainMf;
  p, lits, fold, L, off, L1, off1: SizeUInt;
  mL, mO: PSizeUInt;
  done: PByte;
  base, gain: PtrInt;

  procedure Search(q: SizeUInt);
  begin
    if done[q] <> 0 then exit;
    done[q] := 1;
    XInsertUpto(m, q);
    mL[q] := XFind(m, q, mO[q]);
  end;

begin
  nit := 0;
  m.inp := src; m.n := slen; m.inserted := 0; m.wmask := wsize - 1; m.maxoff := maxoff;
  m.head := PlzoGetMem(SizeOf(LongInt) shl X_H3BITS);
  m.prev := PlzoGetMem(SizeOf(LongInt) * wsize);
  mL := PlzoGetMem(SizeOf(SizeUInt) * (slen + 1));
  mO := PlzoGetMem(SizeOf(SizeUInt) * (slen + 1));
  done := PlzoGetMem(slen + 1);
  if (m.head = nil) or (m.prev = nil) or (mL = nil) or (mO = nil) or (done = nil) then
    Result := PLZO_E_OUT_OF_MEMORY
  else
  begin
    FillChar(m.head^, SizeOf(LongInt) shl X_H3BITS, $ff);
    FillChar(done^, slen + 1, 0);
    p := 0; lits := 0; fold := 0;
    while p < slen do
    begin
      Search(p);
      L := mL[p]; off := mO[p];
      if not XCodable(L, off) then begin Inc(p); Inc(lits); continue; end;
      if p + 1 < slen then
      begin
        if lits < fold then base := 0
        else if (lits = 0) or (lits = fold) then base := -1
        else base := 1;
        if base >= 0 then
        begin
          Search(p + 1);
          L1 := mL[p + 1]; off1 := mO[p + 1];
          if XCodable(L1, off1) then
          begin
            gain := base;
            if XIsM2(L, off) and (off1 > M2_MAX_OFF) then Inc(gain);
            if PtrInt(L1) >= PtrInt(L) + gain then begin Inc(p); Inc(lits); continue; end;
          end;
        end;
      end;
      if isC then
      begin
        items[nit].pos := LongWord(p); items[nit].len := LongWord(L); items[nit].off := LongWord(off);
        Inc(nit);
        if not XIsM2(L, off) then fold := 3
        else if (L = 3) and (lits <> 0) and (lits < 280) then fold := 1
        else fold := 0;
      end
      else
      begin
        EncMatch(e, p, L, off);
        if XIsM2(L, off) and (L = 3) and (lits <> 0) and (lits < 280) then fold := 1 else fold := 0;
      end;
      Inc(p, L); lits := 0;
    end;
    Result := PLZO_OK;
  end;
  PlzoFreeMem(m.head); PlzoFreeMem(m.prev); PlzoFreeMem(mL); PlzoFreeMem(mO); PlzoFreeMem(done);
end;

function Compress1b999(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
var
  e: TEnc;
  nit: SizeUInt;
begin
  EncInit(e, src, slen, dst, False);
  Result := Parse999(src, slen, 65536, 65535, False, e, nil, nit);
  if Result = PLZO_OK then dlen := EncFinish(e, dst);
end;

function Lzo1c999Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
var
  e: TEnc;
  it: PCItem;
  nit, i, ip, L, off, mp, nl, k, t: SizeUInt;
  op: PByte;
  stL: Boolean;
begin
  it := PlzoGetMem(SizeOf(TCItem) * (slen div 3 + 2));
  if it = nil then exit(PLZO_E_OUT_OF_MEMORY);
  EncInit(e, src, slen, dst, True);
  Result := Parse999(src, slen, 16384, 16383, True, e, it, nit);
  if Result <> PLZO_OK then begin PlzoFreeMem(it); exit; end;
  op := dst;
  ip := 0; stL := False;
  i := 0;
  while i < nit do
  begin
    L := it[i].len; off := it[i].off; mp := it[i].pos;
    if mp > ip then begin op := PutLits(op, src + ip, mp - ip); stL := mp - ip < 280; end;
    ip := mp;
    if i + 1 < nit then nl := it[i + 1].pos - (mp + L) else nl := slen - (mp + L);
    if (L = 3) and stL and (off <= M2_MAX_OFF) and (nl = 1) and (i + 1 < nit) then
    begin
      Dec(off);
      op[0] := Byte(off and 31); op[1] := Byte(off shr 5); op[2] := src[mp + 3]; Inc(op, 3);
      ip := mp + 4; Inc(i); continue;               { state stays L }
    end;
    if XIsM2(L, off) then
    begin
      Dec(off);
      op[0] := Byte(((L - 1) shl 5) or (off and 31)); op[1] := Byte(off shr 5); Inc(op, 2);
      ip := mp + L; stL := False; Inc(i); continue;
    end;
    if (nl >= 1) and (nl <= 3) and (i + 1 < nit) then k := nl else k := 0;
    if L - 3 <= 31 then begin op^ := Byte(32 or (L - 3)); Inc(op); end
    else
    begin
      t := L - 3 - 31;
      op^ := 32; Inc(op);
      while t > 255 do begin op^ := 0; Inc(op); Dec(t, 255); end;
      op^ := Byte(t); Inc(op);
    end;
    op[0] := Byte((off and 63) or (k shl 6)); op[1] := Byte(off shr 6); Inc(op, 2);
    Move(src[mp + L], op^, k); Inc(op, k);
    ip := mp + L + k; stL := k <> 0;
    Inc(i);
  end;
  if ip < slen then op := PutLits(op, src + ip, slen - ip);
  op[0] := $21; op[1] := 0; op[2] := 0; Inc(op, 3);
  dlen := SizeUInt(op - dst);
  PlzoFreeMem(it);
  Result := PLZO_OK;
end;

{ ------------------------------------------------------------------ }
function RunLevel(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  wrk: Pointer; level: Integer; c: Boolean): Integer;
var
  dict, own: PLongWord;
  P: TDdPar;
  nent: SizeUInt;
begin
  if level = 999 then
  begin
    if c then exit(PLZO_E_INVALID_ARGUMENT);
    exit(Compress1b999(src, slen, dst, dlen));
  end;
  if not (((level >= 1) and (level <= 9)) or (level = 99)) then exit(PLZO_E_INVALID_ARGUMENT);
  dict := wrk; own := nil;
  if dict = nil then
  begin
    if level = 99 then nent := 65536 else nent := 16384;
    own := PlzoGetMem(SizeOf(LongWord) * nent);
    if own = nil then exit(PLZO_E_OUT_OF_MEMORY);
    dict := own;
  end;
  if level <= 3 then
    Result := CompressFast(src, slen, dst, dlen, dict, c, LongWord(level - 1))
  else
  begin
    if level = 99 then P := DdTab[6] else P := DdTab[level - 4];
    Result := CompressDd(src, slen, dst, dlen, dict, P, c);
  end;
  PlzoFreeMem(own);
end;

function Lzo1bCompress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  level: Integer; wrk: Pointer): Integer;
begin
  Result := RunLevel(src, slen, dst, dlen, wrk, level, False);
end;

function Lzo1cCompress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  level: Integer; wrk: Pointer): Integer;
begin
  Result := RunLevel(src, slen, dst, dlen, wrk, level, True);
end;

end.
