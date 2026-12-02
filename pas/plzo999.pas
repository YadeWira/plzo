{ plzo - LZO1X-999 / LZO1Y-999 compatible compressor (levels 1..9), native
  FreePascal port of c/plzo_1x_999.c. Output is byte-identical to the C code
  (including its known residual differences from liblzo2).
  The C code keeps some per-call state in thread-local statics; here all
  state lives in a per-call context record, so the functions are reentrant.
  The C test hooks (plzo_999_set_*) are not ported: their default values
  are compiled in.
  SPDX-License-Identifier: MIT }
unit plzo999;

{$mode objfpc}{$H+}{$goto on}{$pointermath on}{$R-}{$Q-}
{$warn 6018 off}  { unreachable code: branches of the compiled-in C tunables }

interface

uses plzo1x;

{ level 1..9 (lzo1x_999_compress = level 8). dst needs room for
  slen + slen div 16 + 64 + 3 bytes in the worst case; dlen is output only.
  Returns PLZO_OK, PLZO_E_INVALID_ARGUMENT or PLZO_E_OUT_OF_MEMORY. }
function Lzo1x999Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  level: Integer = 8): Integer;
function Lzo1y999Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  level: Integer = 8): Integer;
function Lzo1z999Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  level: Integer = 8): Integer;
{ variant 0 LZO1X, 1 LZO1Y, 2 LZO1Z, with a preset dictionary (its last
  0xbfff bytes count), as lzo1x_999_compress_level with a dict }
function Lzo999CompressDict(variant: Integer; src: PByte; slen: SizeUInt; dict: PByte;
  dictlen: SizeUInt; dst: PByte; var dlen: SizeUInt; level: Integer = 8): Integer;

implementation

const
  MAX_OFF  = $bfff;
  MAX_LEN  = 2048;
  WBITS    = 16;
  WSIZE    = 1 shl WBITS;
  WMASK    = WSIZE - 1;
  H3BITS   = 14;
  BOFF_MAX = 34;
  { defaults of the C tunables (plzo_999_DG / DMODE / LOOKCUT / REG) }
  CFG_DG      = 0;
  CFG_DMODE   = 1;
  CFG_LOOKCUT = 1;
  CFG_REG     = 0;

type
  TLvl = record
    try_lazy, max_lazy, good_length, max_chain, better: LongWord;
  end;

const
  Levels: array[0..9] of TLvl = (
    (try_lazy: 0; max_lazy: 0; good_length: 0; max_chain: 0; better: 0),
    (try_lazy: 0; max_lazy: 0; good_length: 4096; max_chain: 4; better: 0),
    (try_lazy: 0; max_lazy: 0; good_length: 4096; max_chain: 8; better: 0),
    (try_lazy: 0; max_lazy: 0; good_length: 4096; max_chain: 16; better: 0),
    (try_lazy: 1; max_lazy: 4; good_length: 4096; max_chain: 16; better: 0),
    (try_lazy: 1; max_lazy: 16; good_length: 8; max_chain: 32; better: 0),
    (try_lazy: 1; max_lazy: 16; good_length: 8; max_chain: 128; better: 0),
    (try_lazy: 2; max_lazy: 32; good_length: 8; max_chain: 256; better: 0),
    (try_lazy: 2; max_lazy: 128; good_length: 32; max_chain: 2048; better: 1),
    (try_lazy: 2; max_lazy: 4096; good_length: 4096; max_chain: 4096; better: 1));

type
  TBo = array[0..BOFF_MAX] of SizeUInt;
  TCtx = record
    inp: PByte;
    n, inserted: SizeUInt;
    head3, head2, prev3: PLongInt;
    curDg: LongWord;
    inLook, vy, vz: Boolean;
    lastOff: SizeUInt;           { LZO1Z: offset of the previous match }
    m2Len, m2Off, m1lOff: SizeUInt;
  end;

