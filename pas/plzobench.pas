{ plzo bench (doc/CLI.md), after PJA's (pas/pjabench.pas), MIT: how fast
  this machine runs a, a --no-verify and x on the given files, in memory
  (the best of N runs; MB/s of the original, MB = 2^20 bytes), and the
  write of the .lzo alone, to a folder of its own in the system's temporary
  folder, deleted after. A .lzo given is only extracted.
  bench --methods: every LZO method of the library on each file (size,
  ratio, compression and decompression speed), the table plzo 0.1 had. }
unit plzobench;

{$I plzocli.inc}
{$ifopt R-}{$fatal plzobench: range checks ($R+) are mandatory}{$endif}
{$ifopt Q-}{$fatal plzobench: overflow checks ($Q+) are mandatory}{$endif}

interface

uses Classes, plzo;

function RunBench(files: TStrings; runs: Integer; const opt: TPlzoLzopOptions): Integer;
function RunMethods(files: TStrings; runs: Integer): Integer;

implementation

uses SysUtils, plzofs, plzostage, plzosysinfo, plzoinfo, plzotool;

function Ms(t: Double): string;
begin
  Result := DotNumber(t * 1000, 2) + ' ms';
end;

function Rate(bytes: Int64; t: Double): string;
begin
  if t <= 0 then Exit('-');
  Result := DotNumber(bytes / (1024 * 1024) / t, 2) + ' MB/s';
end;

function StageText(const t: TStageTimes): string;
var s: TStage;
begin
  Result := '';
  for s := Succ(stNone) to High(TStage) do
    if t[s] > 0 then begin
      if Result <> '' then Result := Result + ', ';
      Result := Result + STAGE_NAMES[s] + ' ' + Ms(t[s]);
    end;
end;

function ReadFile(const f: string; out d: TBytes; out msg: string): Boolean;
var s: TFileStream;
begin
  d := nil; msg := '';
  Result := False;
  try
    if DirectoryExists(f) then begin msg := 'is a directory'; Exit; end;
    s := TFileStream.Create(f, fmOpenRead or fmShareDenyNone);
    try
      if s.Size > High(LongInt) then begin msg := 'larger than 2 GiB (bench works in memory)'; Exit; end;
      SetLength(d, s.Size);
      if s.Size > 0 then s.ReadBuffer(d[0], s.Size);
    finally
      s.Free;
    end;
    Result := True;
  except
    on e: Exception do msg := e.Message;
  end;
end;

function IsLzopBytes(const d: TBytes): Boolean;
begin
  Result := (Length(d) >= 9) and CompareMem(@d[0], @LZOP_MAGIC[0], 9);
end;

function RunBench(files: TStrings; runs: Integer; const opt: TPlzoLzopOptions): Integer;
var k, run, fails: Integer; d: TBytes; msg, tmp, path: string; o: TPlzoLzopOptions;
    src, again: TBytesStream; lzo, back: TMemoryStream; r: TCompressResult;
    t0, best, bestNv, bestX, bestW, tw, bestV: Double; st, stBest, stX, stXBest: TStageTimes;
    totalIn, totalInA: Int64; totalA, totalNv, totalX: Double; isLzo, ok: Boolean;
    written: QWord; warn: LongWord; err: string; fr: TFsResult; of_: TOutFile; origLen: Int64;
