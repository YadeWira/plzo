{ .plpc: an lzop file with its LZO blocks undone, rebuilt byte for byte
  (doc/FORMAT-PLPC.md). The body is the stream of zpaq-std's -sa codec
  lzop0 (doc/FORMAT-SA.md, c/plzo_sa.c), between a magic and a trailer
  with the original's size and BLAKE3-128.

    PlpcEncode  pc: reads an lzop file and writes its .plpc. A block is undone
               only when plzo recompresses its data to exactly its bytes;
               everything else is kept as it is (RAW records)
    PlpcDecode  x, t: rebuilds the original, then checks its size and its
               BLAKE3 against the trailer
    PlpcScan    list, info: the records, without recompressing

  All three stream, in bounded memory (one lzop block and its headers).
  SPDX-License-Identifier: MIT }
unit plzoplpc;

{$I plzocli.inc}
{$ifopt R-}{$fatal plzoplpc: range checks ($R+) are mandatory}{$endif}
{$ifopt Q-}{$fatal plzoplpc: overflow checks ($Q+) are mandatory}{$endif}

interface

uses SysUtils, Classes, plzo, plzoblake3, plzosqfs, plzosqpool;

const
  PLPC_MAGIC: array[0..7] of Byte = ($89, Ord('P'), Ord('L'), Ord('P'), $0d, $0a, $1a, $0a);
  PLPC_VERSION = 0;
  { the header: magic, version, then the body's "PZ" 0 1 }
  PLPC_HEAD = 8 + 1 + 4;
  PLPC_TRAILER = 8 + 16;

  PLPC_OK = 0;
  PLPC_E_CORRUPT = -1;   { not a .plpc, or damaged }
  PLPC_E_READ = -2;
  PLPC_E_WRITE = -3;     { the output refused a write }
  PLPC_E_NOMEM = -4;
  PLPC_E_NOTLZOP = -5;   { pc: the input is not an lzop file }
  PLPC_E_INPUT = -6;     { pc: a squashfs image plzo cannot take; why is in st.why }
  { the body's kind }
  PLPC_LZOP = 1;
  PLPC_SQUASHFS = 2;

type
  TPlpcStats = record
    inSize, outSize: QWord;
    members: QWord;
    blocks: QWord;        { the compressed blocks of the lzop file }
    rebuilt: QWord;       { those undone (BLOCK records) }
    undoneSize: QWord;    { their data, as the .plpc holds it }
    rawSize: QWord;       { bytes kept as they are (RAW records) }
    origSize: QWord;      { the original's size (from the trailer: x, t, list) }
    hash: THash16;        { and its BLAKE3-128 }
    firstHeader: TBytes;  { the first member's header, verbatim (lzop) }
    kind: Byte;           { PLPC_LZOP or PLPC_SQUASHFS }
    sqMethod, sqLevel: Byte;   { squashfs: its LZO algorithm and level }
    why: string;          { PLPC_E_INPUT }
  end;

var
  { threads recompressing one squashfs image's blocks (pc, and rebuilding
    it); 1: none is made. The bytes do not depend on it }
  PlpcThreads: Integer = 1;

function IsPlpc(s: TStream): Boolean;

{ pc: inS is an lzop file or a squashfs image (seekable) from its start.
  PLPC_E_NOTLZOP if it is neither. }
function PlpcEncode(inS, outS: TStream; out st: TPlpcStats): Integer;

{ x, t: inS a .plpc from its start; outS gets the original. err: the words
  for a failure. }
function PlpcDecode(inS, outS: TStream; out st: TPlpcStats; out err: string): Integer;

{ list, info: the records and the trailer, nothing recompressed. errAt:
  where a damaged one stops. }
function PlpcScan(inS: TStream; out st: TPlpcStats; out err: string; out errAt: Int64): Integer;

function HashHex(const h: THash16): string;

{ what a body of this kind rebuilds, for messages }
function PlpcOriginal(kind: Byte): string;

implementation

const
  LZOP_BLOCK = 262144;
  LZOP_MAGIC9: array[0..8] of Byte = ($89, $4c, $5a, $4f, $00, $0d, $0a, $1a, $0a);
  HDR_MAX = 65535;          { a MEMBER record's length is a u16 }
  RAW_MAX = 1 shl 24;       { RAW records are cut at 16 MiB }
  BUF_SIZE = (1 shl 20) + 4096;   { holds a member header, or a block and its headers }

type
  EPlpcStop = class(Exception)
  public
    code: Integer;
    constructor Make(c: Integer; const msg: string);
  end;

constructor EPlpcStop.Make(c: Integer; const msg: string);
begin
  inherited Create(msg);
  code := c;
end;

function HashHex(const h: THash16): string;
var i: Integer;
begin
  Result := '';
  for i := 0 to 15 do Result := Result + LowerCase(IntToHex(h[i], 2));
end;

function PlpcOriginal(kind: Byte): string;
begin
  if kind = PLPC_SQUASHFS then Result := 'the squashfs image' else Result := 'the .lzo';
end;

{ ---------- a read buffer: what the parsers look ahead into ---------- }

type
  TInBuf = record
    s: TStream;
    buf: array of Byte;
    pos, len: SizeInt;
    eof: Boolean;
    total: QWord;               { bytes read from s }
    consumed: QWord;            { bytes the parser took }
    hashIn: Boolean;            { pc: the original goes through the hash as it is read }
    h: TBlake3;
  end;

procedure IbInit(var b: TInBuf; s: TStream; hashIn: Boolean);
begin
  b.s := s; SetLength(b.buf, BUF_SIZE); b.pos := 0; b.len := 0; b.eof := False;
  b.total := 0; b.consumed := 0; b.hashIn := hashIn;
  if hashIn then b.h.Init;
end;

{ at least need bytes ahead, unless the input ends first; the number there }
function IbFill(var b: TInBuf; need: SizeInt): SizeInt;
var k: SizeInt;
begin
  if need > Length(b.buf) then need := Length(b.buf);
  if b.len - b.pos < need then begin
    if b.pos > 0 then begin
      if b.len > b.pos then Move(b.buf[b.pos], b.buf[0], b.len - b.pos);
      b.len := b.len - b.pos; b.pos := 0;
    end;
    while (b.len < need) and not b.eof do begin
      try
        k := b.s.Read(b.buf[b.len], Length(b.buf) - b.len);
      except
        on e: EOutOfMemory do raise;
        on e: Exception do raise EPlpcStop.Make(PLPC_E_READ, 'could not read it: ' + e.Message);
      end;
      if k <= 0 then b.eof := True
      else begin
        if b.hashIn then b.h.Update(b.buf[b.len], k);
        Inc(b.len, k); Inc(b.total, k);
      end;
    end;
  end;
  Result := b.len - b.pos;
end;

function IbPtr(var b: TInBuf): PByte; inline;
begin
  Result := @b.buf[b.pos];
end;

procedure IbSkip(var b: TInBuf; n: SizeInt);
begin
  Inc(b.pos, n); Inc(b.consumed, n);
end;

{ ---------- the output ---------- }

type
  TOut = record
    s: TStream;
    count: QWord;
    hashOut: Boolean;           { x: the original goes through the hash as it is written }
    h: TBlake3;
  end;

procedure OutPut(var o: TOut; p: PByte; n: SizeInt);
begin
  if n <= 0 then Exit;
  if o.s <> nil then
    if o.s.Write(p^, n) <> n then raise EPlpcStop.Make(PLPC_E_WRITE, 'could not write it');
  if o.hashOut then o.h.Update(p^, n);
  Inc(o.count, n);
end;

procedure Out8(var o: TOut; v: Byte);
begin
  OutPut(o, @v, 1);
end;

procedure OutLE(var o: TOut; v: QWord; n: Integer);
var c: array[0..7] of Byte; i: Integer;
begin
  for i := 0 to n - 1 do begin c[i] := Byte(v); v := v shr 8; end;
  OutPut(o, @c[0], n);
end;

function Be16(p: PByte): LongWord; inline;
begin
  Result := LongWord(p[0]) shl 8 or p[1];
end;

function Be32(p: PByte): LongWord; inline;
begin
  Result := LongWord(p[0]) shl 24 or LongWord(p[1]) shl 16 or LongWord(p[2]) shl 8 or p[3];
end;

function Le(p: PByte; n: Integer): QWord;
var i: Integer;
begin
  Result := 0;
  for i := n - 1 downto 0 do Result := Result shl 8 or p[i];
end;

{ ---------- lzop ---------- }

{ an lzop member header at p[0..n): its length (magic to header checksum,
  and the extra field), or 0 if it is not one plzo reads (the same walk as
  c/plzo_sa.c) }
function LzopHeaderLen(p: PByte; n: SizeInt; out method, level: Byte; out flags: LongWord): SizeInt;
var i: SizeInt; version, el: LongWord;
begin
  Result := 0; method := 0; level := 0; flags := 0;
  if (n < 9 + 16) or not CompareMem(p, @LZOP_MAGIC9[0], 9) then Exit;
  i := 9;
  version := Be16(p + i); Inc(i, 2);
  if version < $0900 then Exit;
  Inc(i, 2);                                    { lib version }
  if version >= $0940 then Inc(i, 2);           { version needed }
  if i + 2 > n then Exit;
  method := p[i]; Inc(i);
  if version >= $0940 then begin level := p[i]; Inc(i); end;
  if i + 4 > n then Exit;
  flags := Be32(p + i); Inc(i, 4);
  if flags and $800 <> 0 then Inc(i, 4);        { filter }
  Inc(i, 8);                                    { mode, mtime low }
  if version >= $0940 then Inc(i, 4);           { mtime high }
  if i + 1 > n then Exit;
  i := i + 1 + p[i];                            { name }
  Inc(i, 4);                                    { header checksum }
  if i > n then Exit;
  if flags and $40 <> 0 then begin              { extra field }
    if i + 4 > n then Exit;
    el := Be32(p + i);
    if (QWord(el) > QWord(n - i - 4)) or (QWord(n - i - 4) - el < 4) then Exit;
    i := i + 4 + SizeInt(el) + 4;
  end;
  Result := i;
end;

{ which compressed blocks plzo can rebuild: lzop's three methods }
function Covered(method, level: Byte): Boolean;
begin
  Result := (method = 1) or (method = 2) or ((method = 3) and (level >= 1) and (level <= 9));
end;

{ a block compressed as lzop does for this method and level }
function BlockCompress(d: PByte; n: SizeUInt; outp: PByte; var olen: SizeUInt; method, level: Byte): Integer;
begin
  case method of
    1: Result := PlzoCompress(pm1X_1, d, n, outp, olen);
    2: Result := PlzoCompress(pm1X_1_15, d, n, outp, olen);
    3: begin
         if (level < 1) or (level > 9) then Exit(PLZO_E_ERROR);
         Result := PlzoCompress(pm1X_999, d, n, outp, olen, level);
         if Result = PLZO_OK then Result := PlzoOptimize1x(outp, olen, d, n);
       end;
  else
    Result := PLZO_E_ERROR;
  end;
end;

function IsPlpc(s: TStream): Boolean;
var m: array[0..7] of Byte; p: Int64;
begin
  p := s.Position;
  Result := (s.Read(m, 8) = 8) and CompareMem(@m[0], @PLPC_MAGIC[0], 8);
  s.Position := p;
end;

{ ---------- r ---------- }

{ a squashfs image: its compressed blocks undone, the rest as it is }
function SqfsEncode(inS, outS: TStream; out st: TPlpcStats): Integer;
var ib: TInBuf; o: TOut; plan: TSqfsPlan; raw: array of Byte; rawLen, i, k, n: SizeInt;
    hash: THash16; why: string; pool: TSqPool; sl: TSqSlot; gap: QWord;

  procedure FlushRaw;
  begin
    if rawLen = 0 then Exit;
    Out8(o, 3); OutLE(o, rawLen, 4); OutPut(o, @raw[0], rawLen);
    Inc(st.rawSize, rawLen);
    rawLen := 0;
  end;

  { bytes that go as they are: RAW records of RAW_MAX, whatever the pieces }
  procedure AddRaw(p: PByte; len: SizeInt);
  var c: SizeInt;
  begin
    while len > 0 do begin
      c := len;
      if c > RAW_MAX - rawLen then c := RAW_MAX - rawLen;
      Move(p^, raw[rawLen], c);
      Inc(rawLen, c); Inc(p, c); Dec(len, c);
      if rawLen = RAW_MAX then FlushRaw;
    end;
  end;

  procedure EmitOldest;
  var x: TSqSlot;
  begin
    x := pool.Oldest;
    if x.nomem then raise EPlpcStop.Make(PLPC_E_NOMEM, 'out of memory');
    AddRaw(@x.gap[0], x.gapLen);
    if x.ok then begin
      FlushRaw;
      Out8(o, 4); OutLE(o, x.dataLen, 4); OutPut(o, @x.data[0], x.dataLen);
      Inc(st.rebuilt); Inc(st.undoneSize, x.dataLen);
    end else
      AddRaw(@x.src[0], x.srcLen);
    pool.Release;
  end;

  procedure Drain;
  begin
    while not pool.Empty do EmitOldest;
    sl := pool.Fill;
    AddRaw(@sl.gap[0], sl.gapLen);
    sl.gapLen := 0;
  end;

  { the input up to offset upto (or its end) goes as it is, after the blocks
    handed over }
  procedure KeepRawTo(upto: QWord);
  var c: SizeInt;
  begin
    while ib.consumed < upto do begin
      c := IbFill(ib, 65536);
      if c = 0 then Exit;
      if QWord(c) > upto - ib.consumed then c := SizeInt(upto - ib.consumed);
      AddRaw(IbPtr(ib), c);
      IbSkip(ib, c);
    end;
  end;

begin
  st := Default(TPlpcStats);
  st.kind := PLPC_SQUASHFS;
  o := Default(TOut); o.s := outS;
  pool := nil;
  try
    try
      if not SqfsReadPlan(inS, plan, why) then begin st.why := why; Exit(PLPC_E_INPUT); end;
      st.sqMethod := plan.method; st.sqLevel := plan.level;
      inS.Position := 0;
      IbInit(ib, inS, True);
      SetLength(raw, RAW_MAX);
      rawLen := 0;
      pool := TSqPool.Create(plan.method, plan.level, True, PlpcThreads);
      OutPut(o, @PLPC_MAGIC[0], 8); Out8(o, PLPC_VERSION);
      Out8(o, Ord('P')); Out8(o, Ord('Z')); Out8(o, 0); Out8(o, PLPC_SQUASHFS);
      Out8(o, plan.method); Out8(o, plan.level);
      for i := 0 to plan.n - 1 do begin
        if pool.Full then EmitOldest;
        sl := pool.Fill;
        { a short gap travels with the block; a long one waits its turn }
        gap := 0;
        if plan.ext[i].off > ib.consumed then gap := plan.ext[i].off - ib.consumed;
        if gap > SQ_GAP_MAX then begin
          Drain;
          KeepRawTo(plan.ext[i].off);
          sl := pool.Fill;
        end else
          while ib.consumed < plan.ext[i].off do begin
            n := IbFill(ib, 65536);
            if n = 0 then Break;
            if QWord(n) > plan.ext[i].off - ib.consumed then n := SizeInt(plan.ext[i].off - ib.consumed);
            Move(IbPtr(ib)^, sl.gap[sl.gapLen], n);
            Inc(sl.gapLen, n); IbSkip(ib, n);
          end;
        k := plan.ext[i].clen;
        if IbFill(ib, k) < k then Break;
        Inc(st.blocks);
        Move(IbPtr(ib)^, sl.src[0], k);
        sl.srcLen := k; sl.cap := plan.ext[i].cap;
        IbSkip(ib, k);
        pool.Start;
      end;
      Drain;
      KeepRawTo(High(QWord));
      FlushRaw;
      Out8(o, 0);
      hash := ib.h.Final;
      OutLE(o, ib.total, 8); OutPut(o, @hash[0], 16);
      st.inSize := ib.total; st.outSize := o.count;
      st.origSize := ib.total; st.hash := hash;
      Result := PLPC_OK;
    except
      on e: EPlpcStop do Result := e.code;
      on e: EOutOfMemory do Result := PLPC_E_NOMEM;
    end;
  finally
    pool.Free;
  end;
end;

function PlpcEncode(inS, outS: TStream; out st: TPlpcStats): Integer;
var ib: TInBuf; o: TOut; raw, ud, re: array of Byte; rawLen: SizeInt;
    avail, hl, hdr, nck, nckD, nckC: SizeInt; method, level: Byte; flags, ulen, clen: LongWord;
    dl, rl: SizeUInt; cover, restRaw, first: Boolean; hash: THash16;

  procedure FlushRaw;
  begin
    if rawLen = 0 then Exit;
    Out8(o, 3); OutLE(o, rawLen, 4); OutPut(o, @raw[0], rawLen);
    Inc(st.rawSize, rawLen);
    rawLen := 0;
  end;

  { the next n bytes of the input go as they are }
  procedure KeepRaw(n: SizeInt);
  var k: SizeInt;
  begin
    while n > 0 do begin
      k := n;
      if k > RAW_MAX - rawLen then k := RAW_MAX - rawLen;
      Move(IbPtr(ib)^, raw[rawLen], k);
      Inc(rawLen, k); IbSkip(ib, k); Dec(n, k);
      if rawLen = RAW_MAX then FlushRaw;
    end;
  end;

begin
  if IsSquashfs(inS) then Exit(SqfsEncode(inS, outS, st));
  st := Default(TPlpcStats);
  st.kind := PLPC_LZOP;
  raw := nil; ud := nil; re := nil;
  IbInit(ib, inS, True);
  o := Default(TOut); o.s := outS;
  try
    try
      SetLength(raw, RAW_MAX); SetLength(ud, LZOP_BLOCK); SetLength(re, PlzoCompressBound(LZOP_BLOCK));
      rawLen := 0;
      avail := IbFill(ib, HDR_MAX);
      if LzopHeaderLen(IbPtr(ib), avail, method, level, flags) = 0 then
        raise EPlpcStop.Make(PLPC_E_NOTLZOP, 'not an lzop file');
      OutPut(o, @PLPC_MAGIC[0], 8); Out8(o, PLPC_VERSION);
      Out8(o, Ord('P')); Out8(o, Ord('Z')); Out8(o, 0); Out8(o, 1);
      restRaw := False; first := True;
      while not restRaw do begin
        avail := IbFill(ib, HDR_MAX);
        if avail = 0 then Break;
        hl := LzopHeaderLen(IbPtr(ib), avail, method, level, flags);
        if (hl = 0) or (hl > HDR_MAX) then Break;     { not a member: the rest as it is }
        FlushRaw;
        Out8(o, 1); OutLE(o, hl, 2); OutPut(o, IbPtr(ib), hl);
        if first then begin
          SetLength(st.firstHeader, hl); Move(IbPtr(ib)^, st.firstHeader[0], hl); first := False;
        end;
        IbSkip(ib, hl);
        Inc(st.members);
        nckD := Ord(flags and $1 <> 0) + Ord(flags and $100 <> 0);
        nckC := Ord(flags and $2 <> 0) + Ord(flags and $200 <> 0);
        cover := Covered(method, level);
        repeat                                        { its blocks }
          avail := IbFill(ib, 8 + 16 + LZOP_BLOCK);
          if avail < 4 then begin restRaw := True; Break; end;
          ulen := Be32(IbPtr(ib));
          if ulen = 0 then begin KeepRaw(4); Break; end;   { the end marker }
          if avail < 8 then begin restRaw := True; Break; end;
          clen := Be32(IbPtr(ib) + 4);
          if (ulen > LZOP_BLOCK) or (clen = 0) or (clen > ulen) then begin restRaw := True; Break; end;
          nck := nckD;
          if clen < ulen then nck := nck + nckC;
          hdr := 8 + 4 * nck;
          if (avail < hdr) or (avail - hdr < SizeInt(clen)) then begin restRaw := True; Break; end;
          if clen < ulen then begin
            Inc(st.blocks);
            dl := ulen; rl := Length(re);
            if cover and (PlzoDecode(pv1X, IbPtr(ib) + hdr, clen, @ud[0], dl) = PLZO_OK) and (dl = ulen) and
               (BlockCompress(@ud[0], ulen, @re[0], rl, method, level) = PLZO_OK) and
               (rl = clen) and CompareMem(@re[0], IbPtr(ib) + hdr, clen) then begin
              FlushRaw;
              Out8(o, 2); OutLE(o, ulen, 4); Out8(o, nck);
              OutPut(o, IbPtr(ib) + 8, 4 * nck);
              OutPut(o, @ud[0], ulen);
              Inc(st.rebuilt); Inc(st.undoneSize, ulen);
              IbSkip(ib, hdr + SizeInt(clen));
              Continue;
            end;
          end;
          KeepRaw(hdr + SizeInt(clen));               { stored, or not rebuilt }
        until False;
      end;
      { what is left: not a member, or a member cut short }
      repeat
        avail := IbFill(ib, BUF_SIZE);
        if avail = 0 then Break;
        KeepRaw(avail);
      until False;
      FlushRaw;
      Out8(o, 0);
      hash := ib.h.Final;
      OutLE(o, ib.total, 8); OutPut(o, @hash[0], 16);
      st.inSize := ib.total; st.outSize := o.count;
      st.origSize := ib.total; st.hash := hash;
      Result := PLPC_OK;
    except
      on e: EPlpcStop do Result := e.code;
      on e: EOutOfMemory do Result := PLPC_E_NOMEM;
    end;
  finally
    raw := nil; ud := nil; re := nil;
  end;
end;

{ ---------- x, t, list, info ---------- }

{ the records of a .plpc; rebuild: x and t (outp gets the original), or
  list and info (nothing recompressed, nothing written) }
function Walk(inS, outS: TStream; rebuild: Boolean; out st: TPlpcStats; out err: string;
  out errAt: Int64): Integer;
var ib: TInBuf; o: TOut; re: array of Byte; pool: TSqPool; sl: TSqSlot; avail, hl, k: SizeInt; tag, method, level, nck: Byte;
    flags, ulen: LongWord; kind: Byte; n: QWord; rl: SizeUInt; h8: array[0..7] of Byte; got: THash16; haveMember: Boolean;

  procedure Bad(const why: string);
  begin
    errAt := ib.consumed;
    raise EPlpcStop.Make(PLPC_E_CORRUPT, why);
  end;

  procedure Need(k: SizeInt; const what: string);
  begin
    if IbFill(ib, k) < k then Bad('cut short in ' + what);
  end;

  { squashfs: the oldest block handed over, with what came before it }
  procedure EmitOldest;
  var x: TSqSlot;
  begin
    x := pool.Oldest;
    if x.nomem then raise EPlpcStop.Make(PLPC_E_NOMEM, 'out of memory');
    OutPut(o, @x.gap[0], x.gapLen);
    if not x.ok then Bad('a block that does not compress');
    OutPut(o, @x.re[0], x.reLen);
    pool.Release;
  end;

  procedure Drain;
  var x: TSqSlot;
  begin
    if pool = nil then Exit;
    while not pool.Empty do EmitOldest;
    x := pool.Fill;
    OutPut(o, @x.gap[0], x.gapLen);
    x.gapLen := 0;
  end;

begin
  st := Default(TPlpcStats); err := ''; errAt := -1;
  re := nil; pool := nil;
  IbInit(ib, inS, False);
  o := Default(TOut); o.s := outS; o.hashOut := rebuild;
  if rebuild then o.h.Init;
  method := 0; level := 0; haveMember := False;
  try
    try
      if rebuild then SetLength(re, PlzoCompressBound(LZOP_BLOCK));
      avail := IbFill(ib, PLPC_HEAD);
      if (avail < 8) or not CompareMem(IbPtr(ib), @PLPC_MAGIC[0], 8) then Bad('not a .plpc file');
      if (avail < PLPC_HEAD) then Bad('cut short in its header');
      if IbPtr(ib)[8] <> PLPC_VERSION then
        Bad('a .plpc of version ' + IntToStr(IbPtr(ib)[8]) + ', which this plzo does not read');
      if (IbPtr(ib)[9] <> Ord('P')) or (IbPtr(ib)[10] <> Ord('Z')) or (IbPtr(ib)[11] <> 0) then
        Bad('damaged header');
      kind := IbPtr(ib)[12];
      if (kind <> PLPC_LZOP) and (kind <> PLPC_SQUASHFS) then
        Bad('a .plpc of kind ' + IntToStr(kind) + ', which this plzo does not read');
      st.kind := kind;
      IbSkip(ib, PLPC_HEAD);
      if kind = PLPC_SQUASHFS then begin
        Need(2, 'its header');
        method := IbPtr(ib)[0]; level := IbPtr(ib)[1];
        if (method > SQFS_LZO1X_999) or ((method = SQFS_LZO1X_999) <> (level <> 0)) or (level > 9) then
          Bad('damaged header');
        st.sqMethod := method; st.sqLevel := level;
        IbSkip(ib, 2);
        if rebuild then pool := TSqPool.Create(method, level, False, PlpcThreads);
      end;
      repeat
        Need(1, 'its records');
        tag := IbPtr(ib)^;
        case tag of
          0: begin
               Drain;
               IbSkip(ib, 1);
               Break;
             end;
          1: begin
               if kind <> PLPC_LZOP then Bad('damaged: a record of another kind');
               Need(3, 'a member header');
               hl := Le(IbPtr(ib) + 1, 2);
               Need(3 + hl, 'a member header');
               if LzopHeaderLen(IbPtr(ib) + 3, hl, method, level, flags) <> hl then Bad('damaged member header');
               if not haveMember then begin
                 SetLength(st.firstHeader, hl); Move((IbPtr(ib) + 3)^, st.firstHeader[0], hl);
               end;
               haveMember := True;
               Inc(st.members);
               OutPut(o, IbPtr(ib) + 3, hl);
               IbSkip(ib, 3 + hl);
             end;
          2: begin
               Need(6, 'a block');
               ulen := LongWord(Le(IbPtr(ib) + 1, 4)); nck := IbPtr(ib)[5];
               if not haveMember or (ulen = 0) or (ulen > LZOP_BLOCK) or (nck > 4) then Bad('damaged block record');
               Need(6 + 4 * nck + SizeInt(ulen), 'a block');
               Inc(st.blocks); Inc(st.rebuilt); Inc(st.undoneSize, ulen);
               if rebuild then begin
                 rl := Length(re);
                 if (BlockCompress(IbPtr(ib) + 6 + 4 * nck, ulen, @re[0], rl, method, level) <> PLZO_OK) or
                    (rl >= ulen) then Bad('a block that does not compress as its member says');
                 h8[0] := Byte(ulen shr 24); h8[1] := Byte(ulen shr 16); h8[2] := Byte(ulen shr 8); h8[3] := Byte(ulen);
                 h8[4] := Byte(rl shr 24); h8[5] := Byte(rl shr 16); h8[6] := Byte(rl shr 8); h8[7] := Byte(rl);
                 OutPut(o, @h8[0], 8);
                 OutPut(o, IbPtr(ib) + 6, 4 * nck);
                 OutPut(o, @re[0], rl);
               end;
               IbSkip(ib, 6 + 4 * nck + SizeInt(ulen));
             end;
          4: begin
               if kind <> PLPC_SQUASHFS then Bad('damaged: a record of another kind');
               Need(5, 'a block');
               ulen := LongWord(Le(IbPtr(ib) + 1, 4));
               if (ulen = 0) or (ulen > SQFS_BLOCK_MAX) then Bad('damaged block record');
               Need(5 + SizeInt(ulen), 'a block');
               Inc(st.blocks); Inc(st.rebuilt); Inc(st.undoneSize, ulen);
               if rebuild then begin
                 if pool.Full then EmitOldest;
                 sl := pool.Fill;
                 Move((IbPtr(ib) + 5)^, sl.src[0], ulen);
                 sl.srcLen := ulen;
                 pool.Start;
               end;
               IbSkip(ib, 5 + SizeInt(ulen));
             end;
          3: begin
               Need(5, 'a raw record');
               n := Le(IbPtr(ib) + 1, 4);
               IbSkip(ib, 5);
               Inc(st.rawSize, n);
               sl := nil;
               if rebuild and (pool <> nil) then begin
                 { a short one travels with the next block }
                 if pool.Full then EmitOldest;
                 sl := pool.Fill;
                 if n > QWord(SQ_GAP_MAX - sl.gapLen) then begin
                   Drain;
                   sl := nil;
                 end;
               end;
               while n > 0 do begin
                 avail := IbFill(ib, BUF_SIZE);
                 if avail = 0 then Bad('cut short in a raw record');
                 k := avail;
                 if QWord(k) > n then k := SizeInt(n);
                 if sl <> nil then begin
                   Move(IbPtr(ib)^, sl.gap[sl.gapLen], k);
                   Inc(sl.gapLen, k);
                 end else if rebuild then OutPut(o, IbPtr(ib), k);
                 IbSkip(ib, k); Dec(n, k);
               end;
             end;
        else
          Bad('damaged: an unknown record (' + IntToStr(tag) + ')');
        end;
      until False;
      Need(PLPC_TRAILER, 'its trailer');
      st.origSize := Le(IbPtr(ib), 8);
      Move((IbPtr(ib) + 8)^, st.hash[0], 16);
      IbSkip(ib, PLPC_TRAILER);
      if IbFill(ib, 1) > 0 then Bad('bytes after its end');
      st.inSize := ib.consumed;
      st.outSize := o.count;
      if rebuild then begin
        if o.count <> st.origSize then begin
          errAt := -1;
          raise EPlpcStop.Make(PLPC_E_CORRUPT, 'it rebuilds ' + IntToStr(o.count) + ' B, not the ' +
                IntToStr(st.origSize) + ' B its trailer says');
        end;
        got := o.h.Final;
        if not CompareMem(@got[0], @st.hash[0], 16) then begin
          errAt := -1;
          raise EPlpcStop.Make(PLPC_E_CORRUPT, 'what it rebuilds does not match its BLAKE3');
        end;
      end;
      Result := PLPC_OK;
    except
      on e: EPlpcStop do begin Result := e.code; err := e.Message; end;
      on e: EOutOfMemory do begin Result := PLPC_E_NOMEM; err := 'out of memory'; end;
    end;
  finally
    pool.Free;
    re := nil;
    st.inSize := ib.consumed;
    st.outSize := o.count;
  end;
end;

function PlpcDecode(inS, outS: TStream; out st: TPlpcStats; out err: string): Integer;
var at: Int64;
begin
  Result := Walk(inS, outS, True, st, err, at);
  if (Result = PLPC_E_CORRUPT) and (at >= 0) then err := err + ' (at byte ' + IntToStr(at) + ')';
end;

function PlpcScan(inS: TStream; out st: TPlpcStats; out err: string; out errAt: Int64): Integer;
begin
  Result := Walk(inS, nil, False, st, err, errAt);
end;

end.
