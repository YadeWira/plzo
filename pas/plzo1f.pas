{ plzo - LZO1F compatible compressors (lzo1f_1, lzo1f_999); native
  FreePascal port of c/plzo_1f_c.c. Output is byte-identical to the C code
  (lzo1f_1 reproduces liblzo2 called with zero-filled work memory).
  SPDX-License-Identifier: MIT }
unit plzo1f;

{$mode objfpc}{$H+}{$goto on}{$pointermath on}{$R-}{$Q-}

interface

uses plzo1x;

{ dst needs room for slen + slen div 16 + 64 bytes in the worst case; dlen
  is output only. Return PLZO_OK or PLZO_E_OUT_OF_MEMORY. }
function Lzo1f1Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
function Lzo1f999Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;

implementation

type
  TFEnc = record
    inp, op: PByte;
    ii: SizeUInt;
    mpos, mlen, moff: SizeUInt;
    st, useShort: Boolean;
  end;

procedure FLits(var e: TFEnc; n: SizeUInt);
var
  op: PByte;
  t: SizeUInt;
begin
  op := e.op;
  if n <= 31 then begin op^ := Byte(n); Inc(op); end
  else
  begin
    t := n - 31;
    op^ := 0; Inc(op);
    while t > 255 do begin op^ := 0; Inc(op); Dec(t, 255); end;
    op^ := Byte(t); Inc(op);
  end;
  Move(e.inp[e.ii], op^, n);
  e.op := op + n; Inc(e.ii, n); e.st := True;
end;

procedure FFlush(var e: TFEnc; next: SizeUInt);
var
  p, L, off, nl, k, o, t: SizeUInt;
  op: PByte;
begin
  p := e.mpos; L := e.mlen; off := e.moff;
  if L = 0 then exit;
  e.mlen := 0;
  if p > e.ii then FLits(e, p - e.ii);
  nl := next - (p + L);
  if nl <= 3 then k := nl else k := 0;
  op := e.op;
  if e.useShort and e.st and (L = 3) and (off > 2048) and (off <= 4096) then
  begin
    o := off - 2049;
    op[0] := Byte(((o and 7) shl 2) or k); op[1] := Byte(o shr 3); Inc(op, 2);
  end
  else if (L <= 8) and (off <= 2048) then
  begin
    o := off - 1;
    op[0] := Byte(((L - 2) shl 5) or ((o and 7) shl 2) or k); op[1] := Byte(o shr 3); Inc(op, 2);
  end
  else
  begin
    if L <= 33 then begin op^ := Byte($e0 or (L - 2)); Inc(op); end
    else
    begin
      t := L - 33;
      op^ := $e0; Inc(op);
      while t > 255 do begin op^ := 0; Inc(op); Dec(t, 255); end;
      op^ := Byte(t); Inc(op);
    end;
    op[0] := Byte((off shl 2) or k); op[1] := Byte(off shr 6); Inc(op, 2);
  end;
  Move(e.inp[p + L], op^, k);
  e.op := op + k; e.ii := p + L + k; e.st := k <> 0;
end;

procedure FMatch(var e: TFEnc; p, L, off: SizeUInt);
begin
  FFlush(e, p);
  e.mpos := p; e.mlen := L; e.moff := off;
end;

function FFinish(var e: TFEnc; n: SizeUInt; outp: PByte): SizeUInt;
begin
  FFlush(e, n);
  if n > e.ii then FLits(e, n - e.ii);
  e.op[0] := $e1; e.op[1] := 0; e.op[2] := 0; Inc(e.op, 3);
  Result := SizeUInt(e.op - outp);
end;

{ ------------------------------------------------------------------ }
const
  F1_SLOTS = 16384;

function F1fHash(p: PByte): LongWord; inline;
var
  z: LongWord;
begin
  z := (LongWord(p[3]) shl 16) xor (LongWord(p[2]) shl 10) xor (LongWord(p[1]) shl 5) xor p[0];
  Result := (LongWord(z * LongWord(33)) shr 5) and (F1_SLOTS - 1);
end;

function Lzo1f1Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
var
  d: PLongInt;
  e: TFEnc;
  p, off, L, lim, n: SizeUInt;
  h: LongWord;
  c: LongInt;
  cand: Boolean;
  i: Integer;
  inp: PByte;
begin
  inp := src; n := slen;
  d := PlzoGetMem(SizeOf(LongInt) * F1_SLOTS);
  if d = nil then exit(PLZO_E_OUT_OF_MEMORY);
  for i := 0 to F1_SLOTS - 1 do d[i] := -1;
  FillChar(e, SizeOf(e), 0); e.inp := inp; e.op := dst;
  p := 1;
  if n >= 10 then
    while p <= n - 10 do
    begin
      h := F1fHash(inp + p);
      c := d[h];
      cand := True;
      if c >= 0 then off := p - SizeUInt(c) else off := 0;
      if (c < 0) or (off > 16383) then begin d[h] := LongInt(p); Inc(p); continue; end;
      if (off > 2048) and (inp[c + 3] <> inp[p + 3]) then
      begin
        h := (h and $7ff) xor $201f;
        c := d[h];
        if c >= 0 then off := p - SizeUInt(c);
        if (c < 0) or (off > 16383) then begin d[h] := LongInt(p); Inc(p); continue; end;
        cand := (off <= 2048) or (inp[c + 3] = inp[p + 3]);
      end;
      d[h] := LongInt(p);
      if cand and (CompareByte(inp[c], inp[p], 3) = 0) then
      begin
        L := 3; lim := n - p;
        while (L < lim) and (inp[SizeUInt(c) + L] = inp[p + L]) do Inc(L);
        FMatch(e, p, L, off);
        Inc(p, L);
      end
      else Inc(p);
    end;
  dlen := FFinish(e, n, dst);
  PlzoFreeMem(d);
  Result := PLZO_OK;