function H3(k: LongWord): LongWord; inline;
var
  a, b, c: LongWord;
begin
  a := k and $ff; b := (k shr 8) and $ff; c := (k shr 16) and $ff;
  Result := (LongWord(QWord($9f5f) * ((((a shl 5) xor b) shl 5) xor c)) shr 5) and ((1 shl H3BITS) - 1);
end;

procedure MfInsertUpto(var m: TCtx; upto: SizeUInt);
var
  p: SizeUInt;
  k, h: LongWord;
begin
  while m.inserted < upto do
  begin
    p := m.inserted; Inc(m.inserted);
    if p + 2 <= m.n then
      m.head2[m.inp[p] or (LongWord(m.inp[p + 1]) shl 8)] := LongInt(p);
    if p + 3 <= m.n then
    begin
      k := m.inp[p] or (LongWord(m.inp[p + 1]) shl 8) or (LongWord(m.inp[p + 2]) shl 16);
      h := H3(k);
      m.prev3[p and WMASK] := m.head3[h]; m.head3[h] := LongInt(p);
    end;
    { the C code also maintains 4-byte hash chains that are never searched;
      they do not influence the output and are omitted here }
  end;
end;

function MLen(a, b: PByte; lim: SizeUInt): SizeUInt; inline;
begin
  Result := 0;
  while (Result < lim) and (a[Result] = b[Result]) do Inc(Result);
end;

{ longest match at p (smallest offset among longest); bo[len] receives the
  smallest offset seen that reaches len (2..BOFF_MAX), 0 if none.
  offOut is left untouched when fewer than 2 bytes remain (as in C). }
function MfFind(var m: TCtx; p: SizeUInt; maxChain: LongWord; var offOut: SizeUInt;
  var bo: TBo): SizeUInt;
var
  inp, cur: PByte;
  lim, best, boff, l, k, kmax: SizeUInt;
  key: LongWord;
  q: LongInt;
  chain, used, tot: LongWord;
  cut: Boolean;
  i: Integer;
begin
  inp := m.inp; cur := inp + p;
  lim := m.n - p; best := 0; boff := 0;
  for i := 0 to BOFF_MAX do bo[i] := 0;
  if lim > MAX_LEN then lim := MAX_LEN;
  if lim < 2 then exit(0);
  if lim >= 3 then
  begin
    key := cur[0] or (LongWord(cur[1]) shl 8) or (LongWord(cur[2]) shl 16);
    q := m.head3[H3(key)];
    chain := maxChain; cut := False; used := 0;
    while (q >= 0) and (p - SizeUInt(q) <= MAX_OFF) do
    begin
      if chain = 0 then break;
      Dec(chain);
      Inc(used);
      if (inp[q] or (LongWord(inp[q + 1]) shl 8) or (LongWord(inp[q + 2]) shl 16)) = key then
      begin
        l := 3 + MLen(inp + q + 3, cur + 3, lim - 3);
        kmax := l; if kmax > BOFF_MAX then kmax := BOFF_MAX;
        k := best + 1;
        while k <= kmax do
        begin
          if bo[k] = 0 then bo[k] := p - SizeUInt(q);
          Inc(k);
        end;
        if l > best then
        begin
          best := l; boff := p - SizeUInt(q);
          if l = lim then break;
        end;
        if (not cut) and (m.curDg <> 0) and m.inLook and (best >= m.curDg) then
        begin
          cut := True;
          if CFG_DMODE = 1 then chain := chain div 4
          else
          begin
            tot := maxChain div 4;
            if tot > used then chain := tot - used else chain := 0;
          end;
        end;
      end;
      q := m.prev3[SizeUInt(q) and WMASK];
    end;
  end;
  q := m.head2[cur[0] or (LongWord(cur[1]) shl 8)];
  if (q >= 0) and (p - SizeUInt(q) <= MAX_OFF) then
  begin
    bo[2] := p - SizeUInt(q);
    if best < 2 then begin best := 2; boff := bo[2]; end;
  end;
  offOut := boff;
  Result := best;