begin
  fails := 0;
  Writeln('plzo bench: the best of ', runs, ' run(s) of each, level -', opt.Level, '; MB = 2^20 bytes');
  Write(SystemText(True));
  Writeln;
  tmp := IncludeTrailingPathDelimiter(GetTempDir(False)) + 'plzo-bench-' + IntToStr(GetProcessID);
  if not ForceDirectories(tmp) then begin
    Writeln(StdErr, 'plzo: bench: cannot make ', tmp);
    Exit(1);
  end;
  StagesOn := True;
  totalIn := 0; totalInA := 0; totalA := 0; totalNv := 0; totalX := 0;
  lzo := TMemoryStream.Create; back := TMemoryStream.Create;
  try
    for k := 0 to files.Count - 1 do begin
      if not ReadFile(files[k], d, msg) then begin
        Writeln(StdErr, 'plzo: ', files[k], ': ', msg); Inc(fails); Continue;
      end;
      isLzo := IsLzopBytes(d);
      best := -1; bestNv := -1; bestX := -1; bestW := -1; bestV := 0;
      stBest := Default(TStageTimes); stXBest := Default(TStageTimes);
      ok := True;
      if isLzo then begin
        lzo.Clear; lzo.WriteBuffer(d[0], Length(d));
      end else begin
        o := opt;
        o.Name := ExtractFileName(files[k]);
        lzo.SetSize(Length(d) + Length(d) div 16 + 4096);
        for run := 1 to runs do begin
          src := TBytesStream.Create(d); again := TBytesStream.Create(d);
          try
            lzo.Position := 0;
            StageReset;
            t0 := Seconds;
            r := LzopCompressV(src, again, lzo, o);
            t0 := Seconds - t0;
            st := StageTimes;
          finally
            src.Free; again.Free;
          end;
          if not r.ok then begin ok := False; Break; end;
          if (best < 0) or (t0 < best) then begin best := t0; stBest := st; bestV := r.verifySeconds; end;
          src := TBytesStream.Create(d);
          try
            lzo.Position := 0;
            t0 := Seconds;
            r := LzopCompressV(src, nil, lzo, o);
            t0 := Seconds - t0;
          finally
            src.Free;
          end;
          if not r.ok then begin ok := False; Break; end;
          lzo.Size := r.outSize;
          if (bestNv < 0) or (t0 < bestNv) then bestNv := t0;
          { the write, as a's: a temporary, flushed, renamed }
          path := IncludeTrailingPathDelimiter(tmp) + 'bench.lzo';
          tw := Seconds;
          fr := OutBegin(path, of_);
          if fr.Ok then begin
            try
              of_.Stream.WriteBuffer(lzo.Memory^, lzo.Size);
              fr := OutCommit(of_, True, -1, -1);
            except
              OutAbort(of_);
              fr.error := feIo;
            end;
          end;
          tw := Seconds - tw;
          DeleteFile(path);
          if fr.Ok and ((bestW < 0) or (tw < bestW)) then bestW := tw;
        end;
        if not ok then begin
          Writeln(StdErr, 'plzo: ', files[k], ': ', r.error); Inc(fails); Continue;
        end;
      end;
      origLen := 0;
      for run := 1 to runs do begin
        lzo.Position := 0;
        back.Position := 0;
        StageReset;
        t0 := Seconds;
        ok := LzopExtract(lzo, back, High(QWord), written, warn, err) = LZOP_OK;
        t0 := Seconds - t0;
        stX := StageTimes;
        if not ok then Break;
        origLen := written;
        if (bestX < 0) or (t0 < bestX) then begin bestX := t0; stXBest := stX; end;
      end;
      if not ok then begin
        Writeln(StdErr, 'plzo: ', files[k], ': ', err); Inc(fails); Continue;
      end;
      Write(ExtractFileName(files[k]), ': ', origLen, ' B -> ', lzo.Size, ' B');
      if origLen > 0 then Write(' (', DotNumber(100 * lzo.Size / origLen, 2), '%)');
      Writeln;
      if not isLzo then begin
        Writeln('  a              ', Ms(best), '  ', Rate(origLen, best), '  (', StageText(stBest),
                '; verify beside it ', Ms(bestV), ')');
        Writeln('  a --no-verify  ', Ms(bestNv), '  ', Rate(origLen, bestNv));
        if bestW >= 0 then begin
          if SyncToDisk then Writeln('  write          ', Ms(bestW))
          else Writeln('  write          ', Ms(bestW), '  (--no-sync)');
        end;
        totalA := totalA + best; totalNv := totalNv + bestNv;
        Inc(totalInA, origLen);
      end;
      Writeln('  x              ', Ms(bestX), '  ', Rate(origLen, bestX), '  (', StageText(stXBest), ')');
      totalX := totalX + bestX;
      Inc(totalIn, origLen);
    end;
  finally
    StagesOn := False;
    lzo.Free; back.Free;
    RemoveDir(tmp);
  end;
  if files.Count > 1 then begin
    Writeln('all: ', totalIn, ' B');
    if totalA > 0 then begin
      Writeln('  a              ', Ms(totalA), '  ', Rate(totalInA, totalA));
      Writeln('  a --no-verify  ', Ms(totalNv), '  ', Rate(totalInA, totalNv));
    end;
    Writeln('  x              ', Ms(totalX), '  ', Rate(totalIn, totalX));
  end;
  if fails > 0 then Result := 1 else Result := 0;
end;

const
  ALLM: array[0..24] of record m: TPlzoMethod; lv: Integer; end = (
    (m: pm1X_1; lv: 0), (m: pm1X_1_11; lv: 0), (m: pm1X_1_12; lv: 0), (m: pm1X_1_15; lv: 0),
    (m: pm1X_999; lv: 1), (m: pm1X_999; lv: 5), (m: pm1X_999; lv: 8), (m: pm1X_999; lv: 9),
    (m: pm1Y_1; lv: 0), (m: pm1Y_999; lv: 8),
    (m: pm1B; lv: 1), (m: pm1B; lv: 9), (m: pm1B; lv: 99), (m: pm1B; lv: 999),
    (m: pm1C; lv: 1), (m: pm1C; lv: 9), (m: pm1C; lv: 99), (m: pm1C_999; lv: 0),
    (m: pm1; lv: 0), (m: pm1_99; lv: 0), (m: pm1A; lv: 0), (m: pm1A_99; lv: 0),
    (m: pm1F_1; lv: 0), (m: pm1F_999; lv: 0), (m: pm2A_999; lv: 0));

function RunMethods(files: TStrings; runs: Integer): Integer;
var d, comp, back: TBytes; n, cl, ol: SizeUInt; k, f, rc, run, fails: Integer; msg: string;
    t0, tc, td: Double;
begin
  fails := 0;
  Writeln('plzo bench --methods: the best of ', runs, ' run(s) of each; MB = 2^20 bytes');
  Write(SystemText(True));
  for f := 0 to files.Count - 1 do begin
    if not ReadFile(files[f], d, msg) then begin
      Writeln(StdErr, 'plzo: ', files[f], ': ', msg); Inc(fails); Continue;
    end;
    n := Length(d);
    Writeln;
    Writeln(ExtractFileName(files[f]), ': ', n, ' B');
    SetLength(d, n + 1);
    comp := nil; back := nil;
    SetLength(comp, PlzoCompressBound(n)); SetLength(back, n + 1);
    Writeln(Format('  %-14s %10s %8s %12s %12s', ['method', 'size', 'ratio', 'compress', 'decompress']));
    for k := 0 to High(ALLM) do begin
      tc := -1; td := -1; rc := PLZO_OK; cl := 0;
      for run := 1 to runs do begin
        cl := Length(comp);
        t0 := Seconds;
        rc := PlzoCompress(ALLM[k].m, @d[0], n, @comp[0], cl, ALLM[k].lv);
        t0 := Seconds - t0;
        if rc <> PLZO_OK then Break;
        if (tc < 0) or (t0 < tc) then tc := t0;
        ol := n;
        t0 := Seconds;
        rc := PlzoDecode(PlzoMethodVariant(ALLM[k].m), @comp[0], cl, @back[0], ol);
        t0 := Seconds - t0;
        if (rc <> PLZO_OK) or (ol <> n) or ((n > 0) and not CompareMem(@d[0], @back[0], n)) then begin
          rc := PLZO_E_ERROR; Break;
        end;
        if (td < 0) or (t0 < td) then td := t0;
      end;
      if rc <> PLZO_OK then begin
        Writeln(StdErr, 'plzo: ', PlzoMethodName(ALLM[k].m, ALLM[k].lv), ': round trip failed (', rc,
                '). This is a bug in plzo');
        Inc(fails);
        Continue;
      end;
      Write(Format('  %-14s %10d ', [PlzoMethodName(ALLM[k].m, ALLM[k].lv), cl]));
      if n > 0 then Write(DotNumber(100 * cl / n, 2):7, '%') else Write('-':8);
      Writeln(' ', Rate(n, tc):12, ' ', Rate(n, td):12);
    end;
  end;
  if fails > 0 then Result := 1 else Result := 0;
end;

end.
