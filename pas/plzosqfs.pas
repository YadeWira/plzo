{ Where the LZO blocks of a squashfs 4 image are, for pc (doc/FORMAT-PLPC.md).

  The image's own tables say it: the metadata blocks (inode, directory,
  fragment, id, export and xattr tables), the data blocks the file inodes
  list and the fragment blocks. Nothing here is trusted: every offset is
  checked, and what is missed or wrong only stays as it is in the .plpc,
  because a block is undone only when it recompresses to its own bytes.
  SPDX-License-Identifier: MIT }
unit plzosqfs;

{$I plzocli.inc}
{$ifopt R-}{$fatal plzosqfs: range checks ($R+) are mandatory}{$endif}
{$ifopt Q-}{$fatal plzosqfs: overflow checks ($Q+) are mandatory}{$endif}

interface

uses SysUtils, Classes, plzo;

const
  SQFS_HEAD = 96;
  SQFS_META = 8192;
  SQFS_BLOCK_MAX = 1 shl 20;
  { squashfs's own numbers for its LZO algorithms }
  SQFS_LZO1X_1 = 0;
  SQFS_LZO1X_999 = 4;

type
  TSqfsExtent = record
    off: Int64;          { where the compressed bytes start }
    clen: LongWord;      { how many }
    cap: LongWord;       { the most they may decompress to }
  end;

  TSqfsPlan = record
    method, level: Byte;              { level: 1..9 for LZO1X-999, else 0 }
    ext: array of TSqfsExtent;        { by off, none overlapping another }
    n: SizeInt;
  end;

{ the stream starts with squashfs's magic (its position is kept) }
function IsSquashfs(s: TStream): Boolean;

{ s: the whole image, seekable. False: why in err }
function SqfsReadPlan(s: TStream; out p: TSqfsPlan; out err: string): Boolean;

{ a block compressed as mksquashfs does for this algorithm and level }
function SqfsCompress(method, level: Byte; d: PByte; n: SizeUInt; outp: PByte; var olen: SizeUInt): Integer;

function SqfsMethodName(method, level: Byte): string;

implementation

const
  { the most the inode or directory table may unpack to }
  TABLE_MAX = 1 shl 29;

type
  ESqfs = class(Exception);

  TBytesBuf = record
    b: array of Byte;
    n: SizeInt;
  end;

function IsSquashfs(s: TStream): Boolean;
var m: array[0..3] of Byte; p: Int64;
begin
  p := s.Position;
  Result := (s.Read(m, 4) = 4) and (m[0] = Ord('h')) and (m[1] = Ord('s')) and (m[2] = Ord('q')) and (m[3] = Ord('s'));
  s.Position := p;
end;

function SqfsMethodName(method, level: Byte): string;
begin
  case method of
    0: Result := 'lzo1x_1';
    1: Result := 'lzo1x_1_11';
    2: Result := 'lzo1x_1_12';
    3: Result := 'lzo1x_1_15';
    4: Result := 'lzo1x_999 level ' + IntToStr(level);
  else
    Result := 'unknown';
  end;
end;

function SqfsCompress(method, level: Byte; d: PByte; n: SizeUInt; outp: PByte; var olen: SizeUInt): Integer;
begin
  case method of
    0: Result := PlzoCompress(pm1X_1, d, n, outp, olen);
    1: Result := PlzoCompress(pm1X_1_11, d, n, outp, olen);
    2: Result := PlzoCompress(pm1X_1_12, d, n, outp, olen);
    3: Result := PlzoCompress(pm1X_1_15, d, n, outp, olen);
    4: begin
         if (level < 1) or (level > 9) then Exit(PLZO_E_ERROR);
         Result := PlzoCompress(pm1X_999, d, n, outp, olen, level);
         if Result = PLZO_OK then Result := PlzoOptimize1x(outp, olen, d, n);
       end;
  else
    Result := PLZO_E_ERROR;
  end;
end;

function Le(p: PByte; n: Integer): QWord;
var i: Integer;
begin
  Result := 0;
  for i := n - 1 downto 0 do Result := Result shl 8 or p[i];
end;

procedure ReadAt(s: TStream; off, size: Int64; p: PByte; n: SizeInt);
var k, got: SizeInt;
begin
  if (off < 0) or (n < 0) or (off > size - n) then raise ESqfs.Create('a table points outside the image');
  s.Position := off;
  got := 0;
  while got < n do begin
    k := s.Read(p[got], n - got);
    if k <= 0 then raise ESqfs.Create('could not read it');
    Inc(got, k);
  end;
end;

procedure AddExtent(var p: TSqfsPlan; off: Int64; clen, cap: LongWord);
begin
  if p.n = Length(p.ext) then SetLength(p.ext, p.n * 2 + 1024);
  p.ext[p.n].off := off; p.ext[p.n].clen := clen; p.ext[p.n].cap := cap;
  Inc(p.n);
end;

{ the metadata block at pos, unpacked and appended to t; the next one's pos }
function Meta(s: TStream; size, pos: Int64; var p: TSqfsPlan; var t: TBytesBuf): Int64;
var h: array[0..1] of Byte; c: array[0..SQFS_META - 1] of Byte; n: LongWord; dl: SizeUInt;
begin
  ReadAt(s, pos, size, @h[0], 2);
  n := Le(@h[0], 2) and $7fff;
  if (n = 0) or (n > SQFS_META) then raise ESqfs.Create('damaged metadata block');
  ReadAt(s, pos + 2, size, @c[0], n);
  if t.n > TABLE_MAX - SQFS_META then raise ESqfs.Create('a table is too large');
  if t.n + SQFS_META > Length(t.b) then SetLength(t.b, (t.n + SQFS_META) * 2);
  if h[1] and $80 <> 0 then begin
    Move(c[0], t.b[t.n], n);
    Inc(t.n, n);
  end else begin
    dl := SQFS_META;
    if PlzoDecode(pv1X, @c[0], n, @t.b[t.n], dl) <> PLZO_OK then
      raise ESqfs.Create('a metadata block does not decompress');
    Inc(t.n, dl);
    AddExtent(p, pos + 2, n, SQFS_META);
  end;
  Result := pos + 2 + n;
end;

{ a lookup table: u64 pointers at start to the metadata blocks holding count
  entries of esize bytes; low: the lowest of those blocks above floor }
procedure Lookup(s: TStream; size, start, floor: Int64; count: QWord; esize: Integer;
  var p: TSqfsPlan; var t: TBytesBuf; var low: Int64);
var i, blocks: QWord; h: array[0..7] of Byte; at: QWord;
begin
  if (start < 0) or (count = 0) then Exit;
  blocks := (count * QWord(esize) + SQFS_META - 1) div SQFS_META;
  if blocks > QWord(size) div 8 then raise ESqfs.Create('damaged lookup table');
  i := 0;
  while i < blocks do begin
    ReadAt(s, start + Int64(i) * 8, size, @h[0], 8);
    at := Le(@h[0], 8);
    if at >= QWord(size) then raise ESqfs.Create('damaged lookup table');
    Meta(s, size, Int64(at), p, t);
    if (Int64(at) > floor) and (Int64(at) < low) then low := Int64(at);
    Inc(i);
  end;
end;

{ the data blocks of every file inode; a layout this does not know ends the
  walk, keeping what was found }
procedure Inodes(size: Int64; const t: TBytesBuf; count: LongWord; blockSize: LongWord; var p: TSqfsPlan);
var q: SizeInt; i, k, typ, frag, bw, len: LongWord; start, fsize, nb, j: QWord;

  function Get(n: Integer): QWord;
  begin
    if q > t.n - n then raise ESqfs.Create('cut inode');
    Result := Le(@t.b[q], n);
    Inc(q, n);
  end;

  procedure Skip(n: QWord);
  begin
    if n > QWord(t.n - q) then raise ESqfs.Create('cut inode');
    Inc(q, SizeInt(n));
  end;

begin
  q := 0;
  i := 0;
  try
    while i < count do begin
      typ := Get(2);
      Skip(14);                                   { mode, uid, gid, mtime, number }
      case typ of
        2, 9: begin
          if typ = 2 then begin
            start := Get(4); frag := Get(4); Skip(4); fsize := Get(4);
          end else begin
            start := Get(8); fsize := Get(8); Skip(8 + 4); frag := Get(4); Skip(4 + 4);
          end;
          if fsize > QWord(1) shl 50 then raise ESqfs.Create('damaged inode');
          if frag = $ffffffff then nb := (fsize + blockSize - 1) div blockSize
          else nb := fsize div blockSize;
          if nb > QWord(t.n - q) div 4 then raise ESqfs.Create('cut inode');
          j := 0;
          while j < nb do begin
            bw := Get(4);
            len := bw and $ffffff;
            if len > blockSize then raise ESqfs.Create('damaged block list');
            if start > QWord(size) then raise ESqfs.Create('damaged block list');
            if (len > 0) and (bw and $1000000 = 0) and (start + len <= QWord(size)) then
              AddExtent(p, Int64(start), len, blockSize);
            start := start + len;
            Inc(j);
          end;
        end;
        1: Skip(16);
        8: begin
          Skip(4 + 4 + 4 + 4);
          k := Get(2);                            { index entries }
          Skip(2 + 4);
          while k > 0 do begin
            Skip(8); len := Get(4); Skip(QWord(len) + 1);
            Dec(k);
          end;
        end;
        3, 10: begin
          Skip(4); len := Get(4); Skip(len);
          if typ = 10 then Skip(4);
        end;
        4, 5: Skip(8);
        11, 12: Skip(12);
        6, 7: Skip(4);
        13, 14: Skip(8);
      else
        raise ESqfs.Create('unknown inode');
      end;
      Inc(i);
    end;
  except
    on e: ESqfs do ;                              { the rest stays as it is }
  end;
end;

{ by offset; heapsort, so that no image can make it slow }
procedure SortExtents(var p: TSqfsPlan);
var i, m: SizeInt; x: TSqfsExtent;

  procedure Down(r, n: SizeInt);
  var c: SizeInt; v: TSqfsExtent;
  begin
    v := p.ext[r];
    while 2 * r + 1 < n do begin
      c := 2 * r + 1;
      if (c + 1 < n) and (p.ext[c + 1].off > p.ext[c].off) then Inc(c);
      if p.ext[c].off <= v.off then Break;
      p.ext[r] := p.ext[c];
      r := c;
    end;
    p.ext[r] := v;
  end;

begin
  for i := p.n div 2 - 1 downto 0 do Down(i, p.n);
  for i := p.n - 1 downto 1 do begin
    x := p.ext[0]; p.ext[0] := p.ext[i]; p.ext[i] := x;
    Down(0, i);
  end;
  { files that share data list the same blocks }
  m := 0;
  for i := 0 to p.n - 1 do
    if (m = 0) or (p.ext[i].off >= p.ext[m - 1].off + p.ext[m - 1].clen) then begin
      p.ext[m] := p.ext[i];
      Inc(m);
    end;
  p.n := m;
end;

function SqfsReadPlan(s: TStream; out p: TSqfsPlan; out err: string): Boolean;
var sb: array[0..SQFS_HEAD - 1] of Byte; opt: array[0..9] of Byte; size, pos, low: Int64;
    inodeCount, blockSize, frags, ids, i, bw: LongWord; comp, flags, major: Word;
    idT, xattrT, inodeT, dirT, fragT, expT: Int64; t, fr, other: TBytesBuf;
    xh: array[0..15] of Byte; kv: QWord; xcount: LongWord; start: QWord;

  function Table(at: Integer): Int64;
  var v: QWord;
  begin
    v := Le(@sb[at], 8);
    if v = QWord($ffffffffffffffff) then Exit(-1);
    if v > QWord(size) then raise ESqfs.Create('a table points outside the image');
    Result := Int64(v);
  end;

begin
  p := Default(TSqfsPlan); err := ''; Result := False;
  t := Default(TBytesBuf); fr := Default(TBytesBuf); other := Default(TBytesBuf);
  try
    size := s.Size;
    ReadAt(s, 0, size, @sb[0], SQFS_HEAD);
    inodeCount := Le(@sb[4], 4);
    blockSize := Le(@sb[12], 4);
    frags := Le(@sb[16], 4);
    comp := Le(@sb[20], 2);
    flags := Le(@sb[24], 2);
    ids := Le(@sb[26], 2);
    major := Le(@sb[28], 2);
    if major <> 4 then raise ESqfs.Create('squashfs version ' + IntToStr(major) + ' (plzo reads 4)');
    if comp <> 3 then raise ESqfs.Create('a squashfs image not compressed with LZO (compression ' +
      IntToStr(comp) + '): nothing for plzo to undo');
    if (blockSize < 4096) or (blockSize > SQFS_BLOCK_MAX) then raise ESqfs.Create('damaged superblock');
    idT := Table(48); xattrT := Table(56); inodeT := Table(64); dirT := Table(72);
    fragT := Table(80); expT := Table(88);
    if (inodeT < SQFS_HEAD) or (dirT < inodeT) then raise ESqfs.Create('damaged superblock');

    { mksquashfs's default is LZO1X-999 level 8; anything else is recorded
      in a small uncompressed block after the superblock }
    p.method := SQFS_LZO1X_999; p.level := 8;
    if flags and $400 <> 0 then begin
      ReadAt(s, SQFS_HEAD, size, @opt[0], 10);
      if Le(@opt[0], 2) <> ($8000 or 8) then raise ESqfs.Create('damaged compressor options');
      if Le(@opt[2], 4) > SQFS_LZO1X_999 then raise ESqfs.Create('an LZO algorithm plzo does not know');
      p.method := Le(@opt[2], 4);
      if p.method = SQFS_LZO1X_999 then begin
        if (Le(@opt[6], 4) < 1) or (Le(@opt[6], 4) > 9) then raise ESqfs.Create('damaged compressor options');
        p.level := Le(@opt[6], 4);
      end else
        p.level := 0;
    end;

    { inode table, and the data blocks its files list }
    pos := inodeT;
    while pos < dirT do pos := Meta(s, size, pos, p, t);
    Inodes(size, t, inodeCount, blockSize, p);
    t.n := 0;

    { the other tables; the directory table ends where the first of their
      blocks begins }
    low := size;
    Lookup(s, size, fragT, dirT, frags, 16, p, fr, low);
    if (frags > 0) and (fragT >= 0) then
      for i := 0 to frags - 1 do begin
        if QWord(i + 1) * 16 > QWord(fr.n) then Break;
        start := Le(@fr.b[SizeInt(i) * 16], 8);
        bw := Le(@fr.b[SizeInt(i) * 16 + 8], 4);
        if (bw and $1000000 = 0) and (bw and $ffffff > 0) and (bw and $ffffff <= blockSize) and
           (start <= QWord(size)) and (start + (bw and $ffffff) <= QWord(size)) then
          AddExtent(p, Int64(start), bw and $ffffff, blockSize);
      end;
    Lookup(s, size, idT, dirT, ids, 4, p, other, low);
    Lookup(s, size, expT, dirT, inodeCount, 8, p, other, low);
    if xattrT >= 0 then begin
      ReadAt(s, xattrT, size, @xh[0], 16);
      kv := Le(@xh[0], 8);
      xcount := Le(@xh[8], 4);
      Lookup(s, size, xattrT + 16, dirT, xcount, 16, p, other, low);
      if (kv < QWord(size)) and (xcount > 0) then begin
        if (Int64(kv) > dirT) and (Int64(kv) < low) then low := Int64(kv);
        { the key/value blocks run up to the first block of their index }
        ReadAt(s, xattrT + 16, size, @xh[0], 8);
        pos := Int64(kv);
        while pos < Int64(Le(@xh[0], 8)) do pos := Meta(s, size, pos, p, other);
      end;
    end;
    pos := dirT;
    while pos < low do pos := Meta(s, size, pos, p, t);

    SortExtents(p);
    Result := True;
  except
    on e: ESqfs do err := e.Message;
  end;
end;

end.
