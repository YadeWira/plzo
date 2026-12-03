{ plzo - LZO1X / LZO1Y / LZO1Z decoders and LZO1X-1 / LZO1Y-1 compressors,
  native FreePascal port of the C implementation (c/plzo_1x_d.inc,
  c/plzo_1x_c1.c). Written from black-box observation only.
  SPDX-License-Identifier: MIT }
unit plzo1x;

{$mode objfpc}{$H+}{$goto on}{$pointermath on}{$R-}{$Q-}

interface

const
  PLZO_OK                   = 0;
  PLZO_E_ERROR              = -1;
  PLZO_E_OUT_OF_MEMORY      = -2;
  PLZO_E_NOT_COMPRESSIBLE   = -3;
  PLZO_E_INPUT_OVERRUN      = -4;
  PLZO_E_OUTPUT_OVERRUN     = -5;
  PLZO_E_LOOKBEHIND_OVERRUN = -6;
  PLZO_E_EOF_NOT_FOUND      = -7;
  PLZO_E_INPUT_NOT_CONSUMED = -8;
  PLZO_E_NOT_YET_IMPLEMENTED = -9;
  PLZO_E_INVALID_ARGUMENT   = -10;

type
  TLzo1xVariant = (lvX, lvY, lvZ);

{ The hand-written LZO1X decoder (asm/plzo_1x_d_x64.S, asm/plzo_1x_d_a64.S),
  linked when the build defines PLZO_ASM (make cli does, on x86-64 and
  AArch64, from the object the C library builds): the same return code,
  output length and bytes as the Pascal code, faster. }
{$if defined(PLZO_ASM) and defined(CPUX86_64)}
  {$define PLZO_ASM_X64}
{$elseif defined(PLZO_ASM) and defined(CPUAARCH64)}
  {$define PLZO_ASM_A64}
{$endif}
const
  { which one this build has: 'x86-64', 'aarch64', or '' (none) }
  LZO1X_ASM = {$if defined(PLZO_ASM_X64)}'x86-64'{$elseif defined(PLZO_ASM_A64)}'aarch64'{$else}''{$endif};
var
  { LZO1X without a dictionary goes to it (only when the build has it) }
  Lzo1xUseAsm: Boolean = LZO1X_ASM <> '';

{ src/slen: compressed stream; dst: output buffer, dlen: in = capacity,
  out = bytes written. dict/dictlen: optional preset dictionary. }
function Lzo1xDecode(v: TLzo1xVariant; src: PByte; slen: SizeUInt; dst: PByte;
  var dlen: SizeUInt; dict: PByte = nil; dictlen: SizeUInt = 0): Integer;

{ hbits: 14 = lzo1x_1, 11 = lzo1x_1_11, 12 = lzo1x_1_12, 13 = lzo1x_1_15.
  wrk: at least 2 shl hbits bytes. dst: room for slen + slen div 16 + 67. }
function Lzo1x1Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  wrk: Pointer; hbits: Integer = 14): Integer;
function Lzo1y1Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  wrk: Pointer): Integer;

{ heap helpers shared by the plzo units: PlzoGetMem returns nil instead of
  raising when the allocation fails (C malloc semantics). }
function PlzoGetMem(n: SizeUInt): Pointer;
procedure PlzoFreeMem(p: Pointer);

implementation

{$if defined(PLZO_ASM_X64)}
{$L plzo_1x_d_x64.o}
function Lzo1xDecodeAsm(src: PByte; slen: SizeUInt; dst: PByte; dlen: PSizeUInt): LongInt; cdecl;
  external name 'plzo_1x_decode_x64';
{$elseif defined(PLZO_ASM_A64)}
{$L plzo_1x_d_a64.o}
function Lzo1xDecodeAsm(src: PByte; slen: SizeUInt; dst: PByte; dlen: PSizeUInt): LongInt; cdecl;
  external name 'plzo_1x_decode_a64';
{$endif}

function PlzoGetMem(n: SizeUInt): Pointer;
begin
  if n = 0 then n := 1;
  try
    GetMem(Result, n);
  except
    Result := nil;
  end;
