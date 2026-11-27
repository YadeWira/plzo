{ plzo - command-line tool: lzop-compatible .lzo files, built on the plzo units.
  SPDX-License-Identifier: MIT }
program plzo_cli;

{$mode objfpc}{$H+}

uses
  {$IFDEF UNIX} BaseUnix, Unix, {$ENDIF}
  {$IFDEF WINDOWS} Windows, {$ENDIF}
  SysUtils, Classes, DateUtils, Math, plzo;

const
  VERSION = '0.1.0';
  EXIT_OK = 0; EXIT_FILE = 1; EXIT_USAGE = 2; EXIT_BUG = 3;

type
  { a stream that only counts what is written }
  TCountStream = class(TStream)
  public
    Count: Int64;
    function Write(const Buffer; Count_: Longint): Longint; override;
    function Read(var Buffer; Count_: Longint): Longint; override;
  end;

function TCountStream.Write(const Buffer; Count_: Longint): Longint;
begin
  Inc(Count, Count_); Result := Count_;
end;

function TCountStream.Read(var Buffer; Count_: Longint): Longint;
begin
  Result := 0;
end;

var
  optLevel: Integer = 3;
  optForce, optStdout, optKeep, optCrc, optQuiet, optNoVerify: Boolean;
  optFilter: Integer = 0;
  optOut: string = '';
  exitCode_: Integer = EXIT_OK;

procedure Fail(code: Integer; const msg: string);
begin
  WriteLn(StdErr, 'plzo: ', msg);
  if code > exitCode_ then exitCode_ := code;
end;

procedure Usage;
begin
  WriteLn('plzo ', VERSION, ' - LZO compressor compatible with lzop (.lzo files), MIT license');
  WriteLn;
  WriteLn('usage: plzo <command> [options] files...');
  WriteLn('  a  FILE...    compress FILE to FILE.lzo (same format as lzop)');
  WriteLn('  x  FILE.lzo.. decompress');
  WriteLn('  t  FILE.lzo.. test integrity');
  WriteLn('  l  FILE.lzo.. list contents');
  WriteLn('  bench FILE    speed and ratio of every LZO method');
  WriteLn('  selftest      built-in round-trip test of every method');
  WriteLn('  --version');
  WriteLn('options:');
  WriteLn('  -1 .. -9      level, as lzop (1: LZO1X-1(15), 2-6: LZO1X-1, 7-9: LZO1X-999); default 3');
  WriteLn('  -o OUT        output file name (one input only)');
  WriteLn('  -c            write to standard output');
  WriteLn('  -f            overwrite existing files');
  WriteLn('  -k            keep (do not delete) input files (default: kept)');
  WriteLn('  --crc32       CRC-32 instead of Adler-32 checksums');
  WriteLn('  --filter=N    byte delta filter, N = 1..16');
  WriteLn('  --no-verify   do not decompress and compare before writing');
  WriteLn('  -q            quiet');
  WriteLn('exit codes: 0 ok, 1 file error, 2 usage error, 3 bug (please report it)');
end;

{ ---- durable writing: temporary file, flush to disk, rename without overwriting ---- }

procedure SyncFile(fs: TFileStream);
begin
  {$IFDEF UNIX} fpfsync(fs.Handle); {$ENDIF}
  {$IFDEF WINDOWS} FlushFileBuffers(fs.Handle); {$ENDIF}
end;

procedure SyncDir(const dir: string);
{$IFDEF UNIX}
var fd: cint;
begin
  fd := fpOpen(PChar(dir), O_RDONLY);
  if fd >= 0 then begin fpfsync(fd); fpClose(fd); end;
end;
{$ELSE}
begin
end;
{$ENDIF}

function CommitFile(const tmp, dest: string): Boolean;
begin
  if FileExists(dest) then
  begin
    if not optForce then
    begin
      DeleteFile(tmp);
      Fail(EXIT_FILE, dest + ': already exists (use -f to overwrite)');
      exit(False);
    end;
    DeleteFile(dest);
  end;
  Result := RenameFile(tmp, dest);
  if not Result then
  begin
    DeleteFile(tmp);
    Fail(EXIT_FILE, dest + ': cannot rename temporary file');
    exit;
  end;
  SyncDir(ExtractFileDir(ExpandFileName(dest)));
end;