end;

function Codable(const m: TCtx; L, off, lits: SizeUInt): Boolean; inline;
begin
  if L < 2 then exit(False);
  if L = 2 then exit((lits >= 1) and (lits <= 3) and (off <= 1024));
  if (L = 3) and (off > m.m1lOff) and (lits >= 4) then exit(False);
  Result := True;
end;

function ExtLen(L, lim: SizeUInt): SizeUInt; inline;
begin
  if L <= lim then Result := 1 else Result := 2 + (L - lim - 1) div 255;
end;

function CLen(const m: TCtx; L, off, lits: SizeUInt): SizeUInt;
begin
  if L = 2 then exit(2);
  if (L <= m.m2Len) and (off <= m.m2Off) then exit(2);
  if (L = 3) and (lits >= 4) and (off <= m.m1lOff) then exit(2);
  if off <= 16384 then exit(2 + ExtLen(L - 2, 31));
  Result := 2 + ExtLen(L - 2, 7);
end;

{ LZO1Z: the current match may be the previous offset again (a 1-byte code);
  the reference counts it as costing nothing, and only for the current match }
function CLenCur(const m: TCtx; L, off, lits: SizeUInt): SizeUInt;
begin
  if m.vz and (L >= 3) and (L <= 8) and (off = m.lastOff) then exit(0);
  Result := CLen(m, L, off, lits);
end;

function LitPen(a, b: SizeUInt): SizeUInt; inline;
begin
  if a <= 3 then begin if b <= 3 then Result := 0 else Result := 2; end
  else if a <= 18 then begin if b <= 18 then Result := 0 else Result := 1; end
  else Result := 0;
end;

function EmitLits(op, outp, ii: PByte; t: SizeUInt; z: Boolean): PByte;
var
  tt: SizeUInt;
begin
  if (op = outp) and (t <= 238) then begin op^ := Byte(17 + t); Inc(op); end
  else if t <= 3 then begin if z then op[-1] := op[-1] or Byte(t) else op[-2] := op[-2] or Byte(t); end
  else if t <= 18 then begin op^ := Byte(t - 3); Inc(op); end
  else
  begin
    tt := t - 18;
    op^ := 0; Inc(op);
    while tt > 255 do begin Dec(tt, 255); op^ := 0; Inc(op); end;
    op^ := Byte(tt); Inc(op);
  end;
  Move(ii^, op^, t);
  Result := op + t;
end;

function EmitMatchZ(var m: TCtx; op: PByte; L, off, lits: SizeUInt): PByte;
var
  o, t: SizeUInt;
  hi: Byte;
begin
  o := off;
  if (L >= 3) and (L <= 8) and (off = m.lastOff) then
  begin
    op^ := Byte(((L - 1) shl 5) or $1c); Inc(op);
  end
  else if L = 2 then
  begin
    Dec(o); op^ := Byte(o shr 6); Inc(op); op^ := Byte((o and 63) shl 2); Inc(op);
  end
  else if (L <= 8) and (off <= 1792) then
  begin
    Dec(o); op^ := Byte(((L - 1) shl 5) or (o shr 6)); Inc(op); op^ := Byte((o and 63) shl 2); Inc(op);
  end
  else if (L = 3) and (lits >= 4) and (off <= 1792 + 1024) then
  begin
    Dec(o, 1793); op^ := Byte(o shr 6); Inc(op); op^ := Byte((o and 63) shl 2); Inc(op);
  end
  else if off <= 16384 then
  begin
    Dec(o);
    if L - 2 <= 31 then begin op^ := Byte(32 or (L - 2)); Inc(op); end
    else
    begin
      t := L - 2 - 31; op^ := 32; Inc(op);
      while t > 255 do begin Dec(t, 255); op^ := 0; Inc(op); end;
      op^ := Byte(t); Inc(op);
    end;
    op^ := Byte(o shr 6); Inc(op); op^ := Byte((o shl 2) and 255); Inc(op);
  end
  else
  begin
    Dec(o, 16384);
    hi := Byte((o shr 11) and 8);
    if L - 2 <= 7 then begin op^ := Byte(16 or hi or (L - 2)); Inc(op); end
    else
    begin
      t := L - 2 - 7; op^ := Byte(16 or hi); Inc(op);
      while t > 255 do begin Dec(t, 255); op^ := 0; Inc(op); end;
      op^ := Byte(t); Inc(op);
    end;
    op^ := Byte((o shr 6) and 255); Inc(op); op^ := Byte((o shl 2) and 255); Inc(op);
  end;
  m.lastOff := off;
  Result := op;
