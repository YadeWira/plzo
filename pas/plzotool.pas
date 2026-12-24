{ The work behind the plzo command (doc/CLI.md), on streams so that a file
  of any size goes through in bounded memory:

    LzopCompressV  a: the .lzo written while a thread of its own reads it
                   back as x would (PlzoLzopRead) and compares it with a
                   second read of the input, through a pipe: nothing is kept
                   in memory, and the check runs beside the compression
    LzopExtract    x, t: every lzop checksum present checked, the output
                   capped at the size the blocks declare
    LzopScan       the structure without decoding: the header, the members,
                   the blocks and the original's size (x's --max-output is
                   applied to it before anything is decoded; list; info)
    DescribeFile   info and report: what a file is, and what plzo does
    PlpcRecompressV pc: the .plpc written while a thread of its own rebuilds
                   the original from it and compares it with a second
                   read of the input, as LzopCompressV does
    PlpcExtract     x, t: a .plpc rebuilt, its size and BLAKE3 checked
    PlcRecompressV rr: as pc, the .plpc then compressed by lz6 (.plc); the
                   check goes back through the lz6 frame and the .plpc
    PlcExtract     x, t: a .plc rebuilt
    PlrRecompressV r: the lzop file compressed as it is by lzocm (.plr), in
                   memory; the check decodes the stream on a thread of its
                   own while it is written, and compares it with the input
    PlrExtract     x, t: a .plr rebuilt, its size and BLAKE3 checked

  SPDX-License-Identifier: MIT }
unit plzotool;

{$I plzocli.inc}
{$ifopt R-}{$fatal plzotool: range checks ($R+) are mandatory}{$endif}
{$ifopt Q-}{$fatal plzotool: overflow checks ($Q+) are mandatory}{$endif}

interface

uses SysUtils, Classes, plzo, plzoinfo, plzoplpc, plzosqfs, plzoplc, plzoplr;

const
  LZOP_MAGIC: array[0..8] of Byte = ($89, $4c, $5a, $4f, $00, $0d, $0a, $1a, $0a);
  BLOCK_SIZE = 262144;