function TempName(const dest: string): string;
begin
  Result := dest + '.plzo-tmp' + IntToStr(GetProcessID);
end;

{ ---- commands ---- }

procedure CmdCompress(const fn: string);
var
  inS: TFileStream; mem, back: TMemoryStream; outS: TFileStream;
  opt: TPlzoLzopOptions; info: TPlzoLzopInfo; rc: Integer; dest, tmp: string;
  age: LongInt;
  {$IFDEF UNIX} st: Stat; {$ENDIF}
begin
  try
    inS := TFileStream.Create(fn, fmOpenRead or fmShareDenyWrite);
  except
    on E: Exception do begin Fail(EXIT_FILE, fn + ': ' + E.Message); exit; end;
  end;
  mem := TMemoryStream.Create; back := TMemoryStream.Create;
  try
    opt := PlzoLzopDefaults(optLevel);
    if optCrc then opt.Checks := [lcCrc32D] else opt.Checks := [lcAdler32D];
    opt.Filter := optFilter;
    opt.Name := ExtractFileName(fn);
    age := FileAge(fn);
    if age <> -1 then opt.MTime := DateTimeToUnix(FileDateToDateTime(age), False);
    {$IFDEF UNIX}
    if FpStat(PChar(fn), st) = 0 then opt.Mode := st.st_mode;  { informational }
    {$ENDIF}
    rc := PlzoLzopWrite(inS, mem, opt);
    if rc <> LZOP_OK then begin Fail(EXIT_BUG, fn + ': compression failed (' + PlzoLzopStrError(rc) + '). This is a bug, please report it.'); exit; end;
    { verify before writing: decompress and compare }
    if not optNoVerify then
    begin
      mem.Position := 0;
      rc := PlzoLzopRead(mem, back, info);
      inS.Position := 0;
      if (rc <> LZOP_OK) or (back.Size <> inS.Size) then
      begin Fail(EXIT_BUG, fn + ': verification failed. This is a bug, please report it.'); exit; end;
      mem.Position := 0; back.Position := 0;
      { compare with the original }
      begin
        inS.Position := 0;
        with TMemoryStream.Create do
        try
          CopyFrom(inS, 0);
          if (Size <> back.Size) or ((Size > 0) and not CompareMem(Memory, back.Memory, Size)) then
          begin Fail(EXIT_BUG, fn + ': verification failed. This is a bug, please report it.'); exit; end;
        finally
          Free;
        end;
      end;
    end;
    if optStdout then
    begin
      with THandleStream.Create(StdOutputHandle) do
      try mem.Position := 0; CopyFrom(mem, mem.Size); finally Free; end;
      exit;
    end;
    if optOut <> '' then dest := optOut else dest := fn + '.lzo';
    tmp := TempName(dest);
    outS := TFileStream.Create(tmp, fmCreate);
    try
      mem.Position := 0; outS.CopyFrom(mem, mem.Size);
      SyncFile(outS);
    finally
      outS.Free;
    end;
    if CommitFile(tmp, dest) and not optQuiet then
      WriteLn(fn, ' -> ', dest, '  ', inS.Size, ' -> ', mem.Size,
        Format('  (%.1f%%)', [100.0 * mem.Size / Max(1, inS.Size)]));
  finally
    inS.Free; mem.Free; back.Free;
  end;
end;

function StripLzo(const fn: string): string;
begin
  if LowerCase(ExtractFileExt(fn)) = '.lzo' then Result := ChangeFileExt(fn, '')
  else if LowerCase(ExtractFileExt(fn)) = '.tzo' then Result := ChangeFileExt(fn, '.tar')
  else Result := fn + '.out';
end;

procedure CmdDecompress(const fn: string; testOnly: Boolean);
var
  inS: TFileStream; outS: TStream; info: TPlzoLzopInfo; rc: Integer; dest, tmp: string;