end;

function EmitMatch(var m: TCtx; op: PByte; L, off, lits: SizeUInt): PByte;
var
  t: SizeUInt;
  hi: Byte;
begin
  if m.vz then exit(EmitMatchZ(m, op, L, off, lits));
  if L = 2 then
  begin
    Dec(off);
    op^ := Byte((off and 3) shl 2); Inc(op); op^ := Byte(off shr 2); Inc(op);
  end
  else if (L <= m.m2Len) and (off <= m.m2Off) then
  begin
    Dec(off);
    if m.vy then
    begin
      op^ := Byte(((L + 1) shl 4) or ((off and 3) shl 2)); Inc(op); op^ := Byte(off shr 2); Inc(op);
    end
    else
    begin
      op^ := Byte(((L - 1) shl 5) or ((off and 7) shl 2)); Inc(op); op^ := Byte(off shr 3); Inc(op);
    end;
  end
  else if (L = 3) and (lits >= 4) and (off <= m.m1lOff) then
  begin
    Dec(off, 1 + m.m2Off);
    op^ := Byte((off and 3) shl 2); Inc(op); op^ := Byte(off shr 2); Inc(op);
  end
  else if off <= 16384 then
  begin
    Dec(off);
    if L - 2 <= 31 then begin op^ := Byte(32 or (L - 2)); Inc(op); end
    else
    begin
      t := L - 2 - 31; op^ := 32; Inc(op);
      while t > 255 do begin Dec(t, 255); op^ := 0; Inc(op); end;
      op^ := Byte(t); Inc(op);
    end;
    op^ := Byte(off shl 2); Inc(op); op^ := Byte(off shr 6); Inc(op);
  end
  else
  begin
    Dec(off, 16384);
    hi := Byte((off shr 11) and 8);
    if L - 2 <= 7 then begin op^ := Byte(16 or hi or (L - 2)); Inc(op); end
    else
    begin
      t := L - 2 - 7; op^ := Byte(16 or hi); Inc(op);
      while t > 255 do begin Dec(t, 255); op^ := 0; Inc(op); end;
      op^ := Byte(t); Inc(op);
    end;
    op^ := Byte(off shl 2); Inc(op); op^ := Byte(off shr 6); Inc(op);
  end;
  Result := op;
end;

function C999(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  level: Integer; variant: Integer; base: SizeUInt = 0): Integer;
var
  lv: TLvl;
  m: TCtx;
  p, lits, L, off, lazy, ahead, L1, off1, lastLen: SizeUInt;
  op: PByte;
  mL, mO, mB: PSizeUInt;
  l2, lim: SizeUInt;
  done: PByte;
  cutNext, cont: Boolean;
  gain: PtrInt;
  chainArg: LongWord;

  procedure Search(q: SizeUInt; chain: LongWord);
  var
    bo: TBo;
  begin
    if done[q] <> 0 then exit;
    done[q] := 1;
    MfInsertUpto(m, q);
    mL[q] := MfFind(m, q, chain, mO[q], bo);
    if (mL[q] >= 4) and (mL[q] <= BOFF_MAX) then mB[q] := bo[mL[q] - 1] else mB[q] := 0;
    lastLen := mL[q];
    if (lv.better <> 0) and (mL[q] >= 10) and (mL[q] <= BOFF_MAX) and (mO[q] > 16384) and
       (bo[mL[q] - 1] <> 0) and (bo[mL[q] - 1] <= 16384) then
    begin
      Dec(mL[q]); mO[q] := bo[mL[q]];
    end;
    if (lv.better <> 0) and (mL[q] >= 4) and (mL[q] <= m.m2Len + 1) and (mO[q] > m.m2Off) and
       (bo[mL[q] - 1] <> 0) and (bo[mL[q] - 1] <= m.m2Off) then
    begin
      Dec(mL[q]); mO[q] := bo[mL[q]];
    end;
  end;