end;

procedure PlzoFreeMem(p: Pointer);
begin
  if p <> nil then FreeMem(p);
end;

function Lzo1xDecode(v: TLzo1xVariant; src: PByte; slen: SizeUInt; dst: PByte;
  var dlen: SizeUInt; dict: PByte; dictlen: SizeUInt): Integer;
label
  done;
var
  ip, ie, op, oe, m: PByte;
  t, len, off, lits, last, hi, w, back, z: SizeUInt;
  state: Integer;
  m3: Boolean;

  function NeedIp(n: SizeUInt): Boolean; inline;
  begin
    Result := SizeUInt(ie - ip) >= n;
    if not Result then Lzo1xDecode := PLZO_E_INPUT_OVERRUN;
  end;

  function NeedOp(n: SizeUInt): Boolean; inline;
  begin
    Result := SizeUInt(oe - op) >= n;
    if not Result then Lzo1xDecode := PLZO_E_OUTPUT_OVERRUN;
  end;

  { extended length: zero bytes add 255 each, then a non-zero byte }
  function ExtLen(base: SizeUInt; out r: SizeUInt): Boolean;
  begin
    z := 0;
    repeat
      if not NeedIp(1) then exit(False);
      if ip^ <> 0 then break;
      Inc(ip); Inc(z);
    until False;
    r := base + z * 255 + ip^;
    Inc(ip);
    Result := True;
  end;

begin
  {$if defined(PLZO_ASM_X64) or defined(PLZO_ASM_A64)}
  if Lzo1xUseAsm and (v = lvX) and ((dict = nil) or (dictlen = 0)) then
    exit(Lzo1xDecodeAsm(src, slen, dst, @dlen));
  {$endif}
  Result := PLZO_OK;
  ip := src; ie := src + slen; op := dst; oe := dst + dlen;
  state := 0; last := 0;
  if not NeedIp(1) then goto done;
  if ip^ > 17 then
  begin
    t := ip^ - 17; Inc(ip);
    if not NeedOp(t) then goto done;
    if not NeedIp(t + 3) then goto done;
    Move(ip^, op^, t); Inc(op, t); Inc(ip, t);
    if t < 4 then state := t else state := 4;
  end;
  repeat
    if state = 0 then begin if not NeedIp(3) then goto done; end
    else if not NeedIp(1) then goto done;
    t := ip^; Inc(ip);
    if t < 16 then
    begin
      if state = 0 then
      begin
        if t = 0 then if not ExtLen(15, t) then goto done;
        Inc(t, 3);
        if not NeedOp(t) then goto done;
        if not NeedIp(t + 3) then goto done;
        Move(ip^, op^, t); Inc(op, t); Inc(ip, t);
        state := 4;
        continue;
      end;
      if not NeedIp(1) then goto done;
      if v = lvZ then
      begin
        off := (t shl 6) + (ip^ shr 2); lits := ip^ and 3; Inc(ip);
      end
      else
      begin
        off := (t shr 2) + (SizeUInt(ip^) shl 2); lits := t and 3; Inc(ip);
      end;
      if state = 4 then
      begin
        len := 3;
        case v of
          lvX: Inc(off, 2049);
          lvY: Inc(off, 1025);
          lvZ: Inc(off, 1793);
        end;
      end
      else
      begin
        len := 2; Inc(off);
      end;
    end
    else if t >= 64 then
    begin
      case v of
        lvY:
          begin
            len := (t shr 4) - 1;
            if not NeedIp(1) then goto done;
            off := 1 + ((t shr 2) and 3) + (SizeUInt(ip^) shl 2); lits := t and 3; Inc(ip);
          end;
        lvZ:
          begin
            len := (t shr 5) + 1;
            if (t and $1c) = $1c then
            begin
              off := last; lits := t and 3;
            end
            else
            begin
              if not NeedIp(1) then goto done;
              off := 1 + ((t and $1f) shl 6) + (ip^ shr 2); lits := ip^ and 3; Inc(ip);
            end;
          end;
      else
        len := (t shr 5) + 1;
        if not NeedIp(1) then goto done;
        off := 1 + ((t shr 2) and 7) + (SizeUInt(ip^) shl 3); lits := t and 3; Inc(ip);
      end;
    end
    else
    begin
      hi := 0; m3 := t >= 32;
      if m3 then
      begin
        len := t and 31;
        if len = 0 then if not ExtLen(31, len) then goto done;
      end
      else
      begin
        hi := (t and 8) shl 11;
        len := t and 7;
        if len = 0 then if not ExtLen(7, len) then goto done;
      end;
      Inc(len, 2);
      if not NeedIp(2) then goto done;
      if v = lvZ then w := (SizeUInt(ip[0]) shl 8) or ip[1]
      else w := ip[0] or (SizeUInt(ip[1]) shl 8);
      Inc(ip, 2);
      off := w shr 2; lits := w and 3;
      if m3 then Inc(off)
      else
      begin
        Inc(off, hi);
        if off = 0 then
        begin
          if ip = ie then Result := PLZO_OK
          else if ip < ie then Result := PLZO_E_INPUT_NOT_CONSUMED
          else Result := PLZO_E_INPUT_OVERRUN;
          goto done;
        end;
        Inc(off, 16384);
      end;
    end;
    { copy match }
    if (off = 0) or (off > SizeUInt(op - dst) + dictlen) then
    begin
      Result := PLZO_E_LOOKBEHIND_OVERRUN; goto done;
    end;
    if not NeedOp(len) then goto done;
    last := off;
    if off <= SizeUInt(op - dst) then
    begin
      m := op - off;
      while len > 0 do begin op^ := m^; Inc(op); Inc(m); Dec(len); end;
    end
    else
    begin
      back := off - SizeUInt(op - dst);
      m := dict + dictlen - back;
      while (len > 0) and (back > 0) do begin op^ := m^; Inc(op); Inc(m); Dec(len); Dec(back); end;
      m := dst;
      while len > 0 do begin op^ := m^; Inc(op); Inc(m); Dec(len); end;
    end;
    state := lits;
    if lits > 0 then
    begin
      if not NeedOp(lits) then goto done;
      if not NeedIp(lits + 3) then goto done;
      Move(ip^, op^, lits); Inc(op, lits); Inc(ip, lits);
    end;
  until False;