begin
  try
    inS := TFileStream.Create(fn, fmOpenRead or fmShareDenyWrite);
  except
    on E: Exception do begin Fail(EXIT_FILE, fn + ': ' + E.Message); exit; end;
  end;
  outS := nil; tmp := ''; dest := '';
  try
    if testOnly then outS := TCountStream.Create
    else if optStdout then outS := THandleStream.Create(StdOutputHandle)
    else
    begin
      if optOut <> '' then dest := optOut else dest := StripLzo(fn);
      if FileExists(dest) and not optForce then
      begin Fail(EXIT_FILE, dest + ': already exists (use -f to overwrite)'); exit; end;
      tmp := TempName(dest);
      outS := TFileStream.Create(tmp, fmCreate);
    end;
    rc := PlzoLzopRead(inS, outS, info);
    if rc <> LZOP_OK then
    begin
      Fail(EXIT_FILE, fn + ': ' + PlzoLzopStrError(rc));
      if tmp <> '' then begin FreeAndNil(outS); DeleteFile(tmp); end;
      exit;
    end;
    if info.Warnings <> 0 then
      WriteLn(StdErr, 'plzo: ', fn, ': warning: trailing data or several members');
    if tmp <> '' then
    begin
      SyncFile(TFileStream(outS));
      FreeAndNil(outS);
      if CommitFile(tmp, dest) and not optQuiet then WriteLn(fn, ' -> ', dest);
    end
    else if testOnly and not optQuiet then WriteLn(fn, ': OK');
  finally
    outS.Free; inS.Free;
  end;
end;

procedure CmdList(const fn: string);
var
  inS: TFileStream; cnt: TCountStream; info: TPlzoLzopInfo; rc: Integer; meth: string;
begin
  try
    inS := TFileStream.Create(fn, fmOpenRead or fmShareDenyWrite);
  except
    on E: Exception do begin Fail(EXIT_FILE, fn + ': ' + E.Message); exit; end;
  end;
  cnt := TCountStream.Create;
  try
    rc := PlzoLzopRead(inS, cnt, info);
    if rc <> LZOP_OK then begin Fail(EXIT_FILE, fn + ': ' + PlzoLzopStrError(rc)); exit; end;
    case info.Header.method of
      1: meth := 'LZO1X-1';
      2: meth := 'LZO1X-1(15)';
      3: meth := 'LZO1X-999/' + IntToStr(info.Header.level);
    else meth := 'method ' + IntToStr(info.Header.method);
    end;
    WriteLn(Format('%-14s %12d %12d %6.1f%%  %s  %s', [meth, inS.Size, cnt.Count,
      100.0 * inS.Size / Max(1, cnt.Count), FormatDateTime('yyyy-mm-dd hh:nn',
      UnixToDateTime(info.Header.mtime, False)), fn]));
  finally
    cnt.Free; inS.Free;
  end;
end;

{ ---- bench and selftest ---- }

const
  ALLM: array[0..24] of record m: TPlzoMethod; lv: Integer; end = (
    (m: pm1X_1; lv: 0), (m: pm1X_1_11; lv: 0), (m: pm1X_1_12; lv: 0), (m: pm1X_1_15; lv: 0),
    (m: pm1X_999; lv: 1), (m: pm1X_999; lv: 5), (m: pm1X_999; lv: 8), (m: pm1X_999; lv: 9),
    (m: pm1Y_1; lv: 0), (m: pm1Y_999; lv: 8),
    (m: pm1B; lv: 1), (m: pm1B; lv: 9), (m: pm1B; lv: 99), (m: pm1B; lv: 999),
    (m: pm1C; lv: 1), (m: pm1C; lv: 9), (m: pm1C; lv: 99), (m: pm1C_999; lv: 0),
    (m: pm1; lv: 0), (m: pm1_99; lv: 0), (m: pm1A; lv: 0), (m: pm1A_99; lv: 0),
    (m: pm1F_1; lv: 0), (m: pm1F_999; lv: 0), (m: pm2A_999; lv: 0));

procedure CmdBench(const fn: string);
var
  data, comp, back: array of Byte; n, cl, ol: SizeUInt; k, rc, reps, r: Integer;
  t0, tc, td: QWord; ms: TMemoryStream;
