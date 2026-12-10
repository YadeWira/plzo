{ .plr: an lzop file compressed as it is by lzocm (doc/FORMAT-PLR.md).
  r's file:

    a header   magic 89 'P' 'L' 'R' 0D 0A 1A 0A, version 0, method 1
               (lzocm), the level (1 .. 5), 0; the original's size (u64
               LE), the coded stream's length (u64 LE), the original's
               BLAKE3-128
    the body   lzocm's coded stream, that many bytes, and nothing after it

  The size and the hash are in the header because lzocm's decoders read
  zeros past the end of their input: a stream cut short can still decode
  to something of the right size, and only the hash tells.

    PlrMakeHeader  r: the header's bytes
    PlrReadHeader  x, t, list, info: the header, checked against the
                   file's size (cut short, bytes after it)
    PlrDecode      x, t, info: the original rebuilt in memory, its size
                   and BLAKE3 checked, then written
  SPDX-License-Identifier: MIT }
unit plzoplr;

{$I plzocli.inc}
{$ifopt R-}{$fatal plzoplr: range checks ($R+) are mandatory}{$endif}
{$ifopt Q-}{$fatal plzoplr: overflow checks ($Q+) are mandatory}{$endif}

interface

uses SysUtils, Classes, plzoblake3, plzoplpc, plzocm;

const
  PLR_MAGIC: array[0..7] of Byte = ($89, Ord('P'), Ord('L'), Ord('R'), $0d, $0a, $1a, $0a);
  PLR_VERSION = 0;
  PLR_METHOD_CM = 1;
  PLR_HEAD = 8 + 4 + 8 + 8 + 16;
  { r: the input is larger than lzocm takes (codes after PLPC_*) }
  PLR_E_LIMIT = -6;

