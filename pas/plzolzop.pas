{ plzo - reader/writer for the lzop ".lzo" file container; native
  FreePascal port of c/plzo_lzop.c (see doc/FORMAT-LZOP.md). Stream based:
  input and output are TStream objects. Files written and read results are
  identical to the C code.
  SPDX-License-Identifier: MIT }
unit plzolzop;

{$mode objfpc}{$H+}{$goto on}{$pointermath on}{$R-}{$Q-}

interface

uses Classes, plzo1x;

const
  { header flag bits }
  LZOP_F_ADLER32_D   = $00000001;  { adler32 of uncompressed block }
  LZOP_F_ADLER32_C   = $00000002;  { adler32 of compressed block }
  LZOP_F_STDIN       = $00000004;
  LZOP_F_STDOUT      = $00000008;
  LZOP_F_EXTRA_FIELD = $00000040;
  LZOP_F_CRC32_D     = $00000100;  { crc32 of uncompressed block }
  LZOP_F_CRC32_C     = $00000200;  { crc32 of compressed block }
  LZOP_F_MULTIPART   = $00000400;
  LZOP_F_FILTER      = $00000800;
  LZOP_F_H_CRC32     = $00001000;  { header checksum is crc32 }
  LZOP_F_H_PATH      = $00002000;
  LZOP_F_UNKNOWN     = $000fc000;
  LZOP_F_CHARSET     = $00f00000;
  LZOP_F_OS_MASK     = $ff000000;
  LZOP_F_OS_UNIX     = $03000000;

  { methods }
  LZOP_M_LZO1X_1     = 1;   { lzop -2 .. -6 (header level 5) }
  LZOP_M_LZO1X_1_15  = 2;   { lzop -1 (header level 1) }
  LZOP_M_LZO1X_999   = 3;   { lzop -7 .. -9 }

  LZOP_BLOCK_SIZE    = 262144;
  LZOP_VERSION       = $1040;
  LZOP_LIB_VERSION   = $20a0;

  { result codes }
  LZOP_OK               = 0;
  LZOP_E_NOT_LZOP       = -1;
  LZOP_E_HEADER         = -2;
  LZOP_E_HEADER_CKSUM   = -3;
  LZOP_E_FLAGS          = -4;
  LZOP_E_METHOD         = -5;
  LZOP_E_LEVEL          = -6;
  LZOP_E_VERSION        = -7;
  LZOP_E_FILTER         = -8;
  LZOP_E_EOF            = -9;
  LZOP_E_BLOCK_SIZE     = -10;
  LZOP_E_CORRUPT        = -11;
  LZOP_E_CKSUM_C        = -12;
  LZOP_E_CKSUM_D        = -13;
  LZOP_E_READ           = -14;
  LZOP_E_WRITE          = -15;
  LZOP_E_NOMEM          = -16;
  LZOP_E_ARG            = -17;

  { reader warnings (bits) }
  LZOP_W_TRAILING  = 1;   { non-zero bytes after the last member }
  LZOP_W_MULTIPART = 2;   { more than one member, or MULTIPART flag }

  { reader options }
  LZOP_O_SINGLE    = 1;   { stop after the first member }
  LZOP_O_NO_DCHECK = 2;   { ignore uncompressed-data checksum mismatches }

type
  {$PACKRECORDS C}
  { same layout as plzo_lzop_header in c/plzo_lzop.h }
  TLzopHeader = record
    version: Word;          { writer: 0 -> LZOP_VERSION }
    lib_version: Word;      { writer: 0 -> LZOP_LIB_VERSION }
    version_needed: Word;   { writer: 0 -> computed like lzop }
    method: Byte;           { LZOP_M_* }
    level: Byte;            { header level; for LZO1X-999 the level 1..9 }
    flags: LongWord;        { LZOP_F_* }
    filter: LongWord;       { 0 = none, 1..16 = byte delta of that stride }
    mode: LongWord;
    mtime: QWord;
    name_len: Byte;
    name: array[0..255] of AnsiChar;  { NUL added after name_len bytes }
    extra_len: LongWord;    { reader: size of the (skipped) extra field }
  end;
  {$PACKRECORDS DEFAULT}
  PLzopHeader = ^TLzopHeader;