end;

{ ------------------------------------------------------------------ }
const
  F9_WSIZE  = 16384;
  F9_MAXOFF = 16383;
  F9_MAXLEN = 2048;
  F9_CHAIN  = 2048;
  F9_HBITS  = 14;

type
  TF9Mf = record
    inp: PByte;
    n, inserted: SizeUInt;
    head, prev: PLongInt;
  end;

function F9Hash(p: PByte): LongWord; inline;
var
  a, b, c: LongWord;
begin
  a := p[0]; b := p[1]; c := p[2];
  Result := (LongWord(QWord($9f5f) * ((((a shl 5) xor b) shl 5) xor c)) shr 5) and ((1 shl F9_HBITS) - 1);
end;

function F9Find(var m: TF9Mf; p: SizeUInt; out off: SizeUInt): SizeUInt;
var
  inp, cur, s: PByte;
  lim, best, i, l: SizeUInt;
  chain, h: LongWord;
  q: LongInt;
begin
  inp := m.inp; cur := inp + p;
  lim := m.n - p; best := 0; chain := F9_CHAIN;
  while m.inserted < p do
  begin
    i := m.inserted; Inc(m.inserted);
    if i + 3 <= m.n then
    begin
      h := F9Hash(inp + i);
      m.prev[i and (F9_WSIZE - 1)] := m.head[h];
      m.head[h] := LongInt(i);
    end;
  end;
  off := 0;
  if lim > F9_MAXLEN then lim := F9_MAXLEN;
  if lim < 3 then exit(0);
  q := m.head[F9Hash(cur)];
  while (q >= 0) and (p - SizeUInt(q) <= F9_MAXOFF) do
  begin
    if chain = 0 then break;
    Dec(chain);
    s := inp + q;
    if (s[0] = cur[0]) and (s[1] = cur[1]) and (s[2] = cur[2]) then
    begin
      l := 3;
      while (l < lim) and (s[l] = cur[l]) do Inc(l);
      if l > best then
      begin
        best := l; off := p - SizeUInt(q);
        if l = lim then break;
      end;
    end;
    q := m.prev[SizeUInt(q) and (F9_WSIZE - 1)];
  end;
  Result := best;
end;

function Lzo1f999Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
var
  m: TF9Mf;
  e: TFEnc;
  p, lits, cp, cL, cO, L, off, off1, L1, n: SizeUInt;
  haveMatch, cur2, nxt2: Boolean;
  base, pen: PtrInt;
begin
  n := slen;
  m.inp := src; m.n := n; m.inserted := 0;
  m.head := PlzoGetMem(SizeOf(LongInt) shl F9_HBITS);
  m.prev := PlzoGetMem(SizeOf(LongInt) * F9_WSIZE);
  if (m.head = nil) or (m.prev = nil) then
  begin
    PlzoFreeMem(m.head); PlzoFreeMem(m.prev);
    exit(PLZO_E_OUT_OF_MEMORY);
  end;
  FillChar(m.head^, SizeOf(LongInt) shl F9_HBITS, $ff);
  FillChar(e, SizeOf(e), 0); e.inp := src; e.op := dst; e.useShort := True;
  p := 0; lits := 0; cp := High(SizeUInt); cL := 0; cO := 0;
  haveMatch := False;
  while p < n do
  begin
    if cp = p then begin L := cL; off := cO; end else L := F9Find(m, p, off);
    if L < 3 then begin Inc(p); Inc(lits); continue; end;
    if p + 1 < n then
    begin
      L1 := F9Find(m, p + 1, off1);
      cp := p + 1; cL := L1; cO := off1;
      if L1 >= 3 then
      begin
        if (haveMatch and (lits = 3)) or (lits = 31) then base := 3 else base := 1;
        cur2 := (L <= 8) and (off <= 2048);
        nxt2 := ((L1 <= 8) and (off1 <= 2048)) or ((L1 = 3) and (off1 <= 4096));
        if cur2 and (off1 > 2048) then pen := 1
        else if (not cur2) and nxt2 then pen := -1
        else pen := 0;
        if PtrInt(L1) >= PtrInt(L) + base + pen then begin Inc(p); Inc(lits); continue; end;
      end;
    end;
    FMatch(e, p, L, off);
    haveMatch := True;
    Inc(p, L); lits := 0;
  end;
  dlen := FFinish(e, n, dst);
  PlzoFreeMem(m.head); PlzoFreeMem(m.prev);
  Result := PLZO_OK;
end;

end.