type
  { the structure of a .lzo, without decoding }
  TLzopScan = record
    header: TLzopHeader;      { the first member's }
    err: Integer;             { LZOP_OK, or what stopped the walk }
    errAt: Int64;             { where }
    members, blocks, storedBlocks: Int64;
    origSize: QWord;          { the sum of the blocks' lengths }
    dataSize: QWord;          { the bytes of block data as stored }
    fileSize: Int64;
    trailing: Int64;          { bytes after the last member }
    trailingZero: Boolean;    { all of them zero (lzop ignores those) }
  end;

  TCompressResult = record
    ok, bug: Boolean;
    error: string;
    inSize, outSize: Int64;
    { the check's own time (it runs beside the compression) }
    verifySeconds: Double;
  end;

function IsLzop(s: TStream): Boolean;
function LzopScan(s: TStream; out r: TLzopScan): Integer;

{ verifySrc: the input again, from its start (nil: --no-verify); outS nil:
  -n, only counted. A failed write is not a bug; a check that fails is. }
function LzopCompressV(inS, verifySrc, outS: TStream; const opt: TPlzoLzopOptions): TCompressResult;

{ decodes inS to outS (nil: t), checking every checksum; at most cap
  bytes (more is an error: the file does not match its blocks). err: the
  words for a failure. warnings: LZOP_W_* }
function LzopExtract(inS, outS: TStream; cap: QWord; out written: QWord; out warnings: LongWord;
  out err: string): Integer;

type
  TRecompressResult = record
    ok, bug: Boolean;
    error: string;
    inSize, outSize: Int64;
    blocks, rebuilt: QWord;   { the lzop file's compressed blocks, and those undone }
    verifySeconds: Double;
  end;

{ pc: inS an lzop file, verifySrc the same from its start (nil: --no-verify),
  outS nil: -n. ok only when at least one block was undone. }
function PlpcRecompressV(inS, verifySrc, outS: TStream): TRecompressResult;
{ rr: the same, written as a .plc at lz6's level (1 .. 13) }
function PlcRecompressV(inS, verifySrc, outS: TStream; level: Integer): TRecompressResult;

{ r: inS an lzop file (read whole: lzocm works in memory), at lzocm's level
  (1 .. 5); verify: read back what was written, decode it as x does and
  compare it with the input before saying ok (verifySeconds: its time);
  outS nil: -n. blocks: the lzop file's blocks }
function PlrRecompressV(inS, outS: TStream; verify: Boolean; level: Integer): TRecompressResult;
{ x, t: a .plr to outS (nil: t), at most cap bytes }
function PlrExtract(inS, outS: TStream; cap: QWord; out written: QWord; out err: string): Integer;

{ list, info: the lzop header of a .plpc's first member (False: none) }
function PlpcFirstHeader(const st: TPlpcStats; out sc: TLzopScan): Boolean;

{ x, t: a .plpc to outS (nil: t), at most cap bytes. rc: PLPC_OK, or a
  PLPC_E_* with err }
function PlpcExtract(inS, outS: TStream; cap: QWord; out written: QWord; out err: string): Integer;
function PlcExtract(inS, outS: TStream; cap: QWord; out written: QWord; out err: string): Integer;

{ "LZO1X-1(15)", "LZO1X-1", "LZO1X-999" }
function MethodName(m: Integer): string;
{ the lzop option that writes that method and level: "-1", "-3" (-2..-6), "-9" }
function LevelOption(m, level: Integer): string;
{ "adler32", "crc32", "adler32 crc32", "none" (the original's checks),
  and the compressed data's }
function ChecksText(flags: LongWord): string;
function ModeText(mode: LongWord): string;
function TimeText(t: QWord): string;

{ info and report: the structure (lzop) or "not lzop", then what plzo does
  as "plzo". showName: the stored name (report: only its length). opt:
  what a would write (the level...). estimate: a's dry run for a file that
  is not lzop (report above its cap: False). }
function DescribeFile(const name: string; showName, estimate: Boolean; const opt: TPlzoLzopOptions;
  maxOutput: QWord): TInfoNode;

{ the streams the command uses }
type
  { counts, and keeps nothing }
  TNullStream = class(TStream)
  public
    count: Int64;
    function Write(const Buffer; Count_: Longint): Longint; override;
    function Read(var Buffer; Count_: Longint): Longint; override;
  end;

  { reads of src, timed as "read" }
  TTimedReader = class(TStream)
  private
    src: TStream;
  public
    count: Int64;
    constructor Create(s: TStream);
    function Read(var Buffer; Count_: Longint): Longint; override;
    function Write(const Buffer; Count_: Longint): Longint; override;
    function Seek(const Offset: Int64; Origin: TSeekOrigin): Int64; override;
  end;

implementation

uses plzostage, plzothread, plzolzop, plzoblake3, plzocm;

{ ---------- streams ---------- }

function TNullStream.Write(const Buffer; Count_: Longint): Longint;
begin
  Inc(count, Count_); Result := Count_;
end;

function TNullStream.Read(var Buffer; Count_: Longint): Longint;
begin
  Result := 0;
end;

constructor TTimedReader.Create(s: TStream);
begin
  inherited Create;
  src := s;
end;

function TTimedReader.Read(var Buffer; Count_: Longint): Longint;
var was: TStage;
begin
  was := StageEnter(stRead);
  try
    Result := src.Read(Buffer, Count_);
  finally
    StageEnter(was);
  end;
  if Result > 0 then Inc(count, Result);
end;

function TTimedReader.Write(const Buffer; Count_: Longint): Longint;
begin
  Result := 0;
end;

function TTimedReader.Seek(const Offset: Int64; Origin: TSeekOrigin): Int64;
begin
  Result := src.Seek(Offset, Origin);
end;

type
  { the .lzo's bytes to the output (timed as "write"), to the check's pipe,
    and counted; a write the output refuses is kept, not raised: the
    writer then stops with LZOP_E_WRITE }
  TPipe = class;
  TTee = class(TStream)
  public
    a: TStream;
    pipe: TPipe;
    count: Int64;
    failure: string;
    function Write(const Buffer; Count_: Longint): Longint; override;
    function Read(var Buffer; Count_: Longint): Longint; override;
  end;

  { a bounded buffer between the writer and the check's thread }
  TPipe = class
  private
    buf: array of Byte;
    head, used: SizeInt;
    lock: TRTLCriticalSection;
    evData, evRoom: PRTLEvent;
    wClosed, rClosed: Boolean;
  public
    { the reader's time waiting for bytes }
    waited: Double;
    constructor Create(size: SizeInt);
    destructor Destroy; override;
    procedure Put(p: PByte; n: SizeInt);
    function Take(p: PByte; n: SizeInt): SizeInt;
    procedure CloseWrite;
    procedure CloseRead;
  end;

  TPipeReader = class(TStream)
  public
    pipe: TPipe;
    function Read(var Buffer; Count_: Longint): Longint; override;
    function Write(const Buffer; Count_: Longint): Longint; override;
  end;

  { compares what is written with src's bytes }
  TCompare = class(TStream)
  public
    src: TStream;
    mismatch: Boolean;
    count: Int64;
    buf: array of Byte;
    function Write(const Buffer; Count_: Longint): Longint; override;
    function Read(var Buffer; Count_: Longint): Longint; override;
  end;

  { at most cap bytes to dest (nil: counted only) }
  TCap = class(TStream)
  public
    dest: TStream;
    cap, count: QWord;
    over: Boolean;
    failure: string;
    function Write(const Buffer; Count_: Longint): Longint; override;
    function Read(var Buffer; Count_: Longint): Longint; override;
  end;

  TVerifier = class(TJoinThread)
  public
    pipe: TPipe;
    cmp: TCompare;
    rc: Integer;
    info: TPlzoLzopInfo;
    plpc: Boolean;             { the stream is a .plpc (pc), not a .lzo (a) }
    plc: Boolean;             { the stream is a .plc (pc) }
    plpcErr: string;
    failure: string;
    busy: Double;
    procedure Execute; override;
  end;

{ a failed write: TStream's EWriteError says only "Stream write error";
  the system's reason (a full disk, a quota) is in the last OS error }
function WriteFailure(e: Exception): string;
var code: Integer;
begin
  Result := e.Message;
  if e is EWriteError then begin
    code := GetLastOSError;
    if code <> 0 then Result := SysErrorMessage(code);
  end;
end;

function TTee.Write(const Buffer; Count_: Longint): Longint;
var was: TStage;
begin
  Result := Count_;
  if failure <> '' then Exit(0);
  if a <> nil then begin
    was := StageEnter(stWrite);
    try
      a.WriteBuffer(Buffer, Count_);
    except
      on e: Exception do begin failure := WriteFailure(e); StageEnter(was); Exit(0); end;
    end;
    StageEnter(was);
  end;
  if pipe <> nil then pipe.Put(@Buffer, Count_);
  Inc(count, Count_);
end;

function TTee.Read(var Buffer; Count_: Longint): Longint;
begin
  Result := 0;
end;

constructor TPipe.Create(size: SizeInt);
begin
  inherited Create;
  SetLength(buf, size);
  InitCriticalSection(lock);
  evData := RTLEventCreate;
  evRoom := RTLEventCreate;
end;

destructor TPipe.Destroy;
begin
  RTLEventDestroy(evData);
  RTLEventDestroy(evRoom);
  DoneCriticalSection(lock);
  inherited Destroy;
end;

procedure TPipe.Put(p: PByte; n: SizeInt);
var k, at, first: SizeInt;
begin
  while n > 0 do begin
    EnterCriticalSection(lock);
    if rClosed then begin LeaveCriticalSection(lock); Exit; end;   { the check gave up: nothing to feed }
    k := Length(buf) - used;
    if k > 0 then begin
      if k > n then k := n;
      at := (head + used) mod Length(buf);
      first := Length(buf) - at;
      if first > k then first := k;
      Move(p^, buf[at], first);
      if k > first then Move(p[first], buf[0], k - first);
      Inc(used, k);
      LeaveCriticalSection(lock);
      RTLEventSetEvent(evData);
      Inc(p, k); Dec(n, k);
    end else begin
      LeaveCriticalSection(lock);
      RTLEventWaitFor(evRoom, 100);
    end;
  end;
end;

function TPipe.Take(p: PByte; n: SizeInt): SizeInt;
var k, first: SizeInt; t: Double;
begin
  Result := 0;
  while n > 0 do begin
    EnterCriticalSection(lock);
    k := used;
    if k > 0 then begin
      if k > n then k := n;
      first := Length(buf) - head;
      if first > k then first := k;
      Move(buf[head], p^, first);
      if k > first then Move(buf[0], p[first], k - first);
      head := (head + k) mod Length(buf);
      Dec(used, k);
      LeaveCriticalSection(lock);
      RTLEventSetEvent(evRoom);
      Inc(p, k); Dec(n, k); Inc(Result, k);
    end else if wClosed then begin
      LeaveCriticalSection(lock);
      Exit;
    end else begin
      LeaveCriticalSection(lock);
      t := Seconds;
      RTLEventWaitFor(evData, 100);
      waited := waited + (Seconds - t);
    end;
  end;
end;

procedure TPipe.CloseWrite;
begin
  EnterCriticalSection(lock);
  wClosed := True;
  LeaveCriticalSection(lock);
  RTLEventSetEvent(evData);
end;

procedure TPipe.CloseRead;
begin
  EnterCriticalSection(lock);
  rClosed := True;
  LeaveCriticalSection(lock);
  RTLEventSetEvent(evRoom);
end;

function TPipeReader.Read(var Buffer; Count_: Longint): Longint;
begin
  Result := pipe.Take(@Buffer, Count_);
end;

function TPipeReader.Write(const Buffer; Count_: Longint): Longint;
begin
  Result := 0;
end;

function TCompare.Write(const Buffer; Count_: Longint): Longint;
var p: PByte; k, got: Longint;
begin
  Result := Count_;
  if mismatch then Exit(0);
  p := @Buffer;
  while Count_ > 0 do begin
    k := Count_;
    if k > 65536 then k := 65536;
    if Length(buf) < k then SetLength(buf, 65536);
    got := src.Read(buf[0], k);
    if (got <> k) or not CompareMem(p, @buf[0], k) then begin mismatch := True; Exit(0); end;
    Inc(p, k); Dec(Count_, k); Inc(count, k);
  end;
end;

function TCompare.Read(var Buffer; Count_: Longint): Longint;
begin
  Result := 0;
end;

function TCap.Write(const Buffer; Count_: Longint): Longint;
begin
  Result := Count_;
  if over or (failure <> '') then Exit(0);
  if QWord(Count_) > cap - count then begin over := True; Exit(0); end;
  if dest <> nil then
    try
      dest.WriteBuffer(Buffer, Count_);
    except
      on e: Exception do begin failure := WriteFailure(e); Exit(0); end;
    end;
  Inc(count, Count_);
end;

function TCap.Read(var Buffer; Count_: Longint): Longint;
begin
  Result := 0;
end;

procedure TVerifier.Execute;
var r: TPipeReader; t: Double; plpcSt: TPlpcStats; plcInfo: TPlcInfo;
begin
  t := Seconds;
  r := TPipeReader.Create;
  r.pipe := pipe;
  try
    try
      if plc then rc := PlcDecode(r, cmp, plpcSt, plcInfo, plpcErr)
      else if plpc then rc := PlpcDecode(r, cmp, plpcSt, plpcErr)
      else rc := PlzoLzopRead(r, cmp, info);
    except
      on e: Exception do begin failure := e.ClassName + ': ' + e.Message; rc := LZOP_E_ARG; end;
    end;
  finally
    r.Free;
    { whatever is still coming is not needed }
    pipe.CloseRead;
  end;
  busy := Seconds - t - pipe.waited;
  if busy < 0 then busy := 0;
end;

{ ---------- a ---------- }

function LzopCompressV(inS, verifySrc, outS: TStream; const opt: TPlzoLzopOptions): TCompressResult;
var tee: TTee; v: TVerifier; rd: TTimedReader; rc: Integer; extra: Byte;
begin
  Result := Default(TCompressResult);
  tee := TTee.Create;
  rd := TTimedReader.Create(inS);
  v := nil;
  try
    tee.a := outS;
    if verifySrc <> nil then begin
      tee.pipe := TPipe.Create(1 shl 20);
      v := TVerifier.Create(True);
      v.pipe := tee.pipe;
      v.cmp := TCompare.Create;
      v.cmp.src := verifySrc;
      v.Start;
    end;
    StageEnter(stEncode);
    try
      rc := PlzoLzopWrite(rd, tee, opt);
    finally
      if v <> nil then begin
        tee.pipe.CloseWrite;
        v.Join;
      end;
      StageEnter(stNone);
    end;
    Result.inSize := rd.count;
    Result.outSize := tee.count;
    if tee.failure <> '' then begin
      Result.error := 'could not write it: ' + tee.failure;
      Exit;
    end;
    if rc = LZOP_E_READ then begin Result.error := 'could not read it'; Exit; end;
    if rc = LZOP_E_NOMEM then begin Result.error := 'out of memory'; Exit; end;
    if rc <> LZOP_OK then begin
      Result.bug := True;
      Result.error := 'compression failed: ' + PlzoLzopStrError(rc);
      Exit;
    end;
    if v <> nil then begin
      Result.verifySeconds := v.busy;
      if v.failure <> '' then begin
        Result.bug := True; Result.error := 'the check failed: ' + v.failure; Exit;
      end;
      if (v.rc <> LZOP_OK) or v.cmp.mismatch or (v.cmp.count <> rd.count) or (v.info.Members <> 1) or
         (v.info.Warnings <> 0) or (verifySrc.Read(extra, 1) <> 0) then begin
        Result.bug := True;
        if v.rc <> LZOP_OK then
          Result.error := 'its .lzo does not decompress (' + PlzoLzopStrError(v.rc) + ')'
        else Result.error := 'its .lzo does not decompress to the input';
        Result.error := Result.error + ': a bug in plzo, or the file changed while it was read';
        Exit;
      end;
    end;
    Result.ok := True;
  finally
    if v <> nil then begin
      v.cmp.Free;
      v.Free;
    end;
    tee.pipe.Free;
    tee.Free;
    rd.Free;
  end;
end;

{ ---------- r ---------- }

{ plcLevel 0: r (.plpc), else pc (.plc) }
function RecompressV(inS, verifySrc, outS: TStream; plcLevel: Integer): TRecompressResult;
var tee: TTee; v: TVerifier; rd: TTimedReader; rc: Integer; extra: Byte; st: TPlpcStats; encErr, Ext: string;
begin
  if plcLevel > 0 then Ext := 'plc' else Ext := 'plpc';
  Result := Default(TRecompressResult);
  tee := TTee.Create;
  rd := TTimedReader.Create(inS);
  v := nil;
  try
    tee.a := outS;
    if verifySrc <> nil then begin
      tee.pipe := TPipe.Create(1 shl 20);
      v := TVerifier.Create(True);
      v.plpc := True;
      v.plc := plcLevel > 0;
      v.pipe := tee.pipe;
      v.cmp := TCompare.Create;
      v.cmp.src := verifySrc;
      v.Start;
    end;
    StageEnter(stEncode);
    try
      encErr := '';
      if plcLevel > 0 then rc := PlcEncode(rd, tee, plcLevel, st, encErr)
      else rc := PlpcEncode(rd, tee, st);
    finally
      if v <> nil then begin
        tee.pipe.CloseWrite;
        v.Join;
      end;
      StageEnter(stNone);
    end;
    { a squashfs image is read twice (its tables first), so the size is the
      one the encoder hashed, not the reader's count }
    Result.inSize := st.inSize;
    Result.outSize := tee.count;
    Result.blocks := st.blocks;
    Result.rebuilt := st.rebuilt;
    if tee.failure <> '' then begin Result.error := 'could not write it: ' + tee.failure; Exit; end;
    if rc = PLPC_E_NOTLZOP then begin Result.error := 'not a .lzo file or a squashfs image'; Exit; end;
    if rc = PLPC_E_INPUT then begin Result.error := st.why; Exit; end;
    if rc = PLPC_E_READ then begin Result.error := 'could not read it'; Exit; end;
    if rc = PLPC_E_NOMEM then begin Result.error := 'out of memory'; Exit; end;
    if (rc = PLPC_E_WRITE) and (Pos('could not write', encErr) = 1) then begin Result.error := encErr; Exit; end;
    if (rc <> PLPC_OK) and (encErr <> '') then begin
      Result.bug := True; Result.error := 'recompression failed (' + encErr + ')'; Exit;
    end;
    if rc <> PLPC_OK then begin
      Result.bug := True; Result.error := 'recompression failed (' + IntToStr(rc) + ')'; Exit;
    end;
    if st.rebuilt = 0 then begin
      if st.blocks = 0 then Result.error := 'every block of it is stored as it is (not compressed): nothing to undo; nothing written'
      else Result.error := 'plzo rebuilds none of its ' + IntToStr(st.blocks) +
        ' compressed block(s) byte for byte (not lzop''s compressors, or damaged); nothing written';
      Exit;
    end;
    if v <> nil then begin
      Result.verifySeconds := v.busy;
      if v.failure <> '' then begin
        Result.bug := True; Result.error := 'the check failed: ' + v.failure; Exit;
      end;
      if (v.rc = PLPC_E_NOMEM) and not v.cmp.mismatch then begin
        Result.error := 'out of memory (its check)'; Exit;
      end;
      if (v.rc <> PLPC_OK) or v.cmp.mismatch or (v.cmp.count <> st.inSize) or (verifySrc.Read(extra, 1) <> 0) then begin
        Result.bug := True;
        if v.cmp.mismatch or (v.rc = PLPC_OK) then Result.error := 'its .' + Ext + ' does not rebuild the input'
        else Result.error := 'its .' + Ext + ' does not rebuild (' + v.plpcErr + ')';
        Result.error := Result.error + ': a bug in plzo, or the file changed while it was read';
        Exit;
      end;
    end;
    Result.ok := True;
  finally
    if v <> nil then begin
      v.cmp.Free;
      v.Free;
    end;
    tee.pipe.Free;
    tee.Free;
    rd.Free;
  end;
end;


function PlpcRecompressV(inS, verifySrc, outS: TStream): TRecompressResult;
begin
  Result := RecompressV(inS, verifySrc, outS, 0);
end;

function PlcRecompressV(inS, verifySrc, outS: TStream; level: Integer): TRecompressResult;
begin
  Result := RecompressV(inS, verifySrc, outS, level);
end;

function ExtractThrough(inS, outS: TStream; cap: QWord; plc: Boolean; out written: QWord; out err: string): Integer;
var c: TCap; rd: TTimedReader; st: TPlpcStats; info: TPlcInfo;
begin
  err := ''; written := 0;
  c := TCap.Create;
  rd := TTimedReader.Create(inS);
  try
    c.dest := outS; c.cap := cap;
    StageEnter(stDecode);
    try
      if plc then Result := PlcDecode(rd, c, st, info, err)
      else Result := PlpcDecode(rd, c, st, err);
    finally
      StageEnter(stNone);
    end;
    written := c.count;
    if c.failure <> '' then begin err := 'could not write it: ' + c.failure; Exit(PLPC_E_WRITE); end;
    if c.over then begin err := 'it rebuilds more than its trailer says'; Exit(PLPC_E_CORRUPT); end;
  finally
    c.Free;
    rd.Free;
  end;
end;

function PlpcExtract(inS, outS: TStream; cap: QWord; out written: QWord; out err: string): Integer;
begin
  Result := ExtractThrough(inS, outS, cap, False, written, err);
end;

function PlcExtract(inS, outS: TStream; cap: QWord; out written: QWord; out err: string): Integer;
begin
  Result := ExtractThrough(inS, outS, cap, True, written, err);
end;

{ ---------- r ---------- }

type
  { a block of memory read as a stream }
  TPtrStream = class(TCustomMemoryStream)
  public
    constructor Create(p: Pointer; n: PtrInt);
  end;

  { r's output: to a (nil: -n), and kept in p as it is written, for the
    check; over: more than cap bytes came }
  TCapture = class(TStream)
  public
    a: TStream;
    p: PByte;
    cap, used: SizeUInt;
    over: Boolean;
    function Write(const Buffer; Count_: Longint): Longint; override;
    function Read(var Buffer; Count_: Longint): Longint; override;
  end;

constructor TPtrStream.Create(p: Pointer; n: PtrInt);
begin
  inherited Create;
  SetPointer(p, n);
end;

function TCapture.Write(const Buffer; Count_: Longint): Longint;
begin
  if a <> nil then a.WriteBuffer(Buffer, Count_);
  if Count_ > 0 then begin
    if SizeUInt(Count_) > cap - used then over := True
    else begin
      Move(Buffer, p[used], Count_);
      Inc(used, SizeUInt(Count_));
    end;
  end;
  Result := Count_;
end;

function TCapture.Read(var Buffer; Count_: Longint): Longint;
begin
  Result := 0;
end;

{ r: the .plr is made in memory and written; its check reads back the bytes
  as they went to the output, header included, and decodes them as x does
  (header, size, BLAKE3), comparing the result with the input byte for
  byte }
function PlrRecompressV(inS, outS: TStream; verify: Boolean; level: Integer): TRecompressResult;
var buf, stream, back: Pointer; size: Int64; n, sn: SizeUInt; rc: Integer; h: TBlake3; hash: THash16;
    hd: TPlrHeader; sc: TLzopScan; was: TStage; t: Double; target: TStream; cap: TCapture;
    src, orig: TPtrStream; cmp: TCompare; info: TPlrInfo; written: QWord; err: string;
begin
  Result := Default(TRecompressResult);
  buf := nil; stream := nil; back := nil; cap := nil;
  try
    size := inS.Size;
    { the blocks, for --stats (the headers only: cheap) }
    LzopScan(inS, sc);
    Result.blocks := sc.blocks;
    inS.Position := 0;
    if QWord(size) > CM_MAX_INPUT then begin
      Result.error := 'too large for r: lzocm takes at most ' + IntToStr(CM_MAX_INPUT) + ' B (4 GiB - 1)'; Exit;
    end;
    if QWord(size) > QWord(High(SizeInt)) - 64 then begin Result.error := 'out of memory'; Exit; end;
    n := SizeUInt(size);
    try
      GetMem(buf, n + 1);
    except
      on EOutOfMemory do begin Result.error := 'out of memory'; Exit; end;
    end;
    was := StageEnter(stRead);
    try
      if not ReadAll(inS, buf, n) then begin Result.error := 'could not read it (it got shorter)'; Exit; end;
    finally
      StageEnter(was);
    end;
    Result.inSize := n;
    StageEnter(stEncode);
    h.Init;
    h.Update(buf^, SizeInt(n));
    hash := h.Final;
    rc := CmCompress(buf, n, level, stream, sn);
    StageEnter(stNone);
    case rc of
      0: ;
      PLZO_CM_E_NOMEM: begin Result.error := 'out of memory'; Exit; end;
      PLZO_CM_E_LIMIT: begin Result.error := 'too large for r: lzocm takes at most ' + IntToStr(CM_MAX_INPUT) + ' B (4 GiB - 1)'; Exit; end;
    else
      Result.bug := True; Result.error := 'lzocm failed (' + IntToStr(rc) + ')'; Exit;
    end;
    Result.outSize := PLR_HEAD + Int64(sn);
    target := outS;
    if verify then begin
      if QWord(sn) > QWord(High(SizeInt)) - PLR_HEAD - 64 then begin Result.error := 'out of memory (its check)'; Exit; end;
      try
        GetMem(back, PLR_HEAD + sn + 1);
      except
        on EOutOfMemory do begin Result.error := 'out of memory (its check)'; Exit; end;
      end;
      cap := TCapture.Create;
      cap.a := outS; cap.p := back; cap.cap := PLR_HEAD + sn;
      target := cap;
    end;
    if target <> nil then begin
      PlrMakeHeader(hd, level, n, sn, hash);
      was := StageEnter(stWrite);
      try
        try
          target.WriteBuffer(hd, PLR_HEAD);
          WriteAll(target, stream, sn);
        except
          on e: Exception do Result.error := 'could not write it: ' + WriteFailure(e);
        end;
      finally
        StageEnter(was);
      end;
    end;
    CmFree(stream); stream := nil;
    if Result.error <> '' then Exit;
    if verify then begin
      t := Seconds;
      was := StageEnter(stVerify);
      src := TPtrStream.Create(back, PtrInt(cap.used));
      orig := TPtrStream.Create(buf, PtrInt(n));
      cmp := TCompare.Create;
      try
        cmp.src := orig;
        err := '';
        try
          rc := PlrDecode(src, cmp, n, written, info, err);
        except
          on e: Exception do begin
            Result.bug := True; Result.error := 'the check failed: ' + e.ClassName + ': ' + e.Message; Exit;
          end;
        end;
        if rc = PLPC_E_NOMEM then begin Result.error := 'out of memory (its check)'; Exit; end;
        if cap.over or (rc <> PLPC_OK) or cmp.mismatch or (QWord(cmp.count) <> QWord(n)) or (written <> QWord(n)) then begin
          Result.bug := True;
          if cap.over then Result.error := 'it wrote more than its .plr'
          else if rc <> PLPC_OK then Result.error := 'its .plr does not decode (' + err + ')'
          else Result.error := 'its .plr does not decode to the input';
          Result.error := Result.error + ': a bug in plzo';
          Exit;
        end;
      finally
        cmp.Free; orig.Free; src.Free;
        StageEnter(was);
        Result.verifySeconds := Seconds - t;
      end;
    end;
    Result.ok := True;
  finally
    cap.Free;
    if back <> nil then FreeMem(back);
    if stream <> nil then CmFree(stream);
    if buf <> nil then FreeMem(buf);
  end;
end;

function PlrExtract(inS, outS: TStream; cap: QWord; out written: QWord; out err: string): Integer;
var c: TCap; info: TPlrInfo; got: QWord;
begin
  err := ''; written := 0;
  c := TCap.Create;
  try
    c.dest := outS; c.cap := cap;
    StageEnter(stDecode);
    try
      Result := PlrDecode(inS, c, cap, got, info, err);
    finally
      StageEnter(stNone);
    end;
    written := c.count;
    if c.failure <> '' then begin err := 'could not write it: ' + c.failure; Exit(PLPC_E_WRITE); end;
    if c.over then begin err := 'it rebuilds more than its header says'; Exit(PLPC_E_CORRUPT); end;
  finally
    c.Free;
  end;
end;

{ ---------- x, t ---------- }

function LzopExtract(inS, outS: TStream; cap: QWord; out written: QWord; out warnings: LongWord;
  out err: string): Integer;
var c: TCap; rd: TTimedReader; info: TPlzoLzopInfo;
begin
  err := ''; written := 0; warnings := 0;
  c := TCap.Create;
  rd := TTimedReader.Create(inS);
  try
    c.dest := outS; c.cap := cap;
    StageEnter(stDecode);
    try
      Result := PlzoLzopRead(rd, c, info);
    finally
      StageEnter(stNone);
    end;
    written := c.count;
    warnings := info.Warnings;
    if c.failure <> '' then begin err := 'could not write it: ' + c.failure; Exit(LZOP_E_WRITE); end;
    if c.over then begin err := 'it holds more than its blocks declare'; Exit(LZOP_E_CORRUPT); end;
    if Result <> LZOP_OK then err := PlzoLzopStrError(Result);
  finally
    c.Free;
    rd.Free;
  end;
end;

{ ---------- the structure ---------- }

function IsLzop(s: TStream): Boolean;
var m: array[0..8] of Byte; p: Int64;
begin
  p := s.Position;
  Result := (s.Read(m, 9) = 9) and CompareMem(@m[0], @LZOP_MAGIC[0], 9);
  s.Position := p;
end;

function Be(const b: array of Byte; at, n: Integer): QWord;
var i: Integer;
begin
  Result := 0;
  for i := at to at + n - 1 do Result := (Result shl 8) or b[i];
end;

{ one member's header, after its magic (the same checks as the reader) }
function ScanHeader(s: TStream; out h: TLzopHeader): Integer;
var hb: array of Byte; b: array[0..7] of Byte; used: Integer; ck, x, xl: LongWord;
  tmp: array[0..4095] of Byte; n: Integer;

  function Get(cnt: Integer): Boolean;
  begin
    Result := s.Read(b[0], cnt) = cnt;
    if Result then begin
      Move(b[0], hb[used], cnt);
      Inc(used, cnt);
    end;
  end;

begin
  h := Default(TLzopHeader);
  hb := nil;
  SetLength(hb, 400);
  used := 0;
  if not Get(4) then Exit(LZOP_E_EOF);
  h.version := Be(b, 0, 2); h.lib_version := Be(b, 2, 2);
  if h.version < $0900 then Exit(LZOP_E_HEADER);
  if h.version >= $0940 then begin
    if not Get(2) then Exit(LZOP_E_EOF);
    h.version_needed := Be(b, 0, 2);
    if h.version_needed > $1040 then Exit(LZOP_E_VERSION);
    if h.version_needed < $0900 then Exit(LZOP_E_HEADER);
  end;
  if not Get(1) then Exit(LZOP_E_EOF);
  h.method := b[0];
  if h.version >= $0940 then begin
    if not Get(1) then Exit(LZOP_E_EOF);
    h.level := b[0];
  end;
  if not Get(4) then Exit(LZOP_E_EOF);
  h.flags := Be(b, 0, 4);
  if h.flags and $800 <> 0 then begin
    if not Get(4) then Exit(LZOP_E_EOF);
    h.filter := Be(b, 0, 4);
  end;
  if not Get(4) then Exit(LZOP_E_EOF);
  h.mode := Be(b, 0, 4);
  if not Get(4) then Exit(LZOP_E_EOF);
  h.mtime := Be(b, 0, 4);
  if h.version >= $0940 then begin
    if not Get(4) then Exit(LZOP_E_EOF);
    h.mtime := h.mtime or (Be(b, 0, 4) shl 32);
  end;
  if not Get(1) then Exit(LZOP_E_EOF);
  h.name_len := b[0];
  if h.name_len > 0 then begin
    if s.Read(h.name[0], h.name_len) <> h.name_len then Exit(LZOP_E_EOF);
    Move(h.name[0], hb[used], h.name_len);
    Inc(used, h.name_len);
  end;
  if h.flags and $1000 <> 0 then ck := PlzoCrc32(0, @hb[0], used) else ck := PlzoAdler32(1, @hb[0], used);
  if s.Read(b[0], 4) <> 4 then Exit(LZOP_E_EOF);
  if Be(b, 0, 4) <> ck then Exit(LZOP_E_HEADER_CKSUM);
  if (h.method < 1) or (h.method > 3) then Exit(LZOP_E_METHOD);
  if h.level > 9 then Exit(LZOP_E_LEVEL);
  if h.flags and $000fc000 <> 0 then Exit(LZOP_E_FLAGS);
  if h.flags and $40 <> 0 then begin
    if s.Read(b[0], 4) <> 4 then Exit(LZOP_E_EOF);
    xl := Be(b, 0, 4);
    if h.flags and $1000 <> 0 then x := PlzoCrc32(0, @b[0], 4) else x := PlzoAdler32(1, @b[0], 4);
    h.extra_len := xl;
    while xl > 0 do begin
      if xl < SizeOf(tmp) then n := xl else n := SizeOf(tmp);
      if s.Read(tmp[0], n) <> n then Exit(LZOP_E_EOF);
      if h.flags and $1000 <> 0 then x := PlzoCrc32(x, @tmp[0], n) else x := PlzoAdler32(x, @tmp[0], n);
      Dec(xl, n);
    end;
    if s.Read(b[0], 4) <> 4 then Exit(LZOP_E_EOF);
    if Be(b, 0, 4) <> x then Exit(LZOP_E_HEADER_CKSUM);
  end;
  if (h.flags and $800 <> 0) and (h.filter > 16) then Exit(LZOP_E_FILTER);
  Result := LZOP_OK;
end;

function LzopScan(s: TStream; out r: TLzopScan): Integer;
var m: array[0..8] of Byte; b: array[0..7] of Byte; h: TLzopHeader; ulen, clen: QWord; extra, got, i: Integer;
  z: array[0..4095] of Byte; nz: Boolean;
begin
  r := Default(TLzopScan);
  r.fileSize := s.Size;
  s.Position := 0;
  if (s.Read(m, 9) <> 9) or not CompareMem(@m[0], @LZOP_MAGIC[0], 9) then begin
    r.err := LZOP_E_NOT_LZOP; Exit(r.err);
  end;
  repeat
    r.err := ScanHeader(s, h);
    if r.err <> LZOP_OK then begin r.errAt := s.Position; Exit(r.err); end;
    if r.members = 0 then r.header := h;
    Inc(r.members);
    repeat
      r.errAt := s.Position;
      if s.Read(b, 4) <> 4 then begin r.err := LZOP_E_EOF; Exit(r.err); end;
      ulen := Be(b, 0, 4);
      if ulen = 0 then Break;
      if ulen > BLOCK_SIZE then begin r.err := LZOP_E_BLOCK_SIZE; Exit(r.err); end;
      if s.Read(b, 4) <> 4 then begin r.err := LZOP_E_EOF; Exit(r.err); end;
      clen := Be(b, 0, 4);
      if (clen = 0) or (clen > ulen) then begin r.err := LZOP_E_CORRUPT; Exit(r.err); end;
      extra := 0;
      if h.flags and 1 <> 0 then Inc(extra, 4);
      if h.flags and $100 <> 0 then Inc(extra, 4);
      if clen < ulen then begin
        if h.flags and 2 <> 0 then Inc(extra, 4);
        if h.flags and $200 <> 0 then Inc(extra, 4);
      end else Inc(r.storedBlocks);
      if s.Position + extra + Int64(clen) > r.fileSize then begin r.err := LZOP_E_EOF; Exit(r.err); end;
      s.Seek(extra + Int64(clen), soCurrent);
      Inc(r.blocks);
      Inc(r.origSize, ulen);
      Inc(r.dataSize, clen);
    until False;
    { another member, zero padding, or anything else }
    got := s.Read(m, 9);
    if (got = 9) and CompareMem(@m[0], @LZOP_MAGIC[0], 9) then Continue;
    r.trailing := r.fileSize - s.Position + got;
    nz := False;
    for i := 0 to got - 1 do if m[i] <> 0 then nz := True;
    while not nz do begin
      got := s.Read(z, SizeOf(z));
      if got <= 0 then Break;
      for i := 0 to got - 1 do if z[i] <> 0 then begin nz := True; Break; end;
    end;
    r.trailingZero := not nz;
    Break;
  until False;
  r.err := LZOP_OK;
  Result := LZOP_OK;
end;

function MethodName(m: Integer): string;
begin
  case m of
    1: Result := 'LZO1X-1';
    2: Result := 'LZO1X-1(15)';
    3: Result := 'LZO1X-999';
  else Result := 'unknown (' + IntToStr(m) + ')';
  end;
end;

function LevelOption(m, level: Integer): string;
begin
  case m of
    1: Result := '-2 .. -6 (lzop''s default -3)';
    2: Result := '-1';
    3: Result := '-' + IntToStr(level);
  else Result := '?';
  end;
end;

function ChecksText(flags: LongWord): string;
begin
  Result := '';
  if flags and 1 <> 0 then Result := 'adler32';
  if flags and $100 <> 0 then begin if Result <> '' then Result := Result + ' '; Result := Result + 'crc32'; end;
  if Result = '' then Result := 'none';
  if flags and $202 <> 0 then begin
    Result := Result + '; of the compressed data:';
    if flags and 2 <> 0 then Result := Result + ' adler32';
    if flags and $200 <> 0 then Result := Result + ' crc32';
  end;
end;

function ModeText(mode: LongWord): string;
begin
  Result := '0' + OctStr(mode and $FFFF, 6);
  while (Length(Result) > 2) and (Result[2] = '0') do Delete(Result, 2, 1);
end;

function TimeText(t: QWord): string;
begin
  if t = 0 then Exit('0 (none)');
  if t > 253402300799 then Exit(IntToStr(t));
  Result := IntToStr(t) + ' (' + FormatDateTime('yyyy-mm-dd hh:nn:ss', UnixEpoch + t / 86400) + ' UTC)';
end;

function FlagNames(f: LongWord): string;
const
  N: array[0..10] of record bit: LongWord; s: string; end = (
    (bit: $1; s: 'adler32_d'), (bit: $2; s: 'adler32_c'), (bit: $4; s: 'stdin'), (bit: $8; s: 'stdout'),
    (bit: $40; s: 'extra_field'), (bit: $100; s: 'crc32_d'), (bit: $200; s: 'crc32_c'), (bit: $400; s: 'multipart'),
    (bit: $800; s: 'filter'), (bit: $1000; s: 'h_crc32'), (bit: $2000; s: 'h_path'));
var i: Integer;
begin
  Result := '';
  for i := 0 to High(N) do
    if f and N[i].bit <> 0 then begin
      if Result <> '' then Result := Result + ' ';
      Result := Result + N[i].s;
    end;
  if Result <> '' then Result := Result + ' ';
  Result := Result + 'os=' + IntToStr(f shr 24);
  if f shr 24 = 3 then Result := Result + ' (unix)' else if f shr 24 = 0 then Result := Result + ' (fat)';
end;

procedure DescribeLzop(const fileName: string; s: TStream; n: TInfoNode; showName: Boolean; maxOutput: QWord);
var sc: TLzopScan; h, a: TInfoNode; written: QWord; warn: LongWord; err, line: string; rc: Integer;
begin
  LzopScan(s, sc);
  n.Str('format', 'lzop');
  n.Num('size', sc.fileSize);
  if sc.members > 0 then begin
    h := n.Obj('header');
    h.Str('version', '0x' + LowerCase(IntToHex(sc.header.version, 4)));
    h.Str('lib_version', '0x' + LowerCase(IntToHex(sc.header.lib_version, 4)));
    h.Str('version_needed', '0x' + LowerCase(IntToHex(sc.header.version_needed, 4)));
    h.Num('method', sc.header.method);
    h.Str('method_name', MethodName(sc.header.method));
    h.Num('level', sc.header.level);
    h.Str('lzop_option', LevelOption(sc.header.method, sc.header.level));
    h.Str('flags', '0x' + LowerCase(IntToHex(sc.header.flags, 8)) + ' (' + FlagNames(sc.header.flags) + ')');
    h.Str('checksums', ChecksText(sc.header.flags));
    h.Bool('header_crc32', sc.header.flags and $1000 <> 0);
    h.Num('filter', sc.header.filter);
    h.Str('mode', ModeText(sc.header.mode));
    h.Str('mtime', TimeText(sc.header.mtime));
    h.Num('name_length', sc.header.name_len);
    if showName then h.Str('name', LzopHeaderName(sc.header))
    else h.Str('name', '(' + IntToStr(sc.header.name_len) + ' B; contents not shown)');
    h.Bool('name_is_path', sc.header.flags and $2000 <> 0);
    if sc.header.extra_len > 0 then h.Num('extra_field_bytes', sc.header.extra_len);
  end;
  n.Num('members', sc.members);
  n.Num('blocks', sc.blocks);
  n.Num('stored_blocks', sc.storedBlocks);
  n.Num('original_size', sc.origSize);
  if sc.err = LZOP_OK then begin
    n.Num('trailing_bytes', sc.trailing);
    if sc.trailing > 0 then n.Bool('trailing_zero', sc.trailingZero);
  end else begin
    a := n.List('problems');
    a.Str('', PlzoLzopStrError(sc.err) + ' at byte ' + IntToStr(sc.errAt));
  end;
  { what x does }
  a := TInfoNode.Create(ikObject, 'plzo');
  n.Add(a);
  a.Str('command', 'x');
  if (sc.err = LZOP_OK) and (sc.origSize > maxOutput) then begin
    a.Bool('ok', False);
    a.Str('error', 'the original is larger than --max-output');
    line := 'does not extract it: the original (' + IntToStr(sc.origSize) + ' B) is larger than --max-output';
  end else begin
    s.Position := 0;
    rc := LzopExtract(s, nil, maxOutput, written, warn, err);
    a.Bool('ok', rc = LZOP_OK);
    if rc = LZOP_OK then begin
      a.Num('original_size', written);
      line := 'extracts it: ' + IntToStr(written) + ' B';
      if sc.header.flags and $303 = 0 then line := line + ', no checksum to verify (the file has none)'
      else line := line + ', ' + ChecksText(sc.header.flags) + ' of every block verified';
      if warn and LZOP_W_MULTIPART <> 0 then line := line + '; several members, joined';
      if warn and LZOP_W_TRAILING <> 0 then line := line + '; ignores the bytes after its end';
    end else begin
      a.Str('error', err);
      line := 'does not extract it: ' + err;
    end;
  end;
  a.line := line;
  a.Str('summary', line);
end;

{ the lzop header the first MEMBER of a .plpc holds (members = 0: none) }
function PlpcFirstHeader(const st: TPlpcStats; out sc: TLzopScan): Boolean;
var m: TMemoryStream; z: LongWord;
begin
  Result := False;
  if Length(st.firstHeader) = 0 then Exit;
  m := TMemoryStream.Create;
  try
    m.WriteBuffer(st.firstHeader[0], Length(st.firstHeader));
    z := 0; m.WriteBuffer(z, 4);
    m.Position := 0;
    LzopScan(m, sc);
    Result := sc.members = 1;
  finally
    m.Free;
  end;
end;

procedure DescribePlpc(const fileName: string; s: TStream; n: TInfoNode; maxOutput: QWord);
var st: TPlpcStats; sc: TLzopScan; rc: Integer; err, line: string; at: Int64; a: TInfoNode; written: QWord;
begin
  n.Num('size', s.Size);
  rc := PlpcScan(s, st, err, at);
  if st.kind = PLPC_SQUASHFS then begin
    n.Str('format', 'plpc (a squashfs image with its blocks undone)');
    n.Str('squashfs_method', SqfsMethodName(st.sqMethod, st.sqLevel));
  end else
    n.Str('format', 'plpc (an lzop file with its blocks undone)');
  n.Num('version', PLPC_VERSION);
  n.Num('members', st.members);
  n.Num('blocks_undone', st.rebuilt);
  n.Num('undone_size', st.undoneSize);
  n.Num('raw_size', st.rawSize);
  if rc = PLPC_OK then begin
    n.Num('original_size', st.origSize);
    n.Str('original_blake3_128', HashHex(st.hash));
  end;
  if PlpcFirstHeader(st, sc) then begin
    n.Str('lzop_method', MethodName(sc.header.method));
    n.Str('lzop_option', LevelOption(sc.header.method, sc.header.level));
  end;
  if rc <> PLPC_OK then begin
    a := TInfoNode.Create(ikObject, 'damage');
    n.Add(a);
    if at >= 0 then a.Str('', err + ' at byte ' + IntToStr(at)) else a.Str('', err);
  end;
  a := TInfoNode.Create(ikObject, 'plzo');
  n.Add(a);
  a.Str('command', 'x');
  if rc <> PLPC_OK then begin
    a.Bool('ok', False); a.Str('error', err);
    line := 'does not rebuild it: ' + err;
  end else if st.origSize > maxOutput then begin
    a.Bool('ok', False);
    a.Str('error', 'the original is larger than --max-output');
    line := 'does not rebuild it: the original (' + IntToStr(st.origSize) + ' B) is larger than --max-output';
  end else begin
    s.Position := 0;
    rc := PlpcExtract(s, nil, st.origSize, written, err);
    a.Bool('ok', rc = PLPC_OK);
    if rc = PLPC_OK then begin
      a.Num('original_size', written);
      line := 'rebuilds it: ' + PlpcOriginal(st.kind) + ', ' + IntToStr(written) + ' B, its BLAKE3 verified';
    end else begin
      a.Str('error', err);
      line := 'does not rebuild it: ' + err;
    end;
  end;
  a.line := line;
  a.Str('summary', line);
end;

procedure DescribePlc(const fileName: string; s: TStream; n: TInfoNode; maxOutput: QWord);
var st: TPlpcStats; info: TPlcInfo; sc: TLzopScan; rc: Integer; err, line: string; a: TInfoNode; written: QWord;
begin
  n.Str('format', 'plc (a .plpc compressed by lz6)');
  n.Num('size', s.Size);
  rc := PlcScan(s, st, info, err);
  if st.kind = PLPC_SQUASHFS then n.Str('squashfs_method', SqfsMethodName(st.sqMethod, st.sqLevel));
  if info.version >= 0 then n.Num('version', info.version);
  if info.method = PLC_METHOD_LZ6 then n.Str('method', 'lz6')
  else if info.method >= 0 then n.Num('method', info.method);
  if info.level > 0 then n.Num('level', info.level);
  if info.plpcSize > 0 then n.Num('plpc_size', info.plpcSize);
  n.Num('members', st.members);
  n.Num('blocks_undone', st.rebuilt);
  n.Num('undone_size', st.undoneSize);
  n.Num('raw_size', st.rawSize);
  if rc = PLPC_OK then begin
    n.Num('original_size', st.origSize);
    n.Str('original_blake3_128', HashHex(st.hash));
  end;
  if PlpcFirstHeader(st, sc) then begin
    n.Str('lzop_method', MethodName(sc.header.method));
    n.Str('lzop_option', LevelOption(sc.header.method, sc.header.level));
  end;
  if rc <> PLPC_OK then begin
    a := TInfoNode.Create(ikObject, 'damage');
    n.Add(a);
    a.Str('', err);
  end;
  a := TInfoNode.Create(ikObject, 'plzo');
  n.Add(a);
  a.Str('command', 'x');
  if rc <> PLPC_OK then begin
    a.Bool('ok', False); a.Str('error', err);
    line := 'does not rebuild it: ' + err;
  end else if st.origSize > maxOutput then begin
    a.Bool('ok', False);
    a.Str('error', 'the original is larger than --max-output');
    line := 'does not rebuild it: the original (' + IntToStr(st.origSize) + ' B) is larger than --max-output';
  end else begin
    s.Position := 0;
    rc := PlcExtract(s, nil, st.origSize, written, err);
    a.Bool('ok', rc = PLPC_OK);
    if rc = PLPC_OK then begin
      a.Num('original_size', written);
      line := 'rebuilds it: ' + PlpcOriginal(st.kind) + ', ' + IntToStr(written) + ' B, its BLAKE3 verified';
    end else begin
      a.Str('error', err);
      line := 'does not rebuild it: ' + err;
    end;
  end;
  a.line := line;
  a.Str('summary', line);
end;

procedure DescribePlr(const fileName: string; s: TStream; n: TInfoNode; maxOutput: QWord; decode: Boolean);
var info: TPlrInfo; ok: Boolean; err, line: string; a: TInfoNode; written: QWord; rc: Integer;
begin
  n.Str('format', 'plr (an lzop file compressed by lzocm)');
  n.Num('size', s.Size);
  s.Position := 0;
  ok := PlrReadHeader(s, s.Size, info, err);
  if info.version >= 0 then n.Num('version', info.version);
  if info.method = PLR_METHOD_CM then n.Str('method', 'lzocm')
  else if info.method >= 0 then n.Num('method', info.method);
  if info.level > 0 then n.Num('level', info.level);
  if ok then begin
    n.Num('original_size', info.origSize);
    n.Num('stream_size', info.streamSize);
    n.Str('original_blake3_128', HashHex(info.hash));
  end else begin
    a := TInfoNode.Create(ikObject, 'damage');
    n.Add(a);
    a.Str('', err);
  end;
  a := TInfoNode.Create(ikObject, 'plzo');
  n.Add(a);
  a.Str('command', 'x');
  if not ok then begin
    a.Bool('ok', False); a.Str('error', err);
    line := 'does not rebuild it: ' + err;
  end else if not CmBuilt then begin
    a.Bool('ok', False); a.Str('error', 'lzocm is not in this build');
    line := 'does not rebuild it: lzocm is not in this build (built with NOCM=1)';
  end else if info.origSize > maxOutput then begin
    a.Bool('ok', False);
    a.Str('error', 'the original is larger than --max-output');
    line := 'does not rebuild it: the original (' + IntToStr(info.origSize) + ' B) is larger than --max-output';
  end else if not decode then begin
    a.Bool('decoded', False);
    line := 'not decoded (lzocm takes as long to decode as to encode; plzo t checks it)';
  end else begin
    rc := PlrExtract(s, nil, info.origSize, written, err);
    a.Bool('ok', rc = PLPC_OK);
    if rc = PLPC_OK then begin
      a.Num('original_size', written);
      line := 'rebuilds it: the .lzo, ' + IntToStr(written) + ' B, its BLAKE3 verified';
    end else begin
      a.Str('error', err);
      line := 'does not rebuild it: ' + err;
    end;
  end;
  a.line := line;
  a.Str('summary', line);
end;

procedure DescribeOther(const fileName: string; s: TStream; n: TInfoNode; estimate: Boolean;
  const opt: TPlzoLzopOptions);
var a: TInfoNode; r: TCompressResult; null: TNullStream; o: TPlzoLzopOptions; line: string;
begin
  n.Str('format', 'not lzop');
  n.Num('size', s.Size);
  a := TInfoNode.Create(ikObject, 'plzo');
  n.Add(a);
  a.Str('command', 'a');
  case opt.Level of
    1: a.Str('method', MethodName(2));
    2..6: a.Str('method', MethodName(1));
  else a.Str('method', MethodName(3));
  end;
  a.Num('level', opt.Level);
  if not estimate then begin
    a.Bool('estimated', False);
    a.Bool('takes', True);
    line := 'takes it (not estimated: the file is larger than the report''s cap; plzo info does the dry run)';
    a.line := line; a.Str('summary', line);
    Exit;
  end;
  a.Bool('estimated', True);
  null := TNullStream.Create;
  try
    o := opt;
    o.Name := ExtractFileName(fileName);
    s.Position := 0;
    r := LzopCompressV(s, nil, null, o);
  finally
    null.Free;
  end;
  a.Bool('takes', r.ok);
  if not r.ok then begin
    a.Str('error', r.error);
    line := 'refuses it: ' + r.error;
  end else begin
    a.Num('lzo_size', r.outSize);
    if r.inSize > 0 then a.Fixed('ratio_percent', 100 * r.outSize / r.inSize);
    line := 'takes it: ' + a.Find('method').value + ' (-' + IntToStr(opt.Level) + '), ' + IntToStr(r.inSize) +
            ' B -> ' + IntToStr(r.outSize) + ' B';
    if r.inSize > 0 then line := line + ' (' + DotNumber(100 * r.outSize / r.inSize, 2) + '%)';
  end;
  a.line := line;
  a.Str('summary', line);
end;

function DescribeFile(const name: string; showName, estimate: Boolean; const opt: TPlzoLzopOptions;
  maxOutput: QWord): TInfoNode;
var s: TFileStream;
begin
  Result := TInfoNode.Create(ikObject);
  Result.Str('file', name);
  s := TFileStream.Create(name, fmOpenRead or fmShareDenyNone);
  try
    { a bug met here is what a report is for: it goes in the description }
    try
      if IsLzop(s) then DescribeLzop(name, s, Result, showName, maxOutput)
      else if IsPlpc(s) then DescribePlpc(name, s, Result, maxOutput)
      else if IsPlc(s) then DescribePlc(name, s, Result, maxOutput)
      { info decodes a .plr (as long as r took); report does not (showName
        False: the report's) }
      else if IsPlr(s) then DescribePlr(name, s, Result, maxOutput, showName and estimate)
      else DescribeOther(name, s, Result, estimate, opt);
    except
      on e: EStreamError do raise;
      on e: EInOutError do raise;
      on e: EOutOfMemory do raise;
      on e: Exception do Result.Str('internal_error', e.ClassName + ': ' + e.Message);
    end;
  finally
    s.Free;
  end;
end;

end.