done:
  dlen := SizeUInt(op - dst);
end;

{ ---------------- LZO1X-1 / LZO1Y-1 compressor ---------------- }

const
  BLOCK = 49152;

function Le32(p: PByte): LongWord; inline;
begin
  Result := LongWord(p[0]) or (LongWord(p[1]) shl 8) or (LongWord(p[2]) shl 16) or (LongWord(p[3]) shl 24);
end;

function PutLits(op, outp, ii: PByte; t: SizeUInt): PByte;
var
  tt: SizeUInt;
begin
  if (outp <> nil) and (op = outp) and (t <= 238) then
  begin
    op^ := 17 + t; Inc(op);
  end
  else if t <= 3 then
    op[-2] := op[-2] or Byte(t)
  else if t <= 18 then
  begin
    op^ := t - 3; Inc(op);
  end
  else
  begin
    tt := t - 18;
    op^ := 0; Inc(op);
    while tt > 255 do begin Dec(tt, 255); op^ := 0; Inc(op); end;
    op^ := tt; Inc(op);
  end;
  Move(ii^, op^, t);
  Result := op + t;
end;

function DoBlock(inp: PByte; in_len: SizeUInt; var op: PByte; ti: SizeUInt;
  dict: PWord; dbits: Integer; y: Boolean): SizeUInt;
label
  literal, next;
var
  ip, ii, in_end, ip_end, m_pos: PByte;
  m_off, m_len, t: SizeUInt;
  dv, di, mask: LongWord;
  shift: Integer;
  a, b: QWord;
begin
  ip := inp; ii := inp;
  in_end := inp + in_len; ip_end := inp + in_len - 20;
  shift := 32 - dbits; mask := (LongWord(1) shl dbits) - 1;
  if ti < 4 then Inc(ip, 4 - ti);
  repeat