begin
  ms := TMemoryStream.Create;
  try
    try ms.LoadFromFile(fn) except on E: Exception do begin Fail(EXIT_FILE, fn + ': ' + E.Message); exit; end; end;
    n := ms.Size; SetLength(data, n + 1); if n > 0 then Move(ms.Memory^, data[0], n);
  finally
    ms.Free;
  end;
  SetLength(comp, PlzoCompressBound(n)); SetLength(back, n + 1);
  WriteLn(Format('%-14s %10s %8s %10s %10s', ['method', 'size', 'ratio', 'comp MB/s', 'dec MB/s']));
  for k := 0 to High(ALLM) do
  begin
    reps := 1; if n < 8 shl 20 then reps := Max(1, (8 shl 20) div Max(1, n));
    if ALLM[k].lv >= 5 then reps := 1;
    t0 := GetTickCount64;
    for r := 1 to reps do
    begin
      cl := Length(comp);
      rc := PlzoCompress(ALLM[k].m, @data[0], n, @comp[0], cl, ALLM[k].lv);
    end;
    tc := GetTickCount64 - t0;
    if rc <> PLZO_OK then begin Fail(EXIT_BUG, PlzoMethodName(ALLM[k].m, ALLM[k].lv) + ': error ' + IntToStr(rc)); continue; end;
    t0 := GetTickCount64;
    for r := 1 to reps * 4 do
    begin
      ol := n;
      rc := PlzoDecode(PlzoMethodVariant(ALLM[k].m), @comp[0], cl, @back[0], ol);
    end;
    td := GetTickCount64 - t0;
    if (rc <> PLZO_OK) or (ol <> n) or ((n > 0) and not CompareMem(@data[0], @back[0], n)) then
      Fail(EXIT_BUG, PlzoMethodName(ALLM[k].m, ALLM[k].lv) + ': round trip failed. This is a bug, please report it.');
    WriteLn(Format('%-14s %10d %7.2f%% %10.1f %10.1f', [PlzoMethodName(ALLM[k].m, ALLM[k].lv), cl,
      100.0 * cl / Max(1, n), n * reps / 1e6 / Max(0.001, tc / 1000), n * reps * 4 / 1e6 / Max(0.001, td / 1000)]));
  end;
end;

{ same generator and digest as tests/selftest.c, so builds can be compared }
var rs: LongWord;
function Rnd: LongWord;
begin
  rs := rs xor (rs shl 13); rs := rs xor (rs shr 17); rs := rs xor (rs shl 5); Result := rs;
end;

procedure Gen(d: PByte; n: SizeUInt; kind: Integer);
var i: SizeUInt;
begin
  if n = 0 then exit;
  for i := 0 to n - 1 do
    case kind of
      0: d[i] := Byte(Rnd);
      1: if (i > 40) and (Rnd mod 4 <> 0) then d[i] := d[i - 1 - Rnd mod 40] else d[i] := Byte(Rnd mod 26 + Ord('a'));
      2: d[i] := Byte(i div 300);
    else
      if (i > 20000) and (Rnd mod 8 <> 0) then d[i] := d[i - 10000 - Rnd mod 9000] else d[i] := Byte(Rnd mod 7);
    end;
end;

procedure CmdSelftest;
const
  SIZES: array[0..8] of SizeUInt = (0, 1, 5, 31, 32, 100, 4096, 70000, 200000);
  { methods in the order of tests/selftest.c }
  B1: array[0..3] of TPlzoMethod = (pm1X_1, pm1X_1_11, pm1X_1_12, pm1X_1_15);
  LB: array[0..10] of Integer = (1, 2, 3, 4, 5, 6, 7, 8, 9, 99, 999);
  LC: array[0..9] of Integer = (1, 2, 3, 4, 5, 6, 7, 8, 9, 99);
var
  inb, cb, ob: array of Byte; id, kind, si, rc, rd, runs, fails, lv: Integer;
  n, cl, ol: SizeUInt; m: TPlzoMethod; dg, digest: LongWord;
