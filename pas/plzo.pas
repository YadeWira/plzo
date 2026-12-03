{ plzo - façade over the native FreePascal port of plzo (MIT clean-room LZO).
  One entry point per job:
    PlzoDecode    - every LZO variant (1, 1A, 1B, 1C, 1F, 1X, 1Y, 1Z, 2A)
    PlzoCompress  - every compressor / level
    PlzoLzopWrite / PlzoLzopRead - lzop ".lzo" container on TStreams
  All functions are reentrant (no global mutable state). Error codes are the
  PLZO_E_* / LZOP_E_* constants re-exported below.
  SPDX-License-Identifier: MIT }
unit plzo;

{$mode objfpc}{$H+}{$pointermath on}{$R-}{$Q-}

interface

uses Classes, plzo1x, plzocheck, plzodec, plzo999, plzo1bc, plzo1, plzo1f, plzo2a,
  plzoopt, plzolzop;

const
  PLZO_OK                    = plzo1x.PLZO_OK;
  PLZO_E_ERROR               = plzo1x.PLZO_E_ERROR;
  PLZO_E_OUT_OF_MEMORY       = plzo1x.PLZO_E_OUT_OF_MEMORY;
  PLZO_E_NOT_COMPRESSIBLE    = plzo1x.PLZO_E_NOT_COMPRESSIBLE;
  PLZO_E_INPUT_OVERRUN       = plzo1x.PLZO_E_INPUT_OVERRUN;
  PLZO_E_OUTPUT_OVERRUN      = plzo1x.PLZO_E_OUTPUT_OVERRUN;
  PLZO_E_LOOKBEHIND_OVERRUN  = plzo1x.PLZO_E_LOOKBEHIND_OVERRUN;
  PLZO_E_EOF_NOT_FOUND       = plzo1x.PLZO_E_EOF_NOT_FOUND;
  PLZO_E_INPUT_NOT_CONSUMED  = plzo1x.PLZO_E_INPUT_NOT_CONSUMED;
  PLZO_E_NOT_YET_IMPLEMENTED = plzo1x.PLZO_E_NOT_YET_IMPLEMENTED;
  PLZO_E_INVALID_ARGUMENT    = plzo1x.PLZO_E_INVALID_ARGUMENT;

  LZOP_OK             = plzolzop.LZOP_OK;
  LZOP_E_NOT_LZOP     = plzolzop.LZOP_E_NOT_LZOP;
  LZOP_E_HEADER       = plzolzop.LZOP_E_HEADER;
  LZOP_E_HEADER_CKSUM = plzolzop.LZOP_E_HEADER_CKSUM;
  LZOP_E_FLAGS        = plzolzop.LZOP_E_FLAGS;
  LZOP_E_METHOD       = plzolzop.LZOP_E_METHOD;
  LZOP_E_LEVEL        = plzolzop.LZOP_E_LEVEL;
  LZOP_E_VERSION      = plzolzop.LZOP_E_VERSION;
  LZOP_E_FILTER       = plzolzop.LZOP_E_FILTER;
  LZOP_E_EOF          = plzolzop.LZOP_E_EOF;
  LZOP_E_BLOCK_SIZE   = plzolzop.LZOP_E_BLOCK_SIZE;
  LZOP_E_CORRUPT      = plzolzop.LZOP_E_CORRUPT;
  LZOP_E_CKSUM_C      = plzolzop.LZOP_E_CKSUM_C;
  LZOP_E_CKSUM_D      = plzolzop.LZOP_E_CKSUM_D;
  LZOP_E_READ         = plzolzop.LZOP_E_READ;
  LZOP_E_WRITE        = plzolzop.LZOP_E_WRITE;
  LZOP_E_NOMEM        = plzolzop.LZOP_E_NOMEM;
  LZOP_E_ARG          = plzolzop.LZOP_E_ARG;
  LZOP_W_TRAILING     = plzolzop.LZOP_W_TRAILING;
  LZOP_W_MULTIPART    = plzolzop.LZOP_W_MULTIPART;

