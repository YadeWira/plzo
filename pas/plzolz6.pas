{ lz6 frames, for rr (doc/FORMAT-PLC.md): the binding of the vendored lz6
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
  LZ6_VENDORED = '2.5.0';
  LZ6_LEVEL_MIN = 1;
  LZ6_LEVEL_MAX = 15;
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
    oom: Boolean;              { lz6 could not get the memory it asked for }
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
    oom: Boolean;              { lz6 could not get the memory it asked for:
                                 not damage (failure says out of memory) }
    constructor Create(src: TStream);
    destructor Destroy; override;
    function Read(var Buffer; Count_: Longint): Longint; override;
    function Write(const Buffer; Count_: Longint): Longint; override;
    { the frame ended where it should, and nothing came after it }
    function Complete: Boolean;
    { lz6 says the frame ended }
    property Ended: Boolean read fEnded;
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
{$L lz6hc2_dec.o}
{$L lz6hc2_enc.o}
{$L lz6hc2_fast.o}
{$L lz6hc2_dfast.o}
{$L lz6hc2_mid.o}
{$L lz6hc2_opt.o}
{$ifndef MSWINDOWS}
{$linklib c}
{$ifndef DARWIN}{$linklib m}{$endif}
{ libgcc: __builtin_cpu_supports (x86-64), 64-bit division (i386),
  outlined atomics (AArch64) }
{$ifdef LINUX}{$linklib gcc}{$endif}
{$endif}

{ lz6's allocations and getenv come here (vendor/lz6-glue/plzo_lz6_glue.h,
  forced into its sources): a failed allocation is noted for the thread
  that asked, so that running short of memory is told apart from damage
  (lz6 reports both as the same error), and lz6's debugging switches
  (environment variables) never change what plzo writes }
threadvar
  Lz6Oom: Boolean;

const
  { what C calls a symbol: macOS and 32-bit Windows put an underscore before
    C names, and a Pascal "public name" is taken as written }
  CSYM = {$if defined(DARWIN) or (defined(MSWINDOWS) and defined(CPUI386))}'_'{$else}''{$endif};

{$ifndef MSWINDOWS}
function libc_malloc(n: PtrUInt): Pointer; cdecl; external name 'malloc';
function libc_calloc(n, size: PtrUInt): Pointer; cdecl; external name 'calloc';
function libc_realloc(p: Pointer; n: PtrUInt): Pointer; cdecl; external name 'realloc';
procedure libc_free(p: Pointer); cdecl; external name 'free';
{$endif}

function plzo_lz6_malloc(n: PtrUInt): Pointer; cdecl; public name CSYM + 'plzo_lz6_malloc';
begin
  if n = 0 then n := 1;
  {$ifdef MSWINDOWS}
  try Result := GetMem(n); except on EOutOfMemory do Result := nil; end;
  {$else}
  Result := libc_malloc(n);
  {$endif}
  if Result = nil then Lz6Oom := True;
end;

function plzo_lz6_calloc(n, size: PtrUInt): Pointer; cdecl; public name CSYM + 'plzo_lz6_calloc';
begin
  if (size <> 0) and (n > High(PtrUInt) div size) then begin Lz6Oom := True; Exit(nil); end;
  {$ifdef MSWINDOWS}
  n := n * size;
  if n = 0 then n := 1;
  try Result := AllocMem(n); except on EOutOfMemory do Result := nil; end;
  {$else}
  if (n = 0) or (size = 0) then begin n := 1; size := 1; end;
  Result := libc_calloc(n, size);
  {$endif}
  if Result = nil then Lz6Oom := True;
end;

function plzo_lz6_realloc(p: Pointer; n: PtrUInt): Pointer; cdecl; public name CSYM + 'plzo_lz6_realloc';
begin
  if n = 0 then n := 1;
  {$ifdef MSWINDOWS}
  Result := p;
  try ReAllocMem(Result, n); except on EOutOfMemory do Result := nil; end;
  {$else}
  Result := libc_realloc(p, n);
  {$endif}
  if Result = nil then Lz6Oom := True;
end;

procedure plzo_lz6_free(p: Pointer); cdecl; public name CSYM + 'plzo_lz6_free';
begin
  {$ifdef MSWINDOWS}
  FreeMem(p);
  {$else}
  libc_free(p);
  {$endif}
end;

function plzo_lz6_getenv(name: PAnsiChar): PAnsiChar; cdecl; public name CSYM + 'plzo_lz6_getenv';
begin
  Result := nil;
end;
{$endif}

{$if defined(PLZO_LZ6) and defined(MSWINDOWS)}
{ Windows: FPC links no C library, so the few other C functions lz6 calls
  are here (make cli-win64 builds lz6 with -DLZ6SEQ_NO_DYNAMIC_BMI2, which
  leaves only these and the stack probe). Its fprintf calls are in paths
  for debugging and abort: they print nothing here. }