begin
  if (level < 1) or (level > 9) then exit(PLZO_E_INVALID_ARGUMENT);
  lv := Levels[level];
  FillChar(m, SizeOf(m), 0);
  m.curDg := CFG_DG;
  m.vy := variant = 1; m.vz := variant = 2; m.lastOff := 0;
  if m.vy then begin m.m2Len := 14; m.m2Off := 1024; end
  else if m.vz then begin m.m2Len := 8; m.m2Off := 1792; end
  else begin m.m2Len := 8; m.m2Off := 2048; end;
  m.m1lOff := m.m2Off + 1024;
  m.inp := src; m.n := slen; m.inserted := 0;
  m.head3 := PlzoGetMem(SizeOf(LongInt) shl H3BITS);
  m.head2 := PlzoGetMem(SizeOf(LongInt) shl 16);
  m.prev3 := PlzoGetMem(SizeOf(LongInt) * WSIZE);
  mL := PlzoGetMem(SizeOf(SizeUInt) * (slen + 1));
  mO := PlzoGetMem(SizeOf(SizeUInt) * (slen + 1));
  mB := PlzoGetMem(SizeOf(SizeUInt) * (slen + 1));
  done := PlzoGetMem(slen + 1);
  if (m.head3 = nil) or (m.head2 = nil) or (m.prev3 = nil) or (mL = nil) or (mO = nil) or (mB = nil) or (done = nil) then
  begin
    Result := PLZO_E_OUT_OF_MEMORY;
  end
  else
  begin
    FillChar(m.head3^, SizeOf(LongInt) shl H3BITS, $ff);
    FillChar(m.head2^, SizeOf(LongInt) shl 16, $ff);
    FillChar(done^, slen + 1, 0);
    FillChar(mO^, SizeOf(SizeUInt) * (slen + 1), 0);
    p := base; lits := 0; op := dst;
    lastLen := 0;
    cutNext := False;
    while p < slen do
    begin
      lazy := 0;
      if (CFG_REG <> 0) and cutNext then chainArg := lv.max_chain div 4 else chainArg := lv.max_chain;
      Search(p, chainArg);
      cutNext := False;
      L := mL[p]; off := mO[p];
      if m.vz and (lv.better <> 0) and (m.lastOff <> 0) and (m.lastOff <= p) and (m.lastOff <= MAX_OFF) then
      begin
        { LZO1Z at the "better match" levels: the previous offset when it is
          longer, or when it is the nearest offset reaching L-1 }
        lim := slen - p; if lim > 9 then lim := 9;
        l2 := 0;
        while (l2 < lim) and (src[p + l2] = src[p + l2 - m.lastOff]) do Inc(l2);
        if (l2 > L) and (l2 >= 3) and (l2 <= 8) then begin L := l2; off := m.lastOff; end
        else if (off <> m.lastOff) and (L >= 4) and (L <= 9) and (mB[p] = m.lastOff) then
        begin Dec(L); off := m.lastOff; end;
      end;
      if (not Codable(m, L, off, lits)) or ((L = 2) and (op = dst)) or ((op = dst) and (lits = 0)) then
      begin
        if (CFG_REG = 2) and (lv.try_lazy <> 0) and (L >= lv.good_length) then cutNext := True;
        Inc(p); Inc(lits);
        continue;
      end;
      ahead := 1;
      while (ahead <= lv.try_lazy) and (L < lv.max_lazy) and
            not (m.vz and (L >= 3) and (L <= 8) and (off = m.lastOff)) do
      begin
        if p + ahead >= slen then break;
        if (ahead >= 2) and (CLenCur(m, L, off, lits) < 3) then break;
        m.inLook := True;
        if CFG_LOOKCUT = 1 then cont := L >= lv.good_length else cont := lastLen >= lv.good_length;
        if cont then chainArg := lv.max_chain div 4 else chainArg := lv.max_chain;
        Search(p + ahead, chainArg);
        m.inLook := False;
        L1 := mL[p + ahead]; off1 := mO[p + ahead];
        if L1 >= 2 then
        begin
          gain := PtrInt(ahead) + PtrInt(LitPen(lits, lits + ahead))
                + 2 * (PtrInt(CLen(m, L1, off1, lits + ahead)) - PtrInt(CLenCur(m, L, off, lits)));
          if gain < 0 then gain := 0;
          if PtrInt(L1) >= PtrInt(L) + gain then begin lazy := ahead; break; end;
        end;
        Inc(ahead);
      end;
      if (lazy >= 2) and Codable(m, lazy, off, lits) and not ((lazy = 2) and (op = dst)) and
         (CLen(m, lazy, off, lits) <= lazy) then
        L := lazy
      else if lazy <> 0 then
      begin
        Inc(p, lazy); Inc(lits, lazy);
        continue;
      end;
      if lits <> 0 then op := EmitLits(op, dst, src + p - lits, lits, m.vz);
      op := EmitMatch(m, op, L, off, lits);
      if (lv.try_lazy <> 0) and (L >= lv.max_lazy) and (L >= lv.good_length) then cutNext := True;
      Inc(p, L); lits := 0;
    end;
    if lits <> 0 then op := EmitLits(op, dst, src + p - lits, lits, m.vz);
    op[0] := $11; op[1] := 0; op[2] := 0; Inc(op, 3);
    dlen := SizeUInt(op - dst);
    Result := PLZO_OK;
  end;
  PlzoFreeMem(m.head3); PlzoFreeMem(m.head2); PlzoFreeMem(m.prev3);
  PlzoFreeMem(mL); PlzoFreeMem(mO); PlzoFreeMem(mB); PlzoFreeMem(done);
