{ plzo - LZO1 / LZO1A compatible compressors (lzo1, lzo1a, lzo1_99,
  lzo1a_99); native FreePascal port of c/plzo_1_c.c. Output is
  byte-identical to the C code, and all four are byte-exact with liblzo2
  (see doc/COMPRESSOR-1-1A-1F.md).
  SPDX-License-Identifier: MIT }
unit plzo1;

{$mode objfpc}{$H+}{$goto on}{$pointermath on}{$R-}{$Q-}

interface

uses plzo1x;

{ dst needs room for slen + slen div 16 + 64 bytes in the worst case; dlen
  is output only. Return PLZO_OK or PLZO_E_OUT_OF_MEMORY. }
function Lzo1Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
function Lzo1aCompress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
function Lzo1_99Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
function Lzo1a_99Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;

implementation

{ literal run: chunks of 256 << k, then one 280-byte chunk, then a short run }
function P1Lits(op, s: PByte; n: SizeUInt): PByte;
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
      if k >= 1 then begin op^ := 0; Inc(op); op^ := Byte(248 + k); Inc(op); c := SizeUInt(256) shl k; end
      else if n >= 280 then begin op^ := 0; Inc(op); op^ := 248; Inc(op); c := 280; end
      else begin op^ := 0; Inc(op); op^ := Byte(n - 32); Inc(op); c := n; end;
    end;
    Move(s^, op^, c); Inc(op, c); Inc(s, c); Dec(n, c);
  end;
  Result := op;
end;

type
  TP1Enc = record
    inp, op: PByte;
    ii: SizeUInt;
    mpos, mlen, moff: SizeUInt;
    va, st: Boolean;
  end;

procedure P1Flush(var e: TP1Enc; next: SizeUInt);
var
  p, L, off, n: SizeUInt;
begin
  p := e.mpos; L := e.mlen; off := e.moff;
  if L = 0 then exit;
  e.mlen := 0;
  if p > e.ii then
  begin
    n := p - e.ii;
    e.op := P1Lits(e.op, e.inp + e.ii, n);
    e.st := n < 280;
  end;
  if e.va and e.st and (L = 3) and (next - (p + L) = 1) then
  begin
    Dec(off);
    e.op[0] := Byte(off and 31); e.op[1] := Byte(off shr 5); e.op[2] := e.inp[p + 3]; Inc(e.op, 3);
    e.ii := p + 4;
    exit;
  end;
  Dec(off);
  if L <= 8 then
  begin
    e.op[0] := Byte(((L - 2) shl 5) or (off and 31)); e.op[1] := Byte(off shr 5); Inc(e.op, 2);
  end
  else
  begin
    e.op[0] := Byte($e0 or (off and 31)); e.op[1] := Byte(off shr 5); e.op[2] := Byte(L - 9); Inc(e.op, 3);
  end;
  e.ii := p + L; e.st := False;
end;

procedure P1Match(var e: TP1Enc; p, L, off: SizeUInt);
begin
  P1Flush(e, p);
  e.mpos := p; e.mlen := L; e.moff := off;
end;

function P1Finish(var e: TP1Enc; n: SizeUInt; outp: PByte): SizeUInt;
begin
  P1Flush(e, n);
  if n > e.ii then e.op := P1Lits(e.op, e.inp + e.ii, n - e.ii);
  Result := SizeUInt(e.op - outp);
end;

const
  F1_SLOTS  = 8192;
  F1_MASK   = F1_SLOTS - 1;
  F1_MAXOFF = 8192;
  F1_MAXLEN = 264;
  F99_BUCKETS = 8192;

function F1Hash(p: PByte): LongWord; inline;
var
  z: LongWord;
begin
  z := (LongWord(p[2]) shl 10) xor (LongWord(p[1]) shl 5) xor p[0];
  Result := (LongWord(z * LongWord(33)) shr 5) and F1_MASK;
end;

function F1Hash0(p: PByte): LongWord; inline;
var
  z: LongWord;
begin
  z := (LongWord(p[0]) shl 10) xor (LongWord(p[1]) shl 5) xor p[2];
  Result := (LongWord(QWord($9f5f) * z) shr 5) and F1_MASK;
end;

function P1Fast(inp: PByte; n: SizeUInt; outp: PByte; var olen: SizeUInt; va: Boolean): Integer;
var
  d: PLongInt;
  e: TP1Enc;
  p, q, L, lim: SizeUInt;
  s1, s2: LongWord;
  e1, e2: LongInt;
  i: Integer;