function c_memcpy(d, s: Pointer; n: PtrUInt): Pointer; cdecl; public name CSYM + 'memcpy';
begin
  Move(s^, d^, n);
  Result := d;
end;

function c_memmove(d, s: Pointer; n: PtrUInt): Pointer; cdecl; public name CSYM + 'memmove';
begin
  Move(s^, d^, n);
  Result := d;
end;

function c_memset(d: Pointer; c: LongInt; n: PtrUInt): Pointer; cdecl; public name CSYM + 'memset';
begin
  FillChar(d^, n, Byte(c));
  Result := d;
end;

type
  TCCompare = function(a, b: Pointer): LongInt; cdecl;

{ Shell sort: lz6 sorts at most a few hundred Huffman leaves }
procedure c_qsort(base: Pointer; n, size: PtrUInt; cmp: TCCompare); cdecl; public name CSYM + 'qsort';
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

function c_log2(x: Double): Double; cdecl; public name CSYM + 'log2';
begin
  Result := Ln(x) / Ln(2.0);
end;

procedure c_abort; cdecl; public name CSYM + 'abort';
begin
  Halt(3);
end;

function c_atoi(s: PAnsiChar): LongInt; cdecl; public name CSYM + 'atoi';
begin
  Result := 0;
end;

function c_vfprintf(f, fmt, args: Pointer): LongInt; cdecl; public name CSYM + '__mingw_vfprintf';
begin
  Result := 0;
end;

{ newer gcc (16) writes those fprintf calls as fwrite, fputs or fputc }
function c_fwrite(p: Pointer; size, n: PtrUInt; f: Pointer): PtrUInt; cdecl; public name CSYM + 'fwrite';
begin
  Result := n;
end;

function c_fputs(s: PAnsiChar; f: Pointer): LongInt; cdecl; public name CSYM + 'fputs';
begin
  Result := 0;
end;

function c_fputc(c: LongInt; f: Pointer): LongInt; cdecl; public name CSYM + 'fputc';
begin
  Result := c;
end;

{ the stack probe gcc calls before a frame of more than a page: Windows
  grows a thread's stack one guard page at a time, so each page below has
  to be touched in order. rax: the frame's size; every register kept }
{$asmmode intel}
{$ifdef CPUI386}
{ the size comes in eax; 64-bit division is libgcc's }
procedure c_chkstk_ms; assembler; nostackframe; public name '___chkstk_ms';
asm
  push ecx
  push eax
  lea ecx, [esp + 12]
  cmp eax, 4096
  jb @last
@page:
  sub ecx, 4096
  or dword ptr [ecx], 0
  sub eax, 4096
  cmp eax, 4096
  ja @page
@last:
  sub ecx, eax
  or dword ptr [ecx], 0
  pop eax
  pop ecx
end;
{$linklib libgcc.a}   { by file name: else FPC on Windows looks for a gcc.dll }
{$else}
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
{$endif}

function c_acrt_iob(i: LongWord): Pointer; cdecl;
begin
  Result := nil;
end;

var
  ImpAcrtIob: Pointer; public name {$ifdef CPUI386}'__imp____acrt_iob_func'{$else}'__imp___acrt_iob_func'{$endif};
{$endif}

type
  csize = PtrUInt;
  { lz6frame.h's structs, laid out as the target's C does: on 32-bit Linux a
    64-bit field does not widen the struct to a multiple of 8 }
  {$push}{$PACKRECORDS C}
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
  {$pop}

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
  Lz6Oom := False;
  if Lz6Error(LZ6F_createCompressionContext(fCtx, LZ6F_VERSION), msg) then begin
    if Lz6Oom then raise EOutOfMemory.Create('out of memory');
    raise ELz6.Create(msg);
  end;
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
  if Lz6Oom then raise EOutOfMemory.Create('out of memory');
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
    { lz6 may also go on without its match finder when that allocation
      fails (the block then stored): out of memory all the same }
    if Lz6Oom then begin oom := True; failure := 'out of memory'; Exit(0); end;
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
      if Lz6Oom then begin oom := True; failure := 'out of memory'; end
      else if Lz6Error(r, msg) then failure := msg else Emit(r);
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
  Lz6Oom := False;
  if Lz6Error(LZ6F_createDecompressionContext(fCtx, LZ6F_VERSION), msg) then begin
    if Lz6Oom then raise EOutOfMemory.Create('out of memory');
    raise ELz6.Create(msg);
  end;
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
    if Lz6Oom then begin oom := True; failure := 'out of memory'; Exit; end;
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
  if (failure = '') and (fOutPos < fOutLen) then failure := 'the lz6 frame holds more than the .plpc inside it';
  while (failure = '') and not fEnded do
    if Refill then failure := 'the lz6 frame holds more than the .plpc inside it'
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