end;

function Lzo1x999Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  level: Integer): Integer;
begin
  Result := C999(src, slen, dst, dlen, level, 0);
end;

function Lzo999CompressDict(variant: Integer; src: PByte; slen: SizeUInt; dict: PByte;
  dictlen: SizeUInt; dst: PByte; var dlen: SizeUInt; level: Integer): Integer;
var
  buf: PByte;
begin
  if dictlen > MAX_OFF then begin Inc(dict, dictlen - MAX_OFF); dictlen := MAX_OFF; end;
  if (dict = nil) or (dictlen = 0) then exit(C999(src, slen, dst, dlen, level, variant, 0));
  buf := PlzoGetMem(dictlen + slen + 1);
  if buf = nil then exit(PLZO_E_OUT_OF_MEMORY);
  Move(dict^, buf^, dictlen);
  if slen > 0 then Move(src^, buf[dictlen], slen);
  Result := C999(buf, dictlen + slen, dst, dlen, level, variant, dictlen);
  PlzoFreeMem(buf);
end;

function Lzo1z999Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  level: Integer): Integer;
begin
  Result := C999(src, slen, dst, dlen, level, 2);
end;

function Lzo1y999Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  level: Integer): Integer;
begin
  Result := C999(src, slen, dst, dlen, level, 1);
end;

end.
