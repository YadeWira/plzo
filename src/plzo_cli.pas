{ The plzo command: files to lzop's .lzo format and back, with the
  pack-algorithm family's switches (doc/CLI.md). The machinery (durable
  writes, signals, the committer, -th, Windows names) comes from PJA's
  pjacli.pas (MIT, same author), stripped of JPEG.

    plzo a [options] FILE...     compress:  notes.txt -> notes.txt.lzo (lzop's format)
    plzo pc [options] FILE...    precompress: x.lzo -> x.lzo.plpc (its LZO blocks undone)
    plzo rr [options] FILE...    x.lzo -> x.lzo.plc (its .plpc, compressed by lz6)
    plzo r [options] FILE...     x.lzo -> x.lzo.plr (compressed as it is by lzocm)
    plzo x [options] FILE...     extract:   notes.txt.lzo -> notes.txt
    plzo list FILE...            what each .lzo holds
    plzo t FILE...               test each .lzo: extract and verify, write nothing
    plzo info FILE...            the structure of each file, and what plzo does with it
    plzo report [FILE]           a bug report, and a link to open an issue with it
    plzo bench FILE...           how fast this machine runs a, a --no-verify and x
    plzo selftest                every method of the library, and the container
    plzo --version               the build and the system

  Nothing is written under an output's name unless it verified: `a` reads
  its .lzo back and compares it with the input, `x` checks every checksum
  the .lzo has. An existing output is only replaced with -f.
  SPDX-License-Identifier: MIT }
program plzo_cli;

{$I plzocli.inc}
{$ifopt R-}{$fatal plzo_cli: range checks ($R+) are mandatory}{$endif}
{$ifopt Q-}{$fatal plzo_cli: overflow checks ($Q+) are mandatory}{$endif}

uses
  {$ifdef UNIX} cthreads, BaseUnix, {$endif}
  {$ifdef MSWINDOWS} Windows, {$endif}
  SysUtils, Classes, plzo, plzofs, plzothread, plzostage, plzoinfo, plzosysinfo, plzotool, plzoreport,
  plzobench, plzoselftest, plzoconsole, plzo1x, plzoplpc, plzosqfs, plzoplc, plzolz6, plzoplr, plzocm, plzocpu;

const
  { x refuses an original declared above this by default (--max-output) }
  DEFAULT_MAX_OUTPUT = QWord(4) shl 30;

type
  TCommand = (cmNone, cmCompress, cmPrecompress, cmRR, cmRecompress, cmExtract, cmList, cmTest, cmInfo, cmReport, cmBench, cmSelftest);

