{ plzo - LZO1B / LZO1C / LZO1F / LZO1 / LZO1A / LZO2A decoders, native
  FreePascal port of c/plzo_1bcf_d.inc, c/plzo_1_d.c and c/plzo_2a_d.c.
  Written from black-box observation only (see doc/FORMAT-*.md).
  All decoders are always bounds-checked; return codes and the returned
  dlen (bytes written, also on error) are identical to the C code.
  SPDX-License-Identifier: MIT }
unit plzodec;

{$mode objfpc}{$H+}{$goto on}{$pointermath on}{$R-}{$Q-}

interface

uses plzo1x;

{ src/slen: compressed stream; dst: output buffer, dlen: in = capacity,
  out = bytes written. }
function Lzo1bDecode(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
function Lzo1cDecode(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
function Lzo1fDecode(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
function Lzo1Decode(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
function Lzo1aDecode(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
function Lzo2aDecode(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;

implementation

{ ---------------------------------------------------------------- 1B / 1C }
function DecodeBC(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  isC: Boolean): Integer;
label
  done;
var
  ip, ie, op, oe, m: PByte;
  t, len, off, lits, z: SizeUInt;
  afterLit: Boolean;
begin
  Result := PLZO_OK;
  ip := src; ie := src + slen; op := dst; oe := dst + dlen;
  afterLit := False;
  repeat
    if ip >= ie then begin Result := PLZO_E_EOF_NOT_FOUND; goto done; end;
    t := ip^; Inc(ip);
    if (t < 32) and not afterLit then
    begin                                           { literal run }
      afterLit := True;
      if t = 0 then
      begin
        if SizeUInt(ie - ip) < 1 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
        t := ip^; Inc(ip);
        if t >= 248 then afterLit := False;
        if t < 249 then t := 32 + t else t := SizeUInt(256) shl (t - 248);
      end;
      if SizeUInt(ie - ip) < t then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
      if SizeUInt(oe - op) < t then begin Result := PLZO_E_OUTPUT_OVERRUN; goto done; end;
      Move(ip^, op^, t); Inc(op, t); Inc(ip, t);
      continue;
    end;
    if t < 32 then
    begin                                           { M1: 3-byte match + 1 literal }
      if SizeUInt(ie - ip) < 2 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
      if SizeUInt(oe - op) < 4 then begin Result := PLZO_E_OUTPUT_OVERRUN; goto done; end;
      len := 3; off := 1 + t + (SizeUInt(ip^) shl 5); Inc(ip); lits := 1;
    end
    else if t < 64 then
    begin                                           { M3 }
      len := t and 31;
      if len = 0 then
      begin
        z := 0;
        repeat
          if SizeUInt(ie - ip) < 1 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
          if ip^ <> 0 then break;
          Inc(ip); Inc(z);
        until False;
        len := 31 + z * 255 + ip^; Inc(ip);
      end;
      Inc(len, 3);
      if SizeUInt(ie - ip) < 2 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
      if isC then
      begin
        off := (ip[0] and 63) or (SizeUInt(ip[1]) shl 6); lits := ip[0] shr 6;
      end
      else
      begin
        off := ip[0] or (SizeUInt(ip[1]) shl 8); lits := 0;
      end;
      Inc(ip, 2);
      if off = 0 then
      begin                                         { end of stream }
        if ip = ie then Result := PLZO_OK
        else if ip < ie then Result := PLZO_E_INPUT_NOT_CONSUMED
        else Result := PLZO_E_INPUT_OVERRUN;
        goto done;
      end;
    end
    else
    begin                                           { M2 }
      if SizeUInt(ie - ip) < 1 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
      len := (t shr 5) + 1; off := 1 + (t and 31) + (SizeUInt(ip^) shl 5); Inc(ip); lits := 0;
    end;
    if off > SizeUInt(op - dst) then begin Result := PLZO_E_LOOKBEHIND_OVERRUN; goto done; end;
    if SizeUInt(oe - op) < len then begin Result := PLZO_E_OUTPUT_OVERRUN; goto done; end;
    m := op - off;
    while len > 0 do begin op^ := m^; Inc(op); Inc(m); Dec(len); end;
    afterLit := lits <> 0;
    if lits <> 0 then
    begin
      if SizeUInt(ie - ip) < lits then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
      if SizeUInt(oe - op) < lits then begin Result := PLZO_E_OUTPUT_OVERRUN; goto done; end;
      Move(ip^, op^, lits); Inc(op, lits); Inc(ip, lits);
    end;
  until False;
done:
  dlen := SizeUInt(op - dst);
end;

function Lzo1bDecode(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
begin
  Result := DecodeBC(src, slen, dst, dlen, False);
end;

function Lzo1cDecode(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
begin
  Result := DecodeBC(src, slen, dst, dlen, True);
end;

{ ---------------------------------------------------------------- 1F
  The reference may read up to five bytes past the input on truncated
  streams; like the C port, bytes past src+slen are taken as zero and the
  input position is kept as an index (it may pass slen). }
function Lzo1fDecode(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
label
  done, after_literals;
var
  i, t, len, off, lits, v, z: SizeUInt;
  op, oe, m: PByte;

  function IN_(k: SizeUInt): SizeUInt; inline;
  begin
    if k < slen then Result := src[k] else Result := 0;
  end;

  { like the reference: a position already past the end passes the test }
  function NeedIp(n: SizeUInt): Boolean; inline;
  begin
    Result := not ((i <= slen) and (slen - i < n));
    if not Result then Lzo1fDecode := PLZO_E_INPUT_OVERRUN;
  end;

  function NeedOp(n: SizeUInt): Boolean; inline;
  begin
    Result := SizeUInt(oe - op) >= n;
    if not Result then Lzo1fDecode := PLZO_E_OUTPUT_OVERRUN;
  end;

  function ExtLen(base: SizeUInt): Boolean;
  begin
    z := 0;
    repeat
      if not NeedIp(1) then exit(False);
      if IN_(i) <> 0 then break;
      Inc(i); Inc(z);
    until False;
    t := base + z * 255 + IN_(i); Inc(i);
    Result := True;
  end;

begin
  Result := PLZO_OK;
  i := 0; op := dst; oe := dst + dlen;
  repeat
    if i >= slen then begin Result := PLZO_E_EOF_NOT_FOUND; goto done; end;
    t := src[i]; Inc(i);
    if t < 32 then
    begin                                           { literal run }
      if t = 0 then if not ExtLen(31) then goto done;
      if not NeedOp(t) then goto done;
      if not NeedIp(t + 1) then goto done;          { must leave the next opcode byte }
      Move(src[i], op^, t); Inc(op, t); Inc(i, t);
      goto after_literals;
    end;
    repeat                                          { match chain }
      if t >= $e0 then
      begin                                         { M3 }
        len := t and 31;
        if len = 0 then
        begin
          if not ExtLen(31) then goto done;
          len := t;
        end;
        Inc(len, 2);
        if not NeedIp(2) then goto done;
        v := IN_(i) or (IN_(i + 1) shl 8); Inc(i, 2);
        off := v shr 2; lits := v and 3;
        if off = 0 then
        begin                                       { end of stream }
          if i = slen then Result := PLZO_OK
          else if i < slen then Result := PLZO_E_INPUT_NOT_CONSUMED
          else Result := PLZO_E_INPUT_OVERRUN;
          goto done;
        end;
      end
      else if t >= 32 then
      begin                                         { M2 (operand not bounds-checked) }
        len := (t shr 5) + 2; off := 1 + ((t shr 2) and 7) + (IN_(i) shl 3); Inc(i);
        lits := t and 3;
      end
      else
      begin                                         { short far match, only after literals }
        len := 3; off := 2049 + (t shr 2) + (IN_(i) shl 3); Inc(i);
        lits := t and 3;
      end;
      if off > SizeUInt(op - dst) then begin Result := PLZO_E_LOOKBEHIND_OVERRUN; goto done; end;
      if not NeedOp(len) then goto done;
      m := op - off;
      while len > 0 do begin op^ := m^; Inc(op); Inc(m); Dec(len); end;
      if lits = 0 then break;                       { back to the top }
      if not NeedOp(lits) then goto done;
      if not NeedIp(lits + 1) then goto done;
      while lits > 0 do begin op^ := Byte(IN_(i)); Inc(op); Inc(i); Dec(lits); end;
after_literals:
      t := IN_(i); Inc(i);
      if i >= slen then begin Result := PLZO_E_EOF_NOT_FOUND; goto done; end;
    until False;
  until False;
done:
  dlen := SizeUInt(op - dst);
end;

{ ---------------------------------------------------------------- 1 / 1A }
function Decode1(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  variantA: Boolean): Integer;
label
  done;
var
  ip, ie, op, oe, m: PByte;
  t, len, off: SizeUInt;
  afterLit: Boolean;
begin
  Result := PLZO_OK;
  ip := src; ie := src + slen; op := dst; oe := dst + dlen;
  afterLit := False;
  while ip < ie do
  begin
    t := ip^; Inc(ip);
    if t < 32 then
    begin
      if variantA and afterLit then
      begin                                         { LZO1A: M3 + 1 literal }
        if SizeUInt(ie - ip) < 1 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
        off := 1 + t + (SizeUInt(ip^) shl 5); Inc(ip);
        len := 3;
      end
      else
      begin                                         { literal run }
        afterLit := True;
        if t = 0 then
        begin
          if SizeUInt(ie - ip) < 1 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
          t := ip^; Inc(ip);
          if t >= 248 then afterLit := False;
          if t >= 249 then t := SizeUInt(256) shl (t - 248) else t := t + 32;
        end;
        if SizeUInt(ie - ip) < t then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
        if SizeUInt(oe - op) < t then begin Result := PLZO_E_OUTPUT_OVERRUN; goto done; end;
        Move(ip^, op^, t); Inc(op, t); Inc(ip, t);
        continue;
      end;
    end
    else
    begin                                           { match }
      if SizeUInt(ie - ip) < 1 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
      off := 1 + (t and 31) + (SizeUInt(ip^) shl 5); Inc(ip);
      len := t shr 5;
      if len = 7 then
      begin
        if SizeUInt(ie - ip) < 1 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
        len := 9 + SizeUInt(ip^); Inc(ip);
      end
      else Inc(len, 2);
    end;
    if off > SizeUInt(op - dst) then begin Result := PLZO_E_LOOKBEHIND_OVERRUN; goto done; end;
    if SizeUInt(oe - op) < len then begin Result := PLZO_E_OUTPUT_OVERRUN; goto done; end;
    m := op - off;
    while len > 0 do begin op^ := m^; Inc(op); Inc(m); Dec(len); end;
    afterLit := False;
    if t < 32 then
    begin                                           { trailing literal of LZO1A form }
      if SizeUInt(ie - ip) < 1 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
      if SizeUInt(oe - op) < 1 then begin Result := PLZO_E_OUTPUT_OVERRUN; goto done; end;
      op^ := ip^; Inc(op); Inc(ip);
      afterLit := True;
    end;
  end;
done:
  dlen := SizeUInt(op - dst);
end;

function Lzo1Decode(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
begin
  Result := Decode1(src, slen, dst, dlen, False);
end;

function Lzo1aDecode(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
begin
  Result := Decode1(src, slen, dst, dlen, True);
end;

{ ---------------------------------------------------------------- 2A }
function Lzo2aDecode(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
label
  done;
var
  ip, ie, op, oe, m: PByte;
  bb, nb, b, l0, l1: LongWord;
  len, off, z: SizeUInt;

  function GetBit(out v: LongWord): Boolean; inline;
  begin
    if nb = 0 then
    begin
      if ie = ip then begin Lzo2aDecode := PLZO_E_INPUT_OVERRUN; exit(False); end;
      bb := ip^; Inc(ip); nb := 8;
    end;
    v := bb and 1; bb := bb shr 1; Dec(nb);
    Result := True;
  end;

begin
  Result := PLZO_OK;
  ip := src; ie := src + slen; op := dst; oe := dst + dlen;
  bb := 0; nb := 0;
  repeat
    if ip >= ie then begin Result := PLZO_E_EOF_NOT_FOUND; goto done; end;
    if not GetBit(b) then goto done;
    if b = 0 then
    begin                                           { literal }
      if SizeUInt(ie - ip) < 1 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
      if SizeUInt(oe - op) < 1 then begin Result := PLZO_E_OUTPUT_OVERRUN; goto done; end;
      op^ := ip^; Inc(op); Inc(ip);
      continue;
    end;
    if not GetBit(b) then goto done;
    if b = 0 then
    begin                                           { short match }
      if not GetBit(l0) then goto done;
      if not GetBit(l1) then goto done;
      len := 2 + l0 + 2 * l1;
      if SizeUInt(ie - ip) < 1 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
      off := SizeUInt(ip^) + 1; Inc(ip);
    end
    else
    begin                                           { long match }
      if SizeUInt(ie - ip) < 2 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
      off := (ip[0] and 31) or (SizeUInt(ip[1]) shl 5);
      len := ip[0] shr 5;
      Inc(ip, 2);
      if len = 0 then
      begin
        z := 0;
        repeat
          if SizeUInt(ie - ip) < 1 then begin Result := PLZO_E_INPUT_OVERRUN; goto done; end;
          if ip^ <> 0 then break;
          Inc(ip); Inc(z);
        until False;
        len := 9 + z * 255 + ip^; Inc(ip);
      end
      else
      begin
        if off = 0 then
        begin                                       { end of stream }
          if ip = ie then Result := PLZO_OK else Result := PLZO_E_INPUT_NOT_CONSUMED;
          goto done;
        end;
        Inc(len, 2);
      end;
    end;
    if b <> 0 then
    begin       { long match: look-behind is checked before output }
      if (off = 0) or (off > SizeUInt(op - dst)) then begin Result := PLZO_E_LOOKBEHIND_OVERRUN; goto done; end;
      if SizeUInt(oe - op) < len then begin Result := PLZO_E_OUTPUT_OVERRUN; goto done; end;
    end
    else
    begin       { short match: output is checked first }
      if SizeUInt(oe - op) < len then begin Result := PLZO_E_OUTPUT_OVERRUN; goto done; end;
      if off > SizeUInt(op - dst) then begin Result := PLZO_E_LOOKBEHIND_OVERRUN; goto done; end;
    end;
    m := op - off;
    while len > 0 do begin op^ := m^; Inc(op); Inc(m); Dec(len); end;
  until False;
done:
  dlen := SizeUInt(op - dst);
end;

end.