begin
  SetLength(inb, 200000); SetLength(cb, PlzoCompressBound(200000)); SetLength(ob, 200064);
  digest := 1; runs := 0; fails := 0;
  for id := 0 to 43 do
  begin
    lv := 0;
    case id of
      0..3: m := B1[id];
      4: m := pm1Y_1;
      5..13: begin m := pm1X_999; lv := id - 4; end;
      14: begin m := pm1Y_999; lv := 8; end;
      15: m := pm1C_999;
      16: m := pm2A_999;
      17..27: begin m := pm1B; lv := LB[id - 17]; end;
      28..37: begin m := pm1C; lv := LC[id - 28]; end;
      38: m := pm1; 39: m := pm1_99; 40: m := pm1A; 41: m := pm1A_99;
      42: m := pm1F_1;
    else m := pm1F_999;
    end;
    dg := 1;
    for kind := 0 to 3 do
      for si := 0 to High(SIZES) do
      begin
        n := SIZES[si]; cl := Length(cb); ol := n;
        rs := LongWord(2463534242 + kind * 977 + si * 31);
        Gen(@inb[0], n, kind);
        rc := PlzoCompress(m, @inb[0], n, @cb[0], cl, lv);
        rd := PlzoDecode(PlzoMethodVariant(m), @cb[0], cl, @ob[0], ol);
        Inc(runs);
        if (rc <> 0) or (rd <> 0) or (ol <> n) or ((n > 0) and not CompareMem(@inb[0], @ob[0], n)) then
        begin
          Inc(fails); WriteLn('FAIL ', PlzoMethodName(m, lv), ' kind=', kind, ' n=', n, ' rc=', rc, ' drc=', rd);
        end;
        dg := PlzoCrc32(dg, @cb[0], cl);
      end;
    if not optQuiet then WriteLn(Format('%-14s %.8x', [PlzoMethodName(m, lv), dg]));
    digest := PlzoCrc32(digest, @dg, 4);
  end;
  WriteLn(Format('selftest: %d runs, %d failures, digest %.8x', [runs, fails, digest]));
  if fails > 0 then Fail(EXIT_BUG, 'selftest failed. This is a bug, please report it.');
end;

{ ---- main ---- }

var
  cmd, a: string;
  files: TStringList;
  i: Integer;
begin
  if ParamCount = 0 then begin Usage; Halt(EXIT_USAGE); end;
  cmd := ParamStr(1);
  if (cmd = '--version') or (cmd = '-V') then
  begin
    WriteLn('plzo ', VERSION, ' (LZO 2.10 compatible; MIT license)');
    Halt(EXIT_OK);
  end;
  if (cmd = '-h') or (cmd = '--help') or (cmd = 'help') then begin Usage; Halt(EXIT_OK); end;
  files := TStringList.Create;
  i := 2;
  while i <= ParamCount do
  begin
    a := ParamStr(i);
    if (Length(a) = 2) and (a[1] = '-') and (a[2] in ['1'..'9']) then optLevel := Ord(a[2]) - Ord('0')
    else if a = '-f' then optForce := True
    else if a = '-c' then optStdout := True
    else if a = '-k' then optKeep := True
    else if a = '-q' then optQuiet := True
    else if a = '--crc32' then optCrc := True
    else if a = '--no-verify' then optNoVerify := True
    else if Copy(a, 1, 9) = '--filter=' then
    begin
      optFilter := StrToIntDef(Copy(a, 10, 3), -1);
      if (optFilter < 1) or (optFilter > 16) then begin Fail(EXIT_USAGE, 'bad --filter value'); Halt(EXIT_USAGE); end;
    end
    else if a = '-o' then
    begin
      Inc(i); if i > ParamCount then begin Fail(EXIT_USAGE, '-o needs a file name'); Halt(EXIT_USAGE); end;
      optOut := ParamStr(i);
    end
    else if (a <> '') and (a[1] = '-') then begin Fail(EXIT_USAGE, 'unknown option ' + a); Halt(EXIT_USAGE); end
    else files.Add(a);
    Inc(i);
  end;
  if (optOut <> '') and (files.Count > 1) then begin Fail(EXIT_USAGE, '-o works with one input file only'); Halt(EXIT_USAGE); end;
  try
    if cmd = 'selftest' then CmdSelftest
    else
    begin
      if files.Count = 0 then begin Fail(EXIT_USAGE, 'no input files'); Halt(EXIT_USAGE); end;
      for i := 0 to files.Count - 1 do
        if cmd = 'a' then CmdCompress(files[i])
        else if cmd = 'x' then CmdDecompress(files[i], False)
        else if cmd = 't' then CmdDecompress(files[i], True)
        else if cmd = 'l' then CmdList(files[i])
        else if cmd = 'bench' then CmdBench(files[i])
        else begin Fail(EXIT_USAGE, 'unknown command ' + cmd); Halt(EXIT_USAGE); end;
    end;
  except
    on E: Exception do Fail(EXIT_BUG, 'internal error: ' + E.Message + '. This is a bug, please report it.');
  end;
  files.Free;
  Halt(exitCode_);
end.
