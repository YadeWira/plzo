{ The LZO blocks of a squashfs image, worked on by several threads and given
  back in the order they were handed in, so that the output does not depend
  on the threads.

  The caller fills the slot Fill (the bytes that go before the block in gap,
  the block in src) and calls Start; when Full, and at the end, it takes the
  oldest one with Oldest and frees it with Release. With one thread no thread
  is made: Start does the work itself.
  SPDX-License-Identifier: MIT }
unit plzosqpool;

{$I plzocli.inc}
{$ifopt R-}{$fatal plzosqpool: range checks ($R+) are mandatory}{$endif}
{$ifopt Q-}{$fatal plzosqpool: overflow checks ($Q+) are mandatory}{$endif}

interface

uses SysUtils, Classes, plzo, plzosqfs, plzothread;

const
  SQ_GAP_MAX = 1 shl 20;     { the most bytes a slot carries before its block }
  SQ_MAX_THREADS = 32;

type
  TSqSlot = class
    gap: array of Byte;      { bytes before the block, gapLen of them }
    gapLen: SizeInt;
    src: array of Byte;      { pc: the compressed block; x: its data }
    srcLen: SizeInt;
    cap: LongWord;           { pc: the most the block may unpack to }
    data: array of Byte;     { pc: the block unpacked, dataLen bytes }
    dataLen: SizeUInt;
    re: array of Byte;       { the recompressed block, reLen bytes }
    reLen: SizeUInt;
    ok: Boolean;             { pc: it gives the same bytes; x: it compresses }
    nomem: Boolean;
  private
    go, done: PRTLEvent;
  public
    constructor Create;
    destructor Destroy; override;
  end;

  TSqPool = class
  private
    slots: array of TSqSlot;
    threads: array of TJoinThread;
    head, count, workers: Integer;
    method, level: Byte;
    checking, quit: Boolean;
    procedure Work(s: TSqSlot);
  public
    { aChecking: pc (unpack, recompress, compare); else x (compress) }
    constructor Create(aMethod, aLevel: Byte; aChecking: Boolean; aThreads: Integer);
    destructor Destroy; override;
    function Full: Boolean;
    function Empty: Boolean;
    function Fill: TSqSlot;          { the free slot; only when not Full }
    procedure Start;                 { hands Fill over }
    function Oldest: TSqSlot;        { waits for it; only when not Empty }
    procedure Release;               { Oldest's slot is free again }
  end;

implementation

type
  { worker w takes the slots w, w + workers, ... in turn }
  TSqThread = class(TJoinThread)
  private
    pool: TSqPool;
    first: Integer;
  protected
    procedure Execute; override;
  end;

constructor TSqSlot.Create;
begin
  inherited Create;
  go := RTLEventCreate;
  done := RTLEventCreate;
  SetLength(gap, SQ_GAP_MAX);
  SetLength(src, SQFS_BLOCK_MAX);
  SetLength(re, PlzoCompressBound(SQFS_BLOCK_MAX));
end;

destructor TSqSlot.Destroy;
begin
  if go <> nil then RTLEventDestroy(go);
  if done <> nil then RTLEventDestroy(done);
  inherited Destroy;
end;

procedure TSqThread.Execute;
var i: Integer; s: TSqSlot;
begin
  i := first;
  repeat
    s := pool.slots[i];
    RTLEventWaitFor(s.go);
    if pool.quit then Break;
    pool.Work(s);
    RTLEventSetEvent(s.done);
    i := (i + pool.workers) mod Length(pool.slots);
  until False;
end;

constructor TSqPool.Create(aMethod, aLevel: Byte; aChecking: Boolean; aThreads: Integer);
var i: Integer; t: TSqThread;
begin
  inherited Create;
  method := aMethod; level := aLevel; checking := aChecking;
  if aThreads > SQ_MAX_THREADS then aThreads := SQ_MAX_THREADS;
  if aThreads > 1 then begin
    SetLength(slots, 2 * aThreads);
    workers := aThreads;
  end else begin
    SetLength(slots, 1);
    workers := 0;
  end;
  for i := 0 to High(slots) do begin
    slots[i] := TSqSlot.Create;
    if checking then SetLength(slots[i].data, SQFS_BLOCK_MAX);
  end;
  if workers = 0 then Exit;
  SetLength(threads, workers);
  for i := 0 to workers - 1 do
    try
      t := TSqThread.Create(True);
      t.pool := Self;
      t.first := i;
      threads[i] := t;
    except
      on Exception do begin workers := 0; Break; end;   { EOutOfMemory too }
    end;
  { all or none: a worker's slots are its own }
  if workers = 0 then begin
    for i := 0 to High(threads) do FreeAndNil(threads[i]);
    for i := 1 to High(slots) do FreeAndNil(slots[i]);
    SetLength(slots, 1);
  end else
    for i := 0 to workers - 1 do threads[i].Start;
end;

destructor TSqPool.Destroy;
var i: Integer;
begin
  quit := True;
  for i := 0 to High(slots) do
    if (slots[i] <> nil) and (workers > 0) then RTLEventSetEvent(slots[i].go);
  for i := 0 to High(threads) do
    if threads[i] <> nil then begin
      if workers > 0 then threads[i].Join;
      threads[i].Free;
    end;
  for i := 0 to High(slots) do slots[i].Free;
  inherited Destroy;
end;

procedure TSqPool.Work(s: TSqSlot);
begin
  s.ok := False; s.nomem := False;
  try
    s.reLen := Length(s.re);
    if checking then begin
      s.dataLen := s.cap;
      s.ok := (PlzoDecode(pv1X, @s.src[0], s.srcLen, @s.data[0], s.dataLen) = PLZO_OK) and
              (s.dataLen > 0) and
              (SqfsCompress(method, level, @s.data[0], s.dataLen, @s.re[0], s.reLen) = PLZO_OK) and
              (s.reLen = SizeUInt(s.srcLen)) and CompareMem(@s.re[0], @s.src[0], s.srcLen);
    end else
      s.ok := SqfsCompress(method, level, @s.src[0], s.srcLen, @s.re[0], s.reLen) = PLZO_OK;
  except
    on EOutOfMemory do s.nomem := True;
  end;
end;

function TSqPool.Full: Boolean;
begin
  Result := count = Length(slots);
end;

function TSqPool.Empty: Boolean;
begin
  Result := count = 0;
end;

function TSqPool.Fill: TSqSlot;
begin
  Result := slots[(head + count) mod Length(slots)];
end;

procedure TSqPool.Start;
var s: TSqSlot;
begin
  s := Fill;
  Inc(count);
  if workers > 0 then RTLEventSetEvent(s.go) else Work(s);
end;

function TSqPool.Oldest: TSqSlot;
begin
  Result := slots[head];
  if workers > 0 then RTLEventWaitFor(Result.done);
end;

procedure TSqPool.Release;
begin
  slots[head].gapLen := 0;
  head := (head + 1) mod Length(slots);
  Dec(count);
end;

end.