{ what `lzop -<level>` (1..9) writes for a regular file: method/level,
  flags = OS_UNIX or ADLER32_D, no name, mode 0, mtime 0 }
function LzopHeaderInit(var h: TLzopHeader; level: Integer): Integer;
{ stored name, truncated to 255 bytes }
procedure LzopHeaderSetName(var h: TLzopHeader; const name: RawByteString);
function LzopHeaderName(const h: TLzopHeader): RawByteString;

{ write one complete member (header, blocks, end marker) with all data
  read from inS (until its end) }
function LzopCompress(const h: TLzopHeader; inS, outS: TStream): Integer;

{ read every member (or one with LZOP_O_SINGLE), verifying all present
  checksums; uncompressed data goes to outS (nil: test only).
  first: optional, receives the first member's header. }
function LzopDecompress(inS, outS: TStream; opts: LongWord; first: PLzopHeader;
  out members, warnings: LongWord): Integer;

function LzopStrError(rc: Integer): string;

implementation

uses plzocheck, plzo999, plzoopt;

const
  Magic: array[0..8] of Byte = ($89, $4c, $5a, $4f, $00, $0d, $0a, $1a, $0a);
  READ_ERR = High(SizeUInt);

function Put16(p: PByte; v: LongWord): PByte; inline;
begin
  p[0] := Byte(v shr 8); p[1] := Byte(v); Result := p + 2;
end;

function Put32(p: PByte; v: LongWord): PByte; inline;
begin
  p[0] := Byte(v shr 24); p[1] := Byte(v shr 16); p[2] := Byte(v shr 8); p[3] := Byte(v);
  Result := p + 4;
end;

function Get16(p: PByte): LongWord; inline;
begin
  Result := (LongWord(p[0]) shl 8) or p[1];
end;

function Get32(p: PByte): LongWord; inline;
begin
  Result := (LongWord(p[0]) shl 24) or (LongWord(p[1]) shl 16) or (LongWord(p[2]) shl 8) or p[3];
end;

function HdrCksum(flags: LongWord; p: PByte; n: SizeUInt): LongWord;
begin
  if (flags and LZOP_F_H_CRC32) <> 0 then Result := PlzoCrc32(0, p, n)
  else Result := PlzoAdler32(1, p, n);
end;

procedure FilterEnc(b: PByte; len: SizeUInt; n: LongWord);
var
  i: SizeUInt;
begin
  i := len;
  while i > n do
  begin
    Dec(i);
    b[i] := Byte(b[i] - b[i - n]);
  end;
end;

procedure FilterDec(b: PByte; len: SizeUInt; n: LongWord);
var
  i: SizeUInt;
begin
  i := n;
  while i < len do
  begin
    b[i] := Byte(b[i] + b[i - n]);
    Inc(i);
  end;
end;

function LzopStrError(rc: Integer): string;
begin
  case rc of
    LZOP_OK: Result := 'ok';
    LZOP_E_NOT_LZOP: Result := 'not a lzop file';
    LZOP_E_HEADER: Result := 'header corrupted';
    LZOP_E_HEADER_CKSUM: Result := 'header corrupted (checksum error)';
    LZOP_E_FLAGS: Result := 'unknown header flags';
    LZOP_E_METHOD: Result := 'unknown compression method';
    LZOP_E_LEVEL: Result := 'unknown compression level';
    LZOP_E_VERSION: Result := 'a newer lzop version is needed';
    LZOP_E_FILTER: Result := 'invalid filter';
    LZOP_E_EOF: Result := 'unexpected end of file';
    LZOP_E_BLOCK_SIZE: Result := 'block too large';
    LZOP_E_CORRUPT: Result := 'lzop file corrupted';
    LZOP_E_CKSUM_C: Result := 'checksum error (compressed data)';
    LZOP_E_CKSUM_D: Result := 'checksum error';
    LZOP_E_READ: Result := 'read error';
    LZOP_E_WRITE: Result := 'write error';
    LZOP_E_NOMEM: Result := 'out of memory';
    LZOP_E_ARG: Result := 'invalid argument';
  else
    Result := 'unknown error';
  end;
end;

function LzopHeaderInit(var h: TLzopHeader; level: Integer): Integer;
begin
  if (level < 1) or (level > 9) then exit(LZOP_E_ARG);
  FillChar(h, SizeOf(h), 0);
  h.version := LZOP_VERSION;
  h.lib_version := LZOP_LIB_VERSION;
  if level = 1 then begin h.method := LZOP_M_LZO1X_1_15; h.level := 1; end
  else if level <= 6 then begin h.method := LZOP_M_LZO1X_1; h.level := 5; end
  else begin h.method := LZOP_M_LZO1X_999; h.level := Byte(level); end;
  h.flags := LZOP_F_OS_UNIX or LZOP_F_ADLER32_D;
  Result := LZOP_OK;
end;

procedure LzopHeaderSetName(var h: TLzopHeader; const name: RawByteString);
var
  n: SizeInt;
begin
  n := Length(name);
  if n > 255 then n := 255;
  if n > 0 then Move(name[1], h.name[0], n);
  h.name[n] := #0;
  h.name_len := Byte(n);
end;

function LzopHeaderName(const h: TLzopHeader): RawByteString;
begin
  SetLength(Result, h.name_len);
  if h.name_len > 0 then Move(h.name[0], Result[1], h.name_len);
end;

{ ------------------------------------------------------------------ }
{ stream helpers }

{ bytes read (short only at end of stream), READ_ERR on error }
function ReadFull(s: TStream; buf: PByte; n: SizeUInt): SizeUInt;
var
  r: LongInt;
  chunk: SizeUInt;
begin
  Result := 0;
  try
    while Result < n do
    begin
      chunk := n - Result;
      if chunk > $40000000 then chunk := $40000000;
      r := s.Read(buf[Result], LongInt(chunk));
      if r < 0 then exit(READ_ERR);
      if r = 0 then break;
      Inc(Result, SizeUInt(r));
    end;
  except
    Result := READ_ERR;
  end;
end;

{ True on error }
function WriteFail(s: TStream; buf: PByte; n: SizeUInt): Boolean;
var
  r: LongInt;
  chunk: SizeUInt;
begin
  Result := False;
  try
    while n > 0 do
    begin
      chunk := n;
      if chunk > $40000000 then chunk := $40000000;
      r := s.Write(buf^, LongInt(chunk));
      if r <> LongInt(chunk) then exit(True);
      Inc(buf, chunk); Dec(n, chunk);
    end;
  except
    Result := True;
  end;
end;

{ ------------------------------------------------------------------ }
{ writer }

function LzopCompress(const h: TLzopHeader; inS, outS: TStream): Integer;
label
  done;
const
  zero: array[0..3] of Byte = (0, 0, 0, 0);
var
  hh: TLzopHeader;
  hb: array[0..9 + 64 + 256 - 1] of Byte;
  bh: array[0..23] of Byte;
  p, q, inb, flt, outb, wrk, src, data: PByte;
  bs, outcap, ulen, clen: SizeUInt;
  r: Integer;
begin
  if (inS = nil) or (outS = nil) then exit(LZOP_E_ARG);
  hh := h;
  if (hh.method < 1) or (hh.method > 3) or (hh.level > 9) then exit(LZOP_E_ARG);
  if (hh.method = LZOP_M_LZO1X_999) and (hh.level < 1) then exit(LZOP_E_ARG);
  if hh.filter > 16 then exit(LZOP_E_ARG);
  if ((hh.flags and LZOP_F_ADLER32_C) <> 0) and ((hh.flags and LZOP_F_ADLER32_D) = 0) then exit(LZOP_E_ARG);
  if ((hh.flags and LZOP_F_CRC32_C) <> 0) and ((hh.flags and LZOP_F_CRC32_D) = 0) then exit(LZOP_E_ARG);
  if (hh.flags and LZOP_F_UNKNOWN) <> 0 then exit(LZOP_E_ARG);
  if hh.version = 0 then hh.version := LZOP_VERSION;
  if hh.lib_version = 0 then hh.lib_version := LZOP_LIB_VERSION;
  hh.flags := hh.flags and not LongWord(LZOP_F_EXTRA_FIELD or LZOP_F_FILTER);
  if hh.filter <> 0 then hh.flags := hh.flags or LZOP_F_FILTER;
  if hh.version_needed = 0 then
  begin
    if (hh.flags and (LZOP_F_H_CRC32 or LZOP_F_H_PATH)) <> 0 then hh.version_needed := $1001
    else if hh.filter <> 0 then hh.version_needed := $0950
    else hh.version_needed := $0940;
  end;

  { header }
  p := @hb[0];
  Move(Magic, p^, 9); Inc(p, 9);
  p := Put16(p, hh.version); p := Put16(p, hh.lib_version); p := Put16(p, hh.version_needed);
  p^ := hh.method; Inc(p); p^ := hh.level; Inc(p);
  p := Put32(p, hh.flags);
  if (hh.flags and LZOP_F_FILTER) <> 0 then p := Put32(p, hh.filter);
  p := Put32(p, hh.mode);
  p := Put32(p, LongWord(hh.mtime));
  p := Put32(p, LongWord(hh.mtime shr 32));
  p^ := hh.name_len; Inc(p);
  Move(hh.name[0], p^, hh.name_len); Inc(p, hh.name_len);
  p := Put32(p, HdrCksum(hh.flags, @hb[9], SizeUInt(p - @hb[0]) - 9));
  if WriteFail(outS, @hb[0], SizeUInt(p - @hb[0])) then exit(LZOP_E_WRITE);

  bs := LZOP_BLOCK_SIZE; outcap := bs + bs div 16 + 64 + 3;
  Result := LZOP_OK;
  inb := PlzoGetMem(bs);
  if hh.filter <> 0 then flt := PlzoGetMem(bs) else flt := nil;
  outb := PlzoGetMem(outcap);
  wrk := PlzoGetMem(SizeUInt(2) shl 14);
  if (inb = nil) or (outb = nil) or (wrk = nil) or ((hh.filter <> 0) and (flt = nil)) then
  begin
    Result := LZOP_E_NOMEM; goto done;
  end;

  repeat
    q := @bh[0];
    src := inb;
    ulen := ReadFull(inS, inb, bs); clen := outcap;
    if ulen = READ_ERR then begin Result := LZOP_E_READ; goto done; end;
    if ulen = 0 then break;
    if hh.filter <> 0 then
    begin
      Move(inb^, flt^, ulen); FilterEnc(flt, ulen, hh.filter); src := flt;
    end;
    case hh.method of
      LZOP_M_LZO1X_1:
        r := Lzo1x1Compress(src, ulen, outb, clen, wrk, 14);
      LZOP_M_LZO1X_1_15:
        r := Lzo1x1Compress(src, ulen, outb, clen, wrk, 13);
    else
      r := Lzo1x999Compress(src, ulen, outb, clen, hh.level);
      if (r = PLZO_OK) and (clen < ulen) then r := Lzo1xOptimize(outb, clen, src, ulen);
    end;
    if r <> PLZO_OK then
    begin
      if r = PLZO_E_OUT_OF_MEMORY then Result := LZOP_E_NOMEM else Result := LZOP_E_ARG;
      goto done;
    end;
    if clen >= ulen then begin clen := ulen; data := src; end else data := outb;

    q := Put32(q, LongWord(ulen)); q := Put32(q, LongWord(clen));
    if (hh.flags and LZOP_F_ADLER32_D) <> 0 then q := Put32(q, PlzoAdler32(1, inb, ulen));
    if (hh.flags and LZOP_F_CRC32_D) <> 0 then q := Put32(q, PlzoCrc32(0, inb, ulen));
    if clen < ulen then
    begin
      if (hh.flags and LZOP_F_ADLER32_C) <> 0 then q := Put32(q, PlzoAdler32(1, data, clen));
      if (hh.flags and LZOP_F_CRC32_C) <> 0 then q := Put32(q, PlzoCrc32(0, data, clen));
    end;
    if WriteFail(outS, @bh[0], SizeUInt(q - @bh[0])) or WriteFail(outS, data, clen) then
    begin
      Result := LZOP_E_WRITE; goto done;
    end;
  until ulen < bs;
  if WriteFail(outS, @zero[0], 4) then Result := LZOP_E_WRITE;
done:
  PlzoFreeMem(inb); PlzoFreeMem(flt); PlzoFreeMem(outb); PlzoFreeMem(wrk);
end;

{ ------------------------------------------------------------------ }
{ reader }

type
  TRdr = record
    s: TStream;
    hbuf: PByte;
    hlen: SizeUInt;
  end;

function RGet(var r: TRdr; buf: PByte; n: SizeUInt): Integer;
var
  got: SizeUInt;
begin
  got := ReadFull(r.s, buf, n);
  if got = READ_ERR then exit(LZOP_E_READ);
  if got <> n then exit(LZOP_E_EOF);
  if r.hbuf <> nil then begin Move(buf^, r.hbuf[r.hlen], n); Inc(r.hlen, n); end;
  Result := LZOP_OK;
end;

function ReadHeader(var r: TRdr; out h: TLzopHeader): Integer;
var
  hb: array[0..64 + 256 - 1] of Byte;
  b: array[0..7] of Byte;
  tmp: array[0..4095] of Byte;
  ck, xl, x: LongWord;
  n: SizeUInt;
  rc: Integer;

  function Get(cnt: SizeUInt): Boolean;
  begin
    rc := RGet(r, @b[0], cnt);
    Result := rc = LZOP_OK;
  end;

begin
  FillChar(h, SizeOf(h), 0);
  r.hbuf := @hb[0]; r.hlen := 0;
  if not Get(4) then exit(rc);
  h.version := Word(Get16(@b[0])); h.lib_version := Word(Get16(@b[2]));
  if h.version < $0900 then exit(LZOP_E_HEADER);
  if h.version >= $0940 then
  begin
    if not Get(2) then exit(rc);
    h.version_needed := Word(Get16(@b[0]));
    if h.version_needed > LZOP_VERSION then exit(LZOP_E_VERSION);
    if h.version_needed < $0900 then exit(LZOP_E_HEADER);
  end;
  if not Get(1) then exit(rc);
  h.method := b[0];
  if h.version >= $0940 then
  begin
    if not Get(1) then exit(rc);
    h.level := b[0];
  end;
  if not Get(4) then exit(rc);
  h.flags := Get32(@b[0]);
  if (h.flags and LZOP_F_FILTER) <> 0 then
  begin
    if not Get(4) then exit(rc);
    h.filter := Get32(@b[0]);
  end;
  if not Get(4) then exit(rc);
  h.mode := Get32(@b[0]);
  if not Get(4) then exit(rc);
  h.mtime := Get32(@b[0]);
  if h.version >= $0940 then
  begin
    if not Get(4) then exit(rc);
    h.mtime := h.mtime or (QWord(Get32(@b[0])) shl 32);
  end;
  if not Get(1) then exit(rc);
  h.name_len := b[0];
  if h.name_len <> 0 then
  begin
    rc := RGet(r, @h.name[0], h.name_len);
    if rc <> LZOP_OK then exit(rc);
  end;
  h.name[h.name_len] := #0;
  ck := HdrCksum(h.flags, @hb[0], r.hlen);
  r.hbuf := nil;
  if not Get(4) then exit(rc);
  if Get32(@b[0]) <> ck then exit(LZOP_E_HEADER_CKSUM);
  if (h.method < 1) or (h.method > 3) then exit(LZOP_E_METHOD);
  if h.level > 9 then exit(LZOP_E_LEVEL);
  if (h.flags and LZOP_F_UNKNOWN) <> 0 then exit(LZOP_E_FLAGS);
  if (h.flags and LZOP_F_EXTRA_FIELD) <> 0 then
  begin
    { u32 length, data, u32 checksum over length+data }
    if not Get(4) then exit(rc);
    xl := Get32(@b[0]);
    if (h.flags and LZOP_F_H_CRC32) <> 0 then x := PlzoCrc32(0, @b[0], 4)
    else x := PlzoAdler32(1, @b[0], 4);
    h.extra_len := xl;
    while xl <> 0 do
    begin
      if xl < SizeOf(tmp) then n := xl else n := SizeOf(tmp);
      rc := RGet(r, @tmp[0], n);
      if rc <> LZOP_OK then exit(rc);
      if (h.flags and LZOP_F_H_CRC32) <> 0 then x := PlzoCrc32(x, @tmp[0], n)
      else x := PlzoAdler32(x, @tmp[0], n);
      Dec(xl, LongWord(n));
    end;
    if not Get(4) then exit(rc);
    if Get32(@b[0]) <> x then exit(LZOP_E_HEADER_CKSUM);
  end;
  if ((h.flags and LZOP_F_FILTER) <> 0) and (h.filter > 16) then exit(LZOP_E_FILTER);
  Result := LZOP_OK;
end;

function ReadBlocks(var r: TRdr; const h: TLzopHeader; ub, cb: PByte; outS: TStream;
  opts: LongWord): Integer;
var
  b: array[0..15] of Byte;
  rc: Integer;
  ulen, clen, aD, cD, aC, cC: LongWord;
  dlen: SizeUInt;
begin
  repeat
    aD := 0; cD := 0; aC := 0; cC := 0;
    rc := RGet(r, @b[0], 4); if rc <> 0 then exit(rc);
    ulen := Get32(@b[0]);
    if ulen = 0 then exit(LZOP_OK);
    if ulen > LZOP_BLOCK_SIZE then exit(LZOP_E_BLOCK_SIZE);
    rc := RGet(r, @b[0], 4); if rc <> 0 then exit(rc);
    clen := Get32(@b[0]);
    if (clen = 0) or (clen > ulen) then exit(LZOP_E_CORRUPT);
    if (h.flags and LZOP_F_ADLER32_D) <> 0 then
    begin
      rc := RGet(r, @b[0], 4); if rc <> 0 then exit(rc); aD := Get32(@b[0]);
    end;
    if (h.flags and LZOP_F_CRC32_D) <> 0 then
    begin
      rc := RGet(r, @b[0], 4); if rc <> 0 then exit(rc); cD := Get32(@b[0]);
    end;
    if clen < ulen then
    begin
      if (h.flags and LZOP_F_ADLER32_C) <> 0 then
      begin
        rc := RGet(r, @b[0], 4); if rc <> 0 then exit(rc); aC := Get32(@b[0]);
      end;
      if (h.flags and LZOP_F_CRC32_C) <> 0 then
      begin
        rc := RGet(r, @b[0], 4); if rc <> 0 then exit(rc); cC := Get32(@b[0]);
      end;
    end;
    if clen < ulen then
    begin
      dlen := ulen;
      rc := RGet(r, cb, clen); if rc <> 0 then exit(rc);
      if ((h.flags and LZOP_F_ADLER32_C) <> 0) and (PlzoAdler32(1, cb, clen) <> aC) then exit(LZOP_E_CKSUM_C);
      if ((h.flags and LZOP_F_CRC32_C) <> 0) and (PlzoCrc32(0, cb, clen) <> cC) then exit(LZOP_E_CKSUM_C);
      if (Lzo1xDecode(lvX, cb, clen, ub, dlen) <> PLZO_OK) or (dlen <> ulen) then
        exit(LZOP_E_CORRUPT);
    end
    else
    begin
      rc := RGet(r, ub, ulen); if rc <> 0 then exit(rc);
    end;
    if ((h.flags and LZOP_F_FILTER) <> 0) and (h.filter <> 0) then FilterDec(ub, ulen, h.filter);
    if (opts and LZOP_O_NO_DCHECK) = 0 then
    begin
      if ((h.flags and LZOP_F_ADLER32_D) <> 0) and (PlzoAdler32(1, ub, ulen) <> aD) then exit(LZOP_E_CKSUM_D);
      if ((h.flags and LZOP_F_CRC32_D) <> 0) and (PlzoCrc32(0, ub, ulen) <> cD) then exit(LZOP_E_CKSUM_D);
    end;
    if (outS <> nil) and WriteFail(outS, ub, ulen) then exit(LZOP_E_WRITE);
  until False;
end;

function LzopDecompress(inS, outS: TStream; opts: LongWord; first: PLzopHeader;
  out members, warnings: LongWord): Integer;
label
  done;
var
  r: TRdr;
  h: TLzopHeader;
  mb: array[0..8] of Byte;
  ub, cb: PByte;
  nmem, warn: LongWord;
  got, i: SizeUInt;
  nz: Byte;
begin
  members := 0; warnings := 0;
  if inS = nil then exit(LZOP_E_ARG);
  nmem := 0; warn := 0;
  r.s := inS; r.hbuf := nil; r.hlen := 0;
  ub := PlzoGetMem(LZOP_BLOCK_SIZE); cb := PlzoGetMem(LZOP_BLOCK_SIZE);
  if (ub = nil) or (cb = nil) then begin Result := LZOP_E_NOMEM; goto done; end;

  got := ReadFull(inS, @mb[0], 9);
  if got = READ_ERR then begin Result := LZOP_E_READ; goto done; end;
  if (got <> 9) or (CompareByte(mb[0], Magic[0], 9) <> 0) then begin Result := LZOP_E_NOT_LZOP; goto done; end;
  repeat
    Result := ReadHeader(r, h);
    if Result <> 0 then goto done;
    if (nmem = 0) and (first <> nil) then first^ := h;
    if (h.flags and LZOP_F_MULTIPART) <> 0 then warn := warn or LZOP_W_MULTIPART;
    Inc(nmem);
    Result := ReadBlocks(r, h, ub, cb, outS, opts);
    if Result <> 0 then goto done;
    if (opts and LZOP_O_SINGLE) <> 0 then break;
    { what follows: nothing, another member, zero padding or garbage }
    got := ReadFull(inS, @mb[0], 9);
    if got = READ_ERR then begin Result := LZOP_E_READ; goto done; end;
    if (got = 9) and (CompareByte(mb[0], Magic[0], 9) = 0) then
    begin
      warn := warn or LZOP_W_MULTIPART; continue;
    end;
    nz := 0;
    for i := 1 to got do nz := nz or mb[i - 1];
    while (nz = 0) and (got = 9) do
    begin
      got := ReadFull(inS, @mb[0], 9);
      if got = READ_ERR then begin Result := LZOP_E_READ; goto done; end;
      for i := 1 to got do nz := nz or mb[i - 1];
    end;
    if nz <> 0 then warn := warn or LZOP_W_TRAILING;
    break;
  until False;
  Result := LZOP_OK;
done:
  PlzoFreeMem(ub); PlzoFreeMem(cb);
  members := nmem; warnings := warn;
end;

end.
