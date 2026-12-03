{ plzo - LZO1X/LZO1Y stream post-pass ("optimize") as applied by lzop after
  LZO1X-999 compression; native FreePascal port of c/plzo_1x_opt.c (see the
  rules described there and in doc/FORMAT-LZOP.md section 9).
  The pass never changes the stream length.
  SPDX-License-Identifier: MIT }
unit plzoopt;

{$mode objfpc}{$H+}{$goto on}{$pointermath on}{$R-}{$Q-}

interface

uses plzo1x;

{ c/clen: LZO1X stream rewritten in place; orig/olen: the uncompressed data.
  Returns PLZO_OK or an error (stream left unchanged). }
function Lzo1xOptimize(c: PByte; clen: SizeUInt; orig: PByte; olen: SizeUInt): Integer;
{ the same pass on an LZO1Y stream (only M2's length field differs) }
function Lzo1yOptimize(c: PByte; clen: SizeUInt; orig: PByte; olen: SizeUInt): Integer;

implementation

const
  K_LIT = 0; K_M1 = 1; K_M1L = 2; K_M2 = 3; K_M3 = 4; K_M4 = 5;

type
  TItem = record
    kind, lowidx, rawlen: Byte;
    len, pos, raw: SizeUInt;
  end;
  PItem = ^TItem;

function ReadLen(c: PByte; clen: SizeUInt; var ip: SizeUInt; base: SizeUInt; out r: SizeUInt): Boolean;
var
  z: SizeUInt;
begin
  z := 0;
  while (ip < clen) and (c[ip] = 0) do begin Inc(ip); Inc(z); end;
  if ip >= clen then exit(False);
  r := base + 255 * z + c[ip]; Inc(ip);
  Result := True;
end;

function PushLit(it: PItem; n, pos, len: SizeUInt): SizeUInt;
begin
  if (n > 0) and (it[n - 1].kind = K_LIT) then
  begin
    Inc(it[n - 1].len, len); exit(n);
  end;
  FillChar(it[n], SizeOf(TItem), 0);
  it[n].kind := K_LIT; it[n].pos := pos; it[n].len := len;
  Result := n + 1;
end;

function PutRunHdr(o: PByte; n: SizeUInt): PByte;
begin
  if n <= 18 then begin o^ := Byte(n - 3); exit(o + 1); end;
  Dec(n, 18); o^ := 0; Inc(o);
  while n > 255 do begin o^ := 0; Inc(o); Dec(n, 255); end;
  o^ := Byte(n); Inc(o);
  Result := o;
end;

function Optimize(y: Boolean; c: PByte; clen: SizeUInt; orig: PByte; olen: SizeUInt): Integer;
label
  done;
var
  it, ot, cur, x: PItem;
  n, m, ip, op, eos, i, k, st, len, lits, t, r, off, q, p, lastlow: SizeUInt;
  state: LongWord;
  tmp, o: PByte;
  foundEos, doit: Boolean;
  kind, lowidx: Byte;
begin
  n := 0; m := 0; ip := 0; op := 0; eos := 0; state := 0;
  foundEos := False;
  Result := PLZO_E_ERROR;
  if clen < 3 then exit(PLZO_OK);
  it := PlzoGetMem(SizeOf(TItem) * (clen + 1));
  ot := PlzoGetMem(SizeOf(TItem) * (clen + 1));
  tmp := PlzoGetMem(clen + 16);
  if (it = nil) or (ot = nil) or (tmp = nil) then begin Result := PLZO_E_OUT_OF_MEMORY; goto done; end;

  { ---- parse ---- }
  if c[0] > 17 then
  begin
    t := c[0] - 17;
    n := PushLit(it, n, 0, t); ip := 1 + t; op := t;
    if t < 4 then state := t else state := 4;
  end;
  while ip < clen do
  begin
    st := ip; t := c[ip]; Inc(ip);
    if (t < 16) and (state = 0) then
    begin
      r := t;
      if t = 0 then if not ReadLen(c, clen, ip, 15, r) then goto done;
      Inc(r, 3);
      n := PushLit(it, n, op, r); Inc(ip, r); Inc(op, r); state := 4;
      continue;
    end;
    if t < 16 then
    begin
      Inc(ip); lowidx := 0;
      if state = 4 then begin kind := K_M1L; len := 3; end else begin kind := K_M1; len := 2; end;
    end
    else if t >= 64 then
    begin
      Inc(ip); lowidx := 0; kind := K_M2;
      if y then len := (t shr 4) - 1 else len := (t shr 5) + 1;
    end
    else if t >= 32 then
    begin
      len := t and 31; kind := K_M3;
      if len = 0 then if not ReadLen(c, clen, ip, 31, len) then goto done;
      lowidx := Byte(ip - st); Inc(ip, 2); Inc(len, 2);
    end
    else
    begin
      len := t and 7; kind := K_M4;
      if len = 0 then if not ReadLen(c, clen, ip, 7, len) then goto done;
      if ip + 2 > clen then goto done;
      off := ((t and 8) shl 11) + ((c[ip] or (SizeUInt(c[ip + 1]) shl 8)) shr 2);
      lowidx := Byte(ip - st); Inc(ip, 2);
      if off = 0 then begin eos := st; foundEos := True; break; end;
      Inc(len, 2);
    end;
    if (ip > clen) or (ip - st > 255) then goto done;
    FillChar(it[n], SizeOf(TItem), 0);
    it[n].kind := kind; it[n].lowidx := lowidx; it[n].rawlen := Byte(ip - st);
    it[n].len := len; it[n].pos := op; it[n].raw := st;
    Inc(n); Inc(op, len);
    lits := c[st + lowidx] and 3;
    if lits <> 0 then begin n := PushLit(it, n, op, lits); Inc(ip, lits); Inc(op, lits); end;
    state := lits;
  end;
  if (not foundEos) or (op <> olen) then goto done;

  { ---- rewrite ---- }
  i := 0;
  while i < n do
  begin
    cur := @it[i];
    if cur^.kind = K_LIT then begin m := PushLit(ot, m, cur^.pos, cur^.len); Inc(i); continue; end;
    if (i + 1 < n) and (it[i + 1].kind = K_LIT) then q := it[i + 1].len else q := 0;
    if (m > 0) and (ot[m - 1].kind <> K_LIT) then
    begin
      if ((cur^.kind = K_M3) or (cur^.kind = K_M4)) and (cur^.len = 3) then
      begin
        if q = 0 then begin m := PushLit(ot, m, cur^.pos, 3); Inc(i); continue; end;
        if (q >= 4) and (3 + q <= 18) then begin m := PushLit(ot, m, cur^.pos, 3 + q); Inc(i, 2); continue; end;
      end;
    end
    else if m > 1 then
    begin
      p := ot[m - 1].len;
      doit := False;
      if cur^.kind = K_M1 then
        doit := ((p >= 1) and (p <= 3) and (q >= 4) and (p + 2 + q <= 18)) or ((p = 1) and (q = 0))
      else if ((cur^.kind = K_M3) or (cur^.kind = K_M4)) and (cur^.len = 3) then
        doit := (p >= 1) and (p <= 3) and (q >= 4) and (p + 3 + q <= 18)
      else if (cur^.kind = K_M2) and (cur^.len = 3) then
        doit := (p >= 4) and (q >= 4) and (p + 3 + q <= 18);
      if doit then
      begin
        Inc(ot[m - 1].len, cur^.len + q);
        if q <> 0 then Inc(i, 2) else Inc(i);
        continue;
      end;
    end;
    ot[m] := cur^; Inc(m); Inc(i);
  end;

  { ---- encode ---- }
  o := tmp;
  lastlow := 0;
  k := 0;
  while k < m do
  begin
    x := @ot[k]; Inc(k);
    if x^.kind = K_LIT then
    begin
      if (k = 1) and (x^.len <= 238) then begin o^ := Byte(17 + x^.len); Inc(o); end
      else if (k > 1) and (x^.len <= 3) then tmp[lastlow] := tmp[lastlow] or Byte(x^.len)
      else o := PutRunHdr(o, x^.len);
      if SizeUInt(o - tmp) + x^.len > clen then goto done;
      Move(orig[x^.pos], o^, x^.len); Inc(o, x^.len);
    end
    else
    begin
      if SizeUInt(o - tmp) + x^.rawlen > clen then goto done;
      Move(c[x^.raw], o^, x^.rawlen);
      lastlow := SizeUInt(o - tmp) + x^.lowidx;
      tmp[lastlow] := tmp[lastlow] and not Byte(3);
      Inc(o, x^.rawlen);
    end;
  end;
  if SizeUInt(o - tmp) + (clen - eos) <> clen then goto done;
  Move(c[eos], o^, clen - eos);
  Move(tmp^, c^, clen);
  Result := PLZO_OK;
done:
  PlzoFreeMem(it); PlzoFreeMem(ot); PlzoFreeMem(tmp);
end;

function Lzo1xOptimize(c: PByte; clen: SizeUInt; orig: PByte; olen: SizeUInt): Integer;
begin
  Result := Optimize(False, c, clen, orig, olen);
end;

function Lzo1yOptimize(c: PByte; clen: SizeUInt; orig: PByte; olen: SizeUInt): Integer;
begin
  Result := Optimize(True, c, clen, orig, olen);
end;

end.