begin
  d := PlzoGetMem(SizeOf(LongInt) * F1_SLOTS);
  if d = nil then exit(PLZO_E_OUT_OF_MEMORY);
  for i := 0 to F1_SLOTS - 1 do d[i] := -1;
  FillChar(e, SizeOf(e), 0); e.inp := inp; e.op := outp; e.va := va;
  p := 1;
  if n >= 13 then
  begin
    d[F1Hash0(inp)] := 0;
    while p <= n - 13 do
    begin
      s1 := F1Hash(inp + p); s2 := s1 xor F1_MASK;
      e1 := d[s1]; e2 := d[s2];
      if (e1 < 0) or (p - SizeUInt(e1) > F1_MAXOFF) then begin d[s1] := LongInt(p); Inc(p); continue; end;
      if CompareByte(inp[e1], inp[p], 3) = 0 then begin q := SizeUInt(e1); d[s1] := LongInt(p); end
      else if (e2 >= 0) and (p - SizeUInt(e2) <= F1_MAXOFF) and (CompareByte(inp[e2], inp[p], 3) = 0) then
      begin
        q := SizeUInt(e2); d[s2] := LongInt(p);
      end
      else begin d[s2] := LongInt(p); Inc(p); continue; end;
      lim := n - 3 - p; if lim > F1_MAXLEN then lim := F1_MAXLEN;
      L := 3;
      while (L < lim) and (inp[q + L] = inp[p + L]) do Inc(L);
      P1Match(e, p, L, p - q);
      Inc(p, L);
    end;
  end;
  olen := P1Finish(e, n, outp);
  PlzoFreeMem(d);
  Result := PLZO_OK;
end;

function F99Hash(p: PByte): LongWord; inline;
var
  z: LongWord;
begin
  z := (LongWord(p[0]) shl 10) xor (LongWord(p[1]) shl 5) xor p[2];
  Result := (LongWord(QWord($9f5f) * z) shr 5) and (F99_BUCKETS - 1);
end;

function P1_99(inp: PByte; n: SizeUInt; outp: PByte; var olen: SizeUInt; va: Boolean): Integer;
var
  bk, b: PLongInt;
  e: TP1Enc;
  p, i, best, boff, q, L, lim, l10, b10: SizeUInt;
  c: LongWord;
  k: Integer;
  en: LongInt;
begin
  bk := PlzoGetMem(SizeOf(LongInt) * F99_BUCKETS * 8);
  if bk = nil then exit(PLZO_E_OUT_OF_MEMORY);
  for i := 0 to F99_BUCKETS * 8 - 1 do bk[i] := -1;
  FillChar(e, SizeOf(e), 0); e.inp := inp; e.op := outp; e.va := va;
  p := 0; c := 0;
  if n >= 10 then
  begin
    bk[SizeUInt(F99Hash(inp)) * 8] := 0;
    p := 1; c := 1;
    while p <= n - 10 do
    begin
      b := bk + SizeUInt(F99Hash(inp + p)) * 8;
      best := 0; boff := 0;
      for k := 0 to 7 do
      begin
        en := b[k];
        L := 0; lim := n - p;
        if (en < 0) or (p - SizeUInt(en) > F1_MAXOFF) then begin b[k] := LongInt(p); continue; end;
        if lim > F1_MAXLEN then lim := F1_MAXLEN;
        while (L < lim) and (inp[SizeUInt(en) + L] = inp[p + L]) do Inc(L);
        if best >= 9 then
        begin
          { from 9 bytes on, only a nearer candidate that is longer or also
            reaches 10 (lengths counted up to 10) replaces the best one }
          if L < 10 then l10 := L else l10 := 10;
          if best < 10 then b10 := best else b10 := 10;
          if (p - SizeUInt(en) < boff) and ((l10 > b10) or (l10 = 10)) then
          begin best := L; boff := p - SizeUInt(en); end;
        end
        else if L > best then begin best := L; boff := p - SizeUInt(en); end;
      end;
      b[c and 7] := LongInt(p); Inc(c);
      if best >= 3 then
      begin
        P1Match(e, p, best, boff);
        q := p + 1;
        while q < p + best do
        begin
          if q + 3 <= n then bk[SizeUInt(F99Hash(inp + q)) * 8] := LongInt(q);
          Inc(q);
        end;
        Inc(p, best);
      end
      else Inc(p);
    end;
  end;
  olen := P1Finish(e, n, outp);
  PlzoFreeMem(bk);
  Result := PLZO_OK;
end;

function Lzo1Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
begin
  Result := P1Fast(src, slen, dst, dlen, False);
end;

function Lzo1aCompress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
begin
  Result := P1Fast(src, slen, dst, dlen, True);
end;

function Lzo1_99Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
begin
  Result := P1_99(src, slen, dst, dlen, False);
end;

function Lzo1a_99Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
begin
  Result := P1_99(src, slen, dst, dlen, True);
end;

end.