type
  { bitstream formats (decoders) }
  TPlzoVariant = (pv1, pv1A, pv1B, pv1C, pv1F, pv1X, pv1Y, pv1Z, pv2A);

  { compressors, named like the liblzo2 functions. "level" (PlzoCompress)
    is used by pm1B / pm1C (1..9, 99; pm1B also 999) and by pm1X_999 /
    pm1Y_999 (1..9; 0 = 8 = lzo1x_999_compress). Others ignore it. }
  TPlzoMethod = (
    pm1, pm1_99, pm1A, pm1A_99,
    pm1B, pm1C, pm1C_999,
    pm1F_1, pm1F_999,
    pm1X_1, pm1X_1_11, pm1X_1_12, pm1X_1_15, pm1X_999,
    pm1Y_1, pm1Y_999,
    pm2A_999,
    pm1Z_999);

  TLzopHeader = plzolzop.TLzopHeader;
  PLzopHeader = plzolzop.PLzopHeader;

  TPlzoLzopCheck = (lcAdler32D, lcAdler32C, lcCrc32D, lcCrc32C);
  TPlzoLzopChecks = set of TPlzoLzopCheck;

  { writer options (PlzoLzopDefaults gives what `lzop -3` writes) }
  TPlzoLzopOptions = record
    Level: Integer;             { lzop level 1..9: 1 = LZO1X-1(15), 2..6 = LZO1X-1,
                                  7..9 = LZO1X-999 at that level }
    Checks: TPlzoLzopChecks;    { block checksums (a C check needs its D check) }
    HeaderCrc32: Boolean;       { header checksum crc32 instead of adler32 }
    Filter: LongWord;           { 0 = none, 1..16 = byte delta stride }
    Name: RawByteString;        { stored name (<= 255 bytes) }
    NameIsPath: Boolean;        { sets the H_PATH flag }
    Mode: LongWord;             { st_mode of the original file }
    MTime: QWord;               { seconds since the epoch }
    OSFlags: LongWord;          { high byte of flags, default LZOP_F_OS_UNIX }
    ExtraFlags: LongWord;       { other informational flags (STDIN, STDOUT, MULTIPART) }
  end;

  { reader result }
  TPlzoLzopInfo = record
    Header: TLzopHeader;        { first member's header }
    Members: LongWord;
    Warnings: LongWord;         { LZOP_W_* bits }
  end;

{ --- raw codecs --- }
{ dlen: in = capacity of dst, out = bytes written (also on error).
  dict: preset dictionary, only for pv1X / pv1Y / pv1Z (else
  PLZO_E_INVALID_ARGUMENT). }
function PlzoDecode(v: TPlzoVariant; src: PByte; slen: SizeUInt; dst: PByte;
  var dlen: SizeUInt; dict: PByte = nil; dictlen: SizeUInt = 0): Integer;
{ dst must have room for PlzoCompressBound(slen) bytes; dlen is set to the
  compressed size. }
function PlzoCompress(m: TPlzoMethod; src: PByte; slen: SizeUInt; dst: PByte;
  var dlen: SizeUInt; level: Integer = 0): Integer;
function PlzoCompressBound(slen: SizeUInt): SizeUInt;
{ the decoder variant for a compressor's output }
function PlzoMethodVariant(m: TPlzoMethod): TPlzoVariant;
function PlzoMethodName(m: TPlzoMethod; level: Integer = 0): string;
{ length-preserving post-pass of lzop on LZO1X output (in place) }
function PlzoOptimize1x(c: PByte; clen: SizeUInt; orig: PByte; olen: SizeUInt): Integer;
{ the same on LZO1Y output }
function PlzoOptimize1y(c: PByte; clen: SizeUInt; orig: PByte; olen: SizeUInt): Integer;

{ --- checksums --- }
function PlzoAdler32(adler: LongWord; buf: Pointer; len: SizeUInt): LongWord;
function PlzoCrc32(crc: LongWord; buf: Pointer; len: SizeUInt): LongWord;

{ --- lzop container --- }
function PlzoLzopDefaults(level: Integer = 3): TPlzoLzopOptions;
{ builds the header the writer would use (LZOP_OK or LZOP_E_ARG) }
function PlzoLzopMakeHeader(const opt: TPlzoLzopOptions; out h: TLzopHeader): Integer;
{ compress all of inS into one lzop member written to outS }
function PlzoLzopWrite(inS, outS: TStream; const opt: TPlzoLzopOptions): Integer;
function PlzoLzopWriteHeader(inS, outS: TStream; const h: TLzopHeader): Integer;
{ decompress inS to outS (nil: test only). singleMember: stop after the
  first member; noDataCheck: ignore uncompressed-data checksum errors. }
function PlzoLzopRead(inS, outS: TStream; out info: TPlzoLzopInfo;
  singleMember: Boolean = False; noDataCheck: Boolean = False): Integer;
function PlzoLzopStrError(rc: Integer): string;

implementation

function PlzoDecode(v: TPlzoVariant; src: PByte; slen: SizeUInt; dst: PByte;
  var dlen: SizeUInt; dict: PByte; dictlen: SizeUInt): Integer;
begin
  if (dict <> nil) and (dictlen <> 0) and not (v in [pv1X, pv1Y, pv1Z]) then
    exit(PLZO_E_INVALID_ARGUMENT);
  if dict = nil then dictlen := 0;
  case v of
    pv1:  Result := Lzo1Decode(src, slen, dst, dlen);
    pv1A: Result := Lzo1aDecode(src, slen, dst, dlen);
    pv1B: Result := Lzo1bDecode(src, slen, dst, dlen);
    pv1C: Result := Lzo1cDecode(src, slen, dst, dlen);
    pv1F: Result := Lzo1fDecode(src, slen, dst, dlen);
    pv1X: Result := Lzo1xDecode(lvX, src, slen, dst, dlen, dict, dictlen);
    pv1Y: Result := Lzo1xDecode(lvY, src, slen, dst, dlen, dict, dictlen);
    pv1Z: Result := Lzo1xDecode(lvZ, src, slen, dst, dlen, dict, dictlen);
    pv2A: Result := Lzo2aDecode(src, slen, dst, dlen);
  else
    Result := PLZO_E_INVALID_ARGUMENT;
  end;
end;

function Compress1x1(src: PByte; slen: SizeUInt; dst: PByte; var dlen: SizeUInt;
  hbits: Integer; y: Boolean): Integer;
var
  wrk: Pointer;
begin
  wrk := PlzoGetMem(SizeUInt(2) shl 14);
  if wrk = nil then exit(PLZO_E_OUT_OF_MEMORY);
  if y then Result := Lzo1y1Compress(src, slen, dst, dlen, wrk)
  else Result := Lzo1x1Compress(src, slen, dst, dlen, wrk, hbits);
  PlzoFreeMem(wrk);
end;

function PlzoCompress(m: TPlzoMethod; src: PByte; slen: SizeUInt; dst: PByte;
  var dlen: SizeUInt; level: Integer): Integer;
begin
  case m of
    pm1:       Result := Lzo1Compress(src, slen, dst, dlen);
    pm1_99:    Result := Lzo1_99Compress(src, slen, dst, dlen);
    pm1A:      Result := Lzo1aCompress(src, slen, dst, dlen);
    pm1A_99:   Result := Lzo1a_99Compress(src, slen, dst, dlen);
    pm1B:      Result := Lzo1bCompress(src, slen, dst, dlen, level);
    pm1C:      Result := Lzo1cCompress(src, slen, dst, dlen, level);
    pm1C_999:  Result := Lzo1c999Compress(src, slen, dst, dlen);
    pm1F_1:    Result := Lzo1f1Compress(src, slen, dst, dlen);
    pm1F_999:  Result := Lzo1f999Compress(src, slen, dst, dlen);
    pm1X_1:    Result := Compress1x1(src, slen, dst, dlen, 14, False);
    pm1X_1_11: Result := Compress1x1(src, slen, dst, dlen, 11, False);
    pm1X_1_12: Result := Compress1x1(src, slen, dst, dlen, 12, False);
    pm1X_1_15: Result := Compress1x1(src, slen, dst, dlen, 13, False);
    pm1X_999:  begin if level = 0 then level := 8; Result := Lzo1x999Compress(src, slen, dst, dlen, level); end;
    pm1Y_1:    Result := Compress1x1(src, slen, dst, dlen, 14, True);
    pm1Y_999:  begin if level = 0 then level := 8; Result := Lzo1y999Compress(src, slen, dst, dlen, level); end;
    pm1Z_999:  begin if level = 0 then level := 8; Result := Lzo1z999Compress(src, slen, dst, dlen, level); end;
    pm2A_999:  Result := Lzo2a999Compress(src, slen, dst, dlen);
  else
    Result := PLZO_E_INVALID_ARGUMENT;
  end;
end;

function PlzoCompressBound(slen: SizeUInt): SizeUInt;
begin
  { covers every compressor: worst case of LZO2A is slen + slen/8 + 64 }
  Result := slen + slen div 8 + 128;
end;

function PlzoMethodVariant(m: TPlzoMethod): TPlzoVariant;
begin
  case m of
    pm1, pm1_99: Result := pv1;
    pm1A, pm1A_99: Result := pv1A;
    pm1B: Result := pv1B;
    pm1C, pm1C_999: Result := pv1C;
    pm1F_1, pm1F_999: Result := pv1F;
    pm1Y_1, pm1Y_999: Result := pv1Y;
    pm1Z_999: Result := pv1Z;
    pm2A_999: Result := pv2A;
  else
    Result := pv1X;
  end;
end;

function PlzoMethodName(m: TPlzoMethod; level: Integer): string;
begin
  case m of
    pm1: Result := 'lzo1';
    pm1_99: Result := 'lzo1_99';
    pm1A: Result := 'lzo1a';
    pm1A_99: Result := 'lzo1a_99';
    pm1B: begin Str(level, Result); Result := 'lzo1b_' + Result; end;
    pm1C: begin Str(level, Result); Result := 'lzo1c_' + Result; end;
    pm1C_999: Result := 'lzo1c_999';
    pm1F_1: Result := 'lzo1f_1';
    pm1F_999: Result := 'lzo1f_999';
    pm1X_1: Result := 'lzo1x_1';
    pm1X_1_11: Result := 'lzo1x_1_11';
    pm1X_1_12: Result := 'lzo1x_1_12';
    pm1X_1_15: Result := 'lzo1x_1_15';
    pm1X_999: begin if level = 0 then level := 8; Str(level, Result); Result := 'lzo1x_999/' + Result; end;
    pm1Y_1: Result := 'lzo1y_1';
    pm1Y_999: begin if level = 0 then level := 8; Str(level, Result); Result := 'lzo1y_999/' + Result; end;
    pm1Z_999: begin if level = 0 then level := 8; Str(level, Result); Result := 'lzo1z_999/' + Result; end;
    pm2A_999: Result := 'lzo2a_999';
  else
    Result := '?';
  end;
end;

function PlzoOptimize1x(c: PByte; clen: SizeUInt; orig: PByte; olen: SizeUInt): Integer;
begin
  Result := Lzo1xOptimize(c, clen, orig, olen);
end;

function PlzoOptimize1y(c: PByte; clen: SizeUInt; orig: PByte; olen: SizeUInt): Integer;
begin
  Result := Lzo1yOptimize(c, clen, orig, olen);
end;

function PlzoAdler32(adler: LongWord; buf: Pointer; len: SizeUInt): LongWord;
begin
  Result := plzocheck.PlzoAdler32(adler, buf, len);
end;

function PlzoCrc32(crc: LongWord; buf: Pointer; len: SizeUInt): LongWord;
begin
  Result := plzocheck.PlzoCrc32(crc, buf, len);
end;

function PlzoLzopDefaults(level: Integer): TPlzoLzopOptions;
begin
  Result := Default(TPlzoLzopOptions);
  Result.Level := level;
  Result.Checks := [lcAdler32D];
  Result.OSFlags := LZOP_F_OS_UNIX;
end;

function PlzoLzopMakeHeader(const opt: TPlzoLzopOptions; out h: TLzopHeader): Integer;
begin
  h := Default(TLzopHeader);
  Result := LzopHeaderInit(h, opt.Level);
  if Result <> LZOP_OK then exit;
  h.flags := (opt.OSFlags and LZOP_F_OS_MASK) or
    (opt.ExtraFlags and (LZOP_F_STDIN or LZOP_F_STDOUT or LZOP_F_MULTIPART or LZOP_F_CHARSET));
  if lcAdler32D in opt.Checks then h.flags := h.flags or LZOP_F_ADLER32_D;
  if lcAdler32C in opt.Checks then h.flags := h.flags or LZOP_F_ADLER32_C;
  if lcCrc32D in opt.Checks then h.flags := h.flags or LZOP_F_CRC32_D;
  if lcCrc32C in opt.Checks then h.flags := h.flags or LZOP_F_CRC32_C;
  if opt.HeaderCrc32 then h.flags := h.flags or LZOP_F_H_CRC32;
  if opt.NameIsPath then h.flags := h.flags or LZOP_F_H_PATH;
  if opt.Filter > 16 then exit(LZOP_E_ARG);
  if ((h.flags and LZOP_F_ADLER32_C) <> 0) and ((h.flags and LZOP_F_ADLER32_D) = 0) then exit(LZOP_E_ARG);
  if ((h.flags and LZOP_F_CRC32_C) <> 0) and ((h.flags and LZOP_F_CRC32_D) = 0) then exit(LZOP_E_ARG);
  h.filter := opt.Filter;
  h.mode := opt.Mode;
  h.mtime := opt.MTime;
  LzopHeaderSetName(h, opt.Name);
end;

function PlzoLzopWrite(inS, outS: TStream; const opt: TPlzoLzopOptions): Integer;
var
  h: TLzopHeader;
begin
  Result := PlzoLzopMakeHeader(opt, h);
  if Result = LZOP_OK then Result := LzopCompress(h, inS, outS);
end;

function PlzoLzopWriteHeader(inS, outS: TStream; const h: TLzopHeader): Integer;
begin
  Result := LzopCompress(h, inS, outS);
end;

function PlzoLzopRead(inS, outS: TStream; out info: TPlzoLzopInfo;
  singleMember, noDataCheck: Boolean): Integer;
var
  opts: LongWord;
begin
  info := Default(TPlzoLzopInfo);
  opts := 0;
  if singleMember then opts := opts or LZOP_O_SINGLE;
  if noDataCheck then opts := opts or LZOP_O_NO_DCHECK;
  Result := LzopDecompress(inS, outS, opts, @info.Header, info.Members, info.Warnings);
end;

function PlzoLzopStrError(rc: Integer): string;
begin
  Result := LzopStrError(rc);
end;

end.
