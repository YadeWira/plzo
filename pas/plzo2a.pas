{ plzo - LZO2A-999 compatible compressor; native FreePascal port of
  c/plzo_2a_999.c. Output is byte-identical to the C code.
  SPDX-License-Identifier: MIT }
unit plzo2a;

{$mode objfpc}{$H+}{$goto on}{$pointermath on}{$R-}{$Q-}

interface

uses plzo1x;

{ dst needs room for slen + slen div 8 + 64 bytes in the worst case; dlen is
  output only. Returns PLZO_OK or PLZO_E_OUT_OF_MEMORY. }
function Lzo2a999Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;

implementation

const
  A_MAX_OFF   = 8191;
  A_MAX_LEN   = 2048;
  A_SHORT_OFF = 256;
  A_CHAIN     = 2048;
  A_WSIZE     = 8192;
  A_H3BITS    = 14;

type
  TAMf = record
    inp: PByte;
    n, inserted: SizeUInt;
    head, prev, head2: PLongInt;
  end;
  TABw = record
    op, flag: PByte;
    nb: LongWord;
  end;

function AH3(p: PByte): LongWord; inline;
var
  a, b, c: LongWord;
begin
  a := p[0]; b := p[1]; c := p[2];
  Result := (LongWord(QWord($9f5f) * ((((a shl 5) xor b) shl 5) xor c)) shr 5) and ((1 shl A_H3BITS) - 1);
end;

procedure AInsertUpto(var m: TAMf; upto: SizeUInt);
var
  p: SizeUInt;
  h: LongWord;
begin
  while m.inserted < upto do
  begin
    p := m.inserted; Inc(m.inserted);
    if p + 2 <= m.n then m.head2[m.inp[p] or (LongWord(m.inp[p + 1]) shl 8)] := LongInt(p);
    if p + 3 <= m.n then
    begin
      h := AH3(m.inp + p);
      m.prev[p and (A_WSIZE - 1)] := m.head[h];
      m.head[h] := LongInt(p);
    end;
  end;
end;

function AFind(var m: TAMf; p: SizeUInt; out off: SizeUInt): SizeUInt;
var
  inp, cur, s: PByte;
  lim, best, l: SizeUInt;
  chain: LongWord;
  q: LongInt;
begin
  inp := m.inp; cur := inp + p;
  lim := m.n - p; best := 0;
  off := 0;
  if lim > A_MAX_LEN then lim := A_MAX_LEN;
  if lim < 2 then exit(0);
  if lim >= 3 then
  begin
    chain := A_CHAIN;
    q := m.head[AH3(cur)];
    while (q >= 0) and (p - SizeUInt(q) <= A_MAX_OFF) do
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
      q := m.prev[SizeUInt(q) and (A_WSIZE - 1)];
    end;
  end;
  if best < 2 then
  begin
    q := m.head2[cur[0] or (LongWord(cur[1]) shl 8)];
    if (q >= 0) and (p - SizeUInt(q) <= A_MAX_OFF) then begin best := 2; off := p - SizeUInt(q); end;
  end;
  Result := best;
end;

function AShort(L, off: SizeUInt): Boolean; inline;
begin
  Result := (L <= 5) and (off <= A_SHORT_OFF);
end;

function ACodable(L, off: SizeUInt): Boolean; inline;
begin
  Result := (L >= 3) or ((L = 2) and (off <= A_SHORT_OFF));
end;

procedure ABit(var w: TABw; b: LongWord); inline;
begin
  if w.nb = 8 then begin w.flag := w.op; Inc(w.op); w.flag^ := 0; w.nb := 0; end;
  w.flag^ := w.flag^ or Byte(b shl w.nb); Inc(w.nb);
end;

function Lzo2a999Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
var
  m: TAMf;
  p, L, off, L1, off1, gain, t: SizeUInt;
  mL, mO: PSizeUInt;
  done: PByte;
  w: TABw;

  procedure Search(q: SizeUInt);
  begin
    if done[q] <> 0 then exit;
    done[q] := 1;
    AInsertUpto(m, q);
    mL[q] := AFind(m, q, mO[q]);
  end;

begin
  m.inp := src; m.n := slen; m.inserted := 0;
  m.head := PlzoGetMem(SizeOf(LongInt) shl A_H3BITS);
  m.prev := PlzoGetMem(SizeOf(LongInt) * A_WSIZE);
  m.head2 := PlzoGetMem(SizeOf(LongInt) shl 16);
  mL := PlzoGetMem(SizeOf(SizeUInt) * (slen + 1));
  mO := PlzoGetMem(SizeOf(SizeUInt) * (slen + 1));
  done := PlzoGetMem(slen + 1);
  if (m.head = nil) or (m.prev = nil) or (m.head2 = nil) or (mL = nil) or (mO = nil) or (done = nil) then
    Result := PLZO_E_OUT_OF_MEMORY
  else
  begin
    FillChar(m.head^, SizeOf(LongInt) shl A_H3BITS, $ff);
    FillChar(m.head2^, SizeOf(LongInt) shl 16, $ff);
    FillChar(done^, slen + 1, 0);
    w.op := dst; w.flag := nil; w.nb := 8;
    p := 0;
    while p < slen do
    begin
      Search(p);
      L := mL[p]; off := mO[p];
      if ACodable(L, off) and (p + 1 < slen) then
      begin
        Search(p + 1);
        L1 := mL[p + 1]; off1 := mO[p + 1];
        if ACodable(L1, off1) then
        begin
          gain := 1;
          if AShort(L, off) and not AShort(L1, off1) then Inc(gain, 3);
          if L1 >= L + gain then L := 0;            { take a literal, match at p+1 }
        end;
      end;
      if not ACodable(L, off) then
      begin
        ABit(w, 0); w.op^ := src[p]; Inc(w.op); Inc(p);
        continue;
      end;
      ABit(w, 1);
      if AShort(L, off) then
      begin
        ABit(w, 0); ABit(w, LongWord(L - 2) and 1); ABit(w, LongWord(L - 2) shr 1);
        w.op^ := Byte(off - 1); Inc(w.op);
      end
      else
      begin
        ABit(w, 1);
        if L <= 9 then
        begin
          w.op[0] := Byte(((L - 2) shl 5) or (off and 31)); w.op[1] := Byte(off shr 5); Inc(w.op, 2);
        end
        else
        begin
          t := L - 9;
          w.op[0] := Byte(off and 31); w.op[1] := Byte(off shr 5); Inc(w.op, 2);
          while t > 255 do begin w.op^ := 0; Inc(w.op); Dec(t, 255); end;
          w.op^ := Byte(t); Inc(w.op);
        end;
      end;
      Inc(p, L);
    end;
    ABit(w, 1); ABit(w, 1);
    w.op[0] := $20; w.op[1] := 0; Inc(w.op, 2);
    dlen := SizeUInt(w.op - dst);
    Result := PLZO_OK;
  end;
  PlzoFreeMem(m.head); PlzoFreeMem(m.prev); PlzoFreeMem(m.head2);
  PlzoFreeMem(mL); PlzoFreeMem(mO); PlzoFreeMem(done);
end;

end.
