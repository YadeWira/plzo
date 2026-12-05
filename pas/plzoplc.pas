{ .plc: a .plpc compressed (doc/FORMAT-PLC.md). rr's file: an lzop file's
  LZO blocks undone (the .plpc of pc), and the .plpc then compressed by lz6.

    a header   magic 89 'P' 'L' 'C' 0D 0A 1A 0A, version 0, method 1 (lz6),
               the level it was written at (information only), 0
    the body   one lz6 frame (sequence codec) whose content is the .plpc

  Nothing else: the frame's checksum covers the .plpc, the .plpc's trailer
  the original (its size and BLAKE3-128).

    PlcEncode  rr: lzop file in, .plc out (PlpcEncode into a TLz6Writer)
    PlcDecode  x, t: the original rebuilt, through the frame and the .plpc
    PlcScan    list, info: the .plpc's records, nothing recompressed (the
               frame is still decompressed: cheap next to the LZO)
  SPDX-License-Identifier: MIT }
unit plzoplc;

{$I plzocli.inc}
{$ifopt R-}{$fatal plzoplc: range checks ($R+) are mandatory}{$endif}
{$ifopt Q-}{$fatal plzoplc: overflow checks ($Q+) are mandatory}{$endif}

interface

uses SysUtils, Classes, plzoplpc, plzolz6;

const
  PLC_MAGIC: array[0..7] of Byte = ($89, Ord('P'), Ord('L'), Ord('C'), $0d, $0a, $1a, $0a);
  PLC_VERSION = 0;
  PLC_METHOD_LZ6 = 1;
  PLC_HEAD = 12;
  PLC_LEVEL_DEFAULT = 9;

type
  TPlcInfo = record
    version, method: Integer;  { its header's (-1: not read) }
    level: Integer;        { what its header says it was written at }
    frameSize: QWord;      { the lz6 frame's bytes }
    plpcSize: QWord;        { the .plpc inside it }
  end;

function IsPlc(s: TStream): Boolean;

{ rr: inS an lzop file from its start; level 1 .. 13. The codes are pc's
  (PLPC_*); err says why for any but PLPC_OK. }
function PlcEncode(inS, outS: TStream; level: Integer; out st: TPlpcStats; out err: string): Integer;

{ x, t: inS a .plc from its start; outS gets the original }
function PlcDecode(inS, outS: TStream; out st: TPlpcStats; out info: TPlcInfo; out err: string): Integer;

{ list, info }
function PlcScan(inS: TStream; out st: TPlpcStats; out info: TPlcInfo; out err: string): Integer;

implementation

function IsPlc(s: TStream): Boolean;
var m: array[0..7] of Byte; p: Int64;
begin
  p := s.Position;
  Result := (s.Read(m, 8) = 8) and CompareMem(@m[0], @PLC_MAGIC[0], 8);
  s.Position := p;
end;

function PlcEncode(inS, outS: TStream; level: Integer; out st: TPlpcStats; out err: string): Integer;
var h: array[0..PLC_HEAD - 1] of Byte; w: TLz6Writer;
begin
  err := '';
  st := Default(TPlpcStats);
  Move(PLC_MAGIC[0], h[0], 8);
  h[8] := PLC_VERSION; h[9] := PLC_METHOD_LZ6; h[10] := Byte(level); h[11] := 0;
  try
    outS.WriteBuffer(h, PLC_HEAD);
  except
    on e: Exception do begin err := 'could not write it: ' + e.Message; Exit(PLPC_E_WRITE); end;
  end;
  try
    w := TLz6Writer.Create(outS, level);
  except
    on e: EOutOfMemory do begin err := 'out of memory'; Exit(PLPC_E_NOMEM); end;
    on e: Exception do begin err := e.Message; Exit(PLPC_E_WRITE); end;
  end;
  try
    Result := PlpcEncode(inS, w, st);
    if (Result = PLPC_OK) and not w.Finish then Result := PLPC_E_WRITE;
    if w.oom then begin err := 'out of memory'; Result := PLPC_E_NOMEM; end
    else if w.failure <> '' then begin
      err := w.failure;
      if Result = PLPC_OK then Result := PLPC_E_WRITE;
    end;
  finally
    w.Free;
  end;
end;

function ReadHeader(inS: TStream; out info: TPlcInfo; out err: string): Boolean;
var h: array[0..PLC_HEAD - 1] of Byte; n: Longint;
begin
  info := Default(TPlcInfo);
  info.version := -1; info.method := -1;
  Result := False;
  n := inS.Read(h, PLC_HEAD);
  if (n < 8) or not CompareMem(@h[0], @PLC_MAGIC[0], 8) then begin err := 'not a .plc file'; Exit; end;
  if n < PLC_HEAD then begin err := 'cut short in its header'; Exit; end;
  info.version := h[8]; info.method := h[9];
  if h[8] <> PLC_VERSION then begin
    err := 'a .plc of version ' + IntToStr(h[8]) + ', which this plzo does not read'; Exit;
  end;
  if h[9] <> PLC_METHOD_LZ6 then begin
    err := 'a .plc of method ' + IntToStr(h[9]) + ', which this plzo does not read'; Exit;
  end;
  if (h[10] < LZ6_LEVEL_MIN) or (h[10] > LZ6_LEVEL_MAX) or (h[11] <> 0) then begin err := 'damaged header'; Exit; end;
  if not Lz6Built then begin err := 'lz6 is not in this build: it cannot read a .plc'; Exit; end;
  info.level := h[10];
  Result := True;
end;

function Through(inS, outS: TStream; rebuild: Boolean; out st: TPlpcStats; out info: TPlcInfo;
  out err: string): Integer;
var r: TLz6Reader; at: Int64; p0: Int64;
begin
  st := Default(TPlpcStats); err := '';
  p0 := 0;
  try p0 := inS.Position; except end;
  if not ReadHeader(inS, info, err) then Exit(PLPC_E_CORRUPT);
  try
    r := TLz6Reader.Create(inS);
  except
    on e: EOutOfMemory do begin err := 'out of memory'; Exit(PLPC_E_NOMEM); end;
    on e: ELz6 do begin err := e.Message; Exit(PLPC_E_CORRUPT); end;
  end;
  try
    if rebuild then Result := PlpcDecode(r, outS, st, err)
    else Result := PlpcScan(r, st, err, at);
    { damage in the frame is what to say, not what the .plpc made of it }
    if r.failure <> '' then begin
      err := r.failure;
      if r.oom then Result := PLPC_E_NOMEM
      else if Result <> PLPC_E_WRITE then Result := PLPC_E_CORRUPT;
    end else if (Result = PLPC_OK) and not r.Complete then begin
      err := r.failure;
      if r.oom then Result := PLPC_E_NOMEM else Result := PLPC_E_CORRUPT;
    end else if (Result <> PLPC_OK) and r.Ended and (r.count = 0) then
      { lz6 read a frame with nothing in it (a skippable or an empty one) }
      err := 'the lz6 frame holds nothing: no .plpc in it';
    info.plpcSize := r.count;
    try info.frameSize := QWord(inS.Position - p0 - PLC_HEAD); except end;
  finally
    r.Free;
  end;
end;

function PlcDecode(inS, outS: TStream; out st: TPlpcStats; out info: TPlcInfo; out err: string): Integer;
begin
  Result := Through(inS, outS, True, st, info, err);
end;

function PlcScan(inS: TStream; out st: TPlpcStats; out info: TPlcInfo; out err: string): Integer;
begin
  Result := Through(inS, nil, False, st, info, err);
end;

end.
