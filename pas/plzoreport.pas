{ plzo report (doc/CLI.md): a bug report in plain text, and a link that
  opens a GitHub issue with it. From PJA (pas/pjareport.pas), MIT.

  The report: plzo's version and build, the system, the processor, the
  threads; the command line, each path cut to its name; and for the file,
  its size, its CRC-32, its structure and what plzo does with it (as info,
  with a's dry run up to REPORT_ESTIMATE_MAX).

  Privacy: none of the file's contents, not the name stored in a .lzo
  (only its length), no folders. The file itself goes only with
  --with-file, copied beside the report for the person to attach. }
unit plzoreport;

{$I plzocli.inc}
{$ifopt R-}{$fatal plzoreport: range checks ($R+) are mandatory}{$endif}
{$ifopt Q-}{$fatal plzoreport: overflow checks ($Q+) are mandatory}{$endif}

interface

uses SysUtils, plzo;

const
  NEW_ISSUE_URL = 'https://github.com/YadeWira/plzo/issues/new?template=bug_report.yml';
  MAX_URL = 6000;
  { above this, no dry run of a in a report }
  REPORT_ESTIMATE_MAX = 64 * 1024 * 1024;

function BuildReport(const fileName: string; const args: array of string; threads: Integer;
  const opt: TPlzoLzopOptions; maxOutput: QWord; out title: string): string;
function IssueUrl(const title, report: string; out cut: Boolean): string;
function UrlEncode(const s: string): string;
{ an argument as it may be shown: a path loses its folders }
function Shown(const a: string): string;
{ A copy of the file beside the report (dir '' for the current one), named
  plzo-report-NAME, never over an existing file. The path, or '' and msg. }
function CopyBeside(const fileName, dir: string; out msg: string): string;

implementation

uses Classes, plzoinfo, plzosysinfo, plzofs, plzotool;

function UrlEncode(const s: string): string;
var i: Integer; c: Char;
begin
  Result := '';
  for i := 1 to Length(s) do begin
    c := s[i];
    if c in ['A'..'Z', 'a'..'z', '0'..'9', '-', '_', '.', '~'] then Result := Result + c
    else Result := Result + '%' + IntToHex(Ord(c), 2);
  end;
end;

function Shown(const a: string): string;
var k, eq: Integer;
begin
  Result := a;
  eq := Pos('=', a);
  if (Copy(a, 1, 2) = '--') and (eq > 2) and (LastDelimiter('/\', Copy(a, 1, eq)) = 0) then
    Exit(Copy(a, 1, eq) + Shown(Copy(a, eq + 1, MaxInt)));
  while (Length(Result) > 1) and (Result[Length(Result)] in ['/', '\']) do SetLength(Result, Length(Result) - 1);
  k := LastDelimiter('/\', Result);
  if (k > 0) and (k < Length(Result)) then Result := Copy(Result, k + 1, MaxInt);
end;

function CutUtf8(const s: string; n: Integer): string;
begin
  if Length(s) <= n then Exit(s);
  while (n > 0) and (Ord(s[n + 1]) and $C0 = $80) do Dec(n);
  Result := Copy(s, 1, n);
end;

{ the CRC-32 and size of a file, read in pieces }
function FileCrc(const f: string; out size: Int64): LongWord;
var s: TFileStream; buf: array of Byte; got: Integer;
begin
  Result := 0; size := 0;
  buf := nil;
  SetLength(buf, 1 shl 20);
  s := TFileStream.Create(f, fmOpenRead or fmShareDenyNone);
  try
    repeat
      got := s.Read(buf[0], Length(buf));
      if got > 0 then begin Result := PlzoCrc32(Result, @buf[0], got); Inc(size, got); end;
    until got <= 0;
  finally
    s.Free;
  end;
end;

function BuildReport(const fileName: string; const args: array of string; threads: Integer;
  const opt: TPlzoLzopOptions; maxOutput: QWord; out title: string): string;
var sl: TStringList; n, act: TInfoNode; cmd, name: string; i: Integer; size: Int64; crc: LongWord;
begin
  sl := TStringList.Create;
  try
    sl.Add('plzo bug report');
    sl.Add('(made by plzo report: none of the file''s contents, not its stored name, only sizes and its structure)');
    sl.Add('');
    sl.Add('== plzo and the system');
    sl.Text := sl.Text + SystemText(True);
    sl.Add('threads: ' + IntToStr(threads));
    sl.Add('');
    sl.Add('== Command');
    cmd := 'plzo';
    for i := 0 to High(args) do cmd := cmd + ' ' + Shown(args[i]);
    sl.Add(cmd);
    title := 'plzo ' + PLZO_VERSION + ': ';
    if fileName = '' then begin
      sl.Add('');
      sl.Add('== No file');
      title := title + '(describe the problem)';
    end else begin
      name := Shown(fileName);
      sl.Add('');
      sl.Add('== The file');
      crc := FileCrc(fileName, size);
      sl.Add('crc32: ' + LowerCase(IntToHex(crc, 8)));
      n := DescribeFile(fileName, False, size <= REPORT_ESTIMATE_MAX, opt, maxOutput);
      try
        n.Find('file').value := name;
        act := n.Find('plzo');
        if act <> nil then title := title + act.line + ' (' + ExtractFileExt(name) + ')';
        if n.Find('internal_error') <> nil then
          title := 'plzo ' + PLZO_VERSION + ': internal error: ' + n.Find('internal_error').value;
        n.Render(sl, 0);
      finally
        n.Free;
      end;
    end;
    Result := sl.Text;
  finally
    sl.Free;
  end;
  title := CutUtf8(title, 200);
end;

function IssueUrl(const title, report: string; out cut: Boolean): string;
const NOTE = '[%d lines cut here to fit the link: paste the whole report from plzo report]';
var sl: TStringList; base, head, tail, line, mid: string; i, first, last, room, headRoom: Integer;
    enc: array of string; total: Int64;
begin
  base := NEW_ISSUE_URL + '&title=' + UrlEncode(title) + '&body=';
  cut := False;
  sl := TStringList.Create;
  try
    sl.Text := report;
    enc := nil;
    SetLength(enc, sl.Count);
    total := 0;
    for i := 0 to sl.Count - 1 do begin
      enc[i] := UrlEncode(sl[i] + LineEnding);
      Inc(total, Length(enc[i]));
    end;
    if Length(base) + total <= MAX_URL then begin
      head := '';
      for i := 0 to High(enc) do head := head + enc[i];
      Exit(base + head);
    end;
    cut := True;
    room := MAX_URL - Length(base) - Length(UrlEncode(Format(NOTE, [sl.Count]) + LineEnding));
    headRoom := room div 2;
    head := ''; first := 0;
    while (first <= High(enc)) and (Length(head) + Length(enc[first]) <= headRoom) do begin
      head := head + enc[first];
      Inc(first);
    end;
    tail := ''; last := High(enc);
    while (last >= first) and (Length(head) + Length(tail) + Length(enc[last]) <= room) do begin
      tail := enc[last] + tail;
      Dec(last);
    end;
    mid := UrlEncode(Format(NOTE, [last - first + 1]) + LineEnding);
    line := head + mid + tail;
  finally
    sl.Free;
  end;
  Result := base + line;
end;

function CopyBeside(const fileName, dir: string; out msg: string): string;
var path: string; r: TFsResult; o: TOutFile; s: TFileStream;
begin
  Result := '';
  msg := '';
  path := 'plzo-report-' + ExtractFileName(fileName);
  if dir <> '' then path := IncludeTrailingPathDelimiter(dir) + path;
  if FileExists(path) then begin msg := path + ': already exists'; Exit; end;
  r := OutBegin(path, o);
  if not r.Ok then begin msg := path + ': could not write it: ' + r.Message; Exit; end;
  try
    s := TFileStream.Create(fileName, fmOpenRead or fmShareDenyNone);
    try
      o.Stream.CopyFrom(s, 0);
    finally
      s.Free;
    end;
  except
    on e: Exception do begin OutAbort(o); msg := path + ': could not write it: ' + e.Message; Exit; end;
  end;
  r := OutCommit(o, False, -1, -1);
  if r.error = feNotSynced then begin
    msg := path + ': written, but its directory could not be flushed to the disk: ' + r.Message;
    Exit;
  end;
  if not r.Ok then begin msg := path + ': could not write it: ' + r.Message; Exit; end;
  Result := path;
end;

end.