var
  command: TCommand;
  inputs: TStringList;
  outArg: string;
  outDir: string;
  force, keepCorrupt, dryRun, quiet, noVerify, cleanTemps: Boolean;
  threads: Integer;
  stats, jsonOut, withFile, methods: Boolean;
  runs: Integer;
  runsGiven, thGiven, maxGiven, lzoOptGiven, estimate: Boolean;
  { a's options: -1..-9, --crc32, --filter }
  level: Integer;
  rrLevel: Integer;          { rr: lz6's level }
  cmLevel: Integer;          { r: lzocm's level }
  crc32, filterGiven: Boolean;
  filter: Integer;
  bugs: Integer;
  bugFile: string;
  maxOutput: QWord;
  errors: Integer;
  { --cpu chose the decoder's path (selftest then checks that one alone) }
  cpuGiven: Boolean;

type
  { One input: what it printed and whether it failed. Files are processed
    in parallel, and their lines come out in the order of the inputs. }
  TFileJob = record
    name, outText, errText: string;
    index: Integer;
    failed, done, bug: Boolean;
    node: TInfoNode;
    errors: string;
    inBytes, outBytes: Int64;
    size: Int64;
    deferred: Boolean;
  end;
  PFileJob = ^TFileJob;

threadvar
  CurJob: PFileJob;

var
  jobs: array of TFileJob;
  args: array of string;

{$ifdef MSWINDOWS}
function CommandLineToArgvW(cmd: PWideChar; out n: Integer): PPWideChar; stdcall; external 'shell32.dll';

{ the arguments in UTF-16, kept in UTF-8, the code page the program runs in }
procedure ReadArgs;
var w: PPWideChar; n, i: Integer;
begin
  DefaultSystemCodePage := CP_UTF8;
  DefaultFileSystemCodePage := CP_UTF8;
  DefaultRTLFileSystemCodePage := CP_UTF8;
  w := CommandLineToArgvW(GetCommandLineW, n);
  args := nil;
  SetLength(args, n);
  for i := 0 to n - 1 do args[i] := UTF8Encode(UnicodeString(w[i]));
  LocalFree(HLOCAL(w));
end;
{ cmd and PowerShell pass *.txt as it is: an input with * or ? in its name
  becomes the files that match, in order of name; one that matches nothing
  stays, and fails as such }
procedure ExpandWildcards;
var all, found: TStringList; i: Integer; a, dir: string; sr: TUnicodeSearchRec;
begin
  all := TStringList.Create;
  found := TStringList.Create;
  for i := 0 to inputs.Count - 1 do begin
    a := inputs[i];
    if LastDelimiter('*?', a) <= LastDelimiter('\/:', a) then begin all.Add(a); Continue; end;
    dir := Copy(a, 1, LastDelimiter('\/:', a));
    found.Clear;
    if FindFirst(UnicodeString(UTF8Decode(a)), faAnyFile, sr) = 0 then begin
      repeat
        if sr.Attr and faDirectory = 0 then found.Add(dir + UTF8Encode(sr.Name));
      until FindNext(sr) <> 0;
      FindClose(sr);
    end;
    if found.Count = 0 then all.Add(a)
    else begin
      found.Sort;
      all.AddStrings(found);
    end;
  end;
  found.Free;
  inputs.Free;
  inputs := all;
end;
{$else}
procedure ReadArgs;
var i: Integer;
begin
  args := nil;
  SetLength(args, ParamCount + 1);
  for i := 0 to ParamCount do args[i] := ParamStr(i);
end;
{$endif}

function ArgCount: Integer;
begin Result := High(args); end;

procedure Fail(const msg: string);
begin
  CurJob^.failed := True;
  CurJob^.errText := CurJob^.errText + 'plzo: ' + msg + LineEnding;
  if CurJob^.errors <> '' then CurJob^.errors := CurJob^.errors + '; ';
  CurJob^.errors := CurJob^.errors + msg;
end;

{ a warning: on stderr, not a failure }
procedure Warn(const msg: string);
begin
  CurJob^.errText := CurJob^.errText + 'plzo: ' + msg + LineEnding;
end;

procedure Say(const line: string);
begin
  if jsonOut then Exit;
  CurJob^.outText := CurJob^.outText + line + LineEnding;
end;

function JobNode: TInfoNode;
begin
  Result := CurJob^.node;
end;

{ an exception about the file or the system, not a bug in plzo }
function NotABug(e: Exception): Boolean;
begin
  Result := (e is EInOutError) or (e is EStreamError) or (e is EOSError) or (e is EOutOfMemory);
end;

procedure OutputFailed(const why: string);
begin
  TextRec(Output).BufPos := 0;
  InOutRes := 0;
  Writeln(StdErr, 'plzo: could not write the output: ', why);
end;

procedure Finish(code: Integer);
begin
  try
    Flush(Output);
  except
    on e: Exception do begin
      OutputFailed(e.Message);
      if code = 0 then code := 1;
    end;
  end;
  Halt(code);
end;

procedure Usage(code: Integer);
begin
  Writeln('plzo ', PLZO_VERSION, ' - LZO compression in lzop''s .lzo format (MIT clean-room LZO)');
  Writeln;
  Writeln('usage: plzo a [options] FILE...    compress FILE to FILE.lzo (as lzop writes it)');
  Writeln('       plzo pc [options] FILE...   precompress: x.lzo -> x.lzo.plpc, its LZO blocks undone');
  Writeln('                                   (a squashfs image compressed with LZO too)');
  Writeln('                                   (rebuilt byte for byte by x; for an archiver to compress)');
  Writeln('       plzo rr [options] FILE...   precompress + compress: x.lzo -> x.lzo.plc, its .plpc');
  Writeln('                                   compressed by lz6');
  Writeln('                                   (rebuilt byte for byte by x)');
  Writeln('       plzo r [options] FILE...    compress an lzop file as it is: x.lzo -> x.lzo.plr, by lzocm');
  Writeln('                                   (context mixing: smaller than rr, slow both ways)');
  Writeln('       plzo x [options] FILE...    extract: x.lzo -> x, x.tzo -> x.tar, x.lzo.plpc,');
  Writeln('                                   x.lzo.plc and x.lzo.plr -> x.lzo');
  Writeln('       plzo list FILE...           show what each .lzo, .plpc, .plc or .plr holds');
  Writeln('       plzo t FILE...              test each .lzo, .plpc, .plc or .plr: extract and verify, write nothing');
  Writeln('       plzo info FILE...           the structure of each file, and what plzo does with it');
  Writeln('       plzo report [FILE] [-o REPORT.txt] [--with-file]');
  Writeln('                                   a bug report (none of the file''s contents) and a link');
  Writeln('                                   to open an issue with it');
  Writeln('       plzo bench FILE... [-r N]   time a, a --no-verify and x (best of N runs);');
  Writeln('                                   --methods: every LZO method of the library instead');
  Writeln('       plzo selftest               every method of the library, and the container');
  Writeln('       plzo --version, -V          the build and the system');
  Writeln;
  Writeln('  -1 .. -9             a: the level, as lzop: -1 LZO1X-1(15), -2..-6 LZO1X-1,');
  Writeln('                       -7..-9 LZO1X-999 (default -3); --fast = -1, --best = -9');
  Writeln('  -1 .. -15            rr: lz6''s level (default -', PLC_LEVEL_DEFAULT, '; from -7 on, up to ~700 MB of memory)');
  Writeln('  -1 .. -5             r: lzocm''s level (default -', CM_LEVEL_DEFAULT, '; -1 ~2 MB/s, -3 ~0.4 MB/s, -5 ~0.1 MB/s)');
  Writeln('  --crc32              a: CRC-32 checksums instead of Adler-32 (as lzop --crc32)');
  Writeln('  --filter=N           a: byte delta filter of stride N (1..16), as lzop');
  Writeln('  -o PATH              output name (one input), or directory (ends in / or exists)');
  Writeln('  --output-dir=DIR     output directory');
  Writeln('  -f, --force          replace an existing output (only with something that verified)');
  Writeln('  -th N, --threads=N   threads (default: the processors, up to 8): several files at once,');
  Writeln('                       or the blocks of one squashfs image (pc, rr, x, t)');
  Writeln('  --max-output=SIZE    x, t: refuse an original above SIZE (4G; K/M/G; 0 = no limit)');
  Writeln('  --keep-corrupt       x: keep output that does not verify as NAME.corrupt');
  Writeln('  --no-verify          a, pc, rr, r: do not read the output back to check it before writing');
  Writeln('  --no-sync            do not wait for each output to reach the disk: faster,');
  Writeln('                       but a power cut may leave it empty');
  Writeln('  --clean-temps        delete the temporaries an interrupted run left where');
  Writeln('                       this one writes (only plzo''s, old, of no live process)');
  Writeln('  -n, --dry-run        do everything but write');
  Writeln('  -q, --quiet          only errors');
  Writeln('  --stats              a, pc, rr, r, x, t: where each file''s time went');
  Writeln('  --json               a, pc, rr, r, x, t, info, list: a JSON object per file, then a summary');
  Writeln('  -r N                 bench: runs of each, the best counts (default 3)');
  if LZO1X_ASM = '' then
    Writeln('  --cpu=PATH           the decoder''s path: plain (the only one of this build)')
  else
    Writeln('  --cpu=PATH           the LZO1X decoder''s path: asm (', LZO1X_ASM, ' assembly, the default) or plain');
  Writeln('  --                   the rest are files');
  Writeln;
  Writeln('exit status: 0 all went through, 1 a file failed, 2 usage error, 3 a bug in plzo');
  Writeln('bugs: plzo report FILE, then ', ISSUES_URL);
  Finish(code);
end;

procedure UsageError(const msg: string);
begin
  Writeln(StdErr, 'plzo: ', msg);
  Writeln(StdErr, 'plzo: see plzo --help');
  Halt(2);
end;

function ParseSize(s: string; out v: QWord): Boolean;
var mult: QWord; n: QWord; c: Char;
begin
  Result := False;
  if s = '' then Exit;
  mult := 1;
  c := UpCase(s[Length(s)]);
  case c of
    'K': mult := QWord(1) shl 10;
    'M': mult := QWord(1) shl 20;
    'G': mult := QWord(1) shl 30;
  end;
  if mult > 1 then Delete(s, Length(s), 1);
  if not TryStrToQWord(s, n) then Exit;
  if (n > 0) and (n > High(QWord) div mult) then Exit;
  v := n * mult;
  Result := True;
end;

function CommandIndex: Integer;
begin
  Result := 1;
  while (Result < ArgCount) and (Copy(args[Result], 1, 6) = '--cpu=') do Inc(Result);
end;

{ --cpu=PATH: plain, or asm when the build has the assembly LZO1X decoder }
procedure CheckCpu(const v: string);
var p: string;
begin
  p := LowerCase(v);
  if p = 'plain' then begin Lzo1xUseAsm := False; cpuGiven := True; Exit; end;
  if (p = 'asm') and (LZO1X_ASM <> '') then begin Lzo1xUseAsm := True; cpuGiven := True; Exit; end;
  if (p = 'asm') or (p = 'sse41') or (p = 'avx2') or (p = 'x64') or (p = 'x86-64') or (p = 'aarch64') or (p = 'neon') then
    if LZO1X_ASM = '' then
      UsageError('--cpu=' + v + ': this build does not have it; it has: ' + CpuPathsSupported +
                 ' (no assembly decoder for this processor, or built with NOASM=1)')
    else
      UsageError('--cpu=' + v + ': this build does not have it; it has: ' + CpuPathsSupported);
  if LZO1X_ASM = '' then UsageError('--cpu: plain, not "' + v + '"')
  else UsageError('--cpu: plain or asm, not "' + v + '"');
end;

procedure CpuSpaced(next: Integer);
begin
  if next <= ArgCount then UsageError('"--cpu ' + args[next] + '": write --cpu=' + args[next])
  else UsageError('--cpu needs a path: --cpu=plain');
end;

procedure ParseArgs;
var i: Integer; a, v: string; n: Integer; onlyFiles: Boolean;

  function NextValue: string;
  begin
    if i >= ArgCount then UsageError(a + ' needs a value');
    Inc(i);
    Result := args[i];
  end;

begin
  command := cmNone; inputs := TStringList.Create;
  outArg := ''; outDir := ''; force := False; keepCorrupt := False; dryRun := False; quiet := False;
  noVerify := False; cleanTemps := False; estimate := False;
  stats := False; jsonOut := False; withFile := False; methods := False; runs := 3; runsGiven := False;
  thGiven := False; maxGiven := False; lzoOptGiven := False;
  level := 3; rrLevel := PLC_LEVEL_DEFAULT; cmLevel := CM_LEVEL_DEFAULT; crc32 := False; filterGiven := False; filter := 0;
  threads := DefaultThreads;
  maxOutput := DEFAULT_MAX_OUTPUT;
  ReadArgs;
  SetupStdText;
  { PLZO_NOASM=1: the plain decoder unless --cpu=asm says otherwise }
  if GetEnvironmentVariable('PLZO_NOASM') = '1' then Lzo1xUseAsm := False;
  if ArgCount = 0 then Usage(2);
  i := 1;
  while (i < ArgCount) and (Copy(args[i], 1, 6) = '--cpu=') do begin
    CheckCpu(Copy(args[i], 7, MaxInt));
    Inc(i);
  end;
  a := args[i];
  if a = '--cpu' then CpuSpaced(i + 1);
  if Copy(a, 1, 6) = '--cpu=' then begin CheckCpu(Copy(a, 7, MaxInt)); UsageError('--cpu: and the command?'); end;
  if (a = '-h') or (a = '--help') then Usage(0);
  if (a = '--version') or (a = '-V') then begin
    Writeln('plzo ', PLZO_VERSION);
    Write(SystemText(False));
    Finish(0);
  end;
  if a = 'a' then command := cmCompress
  else if a = 'pc' then command := cmPrecompress
  else if a = 'rr' then command := cmRR
  else if a = 'r' then command := cmRecompress
  else if a = 'x' then command := cmExtract
  else if a = 'list' then command := cmList
  else if a = 't' then command := cmTest
  else if a = 'info' then command := cmInfo
  else if a = 'report' then command := cmReport
  else if a = 'bench' then command := cmBench
  else if a = 'selftest' then command := cmSelftest
  else UsageError('unknown command "' + a + '": a, pc, rr, r, x, list, t, info, report, bench or selftest');
  onlyFiles := False;
  i := i + 1;
  while i <= ArgCount do begin
    a := args[i];
    { values go after = or a space: --threads 4 is --threads=4 }
    if not onlyFiles and ((a = '--threads') or (a = '--max-output') or (a = '--output-dir') or (a = '--filter')) then
      a := a + '=' + NextValue;
    if onlyFiles or (a = '') or (a[1] <> '-') or (a = '-') then inputs.Add(a)
    else if a = '--' then onlyFiles := True
    else if a = '--cpu' then CpuSpaced(i + 1)
    else if (a = '-h') or (a = '--help') then Usage(0)
    else if a = '-o' then outArg := NextValue
    else if Copy(a, 1, 13) = '--output-dir=' then begin
      outDir := Copy(a, 14, MaxInt);
      if outDir = '' then UsageError('--output-dir= needs a directory');
    end
    else if (a = '-f') or (a = '--force') then force := True
    else if (a = '-n') or (a = '--dry-run') then dryRun := True
    else if (a = '-q') or (a = '--quiet') then quiet := True
    else if a = '--keep-corrupt' then keepCorrupt := True
    else if a = '--no-verify' then noVerify := True
    else if a = '--clean-temps' then cleanTemps := True
    else if a = '--no-sync' then SyncToDisk := False
    else if a = '--stats' then stats := True
    else if a = '--json' then jsonOut := True
    else if a = '--with-file' then withFile := True
    else if a = '--methods' then methods := True
    else if a = '--estimate' then estimate := True
    else if (command = cmRR) and (Length(a) in [2, 3]) and (a[2] in ['0'..'9']) and
            TryStrToInt(Copy(a, 2, 2), n) then begin
      if (n < LZ6_LEVEL_MIN) or (n > LZ6_LEVEL_MAX) then
        UsageError('rr: a level from -' + IntToStr(LZ6_LEVEL_MIN) + ' to -' + IntToStr(LZ6_LEVEL_MAX) + ', not "' + a + '"');
      rrLevel := n;
    end
    else if (command = cmRecompress) and (Length(a) in [2, 3]) and (a[2] in ['0'..'9']) and
            TryStrToInt(Copy(a, 2, 2), n) then begin
      if (n < CM_LEVEL_MIN) or (n > CM_LEVEL_MAX) then
        UsageError('r: a level from -' + IntToStr(CM_LEVEL_MIN) + ' to -' + IntToStr(CM_LEVEL_MAX) + ', not "' + a + '"');
      cmLevel := n;
    end
    else if (Length(a) = 2) and (a[2] in ['1'..'9']) then begin level := Ord(a[2]) - Ord('0'); lzoOptGiven := True; end
    else if a = '--fast' then begin level := 1; lzoOptGiven := True; end
    else if a = '--best' then begin level := 9; lzoOptGiven := True; end
    else if a = '--crc32' then begin crc32 := True; lzoOptGiven := True; end
    else if Copy(a, 1, 9) = '--filter=' then begin
      v := Copy(a, 10, MaxInt);
      if not TryStrToInt(v, n) or (n < 1) or (n > 16) then UsageError('--filter: a number from 1 to 16, not "' + v + '"');
      filter := n; filterGiven := True; lzoOptGiven := True;
    end
    else if Copy(a, 1, 6) = '--cpu=' then CheckCpu(Copy(a, 7, MaxInt))
    else if a = '-r' then begin
      v := NextValue;
      if not TryStrToInt(v, n) or (n < 1) or (n > 1000) then UsageError('-r: a number from 1 to 1000, not "' + v + '"');
      runs := n;
      runsGiven := True;
    end else if (a = '-th') or (Copy(a, 1, 10) = '--threads=') then begin
      if a = '-th' then v := NextValue else v := Copy(a, 11, MaxInt);
      if not TryStrToInt(v, n) or (n < 1) or (n > 64) then UsageError('threads: a number from 1 to 64, not "' + v + '"');
      threads := n;
      thGiven := True;
    end else if Copy(a, 1, 13) = '--max-output=' then begin
      if not ParseSize(Copy(a, 14, MaxInt), maxOutput) then
        UsageError('--max-output: a size like 256M, 4G or 0, not "' + Copy(a, 14, MaxInt) + '"');
      if maxOutput = 0 then maxOutput := High(QWord);
      maxGiven := True;
    end
    else if Copy(a, 1, 3) = '-th' then UsageError('"' + a + '": write -th ' + Copy(a, 4, MaxInt))
    else UsageError('unknown option "' + a + '"');
    Inc(i);
  end;
  {$ifdef MSWINDOWS} ExpandWildcards; {$endif}
  if (inputs.Count = 0) and not (command in [cmReport, cmSelftest]) then UsageError('no input files');
  if (outArg <> '') and (outDir <> '') then UsageError('-o and --output-dir together');
  if (command in [cmList, cmTest, cmInfo, cmBench, cmSelftest]) and ((outArg <> '') or (outDir <> '')) then
    UsageError(args[CommandIndex] + ' writes nothing');
  if noVerify and not (command in [cmCompress, cmPrecompress, cmRR, cmRecompress]) then
    UsageError('--no-verify is for a, pc, rr and r');
  if stats and not (command in [cmCompress, cmPrecompress, cmRR, cmRecompress, cmExtract, cmTest]) then
    UsageError('--stats is for a, pc, rr, r, x and t');
  if jsonOut and not (command in [cmCompress, cmPrecompress, cmRR, cmRecompress, cmExtract, cmTest, cmInfo, cmList]) then
    UsageError('--json is for a, pc, rr, r, x, t, info and list');
  if withFile and (command <> cmReport) then UsageError('--with-file is for report');
  if withFile and (inputs.Count = 0) then UsageError('--with-file copies the FILE of the report: give one');
  if estimate and (command <> cmInfo) then UsageError('--estimate is for info');
  if runsGiven and (command <> cmBench) then UsageError('-r is for bench');
  if methods and (command <> cmBench) then UsageError('--methods is for bench');
  if lzoOptGiven and not (command in [cmCompress, cmInfo, cmReport, cmBench]) then
    UsageError('-1 .. -9, --fast, --best, --crc32 and --filter are for a (and info, report and bench, which do as a)');
  if lzoOptGiven and methods then UsageError('bench --methods runs every method: no level');
  if maxGiven and not (command in [cmExtract, cmTest, cmInfo, cmReport]) then
    UsageError('--max-output is for x and t (and info and report, which do as x)');
  if (command in [cmList, cmTest, cmInfo, cmReport, cmBench, cmSelftest]) and (force or dryRun or keepCorrupt) then
    UsageError('-f, -n and --keep-corrupt are for a, pc, rr, r and x');
  if keepCorrupt and (command <> cmExtract) then UsageError('--keep-corrupt is for x');
  if (cleanTemps or not SyncToDisk) and (command in [cmList, cmTest, cmInfo, cmSelftest]) then
    UsageError(args[CommandIndex] + ' writes nothing');
  if cleanTemps and not (command in [cmCompress, cmPrecompress, cmRR, cmRecompress, cmExtract]) then
    UsageError('--clean-temps is for a, pc, rr, r and x');
  { rr holds lz6's block (64 MiB) and, from -7 on, its match finder: a few
    files at once, not eight }
  if (command = cmRR) and not thGiven and (threads > 2) then threads := 2;
  if (command = cmReport) and (outDir <> '') then UsageError('report: -o names the report');
  if (command = cmReport) and (inputs.Count > 1) then UsageError('report takes one file');
  if (command = cmSelftest) and (inputs.Count > 0) then UsageError('selftest takes no files: its data is generated');
  if (command = cmSelftest) and thGiven then UsageError('selftest runs on one thread (and the check''s)');
end;

{ what a writes: the level and options asked for }
function BaseOptions: TPlzoLzopOptions;
begin
  Result := PlzoLzopDefaults(level);
  if crc32 then begin
    { as lzop --crc32: the blocks' check and the header's }
    Result.Checks := [lcCrc32D];
    Result.HeaderCrc32 := True;
  end;
  if filterGiven then Result.Filter := filter;
end;

function EndsWithSeparator(const s: string): Boolean;
begin
  Result := (s <> '') and ((s[Length(s)] = '/') or (s[Length(s)] = DirectorySeparator));
end;

function OutputIsName: Boolean;
begin
  Result := (outArg <> '') and not (DirectoryExists(outArg) or EndsWithSeparator(outArg));
end;

function OutputPath(const input, name: string): string;
var dir: string;
begin
  dir := outDir;
  if outArg <> '' then begin
    if DirectoryExists(outArg) or EndsWithSeparator(outArg) then dir := outArg
    else Exit(outArg);
  end;
  if dir = '' then Result := ExtractFilePath(input) + name
  else Result := IncludeTrailingPathDelimiter(dir) + name;
end;

function Human(n: QWord): string;
begin
  Result := HumanSize(n);
end;

var
  outKeys, inKeys: TStringList;
  claimLock: TRTLCriticalSection;

function PathKey(const p: string): string;
begin
  Result := ExpandFileName(p);
  {$ifdef MSWINDOWS} Result := UTF8Encode(WideLowerCase(UTF8Decode(Result))); {$endif}
end;

function NewKeyList: TStringList;
begin
  Result := TStringList.Create;
  Result.CaseSensitive := True;
  Result.UseLocale := False;
  Result.Duplicates := dupAccept;
  Result.Sorted := True;
end;

{ a and b are one file (Unix: the same device and inode, through links) }
function SameFileAs(const a, b: string): Boolean;
{$ifdef UNIX} var sa, sb: Stat; {$endif}
begin
  {$ifdef UNIX}
  Result := (fpStat(a, sa) = 0) and (fpStat(b, sb) = 0) and
            (sa.st_dev = sb.st_dev) and (sa.st_ino = sb.st_ino);
  {$else}
  Result := False;
  {$endif}
end;

{ Takes path as the output of the current job; False, and the job failed,
  if it is another job's output, an input of the run, or its own input
  (with or without -f: `plzo a -f x -o x` must not replace x with its
  .lzo; on Unix a link to the input counts as the input) }
function Claim(const path: string): Boolean;
var key: string; i, j, k: Integer;
begin
  key := PathKey(path); k := CurJob^.index;
  Result := False;
  EnterCriticalSection(claimLock);
  try
    if outKeys.Find(key, i) then begin
      j := PtrInt(outKeys.Objects[i]);
      if j <> k then begin Fail(path + ': also the output of ' + jobs[j].name + ' in this run'); Exit; end;
      Exit(True);
    end;
    if inKeys.Find(key, i) then begin
      while (i > 0) and (inKeys[i - 1] = key) do Dec(i);
      while (i < inKeys.Count) and (inKeys[i] = key) do begin
        if PtrInt(inKeys.Objects[i]) = k then Fail(path + ': is the input itself')
        else Fail(path + ': also an input of this run');
        Exit;
      end;
    end;
    if SameFileAs(path, jobs[k].name) then begin Fail(path + ': is the input itself (a link to it)'); Exit; end;
    outKeys.AddObject(key, TObject(PtrInt(k)));
    Result := True;
  finally
    LeaveCriticalSection(claimLock);
  end;
end;

function Exists(const path: string): Boolean;
{$ifdef UNIX} var st: Stat; {$endif}
begin
  {$ifdef UNIX}
  Result := fpLstat(path, st) = 0;
  {$else}
  Result := FileExists(path) or DirectoryExists(path);
  {$endif}
end;

function SaveCheck(const path: string): Boolean;
var note: string;
begin
  Result := False;
  if not Claim(path) then Exit;
  note := CheckLeftovers(path, cleanTemps and not dryRun);
  if note <> '' then Warn(note);
  if not force and Exists(path) then begin
    Fail(path + ': already exists (-f to replace it)');
    Exit;
  end;
  Result := True;
end;

{ the temporary for path; nil (and the job failed) if it cannot be made }
function SaveBegin(const path: string): TOutFile;
var r: TFsResult;
begin
  r := OutBegin(path, Result);
  if not r.Ok then begin
    Fail(path + ': could not write it: ' + r.Message);
    Result := nil;
  end;
end;

{ flushed, given mode and time (x), and its name }
function SaveCommit(o: TOutFile; mtime: Int64; mode: LongInt): Boolean;
var r: TFsResult; path: string; was: TStage;
begin
  path := o.path;
  was := StageEnter(stWrite);
  r := OutCommit(o, force, mtime, mode);
  StageEnter(was);
  Result := False;
  if r.error = feNotSynced then begin
    Fail(path + ': written, but its directory could not be flushed to the disk: ' + r.Message);
    Exit;
  end;
  if not r.Ok then begin
    if r.code = {$ifdef MSWINDOWS} ERROR_FILE_EXISTS {$else} ESysEEXIST {$endif} then
      Fail(path + ': already exists (-f to replace it)')
    else Fail(path + ': could not write it: ' + r.Message);
    Exit;
  end;
  Result := True;
end;

threadvar
  { the time of the file's check, beside it, and its blocks (--stats) }
  statVerify: Double;
  statBlocks: Int64;
  { r: its check, which decodes the .plr once it is written (-1: none) }
  statWait: Double;

{ --stats: where the file's time went }
procedure StatsOf;
var t: TStageTimes; st: TStage; o: TInfoNode; line: string; total: Double; th: Integer;
begin
  if not stats then Exit;
  t := StageTimes;
  o := JobNode.Obj('stats');
  line := '';
  total := 0;
  for st := Low(TStage) to High(TStage) do
    if (t[st] > 0) and (st <> stVerify) then begin
      total := total + t[st];
      o.Fixed(STAGE_NAMES[st] + '_ms', t[st] * 1000, 3);
      if line <> '' then line := line + ', ';
      line := line + STAGE_NAMES[st] + ' ' + DotNumber(t[st] * 1000, 2) + ' ms';
    end;
  if statWait >= 0 then begin
    total := total + statWait;
    o.Fixed('check_ms', statWait * 1000, 3);
    if line <> '' then line := line + ', ';
    line := line + 'check ' + DotNumber(statWait * 1000, 2) + ' ms';
  end;
  th := 1;
  if statVerify >= 0 then begin
    th := 2;
    o.Fixed('verify_ms', statVerify * 1000, 3);
    line := line + '; verify ' + DotNumber(statVerify * 1000, 2) + ' ms beside it';
  end;
  o.Fixed('total_ms', total * 1000, 3);
  o.Num('threads', th);
  o.Num('blocks', statBlocks);
  if not jsonOut and quiet then CurJob^.outText := CurJob^.outText + CurJob^.name + ':' + LineEnding;
  if not jsonOut then
    CurJob^.outText := CurJob^.outText + '  stats: ' + line + '; total ' + DotNumber(total * 1000, 2) + ' ms; ' +
                       IntToStr(th) + ' thread(s), ' + IntToStr(statBlocks) + ' block(s)' + LineEnding;
end;

{ ---------- the committer (from PJA 0.9.7): the flush and rename of each
  output on a thread of its own, while the worker goes on; the job's line
  comes out once its write is done, in the same order ---------- }
type
  TDoneKind = (dkCompress, dkPrecompress, dkRR, dkR, dkExtract);
  TPending = record
    k: Integer;
    kind: TDoneKind;
    f, note: string;
    o: TOutFile;
    origLen, lzoLen, mtime: Int64;
    mode: LongInt;
  end;
  TCommitter = class(TJoinThread)
    procedure Execute; override;
  end;

const
  MAX_PENDING = 8;

var
  asyncCommit: Boolean = False;
  pend: array[0..MAX_PENDING - 1] of TPending;
  pendHead, pendCount: Integer;
  pendStop: Boolean;
  pendLock: TRTLCriticalSection;
  pendWake, pendRoom: PRTLEvent;
  committer: TCommitter = nil;

procedure FinishJob(k: Integer); forward;

procedure CompressDone(const f, path: string; origLen, lzoLen: Int64);
begin
  CurJob^.outBytes := lzoLen;
  JobNode.Str('output', path);
  JobNode.Num('original_size', origLen);
  JobNode.Num('lzo_size', lzoLen);
  if origLen > 0 then JobNode.Fixed('ratio_percent', 100 * lzoLen / origLen);
  JobNode.Num('level', level);
  if not quiet then begin
    if origLen > 0 then
      Say(f + ' -> ' + path + '  ' + Human(origLen) + ' -> ' + Human(lzoLen) + Format('  %s%%', [DotNumber(100 * lzoLen / origLen, 2)]))
    else Say(f + ' -> ' + path + '  ' + Human(origLen) + ' -> ' + Human(lzoLen));
  end;
end;

{ note: "N of M blocks undone" }
procedure RecompressDone(const f, path: string; lzoLen, plpcLen: Int64; const note: string; plc: Boolean = False);
var pct: string;
begin
  CurJob^.outBytes := plpcLen;
  JobNode.Str('output', path);
  JobNode.Num('lzo_size', lzoLen);
  if plc then begin
    JobNode.Num('plc_size', plpcLen);
    JobNode.Num('level', rrLevel);
    if lzoLen > 0 then JobNode.Fixed('ratio_percent', 100 * plpcLen / lzoLen);
  end else JobNode.Num('plpc_size', plpcLen);
  pct := '';
  if plc and (lzoLen > 0) then pct := Format('  %s%%', [DotNumber(100 * plpcLen / lzoLen, 2)]);
  if not quiet then Say(f + ' -> ' + path + '  ' + Human(lzoLen) + ' -> ' + Human(plpcLen) + pct + ', ' + note);
end;

{ r: x.lzo -> x.lzo.plr }
procedure CmDone(const f, path: string; lzoLen, plrLen: Int64);
var pct: string;
begin
  CurJob^.outBytes := plrLen;
  JobNode.Str('output', path);
  JobNode.Num('lzo_size', lzoLen);
  JobNode.Num('plr_size', plrLen);
  JobNode.Num('level', cmLevel);
  pct := '';
  if lzoLen > 0 then begin
    JobNode.Fixed('ratio_percent', 100 * plrLen / lzoLen);
    pct := Format('  %s%%', [DotNumber(100 * plrLen / lzoLen, 2)]);
  end;
  if not quiet then Say(f + ' -> ' + path + '  ' + Human(lzoLen) + ' -> ' + Human(plrLen) + pct);
end;

procedure ExtractDone(const f, path: string; origLen, lzoLen: Int64);
begin
  CurJob^.outBytes := origLen;
  JobNode.Str('output', path);
  JobNode.Num('original_size', origLen);
  JobNode.Num('lzo_size', lzoLen);
  if not quiet then Say(f + ' -> ' + path + '  ' + Human(origLen));
end;

procedure Defer(kind: TDoneKind; const f: string; o: TOutFile; origLen, lzoLen, mtime: Int64; mode: LongInt;
  const note: string = '');
var i: Integer;
begin
  CurJob^.deferred := True;
  repeat
    EnterCriticalSection(pendLock);
    if pendCount < MAX_PENDING then begin
      i := (pendHead + pendCount) mod MAX_PENDING;
      pend[i].k := CurJob^.index; pend[i].kind := kind;
      pend[i].f := f; pend[i].o := o; pend[i].note := note;
      pend[i].origLen := origLen; pend[i].lzoLen := lzoLen; pend[i].mtime := mtime; pend[i].mode := mode;
      Inc(pendCount);
      LeaveCriticalSection(pendLock);
      RTLEventSetEvent(pendWake);
      Exit;
    end;
    LeaveCriticalSection(pendLock);
    RTLEventWaitFor(pendRoom, 50);
  until False;
end;

procedure TCommitter.Execute;
var p: TPending; have: Boolean; path: string;
begin
  SetupStdText;
  repeat
    EnterCriticalSection(pendLock);
    have := pendCount > 0;
    if have then begin
      p := pend[pendHead];
      pend[pendHead].o := nil;
      pendHead := (pendHead + 1) mod MAX_PENDING;
      Dec(pendCount);
    end;
    LeaveCriticalSection(pendLock);
    if not have then begin
      if pendStop then Break;
      RTLEventWaitFor(pendWake, 50);
      Continue;
    end;
    RTLEventSetEvent(pendRoom);
    CurJob := @jobs[p.k];
    try
      path := p.o.path;
      if SaveCommit(p.o, p.mtime, p.mode) then
        case p.kind of
          dkCompress: CompressDone(p.f, path, p.origLen, p.lzoLen);
          dkPrecompress: RecompressDone(p.f, path, p.origLen, p.lzoLen, p.note);
          dkRR: RecompressDone(p.f, path, p.origLen, p.lzoLen, p.note, True);
          dkR: CmDone(p.f, path, p.origLen, p.lzoLen);
          dkExtract: ExtractDone(p.f, path, p.origLen, p.lzoLen);
        end;
    except
      on e: Exception do begin
        if not NotABug(e) then begin
          jobs[p.k].bug := True;
          Fail(jobs[p.k].name + ': internal error: ' + e.ClassName + ': ' + e.Message);
        end else Fail(jobs[p.k].name + ': ' + e.ClassName + ': ' + e.Message);
      end;
    end;
    FinishJob(p.k);
  until False;
end;

procedure StartCommitter;
begin
  InitCriticalSection(pendLock);
  pendWake := RTLEventCreate; pendRoom := RTLEventCreate;
  pendHead := 0; pendCount := 0; pendStop := False;
  try
    committer := TCommitter.Create(False);
  except
    on Exception do committer := nil;   { EOutOfMemory too }
  end;
  asyncCommit := committer <> nil;
end;

procedure StopCommitter;
begin
  if committer = nil then Exit;
  EnterCriticalSection(pendLock);
  pendStop := True;
  LeaveCriticalSection(pendLock);
  RTLEventSetEvent(pendWake);
  committer.Join;
  committer.Free;
  committer := nil;
  asyncCommit := False;
end;

{ ---------- the commands, one file each ---------- }

function OpenInput(const f: string; out s: TFileStream): Boolean;
begin
  s := nil;
  Result := False;
  if DirectoryExists(f) then begin Fail(f + ': is a directory'); Exit; end;
  {$ifdef MSWINDOWS}
  if LastDelimiter('*?', f) > 0 then begin Fail(f + ': no file matches'); Exit; end;
  {$endif}
  try
    s := TFileStream.Create(f, fmOpenRead or fmShareDenyNone);
    Result := True;
  except
    on e: Exception do Fail(f + ': ' + e.Message);
  end;
end;

{ what lzop stores of the input: its mode and its time (0 if before 1970) }
procedure InputMeta(const f: string; var opt: TPlzoLzopOptions);
{$ifdef UNIX} var st: Stat; {$endif}
{$ifdef MSWINDOWS} var age: LongInt; {$endif}
begin
  {$ifdef UNIX}
  if fpStat(f, st) = 0 then begin
    opt.Mode := st.st_mode;
    if Int64(st.st_mtime) > 0 then opt.MTime := QWord(st.st_mtime);
  end;
  {$endif}
  {$ifdef MSWINDOWS}
  age := FileAge(f);
  if (age <> -1) and (FileDateToDateTime(age) > UnixEpoch) then
    opt.MTime := QWord(Round((FileDateToDateTime(age) - UnixEpoch) * 86400));
  opt.Mode := $81a4;
  {$endif}
end;

function BlocksOf(n: Int64): Int64;
begin
  Result := (n + BLOCK_SIZE - 1) div BLOCK_SIZE;
end;

procedure CompressOne(const f: string);
var inS, again: TFileStream; o: TOutFile; opt: TPlzoLzopOptions; r: TCompressResult; path: string;
    outS: TStream;
begin
  if not OpenInput(f, inS) then Exit;
  again := nil; o := nil;
  try
    if IsLzop(inS) then begin Fail(f + ': already a .lzo file'); Exit; end;
    path := OutputPath(f, ExtractFileName(f) + '.lzo');
    { a's outputs are claimed when the run starts }
    if not SaveCheck(path) then Exit;
    opt := BaseOptions;
    opt.Name := ExtractFileName(f);
    InputMeta(f, opt);
    if not noVerify then again := TFileStream.Create(f, fmOpenRead or fmShareDenyNone);
    outS := nil;
    if not dryRun then begin
      o := SaveBegin(path);
      if o = nil then Exit;
      outS := o.Stream;
    end;
    r := LzopCompressV(inS, again, outS, opt);
    CurJob^.inBytes := r.inSize;
    if again <> nil then statVerify := r.verifySeconds;
    statBlocks := BlocksOf(r.inSize);
    if not r.ok then begin
      OutAbort(o); o := nil;
      if r.bug then CurJob^.bug := True;
      if Pos('could not write', r.error) = 1 then Fail(path + ': ' + r.error) else Fail(f + ': ' + r.error);
      Exit;
    end;
    if dryRun then CompressDone(f, path, r.inSize, r.outSize)
    else if asyncCommit then begin
      Defer(dkCompress, f, o, r.inSize, r.outSize, -1, -1);
      o := nil;
    end else begin
      if SaveCommit(o, -1, -1) then CompressDone(f, path, r.inSize, r.outSize);
      o := nil;
    end;
  finally
    OutAbort(o);
    inS.Free;
    again.Free;
  end;
  if not CurJob^.deferred then StatsOf;
end;

{ pc: x.lzo -> x.lzo.plpc, its LZO blocks undone where plzo rebuilds them
  byte for byte; checked by rebuilding the .lzo from the .plpc beside it }
procedure RecompressOne(const f: string; plc: Boolean);
var inS, again: TFileStream; o: TOutFile; r: TRecompressResult; path, note: string; outS: TStream;
begin
  if not OpenInput(f, inS) then Exit;
  again := nil; o := nil;
  try
    if IsPlpc(inS) then begin Fail(f + ': already a .plpc file'); Exit; end;
    if IsPlc(inS) then begin Fail(f + ': already a .plc file'); Exit; end;
    if IsPlr(inS) then begin Fail(f + ': already a .plr file'); Exit; end;
    if not IsLzop(inS) and not IsSquashfs(inS) then begin
      if plc then Fail(f + ': not a .lzo file or a squashfs image (rr takes those)')
      else Fail(f + ': not a .lzo file or a squashfs image (pc takes those)');
      Exit;
    end;
    if plc and not Lz6Built then begin Fail(f + ': rr: lz6 is not in this build (built with NOLZ6=1)'); Exit; end;
    if plc then path := OutputPath(f, ExtractFileName(f) + '.plc')
    else path := OutputPath(f, ExtractFileName(f) + '.plpc');
    if not SaveCheck(path) then Exit;
    if not noVerify then again := TFileStream.Create(f, fmOpenRead or fmShareDenyNone);
    outS := nil;
    if not dryRun then begin
      o := SaveBegin(path);
      if o = nil then Exit;
      outS := o.Stream;
    end;
    if plc then r := PlcRecompressV(inS, again, outS, rrLevel)
    else r := PlpcRecompressV(inS, again, outS);
    CurJob^.inBytes := r.inSize;
    if again <> nil then statVerify := r.verifySeconds;
    statBlocks := r.blocks;
    JobNode.Num('blocks', r.blocks);
    JobNode.Num('blocks_undone', r.rebuilt);
    if not r.ok then begin
      OutAbort(o); o := nil;
      if r.bug then CurJob^.bug := True;
      if Pos('could not write', r.error) = 1 then Fail(path + ': ' + r.error) else Fail(f + ': ' + r.error);
      Exit;
    end;
    note := IntToStr(r.rebuilt) + ' of ' + IntToStr(r.blocks) + ' block(s) undone';
    if dryRun then RecompressDone(f, path, r.inSize, r.outSize, note, plc)
    else if asyncCommit then begin
      if plc then Defer(dkRR, f, o, r.inSize, r.outSize, -1, -1, note)
      else Defer(dkPrecompress, f, o, r.inSize, r.outSize, -1, -1, note);
      o := nil;
    end else begin
      if SaveCommit(o, -1, -1) then RecompressDone(f, path, r.inSize, r.outSize, note, plc);
      o := nil;
    end;
  finally
    OutAbort(o);
    inS.Free;
    again.Free;
  end;
  if not CurJob^.deferred then StatsOf;
end;

{ r: x.lzo -> x.lzo.plr, the lzop file compressed as it is by lzocm (in
  memory); checked by decoding the stream on a thread of its own while it
  is written }
procedure CmOne(const f: string);
var inS: TFileStream; o: TOutFile; r: TRecompressResult; path: string; outS: TStream;
begin
  if not OpenInput(f, inS) then Exit;
  o := nil;
  try
    if IsPlpc(inS) then begin Fail(f + ': already a .plpc file'); Exit; end;
    if IsPlc(inS) then begin Fail(f + ': already a .plc file'); Exit; end;
    if IsPlr(inS) then begin Fail(f + ': already a .plr file'); Exit; end;
    if not IsLzop(inS) then begin Fail(f + ': not a .lzo file (r takes lzop''s files)'); Exit; end;
    if not CmBuilt then begin Fail(f + ': r: lzocm is not in this build (built with NOCM=1)'); Exit; end;
    path := OutputPath(f, ExtractFileName(f) + '.plr');
    if not SaveCheck(path) then Exit;
    outS := nil;
    if not dryRun then begin
      o := SaveBegin(path);
      if o = nil then Exit;
      outS := o.Stream;
    end;
    r := PlrRecompressV(inS, outS, not noVerify, cmLevel);
    CurJob^.inBytes := r.inSize;
    if not noVerify then statWait := r.verifySeconds;
    statBlocks := r.blocks;
    if not r.ok then begin
      OutAbort(o); o := nil;
      if r.bug then CurJob^.bug := True;
      if Pos('could not write', r.error) = 1 then Fail(path + ': ' + r.error) else Fail(f + ': ' + r.error);
      Exit;
    end;
    if dryRun then CmDone(f, path, r.inSize, r.outSize)
    else if asyncCommit then begin
      Defer(dkR, f, o, r.inSize, r.outSize, -1, -1);
      o := nil;
    end else begin
      if SaveCommit(o, -1, -1) then CmDone(f, path, r.inSize, r.outSize);
      o := nil;
    end;
  finally
    OutAbort(o);
    inS.Free;
  end;
  if not CurJob^.deferred then StatsOf;
end;

{ x's output name for a .plpc: x.lzo.plpc -> x.lzo ('' without the suffix) }
function PlpcExtractName(const f: string): string;
var base, ext: string;
begin
  base := ExtractFileName(f);
  ext := LowerCase(ExtractFileExt(base));
  if ((ext = '.plpc') or (ext = '.plc') or (ext = '.plr')) and (Length(base) > Length(ext)) then Result := Copy(base, 1, Length(base) - Length(ext))
  else Result := '';
end;

{ a .plpc's structure, walked without recompressing (cheap), before
  anything is rebuilt: the original's size it gives is what --max-output
  is checked against. err: why it does not hold }
function PlpcCheckFirst(s: TStream; plc: Boolean; out orig: QWord; out kind: Byte; out err: string): Boolean;
var st: TPlpcStats; at: Int64; info: TPlcInfo;
begin
  if plc then Result := PlcScan(s, st, info, err) = PLPC_OK
  else begin
    Result := PlpcScan(s, st, err, at) = PLPC_OK;
    if not Result and (at >= 0) then err := err + ' (at byte ' + IntToStr(at) + ')';
  end;
  orig := st.origSize;
  kind := st.kind;
  statBlocks := st.rebuilt;
  s.Position := 0;
end;

{ x on a .plpc: the .lzo rebuilt, its size and BLAKE3 checked before it
  takes its name }
procedure ExtractPlpcOne(const f: string; inS: TFileStream; plc: Boolean);
var name, path, err: string; kept: RawByteString; o: TOutFile; rc: Integer; written, orig, cap: QWord; fr: TFsResult;
    whole: Boolean; kind: Byte;
begin
  o := nil;
  try
    { a structure that does not hold goes no further, unless what it gives
      is to be kept }
    whole := PlpcCheckFirst(inS, plc, orig, kind, err);
    if not whole and not keepCorrupt then begin Fail(f + ': ' + err); Exit; end;
    if whole then cap := orig else cap := maxOutput;
    if whole and (orig > maxOutput) then begin
      Fail(f + ': the original (' + IntToStr(orig) + ' B) is larger than --max-output'); Exit;
    end;
    name := PlpcExtractName(f);
    if (name = '') and not OutputIsName then begin
      Fail(f + ': no .plpc or .plc suffix to take the output''s name from: give -o NAME'); Exit;
    end;
    path := OutputPath(f, name);
    if not SaveCheck(path) then Exit;
    if dryRun then begin
      if plc then rc := PlcExtract(inS, nil, cap, written, err)
      else rc := PlpcExtract(inS, nil, cap, written, err);
      CurJob^.inBytes := inS.Size;
      if rc <> PLPC_OK then begin Fail(f + ': does not verify (' + err + ')'); Exit; end;
      ExtractDone(f, path, written, inS.Size);
      Exit;
    end;
    o := SaveBegin(path);
    if o = nil then Exit;
    if plc then rc := PlcExtract(inS, o.Stream, cap, written, err)
    else rc := PlpcExtract(inS, o.Stream, cap, written, err);
    CurJob^.inBytes := inS.Size;
    if rc <> PLPC_OK then begin
      if rc = PLPC_E_WRITE then begin Fail(path + ': ' + err); Exit; end;
      if keepCorrupt then begin
        fr := OutKeep(o, kept); o := nil;
        if fr.Ok then Fail(path + ': does not verify (' + err + '); kept as ' + kept)
        else if fr.error = feNotSynced then
          Fail(path + ': does not verify (' + err + '); kept as ' + kept +
               ', but its directory could not be flushed to the disk: ' + fr.Message)
        else Fail(path + ': does not verify (' + err + '); could not keep it: ' + fr.Message);
      end else Fail(f + ': ' + err + '; nothing written');
      Exit;
    end;
    if asyncCommit then begin
      Defer(dkExtract, f, o, written, inS.Size, -1, -1);
      o := nil;
    end else begin
      if SaveCommit(o, -1, -1) then ExtractDone(f, path, written, inS.Size);
      o := nil;
    end;
  finally
    OutAbort(o);
    inS.Free;
  end;
  if not CurJob^.deferred then StatsOf;
end;

procedure TestPlpcOne(const f: string; inS: TFileStream; plc: Boolean);
var rc: Integer; written, orig: QWord; err: string; kind: Byte;
begin
  try
    if not PlpcCheckFirst(inS, plc, orig, kind, err) then begin Fail(f + ': FAILED: ' + err); Exit; end;
    if orig > maxOutput then begin Fail(f + ': FAILED: the original is larger than --max-output'); Exit; end;
    if plc then rc := PlcExtract(inS, nil, orig, written, err)
    else rc := PlpcExtract(inS, nil, orig, written, err);
    CurJob^.inBytes := inS.Size;
    if rc <> PLPC_OK then begin Fail(f + ': FAILED: ' + err); Exit; end;
    CurJob^.outBytes := written;
    JobNode.Num('original_size', written);
    if plc then JobNode.Num('plc_size', inS.Size) else JobNode.Num('plpc_size', inS.Size);
    JobNode.Str('checksums', 'blake3');
    if not quiet then Say(f + ': OK  ' + Human(written) + ' (' + PlpcOriginal(kind) + '), BLAKE3 verified');
  finally
    inS.Free;
  end;
  StatsOf;
end;

procedure ListPlpcOne(const f: string; inS: TFileStream; plc: Boolean);
var st: TPlpcStats; sc: TLzopScan; rc: Integer; err, what, kind, name: string; at: Int64; info: TPlcInfo;
begin
  try
    at := -1;
    if plc then rc := PlcScan(inS, st, info, err) else rc := PlpcScan(inS, st, err, at);
    if rc <> PLPC_OK then begin
      if at >= 0 then err := err + ' (at byte ' + IntToStr(at) + ')';
      Fail(f + ': ' + err); Exit;
    end;
    JobNode.Num('original_size', st.origSize);
    if plc then begin
      JobNode.Num('plc_size', inS.Size);
      JobNode.Num('plpc_size', info.plpcSize);
      JobNode.Num('lz6_level', info.level);
      kind := ', .plc ' + IntToStr(inS.Size) + ' B (lz6 -' + IntToStr(info.level) + ')';
    end else begin
      JobNode.Num('plpc_size', inS.Size);
      kind := ', .plpc ' + IntToStr(inS.Size) + ' B';
    end;
    if st.origSize > 0 then JobNode.Fixed('ratio_percent', 100 * inS.Size / st.origSize);
    JobNode.Num('members', st.members);
    JobNode.Num('blocks_undone', st.rebuilt);
    JobNode.Num('raw_size', st.rawSize);
    JobNode.Str('blake3_128', HashHex(st.hash));
    what := '';
    if st.kind = PLPC_SQUASHFS then begin
      JobNode.Str('method', SqfsMethodName(st.sqMethod, st.sqLevel));
      what := '  ' + SqfsMethodName(st.sqMethod, st.sqLevel);
    end;
    if PlpcFirstHeader(st, sc) then begin
      JobNode.Str('method', MethodName(sc.header.method));
      JobNode.Num('level', sc.header.level);
      what := '  lzop ' + MethodName(sc.header.method) + ' ' + LevelOption(sc.header.method, sc.header.level);
    end;
    if st.kind = PLPC_SQUASHFS then name := '  squashfs ' else name := '  .lzo ';
    Say(f + name + IntToStr(st.origSize) + ' B' + kind + what + ', ' +
        IntToStr(st.rebuilt) + ' block(s) undone, ' + IntToStr(st.rawSize) + ' B kept as they are');
  finally
    inS.Free;
  end;
end;

{ x on a .plr: its header checked against the file and --max-output, then
  the original decoded in memory, its size and BLAKE3 checked, and only
  then written (a damaged one leaves nothing to keep) }
procedure ExtractPlrOne(const f: string; inS: TFileStream);
var name, path, err: string; o: TOutFile; rc: Integer; written: QWord; info: TPlrInfo;
begin
  o := nil;
  try
    if not PlrReadHeader(inS, inS.Size, info, err) then begin Fail(f + ': ' + err); Exit; end;
    inS.Position := 0;
    if info.origSize > maxOutput then begin
      Fail(f + ': the original (' + IntToStr(info.origSize) + ' B) is larger than --max-output'); Exit;
    end;
    name := PlpcExtractName(f);
    if (name = '') and not OutputIsName then begin
      Fail(f + ': no .plr suffix to take the output''s name from: give -o NAME'); Exit;
    end;
    path := OutputPath(f, name);
    if not SaveCheck(path) then Exit;
    if dryRun then begin
      rc := PlrExtract(inS, nil, info.origSize, written, err);
      CurJob^.inBytes := inS.Size;
      if rc <> PLPC_OK then begin Fail(f + ': does not verify (' + err + ')'); Exit; end;
      ExtractDone(f, path, written, inS.Size);
      Exit;
    end;
    o := SaveBegin(path);
    if o = nil then Exit;
    rc := PlrExtract(inS, o.Stream, info.origSize, written, err);
    CurJob^.inBytes := inS.Size;
    if rc <> PLPC_OK then begin
      if rc = PLPC_E_WRITE then Fail(path + ': ' + err) else Fail(f + ': ' + err + '; nothing written');
      Exit;
    end;
    if asyncCommit then begin
      Defer(dkExtract, f, o, written, inS.Size, -1, -1);
      o := nil;
    end else begin
      if SaveCommit(o, -1, -1) then ExtractDone(f, path, written, inS.Size);
      o := nil;
    end;
  finally
    OutAbort(o);
    inS.Free;
  end;
  if not CurJob^.deferred then StatsOf;
end;

procedure TestPlrOne(const f: string; inS: TFileStream);
var rc: Integer; written: QWord; err: string; info: TPlrInfo;
begin
  try
    if not PlrReadHeader(inS, inS.Size, info, err) then begin Fail(f + ': FAILED: ' + err); Exit; end;
    inS.Position := 0;
    if info.origSize > maxOutput then begin Fail(f + ': FAILED: the original is larger than --max-output'); Exit; end;
    rc := PlrExtract(inS, nil, info.origSize, written, err);
    CurJob^.inBytes := inS.Size;
    if rc <> PLPC_OK then begin Fail(f + ': FAILED: ' + err); Exit; end;
    CurJob^.outBytes := written;
    JobNode.Num('original_size', written);
    JobNode.Num('plr_size', inS.Size);
    JobNode.Str('checksums', 'blake3');
    if not quiet then Say(f + ': OK  ' + Human(written) + ' (the .lzo), BLAKE3 verified');
  finally
    inS.Free;
  end;
  StatsOf;
end;

{ list: the header alone (nothing decoded) }
procedure ListPlrOne(const f: string; inS: TFileStream);
var err: string; info: TPlrInfo;
begin
  try
    if not PlrReadHeader(inS, inS.Size, info, err) then begin Fail(f + ': ' + err); Exit; end;
    JobNode.Num('original_size', info.origSize);
    JobNode.Num('plr_size', inS.Size);
    if info.origSize > 0 then JobNode.Fixed('ratio_percent', 100 * inS.Size / info.origSize);
    JobNode.Str('method', 'lzocm');
    JobNode.Num('level', info.level);
    JobNode.Num('stream_size', info.streamSize);
    JobNode.Str('blake3_128', HashHex(info.hash));
    if info.origSize > 0 then
      Say(f + '  .lzo ' + IntToStr(info.origSize) + ' B, .plr ' + IntToStr(inS.Size) + ' B (' +
          DotNumber(100 * inS.Size / info.origSize, 2) + '%)  lzocm -' + IntToStr(info.level) +
          ', BLAKE3-128 ' + HashHex(info.hash))
    else
      Say(f + '  .lzo 0 B, .plr ' + IntToStr(inS.Size) + ' B  lzocm -' + IntToStr(info.level) +
          ', BLAKE3-128 ' + HashHex(info.hash));
  finally
    inS.Free;
  end;
end;

{ x's output name: x.lzo -> x, x.tzo -> x.tar; otherwise the name the
  .lzo keeps (its last component), if any }
function ExtractName(const f: string; const h: TLzopHeader): string;
var base, ext, stored: string; k: Integer;
begin
  base := ExtractFileName(f);
  ext := LowerCase(ExtractFileExt(base));
  if (ext = '.lzo') and (Length(base) > 4) then Exit(Copy(base, 1, Length(base) - 4));
  if (ext = '.tzo') and (Length(base) > 4) then Exit(Copy(base, 1, Length(base) - 4) + '.tar');
  SetLength(stored, h.name_len);
  if h.name_len > 0 then Move(h.name[0], stored[1], h.name_len);
  k := LastDelimiter('/\', stored);
  stored := Copy(stored, k + 1, MaxInt);
  if (stored = '.') or (stored = '..') or (Pos(#0, stored) > 0) then stored := '';
  Result := stored;
end;

procedure WarnOf(const f: string; w: LongWord);
begin
  if w and LZOP_W_MULTIPART <> 0 then Warn(f + ': warning: several members, joined (as lzop -d does)');
  if w and LZOP_W_TRAILING <> 0 then Warn(f + ': warning: ignored the bytes after its end');
end;

procedure ExtractOne(const f: string);
var isPlpcIn, isPlcIn, isPlrIn: Boolean; inS: TFileStream; sc: TLzopScan; name, path, err: string; kept: RawByteString; o: TOutFile; rc: Integer;
    written, cap: QWord; warn: LongWord; mt: Int64; md: LongInt; fr: TFsResult;
begin
  if not OpenInput(f, inS) then Exit;
  try
    isPlcIn := IsPlc(inS);
    isPlpcIn := IsPlpc(inS) or isPlcIn;
    isPlrIn := IsPlr(inS);
  except
    inS.Free; raise;
  end;
  if isPlrIn then begin ExtractPlrOne(f, inS); Exit; end;
  if isPlpcIn then begin ExtractPlpcOne(f, inS, isPlcIn); Exit; end;
  o := nil;
  try
    if not IsLzop(inS) then begin Fail(f + ': not a .lzo, .plpc, .plc or .plr file'); Exit; end;
    LzopScan(inS, sc);
    statBlocks := sc.blocks;
    { a structure that does not hold goes no further, unless what it gives
      is to be kept }
    if (sc.err <> LZOP_OK) and (not keepCorrupt or (sc.members = 0)) then begin
      Fail(f + ': ' + PlzoLzopStrError(sc.err) + ' (at byte ' + IntToStr(sc.errAt) + ')'); Exit;
    end;
    if (sc.err = LZOP_OK) and (sc.origSize > maxOutput) then begin
      Fail(f + ': the original (' + IntToStr(sc.origSize) + ' B) is larger than --max-output'); Exit;
    end;
    name := ExtractName(f, sc.header);
    if (name = '') and not OutputIsName then begin
      Fail(f + ': no .lzo or .tzo suffix and no stored name to take the output''s from: give -o NAME'); Exit;
    end;
    path := OutputPath(f, name);
    if not SaveCheck(path) then Exit;
    if sc.err = LZOP_OK then cap := sc.origSize else cap := maxOutput;
    inS.Position := 0;
    if dryRun then begin
      rc := LzopExtract(inS, nil, cap, written, warn, err);
      CurJob^.inBytes := inS.Size;
      if rc <> LZOP_OK then begin Fail(f + ': does not verify (' + err + ')'); Exit; end;
      WarnOf(f, warn);
      ExtractDone(f, path, written, inS.Size);
      Exit;
    end;
    o := SaveBegin(path);
    if o = nil then Exit;
    rc := LzopExtract(inS, o.Stream, cap, written, warn, err);
    CurJob^.inBytes := inS.Size;
    if sc.err <> LZOP_OK then begin
      rc := sc.err;
      err := PlzoLzopStrError(sc.err) + ' (at byte ' + IntToStr(sc.errAt) + ')';
    end;
    if rc <> LZOP_OK then begin
      if rc = LZOP_E_WRITE then begin Fail(path + ': ' + err); Exit; end;
      if keepCorrupt then begin
        fr := OutKeep(o, kept); o := nil;
        if fr.Ok then Fail(path + ': does not verify (' + err + '); kept as ' + kept)
        else if fr.error = feNotSynced then
          Fail(path + ': does not verify (' + err + '); kept as ' + kept +
               ', but its directory could not be flushed to the disk: ' + fr.Message)
        else Fail(path + ': does not verify (' + err + '); could not keep it: ' + fr.Message);
      end else Fail(f + ': ' + err + '; nothing written');
      Exit;
    end;
    WarnOf(f, warn);
    { the original's time and permissions, as lzop -d gives them back }
    if sc.header.mtime > 0 then mt := Int64(sc.header.mtime) else mt := -1;
    if sc.header.mode and $FFF <> 0 then md := sc.header.mode and $FFF else md := -1;
    if asyncCommit then begin
      Defer(dkExtract, f, o, written, inS.Size, mt, md);
      o := nil;
    end else begin
      if SaveCommit(o, mt, md) then ExtractDone(f, path, written, inS.Size);
      o := nil;
    end;
  finally
    OutAbort(o);
    inS.Free;
  end;
  if not CurJob^.deferred then StatsOf;
end;

procedure TestOne(const f: string);
var isPlpcIn, isPlcIn, isPlrIn: Boolean; inS: TFileStream; sc: TLzopScan; rc: Integer; written: QWord; warn: LongWord; err, what: string;
begin
  if not OpenInput(f, inS) then Exit;
  try
    isPlcIn := IsPlc(inS);
    isPlpcIn := IsPlpc(inS) or isPlcIn;
    isPlrIn := IsPlr(inS);
  except
    inS.Free; raise;
  end;
  if isPlrIn then begin TestPlrOne(f, inS); Exit; end;
  if isPlpcIn then begin TestPlpcOne(f, inS, isPlcIn); Exit; end;
  try
    if not IsLzop(inS) then begin Fail(f + ': FAILED: not a .lzo, .plpc, .plc or .plr file'); Exit; end;
    LzopScan(inS, sc);
    statBlocks := sc.blocks;
    if sc.err <> LZOP_OK then begin
      Fail(f + ': FAILED: ' + PlzoLzopStrError(sc.err) + ' (at byte ' + IntToStr(sc.errAt) + ')'); Exit;
    end;
    if sc.origSize > maxOutput then begin Fail(f + ': FAILED: the original is larger than --max-output'); Exit; end;
    inS.Position := 0;
    rc := LzopExtract(inS, nil, sc.origSize, written, warn, err);
    CurJob^.inBytes := inS.Size;
    if rc <> LZOP_OK then begin Fail(f + ': FAILED: ' + err); Exit; end;
    WarnOf(f, warn);
    CurJob^.outBytes := written;
    JobNode.Num('original_size', written);
    JobNode.Num('lzo_size', inS.Size);
    JobNode.Str('checksums', ChecksText(sc.header.flags));
    if sc.header.flags and $303 = 0 then what := 'no checksum to verify (the file has none)'
    else what := ChecksText(sc.header.flags) + ' verified';
    if not quiet then Say(f + ': OK  ' + Human(written) + ', ' + what);
  finally
    inS.Free;
  end;
  StatsOf;
end;

procedure InfoOne(const f: string);
var n, bug: TInfoNode; sl: TStringList;
begin
  if DirectoryExists(f) then begin Fail(f + ': is a directory'); Exit; end;
  try
    n := DescribeFile(f, True, True, BaseOptions, maxOutput);
  except
    on e: Exception do begin
      if not NotABug(e) then raise;
      Fail(f + ': ' + e.Message); Exit;
    end;
  end;
  bug := n.Find('internal_error');
  if bug <> nil then begin
    CurJob^.bug := True;
    Fail(f + ': internal error: ' + bug.value);
  end;
  if jsonOut then begin
    CurJob^.node.Free;
    CurJob^.node := n;
    Exit;
  end;
  sl := TStringList.Create;
  try
    n.Render(sl, 2);
    sl.Delete(0);
    sl.Insert(0, f);
    Say(TrimRight(sl.Text));
  finally
    sl.Free;
    n.Free;
  end;
end;

procedure ListOne(const f: string);
var isPlpcIn, isPlcIn, isPlrIn: Boolean; inS: TFileStream; sc: TLzopScan; name: string;
begin
  if not OpenInput(f, inS) then Exit;
  try
    isPlcIn := IsPlc(inS);
    isPlpcIn := IsPlpc(inS) or isPlcIn;
    isPlrIn := IsPlr(inS);
  except
    inS.Free; raise;
  end;
  if isPlrIn then begin ListPlrOne(f, inS); Exit; end;
  if isPlpcIn then begin ListPlpcOne(f, inS, isPlcIn); Exit; end;
  try
    if not IsLzop(inS) then begin Fail(f + ': not a .lzo, .plpc, .plc or .plr file'); Exit; end;
    LzopScan(inS, sc);
    if sc.err <> LZOP_OK then begin
      Fail(f + ': ' + PlzoLzopStrError(sc.err) + ' (at byte ' + IntToStr(sc.errAt) + ')'); Exit;
    end;
    SetLength(name, sc.header.name_len);
    if sc.header.name_len > 0 then Move(sc.header.name[0], name[1], sc.header.name_len);
    JobNode.Num('original_size', sc.origSize);
    JobNode.Num('lzo_size', sc.fileSize);
    if sc.origSize > 0 then JobNode.Fixed('ratio_percent', 100 * sc.fileSize / sc.origSize);
    JobNode.Str('method', MethodName(sc.header.method));
    JobNode.Num('level', sc.header.level);
    JobNode.Str('checksums', ChecksText(sc.header.flags));
    JobNode.Num('filter', sc.header.filter);
    JobNode.Str('stored_name', name);
    JobNode.Num('mtime', sc.header.mtime);
    JobNode.Str('mode', ModeText(sc.header.mode));
    JobNode.Num('members', sc.members);
    JobNode.Num('blocks', sc.blocks);
    if sc.origSize > 0 then
      Say(f + '  original ' + IntToStr(sc.origSize) + ' B, .lzo ' + IntToStr(sc.fileSize) + ' B (' +
          DotNumber(100 * sc.fileSize / sc.origSize, 2) + '%)  ' + MethodName(sc.header.method) + ' ' +
          LevelOption(sc.header.method, sc.header.level) + ', ' + ChecksText(sc.header.flags) + ', name "' + name + '"')
    else
      Say(f + '  original 0 B, .lzo ' + IntToStr(sc.fileSize) + ' B  ' + MethodName(sc.header.method) + ' ' +
          LevelOption(sc.header.method, sc.header.level) + ', ' + ChecksText(sc.header.flags) + ', name "' + name + '"');
  finally
    inS.Free;
  end;
end;

var
  nextJob, nextPrint: LongInt;
  order: array of Integer;
  printLock, jobLock: TRTLCriticalSection;
  sumIn, sumOut: Int64;
  outputError: string;

{ PLZO_TEST_CRASH=range or access: a bug on purpose (tests/cli.sh) }
var crashTarget: PInteger = nil;

procedure CrashTest;
var w: string;
begin
  w := GetEnvironmentVariable('PLZO_TEST_CRASH');
  if w = 'range' then raise ERangeError.Create('Range check error (PLZO_TEST_CRASH)');
  if w = 'access' then crashTarget^ := 1;
end;

procedure RunJob(k: Integer);
begin
  CurJob := @jobs[k];
  jobs[k].node := TInfoNode.Create(ikObject);
  jobs[k].node.Str('file', jobs[k].name);
  StageReset;
  statVerify := -1; statBlocks := 0; statWait := -1;
  try
    CrashTest;
    if not jobs[k].failed then
    case command of
      cmCompress: CompressOne(jobs[k].name);
      cmPrecompress: RecompressOne(jobs[k].name, False);
      cmRR: RecompressOne(jobs[k].name, True);
      cmRecompress: CmOne(jobs[k].name);
      cmExtract: ExtractOne(jobs[k].name);
      cmList: ListOne(jobs[k].name);
      cmTest: TestOne(jobs[k].name);
      cmInfo: InfoOne(jobs[k].name);
    end;
  except
    on e: Exception do begin
      if not NotABug(e) then begin
        jobs[k].bug := True;
        Fail(jobs[k].name + ': internal error: ' + e.ClassName + ': ' + e.Message);
      end else Fail(jobs[k].name + ': ' + e.ClassName + ': ' + e.Message);
    end;
  end;
  if jobs[k].deferred then Exit;
  FinishJob(k);
end;

procedure FinishJob(k: Integer);
begin
  if jsonOut then begin
    jobs[k].node.Bool('ok', not jobs[k].failed);
    if jobs[k].errors <> '' then jobs[k].node.Str('error', jobs[k].errors);
    if jobs[k].bug and (jobs[k].node.Find('internal_error') = nil) then jobs[k].node.Bool('internal_error', True);
    jobs[k].outText := jobs[k].node.Json + LineEnding;
  end;
  FreeAndNil(jobs[k].node);
  EnterCriticalSection(printLock);
  try
    jobs[k].done := True;
    while (nextPrint < Length(jobs)) and jobs[nextPrint].done do begin
      if (jobs[nextPrint].outText <> '') and (outputError = '') then
        try
          Write(jobs[nextPrint].outText); Flush(Output);
        except
          on e: Exception do begin
            TextRec(Output).BufPos := 0;
            InOutRes := 0;
            outputError := e.Message;
          end;
        end;
      if jobs[nextPrint].errText <> '' then begin Write(StdErr, jobs[nextPrint].errText); Flush(StdErr); end;
      if jobs[nextPrint].failed then Inc(errors);
      if jobs[nextPrint].bug then begin
        if bugs = 0 then bugFile := jobs[nextPrint].name;
        Inc(bugs);
      end;
      Inc(sumIn, jobs[nextPrint].inBytes);
      Inc(sumOut, jobs[nextPrint].outBytes);
      jobs[nextPrint].outText := ''; jobs[nextPrint].errText := '';
      Inc(nextPrint);
    end;
  finally
    LeaveCriticalSection(printLock);
  end;
end;

{ takes the next input, the largest first, until none is left }
procedure Work;
var k: LongInt;
begin
  repeat
    EnterCriticalSection(jobLock);
    k := nextJob;
    if k < Length(jobs) then Inc(nextJob);
    LeaveCriticalSection(jobLock);
    if k >= Length(jobs) then Break;
    RunJob(order[k]);
  until False;
end;

{ With several workers the largest inputs go first, so that no big file is
  left for the end; the lines still come out in the order of the inputs }
procedure ScheduleJobs(workers: Integer);
var i, j, t: Integer; size: array of Int64; sr: TSearchRec;
begin
  order := nil; size := nil;
  SetLength(order, Length(jobs)); SetLength(size, Length(jobs));
  for i := 0 to High(jobs) do begin
    order[i] := i; size[i] := 0;
    if (workers > 1) and (FindFirst(jobs[i].name, faAnyFile, sr) = 0) then begin
      size[i] := sr.Size; FindClose(sr);
    end;
    if size[i] < 0 then size[i] := 0;
    jobs[i].size := size[i];
  end;
  for i := 1 to High(order) do begin
    t := order[i]; j := i - 1;
    while (j >= 0) and (size[order[j]] < size[t]) do begin order[j + 1] := order[j]; Dec(j); end;
    order[j + 1] := t;
  end;
end;

type
  TWorker = class(TJoinThread)
    procedure Execute; override;
  end;

procedure TWorker.Execute;
begin
  SetupStdText;
  Work;
end;

procedure BugNote(const f: string);
var name: string;
begin
  name := f;
  if name = '' then name := 'FILE';
  if Pos(' ', name) > 0 then name := '"' + name + '"';
  Writeln(StdErr, 'plzo: This is a bug in plzo. Please run: plzo report ', name, ' and open an issue at ', ISSUES_URL);
end;

function DoReport: Integer;
var f, title, text, url, copied, msg, dir: string; rest: array of string; i: Integer;
    r: TFsResult; tb: TBytes; cut: Boolean;
begin
  Result := 0;
  f := '';
  if inputs.Count > 0 then begin
    f := inputs[0];
    if DirectoryExists(f) then begin Writeln(StdErr, 'plzo: ', f, ': is a directory'); Exit(1); end;
    if not FileExists(f) then begin Writeln(StdErr, 'plzo: ', f, ': cannot open it: no such file'); Exit(1); end;
  end;
  rest := nil;
  SetLength(rest, ArgCount);
  for i := 1 to ArgCount do rest[i - 1] := args[i];
  try
    text := BuildReport(f, rest, threads, BaseOptions, maxOutput, title);
  except
    on e: Exception do begin
      if not NotABug(e) then raise;
      Writeln(StdErr, 'plzo: ', f, ': ', e.Message);
      Exit(1);
    end;
  end;
  url := IssueUrl(title, text, cut);
  if outArg = '' then Write(text)
  else begin
    tb := nil;
    SetLength(tb, Length(text));
    if Length(text) > 0 then Move(text[1], tb[0], Length(text));
    r := WriteWhole(outArg, tb, False);
    if r.error = feNotSynced then begin
      Writeln(StdErr, 'plzo: ', outArg, ': written, but its directory could not be flushed to the disk: ', r.Message);
      Exit(1);
    end;
    if not r.Ok then begin
      if r.code = {$ifdef MSWINDOWS} ERROR_FILE_EXISTS {$else} ESysEEXIST {$endif} then
        Writeln(StdErr, 'plzo: ', outArg, ': already exists (the report never replaces a file)')
      else Writeln(StdErr, 'plzo: ', outArg, ': could not write it: ', r.Message);
      Exit(1);
    end;
    Writeln('plzo: the report is in ', outArg);
  end;
  if withFile and (f <> '') then begin
    if outArg <> '' then dir := ExtractFilePath(outArg) else dir := '';
    copied := CopyBeside(f, dir, msg);
    if copied = '' then begin Writeln(StdErr, 'plzo: ', msg); Result := 1; end
    else Writeln('plzo: the file, to attach if you wish: ', copied, ' (zip it first: GitHub does not take .lzo)');
  end;
  Writeln;
  if cut then
    Writeln('Open an issue with this report (the link has room for part of it: paste the whole report ',
            'in the issue, check it and add the steps):')
  else Writeln('Open an issue with this report (the link holds it; check it and add the steps):');
  Writeln(url);
end;

procedure Summary(wall: Double);
var o, s: TInfoNode; orig: Int64;
begin
  if jsonOut then begin
    o := TInfoNode.Create(ikObject);
    try
      s := o.Obj('summary');
      s.Str('command', args[CommandIndex]);
      s.Num('files', Length(jobs));
      s.Num('failed', errors);
      s.Num('bugs', bugs);
      s.Num('bytes_in', sumIn);
      s.Num('bytes_out', sumOut);
      s.Fixed('seconds', wall, 6);
      s.Num('threads', threads);
      Writeln(o.Json);
    finally
      o.Free;
    end;
  end else if stats then begin
    if command in [cmCompress, cmPrecompress, cmRR, cmRecompress] then orig := sumIn else orig := sumOut;
    Write('plzo: ', Length(jobs), ' file(s), ', Human(sumIn), ' -> ', Human(sumOut), ', ',
          DotNumber(wall * 1000, 2), ' ms, ', threads, ' thread(s)');
    if wall > 0 then Write(', ', DotNumber(orig / (1024 * 1024) / wall, 2), ' MB/s');
    Writeln;
  end;
end;

{ want, or fewer: as many as fit in half the physical memory at per bytes
  each (per 0: want; 2 at most when the memory is not known) }
function FitMemory(want: Integer; per: QWord): Integer;
var phys: QWord;
begin
  Result := want;
  if per = 0 then Exit;
  phys := PhysicalMemory;
  if phys = 0 then begin
    if Result > 2 then Result := 2;
    Exit;
  end;
  { a 32-bit process has 2 GiB of addresses, however much the machine has }
  {$ifdef CPU32} if phys > QWord(2) shl 30 then phys := QWord(2) shl 30; {$endif}
  if QWord(Result) > (phys div 2) div per then Result := Integer((phys div 2) div per);
  if Result < 1 then Result := 1;
end;

{ r without -th: each file takes lzocm's own (plzo_cm_memory: its tables,
  whatever the input) and four times the largest input (the input, its
  stream, the copy written for the check, and the check's decoded copy) }
function CmThreads(want: Integer): Integer;
var big: QWord; i: Integer; sr: TSearchRec;
begin
  big := 0;
  for i := 0 to inputs.Count - 1 do
    if FindFirst(inputs[i], faAnyFile, sr) = 0 then begin
      if (sr.Size > 0) and (QWord(sr.Size) > big) then big := QWord(sr.Size);
      FindClose(sr);
    end;
  if big > QWord(1) shl 40 then big := QWord(1) shl 40;
  Result := FitMemory(want, CmMemory(cmLevel) + 4 * big);
end;

{ x, t, info without -th, when some inputs are .plr files: each takes
  lzocm's own at its level, its stream and its original (whatever is not a
  .plr counts nothing here) }
function PlrThreads(want: Integer): Integer;
var per, p: QWord; i: Integer; fs: TFileStream; info: TPlrInfo; err: string;
begin
  per := 0;
  for i := 0 to inputs.Count - 1 do
    try
      fs := TFileStream.Create(inputs[i], fmOpenRead or fmShareDenyNone);
      try
        if IsPlr(fs) and PlrReadHeader(fs, fs.Size, info, err) then begin
          p := CmMemory(info.level) + info.streamSize + info.origSize;
          if p > per then per := p;
        end;
      finally
        fs.Free;
      end;
    except
      on Exception do ;   { it is reported when its turn comes }
    end;
  Result := FitMemory(want, per);
end;

var i, n, workers: Integer; pool: array of TWorker; path: string; started: Double;
begin
  {$ifndef MSWINDOWS} AllowDirectorySeparators := ['/']; {$endif}
  BuildCommit := {$I %PLZO_COMMIT%};
  BuildDate := {$I %DATE%};
  errors := 0; bugs := 0; bugFile := ''; sumIn := 0; sumOut := 0; outputError := '';
  try
  ParseArgs;
  InstallInterruptCleanup;
  StagesOn := stats;
  case command of
    cmReport: Finish(DoReport);
    cmBench: if methods then Finish(RunMethods(inputs, runs)) else Finish(RunBench(inputs, runs, BaseOptions));
    cmSelftest: Finish(RunSelftest(quiet, not cpuGiven));
  end;
  started := Seconds;
  if (outArg <> '') and (inputs.Count > 1) and not (DirectoryExists(outArg) or EndsWithSeparator(outArg)) then
    UsageError('-o with several inputs has to be a directory');
  jobs := nil;
  SetLength(jobs, inputs.Count);
  InitCriticalSection(claimLock);
  outKeys := NewKeyList; inKeys := NewKeyList;
  for i := 0 to inputs.Count - 1 do begin
    jobs[i] := Default(TFileJob);
    jobs[i].name := inputs[i];
    jobs[i].index := i;
    inKeys.AddObject(PathKey(inputs[i]), TObject(PtrInt(i)));
  end;
  { a's outputs follow from the names alone: claimed here, in the order of
    the inputs, so that it is always the later one that fails }
  if command in [cmCompress, cmPrecompress, cmRR, cmRecompress] then
    for i := 0 to High(jobs) do if FileExists(jobs[i].name) then begin
      CurJob := @jobs[i];
      if command = cmCompress then path := OutputPath(jobs[i].name, ExtractFileName(jobs[i].name) + '.lzo')
      else if command = cmRR then path := OutputPath(jobs[i].name, ExtractFileName(jobs[i].name) + '.plc')
      else if command = cmRecompress then path := OutputPath(jobs[i].name, ExtractFileName(jobs[i].name) + '.plr')
      else path := OutputPath(jobs[i].name, ExtractFileName(jobs[i].name) + '.plpc');
      Claim(path);
    end;
  if (command = cmRecompress) and not thGiven then threads := CmThreads(threads);
  if (command in [cmExtract, cmTest, cmInfo]) and not thGiven then threads := PlrThreads(threads);
  workers := threads;
  if workers > inputs.Count then workers := inputs.Count;
  { a squashfs image's blocks: the threads left by the files at once, half of
    them for the check when there is one }
  if thGiven then PlpcThreads := threads else PlpcThreads := DefaultThreads;
  if workers > 1 then PlpcThreads := PlpcThreads div workers;
  if (command in [cmPrecompress, cmRR]) and not noVerify then PlpcThreads := PlpcThreads div 2;
  if PlpcThreads < 1 then PlpcThreads := 1;
  nextJob := 0; nextPrint := 0;
  ScheduleJobs(workers);
  InitCriticalSection(printLock);
  InitCriticalSection(jobLock);
  if (command in [cmCompress, cmPrecompress, cmRR, cmRecompress, cmExtract]) and SyncToDisk and not dryRun and not stats and
     (GetEnvironmentVariable('PLZO_SYNC_INLINE') = '') then StartCommitter;
  pool := nil;
  SetLength(pool, workers - 1);
  n := 0;
  while n < Length(pool) do begin
    try
      pool[n] := TWorker.Create(False);
    except
      on Exception do Break;   { EOutOfMemory too: fewer workers }
    end;
    Inc(n);
  end;
  SetLength(pool, n);
  Work;
  for i := 0 to High(pool) do begin pool[i].Join; pool[i].Free; end;
  StopCommitter;
  DoneCriticalSection(printLock);
  DoneCriticalSection(claimLock);
  if (stats or jsonOut) and (outputError = '') then Summary(Seconds - started);
  if outputError <> '' then begin
    Writeln(StdErr, 'plzo: could not write the output: ', outputError);
    if bugs > 0 then begin BugNote(bugFile); Halt(3); end;
    Halt(1);
  end;
  if errors > 0 then begin
    if inputs.Count > 1 then Writeln(StdErr, 'plzo: ', errors, ' of ', inputs.Count, ' files failed');
    if bugs > 0 then begin BugNote(bugFile); Halt(3); end;
    Halt(1);
  end;
  Finish(0);
  except
    on e: Exception do begin
      if NotABug(e) then begin
        if e is EInOutError then OutputFailed(e.Message) else Writeln(StdErr, 'plzo: ', e.Message);
        Halt(1);
      end;
      Writeln(StdErr, 'plzo: internal error: ', e.ClassName, ': ', e.Message);
      if inputs <> nil then begin
        if inputs.Count > 0 then BugNote(inputs[0]) else BugNote('');
      end else BugNote('');
      Halt(3);
    end;
  end;
end.
