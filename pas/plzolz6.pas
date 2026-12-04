{ lz6 frames, for pc (doc/FORMAT-PLC.md): the binding of the vendored lz6
  library (vendor/lz6, C, MIT, built by make cli into build/lz6/) and two
  streams over it.

    TLz6Writer  the bytes written to it go out as one lz6 frame (the
                sequence codec, blocks of 64 MiB, independent, the content's
                checksum on); Finish ends the frame
    TLz6Reader  reads one lz6 frame from a stream and gives its content;
                damage, or bytes after the frame, end it with failure set

  Built only when PLZO_LZ6 is defined (make cli does, unless NOLZ6=1);
  without it Lz6Built is False and both streams refuse to start.
  SPDX-License-Identifier: MIT }
unit plzolz6;

{$I plzocli.inc}
{$ifopt R-}{$fatal plzolz6: range checks ($R+) are mandatory}{$endif}
{$ifopt Q-}{$fatal plzolz6: overflow checks ($Q+) are mandatory}{$endif}

interface

uses SysUtils, Classes;

const
  Lz6Built = {$ifdef PLZO_LZ6}True{$else}False{$endif};
  LZ6_VENDORED = '2.1.0';
  LZ6_LEVEL_MIN = 1;
  LZ6_LEVEL_MAX = 13;
  { the frame's blocks: lz6's block size 6, 64 MiB. Larger ones gain
    nothing (the sequence codec's matches reach 32 MiB back), smaller
    ones lose what repeats across their boundaries }
  LZ6_BLOCK = 64 shl 20;

type
  ELz6 = class(Exception);

  TLz6Writer = class(TStream)
  private
    fDest: TStream;
    fCtx: Pointer;
    fOut: array of Byte;
    fDone: Boolean;
    procedure Emit(n: SizeUInt);
  public
    count: QWord;              { bytes taken in }
    failure: string;           { why it stopped ('' while it goes) }
    constructor Create(dest: TStream; level: Integer);
    destructor Destroy; override;
    function Write(const Buffer; Count_: Longint): Longint; override;
    function Read(var Buffer; Count_: Longint): Longint; override;
    { ends the frame; False (failure set) if it could not }
    function Finish: Boolean;
  end;

  TLz6Reader = class(TStream)
  private
    fSrc: TStream;
    fCtx: Pointer;
    fIn: array of Byte;
    fInPos, fInLen: SizeInt;
    fOut: array of Byte;
    fOutPos, fOutLen: SizeInt;
    fEnded, fSrcEof: Boolean;
    function Refill: Boolean;
  public
    count: QWord;              { bytes given out }
    failure: string;           { damage found ('' if none) }
    constructor Create(src: TStream);
    destructor Destroy; override;
    function Read(var Buffer; Count_: Longint): Longint; override;
    function Write(const Buffer; Count_: Longint): Longint; override;
    { the frame ended where it should, and nothing came after it }
    function Complete: Boolean;
  end;

implementation

{$ifdef PLZO_LZ6}
{$L lz6frame.o}
{$L lz6.o}
{$L lz6hc.o}
{$L xxhash.o}
{$L lz6seq.o}
{$L lz6fse.o}
{$L lz6huf.o}
{$ifndef MSWINDOWS}
{$linklib c}
{$ifndef DARWIN}{$linklib m}{$endif}
{ __builtin_cpu_supports (lz6huf.c's BMI2 path, x86-64 only) is libgcc's }
{$if defined(LINUX) and defined(CPUX86_64)}{$linklib gcc}{$endif}
{$endif}
{$endif}

{$if defined(PLZO_LZ6) and defined(MSWINDOWS)}
{ Windows: FPC links no C library, so the few C functions lz6 calls are
  here (make cli-win64 builds lz6 with -DLZ6SEQ_NO_DYNAMIC_BMI2, which
  leaves only these and the stack probe). Its fprintf calls are in
  paths for debugging and abort: they print nothing here. }

function c_malloc(n: PtrUInt): Pointer; cdecl; public name 'malloc';
begin
  if n = 0 then n := 1;
  Result := GetMem(n);
end;

function c_calloc(n, size: PtrUInt): Pointer; cdecl; public name 'calloc';
begin
  if (size <> 0) and (n > High(PtrUInt) div size) then Exit(nil);
  n := n * size;
  if n = 0 then n := 1;
  Result := AllocMem(n);
end;

function c_realloc(p: Pointer; n: PtrUInt): Pointer; cdecl; public name 'realloc';
begin
  if n = 0 then n := 1;
  Result := ReAllocMem(p, n);
end;

procedure c_free(p: Pointer); cdecl; public name 'free';
begin
  FreeMem(p);
end;

function c_memcpy(d, s: Pointer; n: PtrUInt): Pointer; cdecl; public name 'memcpy';
begin
  Move(s^, d^, n);
  Result := d;
end;

function c_memmove(d, s: Pointer; n: PtrUInt): Pointer; cdecl; public name 'memmove';
begin
  Move(s^, d^, n);
  Result := d;
end;

function c_memset(d: Pointer; c: LongInt; n: PtrUInt): Pointer; cdecl; public name 'memset';
begin
  FillChar(d^, n, Byte(c));
  Result := d;
end;

type
  TCCompare = function(a, b: Pointer): LongInt; cdecl;

{ Shell sort: lz6 sorts at most a few hundred Huffman leaves }
procedure c_qsort(base: Pointer; n, size: PtrUInt; cmp: TCCompare); cdecl; public name 'qsort';
var gap, i, j: PtrUInt; t: array of Byte; b: PByte;
begin
  if (n < 2) or (size = 0) then Exit;
  SetLength(t, size);
  b := base;
  gap := n div 2;
  while gap > 0 do begin
    for i := gap to n - 1 do begin
      Move(b[i * size], t[0], size);
      j := i;
      while (j >= gap) and (cmp(@b[(j - gap) * size], @t[0]) > 0) do begin
        Move(b[(j - gap) * size], b[j * size], size);
        Dec(j, gap);
      end;
      Move(t[0], b[j * size], size);
    end;
    gap := gap div 2;
  end;
end;

function c_log2(x: Double): Double; cdecl; public name 'log2';
begin
  Result := Ln(x) / Ln(2.0);
end;

procedure c_abort; cdecl; public name 'abort';
begin
  Halt(3);
end;

function c_getenv(name: PAnsiChar): PAnsiChar; cdecl; public name 'getenv';
begin
  Result := nil;
end;

function c_atoi(s: PAnsiChar): LongInt; cdecl; public name 'atoi';
begin
  Result := 0;
end;

function c_vfprintf(f, fmt, args: Pointer): LongInt; cdecl; public name '__mingw_vfprintf';
begin
  Result := 0;
end;

{ the stack probe gcc calls before a frame of more than a page: Windows
  grows a thread's stack one guard page at a time, so each page below has
  to be touched in order. rax: the frame's size; every register kept }
{$asmmode intel}
procedure c_chkstk_ms; assembler; nostackframe; public name '___chkstk_ms';
asm
  push rcx
  push rax
  lea rcx, [rsp + 24]
  cmp rax, 4096
  jb @last
@page:
  sub rcx, 4096
  or qword ptr [rcx], 0
  sub rax, 4096
  cmp rax, 4096
  ja @page
@last:
  sub rcx, rax
  or qword ptr [rcx], 0
  pop rax
  pop rcx
end;

function c_acrt_iob(i: LongWord): Pointer; cdecl;
begin
  Result := nil;
end;

var
  ImpAcrtIob: Pointer; public name '__imp___acrt_iob_func';
{$endif}

type
  csize = PtrUInt;
  TLz6FrameInfo = record
    blockSizeID, blockMode, contentChecksumFlag, frameType: LongInt;
    contentSize: QWord;
    blockCodec: LongInt;
    reserved: array[0..1] of LongWord;
  end;
  TLz6Prefs = record
    frameInfo: TLz6FrameInfo;
    compressionLevel: LongInt;
    autoFlush: LongWord;
    reserved: array[0..3] of LongWord;
  end;

const
  LZ6F_VERSION = 101;
  LZ6F_MAX64MB = 6;
  LZ6F_BLOCK_INDEPENDENT = 1;
  LZ6F_CHECKSUM = 1;
  LZ6F_CODEC_SEQ = 1;
  IN_CHUNK = 1 shl 20;
  OUT_CHUNK = 4 shl 20;

{$ifdef PLZO_LZ6}
function LZ6F_isError(code: csize): LongWord; cdecl; external;
function LZ6F_getErrorName(code: csize): PAnsiChar; cdecl; external;
function LZ6F_createCompressionContext(out ctx: Pointer; version: LongWord): csize; cdecl; external;
function LZ6F_freeCompressionContext(ctx: Pointer): csize; cdecl; external;
function LZ6F_compressBegin(ctx: Pointer; dst: Pointer; dstMax: csize; prefs: Pointer): csize; cdecl; external;
function LZ6F_compressBound(srcSize: csize; prefs: Pointer): csize; cdecl; external;
function LZ6F_compressUpdate(ctx: Pointer; dst: Pointer; dstMax: csize; src: Pointer; srcSize: csize; opt: Pointer): csize; cdecl; external;
function LZ6F_compressEnd(ctx: Pointer; dst: Pointer; dstMax: csize; opt: Pointer): csize; cdecl; external;
function LZ6F_createDecompressionContext(out ctx: Pointer; version: LongWord): csize; cdecl; external;
function LZ6F_freeDecompressionContext(ctx: Pointer): csize; cdecl; external;
function LZ6F_decompress(ctx: Pointer; dst: Pointer; var dstSize: csize; src: Pointer; var srcSize: csize; opt: Pointer): csize; cdecl; external;
{$endif}

function Lz6Error(code: csize; out msg: string): Boolean;
begin
  {$ifdef PLZO_LZ6}
  Result := LZ6F_isError(code) <> 0;
  if Result then msg := 'lz6: ' + string(LZ6F_getErrorName(code)) else msg := '';
  {$else}
  Result := True; msg := 'lz6 is not in this build';
  {$endif}
end;

{ ---------- writer ---------- }

constructor TLz6Writer.Create(dest: TStream; level: Integer);
{$ifdef PLZO_LZ6}var r: csize; p: TLz6Prefs; msg: string;{$endif}
begin
  inherited Create;
  fDest := dest;
  {$ifdef PLZO_LZ6}
  if (level < LZ6_LEVEL_MIN) or (level > LZ6_LEVEL_MAX) then raise ELz6.Create('lz6: no level ' + IntToStr(level));
  if Lz6Error(LZ6F_createCompressionContext(fCtx, LZ6F_VERSION), msg) then raise ELz6.Create(msg);
  p := Default(TLz6Prefs);
  p.frameInfo.blockSizeID := LZ6F_MAX64MB;
  p.frameInfo.blockMode := LZ6F_BLOCK_INDEPENDENT;
  p.frameInfo.contentChecksumFlag := LZ6F_CHECKSUM;
  p.frameInfo.blockCodec := LZ6F_CODEC_SEQ;
  p.compressionLevel := level;
  { lz6 gathers the block itself: what goes out of one update is at most
    that block, coded }
  SetLength(fOut, LZ6F_compressBound(IN_CHUNK, @p));
  r := LZ6F_compressBegin(fCtx, @fOut[0], Length(fOut), @p);
  if Lz6Error(r, msg) then raise ELz6.Create(msg);
  Emit(r);
  {$else}
  raise ELz6.Create('lz6 is not in this build (built with NOLZ6=1, or without a C compiler)');
  {$endif}
end;

destructor TLz6Writer.Destroy;
begin
  {$ifdef PLZO_LZ6}
  if fCtx <> nil then LZ6F_freeCompressionContext(fCtx);
  {$endif}
  inherited Destroy;
end;

procedure TLz6Writer.Emit(n: SizeUInt);
begin
  if (n = 0) or (failure <> '') then Exit;
  try
    fDest.WriteBuffer(fOut[0], n);
  except
    on e: Exception do failure := 'could not write it: ' + e.Message;
  end;
end;

function TLz6Writer.Write(const Buffer; Count_: Longint): Longint;
{$ifdef PLZO_LZ6}var p: PByte; k: SizeInt; r: csize; msg: string;{$endif}
begin
  Result := Count_;
  if (failure <> '') or fDone then Exit(0);
  {$ifdef PLZO_LZ6}
  p := @Buffer;
  while Count_ > 0 do begin
    k := Count_;
    if k > IN_CHUNK then k := IN_CHUNK;
    r := LZ6F_compressUpdate(fCtx, @fOut[0], Length(fOut), p, k, nil);
    if Lz6Error(r, msg) then begin failure := msg; Exit(0); end;
    Emit(r);
    if failure <> '' then Exit(0);
    Inc(p, k); Dec(Count_, k); Inc(count, k);
  end;
  {$endif}
end;

function TLz6Writer.Read(var Buffer; Count_: Longint): Longint;
begin
  Result := 0;
end;

function TLz6Writer.Finish: Boolean;
{$ifdef PLZO_LZ6}var r: csize; msg: string;{$endif}
begin
  if not fDone then begin
    fDone := True;
    {$ifdef PLZO_LZ6}
    if failure = '' then begin
      r := LZ6F_compressEnd(fCtx, @fOut[0], Length(fOut), nil);
      if Lz6Error(r, msg) then failure := msg else Emit(r);
    end;
    {$endif}
    SetLength(fOut, 0);
  end;
  Result := failure = '';
end;

{ ---------- reader ---------- }

constructor TLz6Reader.Create(src: TStream);
{$ifdef PLZO_LZ6}var msg: string;{$endif}
begin
  inherited Create;
  fSrc := src;
  {$ifdef PLZO_LZ6}
  if Lz6Error(LZ6F_createDecompressionContext(fCtx, LZ6F_VERSION), msg) then raise ELz6.Create(msg);
  SetLength(fIn, IN_CHUNK);
  SetLength(fOut, OUT_CHUNK);
  {$else}
  raise ELz6.Create('lz6 is not in this build (built with NOLZ6=1, or without a C compiler)');
  {$endif}
end;

destructor TLz6Reader.Destroy;
begin
  {$ifdef PLZO_LZ6}
  if fCtx <> nil then LZ6F_freeDecompressionContext(fCtx);
  {$endif}
  inherited Destroy;
end;

{ more content into fOut; False at the frame's end or on damage }
function TLz6Reader.Refill: Boolean;
{$ifdef PLZO_LZ6}var r, dn, sn: csize; msg: string; got: Longint;{$endif}
begin
  Result := False;
  {$ifdef PLZO_LZ6}
  while not fEnded and (failure = '') do begin
    if (fInPos = fInLen) and not fSrcEof then begin
      try
        got := fSrc.Read(fIn[0], Length(fIn));
      except
        on e: Exception do begin failure := 'could not read it: ' + e.Message; Exit; end;
      end;
      fInPos := 0; fInLen := got;
      if got <= 0 then begin fInLen := 0; fSrcEof := True; end;
    end;
    sn := fInLen - fInPos;
    dn := Length(fOut);
    r := LZ6F_decompress(fCtx, @fOut[0], dn, @fIn[fInPos], sn, nil);
    if Lz6Error(r, msg) then begin failure := 'the lz6 frame is damaged (' + msg + ')'; Exit; end;
    Inc(fInPos, sn);
    if r = 0 then fEnded := True;
    if dn > 0 then begin
      fOutPos := 0; fOutLen := dn;
      Exit(True);
    end;
    if fEnded then Exit;
    { no progress: lz6 wants more input, and there is none }
    if (sn = 0) and fSrcEof then begin failure := 'the lz6 frame is cut short'; Exit; end;
  end;
  {$endif}
end;

function TLz6Reader.Read(var Buffer; Count_: Longint): Longint;
var p: PByte; k: SizeInt;
begin
  Result := 0;
  p := @Buffer;
  while Count_ > 0 do begin
    if fOutPos = fOutLen then
      if not Refill then Exit;
    k := fOutLen - fOutPos;
    if k > Count_ then k := Count_;
    Move(fOut[fOutPos], p^, k);
    Inc(fOutPos, k); Inc(p, k); Dec(Count_, k); Inc(Result, k); Inc(count, k);
  end;
end;

function TLz6Reader.Write(const Buffer; Count_: Longint): Longint;
begin
  Result := 0;
end;

function TLz6Reader.Complete: Boolean;
var b: Byte;
begin
  { the content must end where its reader stopped }
  if (failure = '') and (fOutPos < fOutLen) then failure := 'the lz6 frame holds more than the .plr inside it';
  while (failure = '') and not fEnded do
    if Refill then failure := 'the lz6 frame holds more than the .plr inside it'
    else if not fEnded and (failure = '') then failure := 'the lz6 frame is cut short';
  if (failure = '') and ((fInPos < fInLen) or (not fSrcEof and (fSrc.Read(b, 1) = 1))) then
    failure := 'bytes after the lz6 frame';
  Result := failure = '';
end;

{$if defined(PLZO_LZ6) and defined(MSWINDOWS)}
initialization
  ImpAcrtIob := @c_acrt_iob;
{$endif}
end.