literal:
    Inc(ip, 1 + (SizeUInt(ip - ii) shr 5));
next:
    if ip >= ip_end then break;
    dv := Le32(ip);
    di := (LongWord(QWord($1824429d) * dv) shr shift) and mask;
    m_pos := inp + dict[di];
    dict[di] := Word(ip - inp);
    if dv <> Le32(m_pos) then goto literal;

    Dec(ii, ti); ti := 0;
    t := SizeUInt(ip - ii);
    if t <> 0 then op := PutLits(op, nil, ii, t);
    m_len := 4;
    repeat
      a := PQWord(ip + m_len)^; b := PQWord(m_pos + m_len)^;
      if a <> b then
      begin
        Inc(m_len, BsfQWord(a xor b) shr 3);
        break;
      end;
      Inc(m_len, 8);
      if ip + m_len >= ip_end then break;
    until False;
    m_off := SizeUInt(ip - m_pos);
    Inc(ip, m_len); ii := ip;
    if y and (m_len <= 14) and (m_off <= $0400) then
    begin
      Dec(m_off);
      op[0] := ((m_len + 1) shl 4) or ((m_off and 3) shl 2);
      op[1] := m_off shr 2; Inc(op, 2);
    end
    else if (not y) and (m_len <= 8) and (m_off <= $0800) then
    begin
      Dec(m_off);
      op[0] := ((m_len - 1) shl 5) or ((m_off and 7) shl 2);
      op[1] := m_off shr 3; Inc(op, 2);
    end
    else if m_off <= $4000 then
    begin
      Dec(m_off);
      if m_len <= 33 then begin op^ := 32 or (m_len - 2); Inc(op); end
      else
      begin
        Dec(m_len, 33); op^ := 32; Inc(op);
        while m_len > 255 do begin Dec(m_len, 255); op^ := 0; Inc(op); end;
        op^ := m_len; Inc(op);
      end;
      op[0] := Byte(m_off shl 2); op[1] := Byte(m_off shr 6); Inc(op, 2);
    end
    else
    begin
      Dec(m_off, $4000);
      if m_len <= 9 then begin op^ := 16 or ((m_off shr 11) and 8) or (m_len - 2); Inc(op); end
      else
      begin
        Dec(m_len, 9); op^ := 16 or ((m_off shr 11) and 8); Inc(op);
        while m_len > 255 do begin Dec(m_len, 255); op^ := 0; Inc(op); end;
        op^ := m_len; Inc(op);
      end;
      op[0] := Byte(m_off shl 2); op[1] := Byte(m_off shr 6); Inc(op, 2);
    end;
    goto next;
  until False;
  Result := SizeUInt(in_end - (ii - ti));
end;

function C1(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  wrk: Pointer; dbits: Integer; y: Boolean): Integer;
var
  ip, op: PByte;
  l, t, ll: SizeUInt;
begin
  ip := src; op := dst; l := slen; t := 0;
  while l > 20 do
  begin
    if l <= BLOCK then ll := l else ll := BLOCK;
    if ((t + ll) shr 5) = 0 then break;     { observed threshold }
    FillChar(wrk^, SizeUInt(2) shl dbits, 0);
    t := DoBlock(ip, ll, op, t, PWord(wrk), dbits, y);
    Inc(ip, ll); Dec(l, ll);
  end;
  Inc(t, l);
  if t > 0 then op := PutLits(op, dst, src + slen - t, t);
  op[0] := 16 or 1; op[1] := 0; op[2] := 0; Inc(op, 3);
  dlen := SizeUInt(op - dst);
  Result := PLZO_OK;
end;

function Lzo1x1Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  wrk: Pointer; hbits: Integer): Integer;
begin
  Result := C1(src, slen, dst, dlen, wrk, hbits, False);
end;

function Lzo1y1Compress(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  wrk: Pointer): Integer;
begin
  Result := C1(src, slen, dst, dlen, wrk, 14, True);
end;

end.