type
  TPlrHeader = array[0..PLR_HEAD - 1] of Byte;
  TPlrInfo = record
    version, method: Integer;  { its header's (-1: not read) }
    level: Integer;            { 1 .. 5 (0: not read) }
    origSize: QWord;           { the original (the .lzo) }
    streamSize: QWord;         { the coded stream }
    hash: THash16;             { the original's BLAKE3-128 }
  end;

function IsPlr(s: TStream): Boolean;

procedure PlrMakeHeader(out h: TPlrHeader; level: Integer; origSize, streamSize: QWord; const hash: THash16);

{ s a .plr from its start, size its size; leaves s after the header. err:
  why it does not hold (not a .plr, damaged, cut short, bytes after it) }
function PlrReadHeader(s: TStream; size: Int64; out info: TPlrInfo; out err: string): Boolean;

{ x, t, info: s a .plr from its start; the original to outS (nil: t), if
  it is at most cap bytes. rc PLPC_OK or a PLPC_E_* (PLPC_E_NOMEM: out of
  memory, not damage), err the words for it }
function PlrDecode(s, outS: TStream; cap: QWord; out written: QWord; out info: TPlrInfo; out err: string): Integer;

{ reads n bytes to p, in pieces (TStream's counts are 32-bit); False if
  the stream ends first }
function ReadAll(s: TStream; p: PByte; n: QWord): Boolean;
{ writes n bytes from p, in pieces; raises what the stream raises }
procedure WriteAll(s: TStream; p: PByte; n: QWord);

implementation

const
  PIECE = 1 shl 24;

function IsPlr(s: TStream): Boolean;
var m: array[0..7] of Byte; p: Int64;
begin
  p := s.Position;
  Result := (s.Read(m, 8) = 8) and CompareMem(@m[0], @PLR_MAGIC[0], 8);
  s.Position := p;
end;

procedure PutLE(var h: TPlrHeader; at: Integer; v: QWord);
var i: Integer;
begin
  for i := 0 to 7 do h[at + i] := Byte(v shr (8 * i));
end;

function GetLE(const h: TPlrHeader; at: Integer): QWord;
var i: Integer;
begin
  Result := 0;
  for i := 7 downto 0 do Result := (Result shl 8) or h[at + i];
end;

procedure PlrMakeHeader(out h: TPlrHeader; level: Integer; origSize, streamSize: QWord; const hash: THash16);
begin
  h := Default(TPlrHeader);
  Move(PLR_MAGIC[0], h[0], 8);
  h[8] := PLR_VERSION; h[9] := PLR_METHOD_CM; h[10] := Byte(level); h[11] := 0;
  PutLE(h, 12, origSize);
  PutLE(h, 20, streamSize);
  Move(hash[0], h[28], 16);
end;

function ReadAll(s: TStream; p: PByte; n: QWord): Boolean;
var k, got: Longint;
begin
  while n > 0 do begin
    if n > PIECE then k := PIECE else k := Longint(n);
    got := s.Read(p^, k);
    if got <= 0 then Exit(False);
    Inc(p, got); Dec(n, got);
  end;
  Result := True;
end;

procedure WriteAll(s: TStream; p: PByte; n: QWord);
var k: Longint;
begin
  while n > 0 do begin
    if n > PIECE then k := PIECE else k := Longint(n);
    s.WriteBuffer(p^, k);
    Inc(p, k); Dec(n, k);
  end;
end;

function PlrReadHeader(s: TStream; size: Int64; out info: TPlrInfo; out err: string): Boolean;
var h: TPlrHeader; n: Longint; body: QWord;
begin
  info := Default(TPlrInfo);
  info.version := -1; info.method := -1;
  err := '';
  Result := False;
  n := s.Read(h, PLR_HEAD);
  if (n < 8) or not CompareMem(@h[0], @PLR_MAGIC[0], 8) then begin err := 'not a .plr file'; Exit; end;
  if n < 12 then begin err := 'cut short in its header'; Exit; end;
  info.version := h[8]; info.method := h[9];
  if h[8] <> PLR_VERSION then begin
    err := 'a .plr of version ' + IntToStr(h[8]) + ', which this plzo does not read (another plzo made it: read it with that one)'; Exit;
  end;
  if h[9] <> PLR_METHOD_CM then begin
    err := 'a .plr of method ' + IntToStr(h[9]) + ', which this plzo does not read'; Exit;
  end;
  if (h[10] < CM_LEVEL_MIN) or (h[10] > CM_LEVEL_MAX) or (h[11] <> 0) then begin err := 'damaged header'; Exit; end;
  info.level := h[10];
  if n < PLR_HEAD then begin err := 'cut short in its header'; Exit; end;
  info.origSize := GetLE(h, 12);
  info.streamSize := GetLE(h, 20);
  Move(h[28], info.hash[0], 16);
  { r never writes an original lzocm does not take }
  if info.origSize > CM_MAX_INPUT then begin err := 'damaged header (the original''s size)'; Exit; end;
  body := QWord(size - PLR_HEAD);
  if info.streamSize > body then begin
    err := 'cut short: its stream has ' + IntToStr(body) + ' of ' + IntToStr(info.streamSize) + ' B'; Exit;
  end;
  if info.streamSize < body then begin
    err := 'damaged: bytes after its end (' + IntToStr(body - info.streamSize) + ')'; Exit;
  end;
  Result := True;
end;

function PlrDecode(s, outS: TStream; cap: QWord; out written: QWord; out info: TPlrInfo; out err: string): Integer;
var stream, orig: Pointer; on: SizeUInt; rc: Integer; h: TBlake3; got: THash16; size: Int64;
begin
  written := 0; err := '';
  size := s.Size;
  s.Position := 0;
  if not PlrReadHeader(s, size, info, err) then Exit(PLPC_E_CORRUPT);
  if not CmBuilt then begin err := 'lzocm is not in this build (built with NOCM=1): it cannot read a .plr'; Exit(PLPC_E_CORRUPT); end;
  if info.origSize > cap then begin
    err := 'the original (' + IntToStr(info.origSize) + ' B) is larger than --max-output'; Exit(PLPC_E_CORRUPT);
  end;
  if info.streamSize > QWord(High(SizeInt)) then begin err := 'out of memory'; Exit(PLPC_E_NOMEM); end;
  stream := nil; orig := nil;
  try
    try
      GetMem(stream, SizeInt(info.streamSize) + 1);
    except
      on EOutOfMemory do begin err := 'out of memory'; Exit(PLPC_E_NOMEM); end;
    end;
    try
      if not ReadAll(s, stream, info.streamSize) then begin err := 'cut short'; Exit(PLPC_E_CORRUPT); end;
    except
      on e: Exception do begin err := 'could not read it: ' + e.Message; Exit(PLPC_E_READ); end;
    end;
    rc := CmDecompress(stream, SizeUInt(info.streamSize), info.level, info.origSize, orig, on);
    FreeMem(stream); stream := nil;
    case rc of
      0: ;
      PLZO_CM_E_NOMEM: begin err := 'out of memory'; Exit(PLPC_E_NOMEM); end;
      PLZO_CM_E_LIMIT: begin err := 'out of memory (the original does not fit in this system''s addresses)'; Exit(PLPC_E_NOMEM); end;
    else
      err := 'damaged: lzocm could not decode its stream'; Exit(PLPC_E_CORRUPT);
    end;
    if QWord(on) <> info.origSize then begin err := 'damaged: it decodes to the wrong size'; Exit(PLPC_E_CORRUPT); end;
    h.Init;
    h.Update(orig^, SizeInt(on));
    got := h.Final;
    if not CompareMem(@got[0], @info.hash[0], 16) then begin
      err := 'what it rebuilds does not match its BLAKE3'; Exit(PLPC_E_CORRUPT);
    end;
    if outS <> nil then
      try
        WriteAll(outS, orig, on);
      except
        on e: Exception do begin err := 'could not write it: ' + e.Message; Exit(PLPC_E_WRITE); end;
      end;
    written := on;
    Result := PLPC_OK;
  finally
    if stream <> nil then FreeMem(stream);
    if orig <> nil then CmFree(orig);
  end;
end;

end.
