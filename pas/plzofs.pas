{ Writing an output to disk: from PJA (pas/pjafs.pas), MIT, made to
  stream (an .lzo or its original can be far larger than memory).

  An output is always written as a temporary in its own directory
  (.plzo-tmp-<pid>-<n>), created without following links and never over an
  existing file. Once complete it is flushed to the disk (fsync,
  FlushFileBuffers), given the original's mode and time when asked (x), and
  only then takes its name: without -f only if the name is still free
  (renameat2 RENAME_NOREPLACE, or link; MoveFileExW without
  REPLACE_EXISTING), with -f renamed on top, so what was there is only
  replaced by something that verified. On Unix the directory is flushed
  after. What does not verify is deleted, or kept under NAME.corrupt.

  SIGINT, SIGTERM, SIGHUP and SIGPIPE (Ctrl-C and closing the console on
  Windows) delete the temporaries still being written; what a SIGKILL or a
  crash leaves is reported by the next run that writes in that directory,
  and deleted when asked (--clean-temps), never while its process lives.

  Paths are UTF-8; on Windows converted to UTF-16 only for the API. }
unit plzofs;

{$I plzocli.inc}
{$ifopt R-}{$fatal plzofs: range checks ($R+) are mandatory}{$endif}
{$ifopt Q-}{$fatal plzofs: overflow checks ($Q+) are mandatory}{$endif}

interface

uses
  SysUtils, Classes;

type
  TFsError = (feNone,
              { could not write; whatever was written is already deleted }
              feIo,
              { did not verify, keeping was asked, and it could not be kept:
                deleted }
              feCouldNotKeep,
              { written and given its name, but the directory could not be
                flushed after: whole and in place, but a power cut may lose
                its name. Not a success either. }
              feNotSynced);
  TFsResult = record
    error: TFsError;
    { errno on Unix, GetLastError on Windows; -1 if not from the system }
    code: LongInt;
    function Ok: Boolean;
    { "Io(13)", "CouldNotKeep(-)" }
    function Text: string;
    { what to print: the system's words and the code }
    function Message: string;
  end;

  { An output being written: its temporary, open. Write into Stream; then
    Commit, Keep or Abort (each frees it). }
  TOutFile = class
  private
    fd: THandle;
    slot: Integer;
    fStream: THandleStream;
    procedure CloseIt;
  public
    path: RawByteString;      { the name it will take }
    tmp: RawByteString;       { the temporary it is written as }
    property Stream: THandleStream read fStream;
    destructor Destroy; override;
  end;

var
  { each output reaches the disk before it takes its name, and the
    directory after (Unix); False: --no-sync. Set once, before any write. }
  SyncToDisk: Boolean = True;

{ Creates the temporary for `fileName` (and the directories it needs). }
function OutBegin(const fileName: RawByteString; out o: TOutFile): TFsResult;
{ Flushes it, gives it mode and mtime (mtime < 0 or mode < 0: left as
  they are), and gives it its name: only if free unless `overwrite`. }
function OutCommit(o: TOutFile; overwrite: Boolean; mtime: Int64; mode: LongInt): TFsResult;
{ It did not verify: kept as <path>.corrupt[.N] (plzo.corrupt[.N] beside
  it if that name is too long), never under its own name. }
function OutKeep(o: TOutFile; out kept: RawByteString): TFsResult;
{ Deleted, as if never written. }
procedure OutAbort(o: TOutFile);
{ A whole small file (report), never over an existing one unless overwrite. }
function WriteWhole(const fileName: RawByteString; const data: TBytes; overwrite: Boolean): TFsResult;

{ Path::parent; False at the root or with an empty path. }
function Parent(const p: RawByteString; out q: RawByteString): Boolean;

{ The signals delete the temporaries being written and end the process
  as the signal would have (130 for SIGINT; STATUS_CONTROL_C_EXIT on
  Windows). A signal ignored when the program started stays ignored. }
procedure InstallInterruptCleanup;

const
  { a temporary older than this, of a process that is gone, is a leftover }
  LEFTOVER_AGE = 3600;

{ The temporaries an interrupted run left in the directory `fileName` is
  written to: only plzo's own pattern, only regular files, only older than
  LEFTOVER_AGE, never of a live process. Each directory once per run: ''
  when already looked at or when there is nothing; otherwise a line to
  show. Nothing is deleted without `clean`. }
function CheckLeftovers(const fileName: RawByteString; clean: Boolean): RawByteString;

function IsTempName(const name: RawByteString; out pid: Int64): Boolean;
function TempName(n: Integer): RawByteString;

implementation

uses
  {$ifdef MSWINDOWS} Windows {$else} BaseUnix, Unix {$ifdef linux}, initc{$endif} {$endif};

function TFsResult.Ok: Boolean; begin Result := error = feNone; end;
function TFsResult.Text: string;
const N: array[TFsError] of string = ('None', 'Io', 'CouldNotKeep', 'NotSynced');
begin
  Result := N[error];
  if error <> feNone then
    if code < 0 then Result := Result + '(-)' else Result := Result + '(' + IntToStr(code) + ')';
end;
function TFsResult.Message: string;
begin
  if code > 0 then Result := SysErrorMessage(code) + ' (' + Text + ')'
  else Result := Text;
end;

function FsFail(e: TFsError; code: LongInt): TFsResult;
begin Result.error := e; Result.code := code; end;

{ ------------------------------------------------------------------------
  System layer. }

{$ifdef MSWINDOWS}
const
  FILE_SHARE_DELETE_ = $00000004;
function W(const p: RawByteString): UnicodeString;
begin Result := UTF8Decode(p); end;

function IsDirectory(const p: RawByteString): Boolean;
var a: DWORD;
begin
  a := GetFileAttributesW(PWideChar(W(p)));
  Result := (a <> INVALID_FILE_ATTRIBUTES) and ((a and FILE_ATTRIBUTE_DIRECTORY) <> 0);
end;

function EntryExists(const p: RawByteString): Boolean;
begin Result := GetFileAttributesW(PWideChar(W(p))) <> INVALID_FILE_ATTRIBUTES; end;

function LastError: LongInt; begin Result := LongInt(GetLastError); end;
const E_NOT_FOUND = ERROR_FILE_NOT_FOUND; E_NOT_FOUND2 = ERROR_PATH_NOT_FOUND;
  E_NOT_DIR = ERROR_DIRECTORY;
  E_EXISTS = ERROR_FILE_EXISTS;

function TooLong(code: LongInt): Boolean;
begin
  Result := (code = ERROR_FILENAME_EXCED_RANGE) or (code = ERROR_PATH_NOT_FOUND) or (code = ERROR_INVALID_NAME);
end;

function MakeDir(const p: RawByteString): Boolean;
begin Result := CreateDirectoryW(PWideChar(W(p)), nil); end;
function DeleteEntry(const p: RawByteString): Boolean;
begin Result := DeleteFileW(PWideChar(W(p))); end;
const
  MOVEFILE_WRITE_THROUGH_ = $8;
function WriteThrough: DWORD;
begin if SyncToDisk then Result := MOVEFILE_WRITE_THROUGH_ else Result := 0; end;
function RenameEntry(const a, b: RawByteString): Boolean;
begin Result := MoveFileExW(PWideChar(W(a)), PWideChar(W(b)), MOVEFILE_REPLACE_EXISTING or WriteThrough); end;
function MoveNoReplace(const a, b: RawByteString; out code: LongInt): Boolean;
begin
  Result := MoveFileExW(PWideChar(W(a)), PWideChar(W(b)), WriteThrough);
  if Result then begin code := 0; Exit; end;
  code := LastError;
  if code = ERROR_ALREADY_EXISTS then code := ERROR_FILE_EXISTS;
end;

function CreateNew(const p: RawByteString; out f: THandle): Boolean;
begin
  f := CreateFileW(PWideChar(W(p)), GENERIC_WRITE, FILE_SHARE_READ or FILE_SHARE_WRITE or FILE_SHARE_DELETE_,
                   nil, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, 0);
  Result := f <> INVALID_HANDLE_VALUE;
end;
procedure CloseHandleOf(f: THandle); begin CloseHandle(f); end;
function SyncFile(f: THandle): Boolean;
var e: DWORD;
begin
  if not SyncToDisk then Exit(True);
  Result := FlushFileBuffers(f);
  if not Result then begin
    e := GetLastError;
    Result := (e = ERROR_INVALID_FUNCTION) or (e = ERROR_NOT_SUPPORTED);
    if not Result then SetLastError(e);
  end;
end;
{ the original's time (seconds since 1970) on the open file; the mode has
  no counterpart here }
procedure SetMeta(f: THandle; const path: RawByteString; mtime: Int64; mode: LongInt);
var ft: TFileTime; t: QWord;
begin
  if mtime < 0 then Exit;
  t := QWord(mtime + 11644473600) * 10000000;
  ft.dwLowDateTime := DWORD(t and $FFFFFFFF);
  ft.dwHighDateTime := DWORD(t shr 32);
  SetFileTime(f, nil, nil, @ft);
end;
function SyncDir(const dir: RawByteString; out code: LongInt): Boolean;
begin code := 0; Result := True; end;
function OwnPid: Int64; begin Result := GetCurrentProcessId; end;
function PidAlive(pid: Int64): Boolean;
var h: THandle; c: DWORD;
begin
  if (pid <= 0) or (pid > High(DWORD)) then Exit(False);
  h := OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, DWORD(pid));
  if h = 0 then Exit(GetLastError <> ERROR_INVALID_PARAMETER);
  Result := not GetExitCodeProcess(h, c) or (c = STILL_ACTIVE);
  CloseHandle(h);
end;

{$else}
const
  {$ifdef linux} O_CLOEXEC_ = $80000; {$else} O_CLOEXEC_ = 0; {$endif}

function IsDirectory(const p: RawByteString): Boolean;
var st: Stat;
begin Result := (Pos(#0, p) = 0) and (fpStat(PChar(p), st) = 0) and fpS_ISDIR(st.st_mode); end;

function EntryExists(const p: RawByteString): Boolean;
var st: Stat;
begin Result := (Pos(#0, p) = 0) and (fpLstat(PChar(p), st) = 0); end;

function LastError: LongInt; begin Result := fpgeterrno; end;
const E_NOT_FOUND = ESysENOENT; E_NOT_FOUND2 = ESysENOENT;
  E_NOT_DIR = ESysENOTDIR;
  E_EXISTS = ESysEEXIST;

function TooLong(code: LongInt): Boolean;
begin Result := code = ESysENAMETOOLONG; end;

function MakeDir(const p: RawByteString): Boolean;
begin Result := fpMkdir(PChar(p), &777) = 0; end;
function DeleteEntry(const p: RawByteString): Boolean;
begin Result := fpUnlink(PChar(p)) = 0; end;
function RenameEntry(const a, b: RawByteString): Boolean;
begin Result := fpRename(PChar(a), PChar(b)) = 0; end;
{$ifdef linux}
function renameat2(olddirfd: cint; oldpath: PChar; newdirfd: cint; newpath: PChar; flags: cuint): cint;
  cdecl; external 'c' name 'renameat2';
const
  AT_FDCWD = -100;
  RENAME_NOREPLACE = 1;
{$endif}

{ The temporary takes the name only if it is free: renameat2 with
  RENAME_NOREPLACE on Linux, otherwise link(), which never replaces nor
  follows a link at `b`. }
function MoveNoReplace(const a, b: RawByteString; out code: LongInt): Boolean;
{$ifdef linux} var e: cint; {$endif}
begin
  {$ifdef linux}
  if renameat2(AT_FDCWD, PChar(a), AT_FDCWD, PChar(b), RENAME_NOREPLACE) = 0 then begin
    code := 0;
    Exit(True);
  end;
  e := fpgetCerrno;
  if e = ESysEEXIST then begin code := e; Exit(False); end;
  {$endif}
  Result := fpLink(PChar(a), PChar(b)) = 0;
  if not Result then begin code := LastError; Exit; end;
  code := 0;
  fpUnlink(PChar(a));
end;

function CreateNew(const p: RawByteString; out f: THandle): Boolean;
var h: cint;
begin
  h := fpOpen(PChar(p), O_WRONLY or O_CREAT or O_EXCL or O_CLOEXEC_, &666);
  f := THandle(h);
  Result := h >= 0;
end;
procedure CloseHandleOf(f: THandle); begin fpClose(cint(f)); end;
function SyncFile(f: THandle): Boolean;
begin
  if not SyncToDisk then Exit(True);
  repeat
    if fpfsync(cint(f)) = 0 then Exit(True);
  until fpgeterrno <> ESysEINTR;
  Result := fpgeterrno = ESysEINVAL;
end;
{ the original's permission bits (less this process's umask, as a new file
  would get) and its time, on the temporary before it is flushed }
var
  procUmask: TMode = &022;
procedure SetMeta(f: THandle; const path: RawByteString; mtime: Int64; mode: LongInt);
var t: UTimBuf;
begin
  if mode >= 0 then fpChmod(PChar(path), TMode(mode and &777) and not procUmask);
  if mtime >= 0 then begin
    t.actime := time_t(mtime); t.modtime := time_t(mtime);
    fpUtime(PChar(path), @t);
  end;
end;
function SyncDir(const dir: RawByteString; out code: LongInt): Boolean;
var d: RawByteString; fd: cint;
begin
  code := 0;
  if not SyncToDisk then Exit(True);
  d := dir;
  if d = '' then d := '.';
  fd := fpOpen(PChar(d), O_RDONLY or O_CLOEXEC_);
  if fd < 0 then Exit(True);
  repeat
    Result := fpfsync(fd) = 0;
  until Result or (fpgeterrno <> ESysEINTR);
  if not Result then begin
    code := fpgeterrno;
    Result := (code = ESysEINVAL) or (code = ESysEBADF);
    if Result then code := 0;
  end;
  fpClose(fd);
end;
function OwnPid: Int64; begin Result := fpGetPid; end;
function PidAlive(pid: Int64): Boolean;
begin
  if (pid <= 0) or (pid > High(LongInt)) then Exit(False);
  if fpKill(TPid(pid), 0) = 0 then Exit(True);
  Result := fpgeterrno <> ESysESRCH;
end;
{$endif}

{ ------------------------------------------------------------------------
  Paths as text. }

function IsSep(c: Char): Boolean; inline;
begin
  {$ifdef MSWINDOWS} Result := (c = '\') or (c = '/'); {$else} Result := c = '/'; {$endif}
end;

function IsRoot(const p: RawByteString): Boolean;
{$ifdef MSWINDOWS}
var r: RawByteString; i, n: SizeInt;
begin
  if (p = '') or not IsSep(p[Length(p)]) then Exit(False);
  if Copy(p, 1, 8) = '\\?\UNC\' then r := '\\' + Copy(p, 9, MaxInt)
  else if Copy(p, 1, 4) = '\\?\' then r := Copy(p, 5, MaxInt)
  else r := p;
  if (Length(r) = 3) and (r[2] = ':') then Exit(True);
  if (Length(r) >= 2) and IsSep(r[1]) and IsSep(r[2]) then begin
    n := 0;
    for i := 3 to Length(r) do if IsSep(r[i]) then Inc(n);
    Exit(n = 2);
  end;
  Result := False;
end;
{$else}
begin
  Result := p = '/';
end;
{$endif}

function Parent(const p: RawByteString; out q: RawByteString): Boolean;
var i: SizeInt;
begin
  q := '';
  if IsRoot(p) or (p = '') then Exit(False);
  i := Length(p);
  while (i > 0) and not IsSep(p[i]) do Dec(i);
  if i = 0 then begin q := ''; Exit(True); end;
  q := Copy(p, 1, i - 1);
  if (q = '') or IsRoot(Copy(p, 1, i)) then q := Copy(p, 1, i);
  Result := True;
end;

function MakeDirs(const p: RawByteString; out code: LongInt): Boolean;
var q: RawByteString;
begin
  code := 0;
  if p = '' then Exit(True);
  if MakeDir(p) then Exit(True);
  code := LastError;
  if (code <> E_NOT_FOUND) and (code <> E_NOT_FOUND2) then begin
    Result := IsDirectory(p);
    if Result then code := 0 else if EntryExists(p) then code := E_NOT_DIR;
    Exit;
  end;
  if not Parent(p, q) then begin code := -1; Exit(False); end;
  if not MakeDirs(q, code) then Exit(False);
  if MakeDir(p) then begin code := 0; Exit(True); end;
  code := LastError;
  Result := IsDirectory(p);
  if Result then code := 0 else if EntryExists(p) then code := E_NOT_DIR;
end;

function DirPrefix(const fileName: RawByteString): RawByteString;
var i: SizeInt;
begin
  i := Length(fileName);
  {$ifdef MSWINDOWS}
  while (i > 0) and not IsSep(fileName[i]) and (fileName[i] <> ':') do Dec(i);
  {$else}
  while (i > 0) and not IsSep(fileName[i]) do Dec(i);
  {$endif}
  Result := Copy(fileName, 1, i);
end;

function FreeCorruptPath(const fileName: RawByteString; out r: RawByteString): Boolean;
var n: Integer;
begin
  r := fileName + '.corrupt';
  if not EntryExists(r) then Exit(True);
  for n := 1 to 999 do begin
    r := fileName + '.corrupt.' + IntToStr(n);
    if not EntryExists(r) then Exit(True);
  end;
  r := '';
  Result := False;
end;

{ ------------------------------------------------------------------------
  The names being written, for the interrupt handler (as PJA's): a fixed
  table the handler only reads; a slot is 0 free, 1 being filled, 2 live,
  3 taken by the handler. }

const
  LIVE_SLOTS = 160;
type
  {$ifdef MSWINDOWS} PLiveName = PWideChar; {$else} PLiveName = PAnsiChar; {$endif}
  TLiveSlot = record
    state: LongInt;
    name: PLiveName;
    cap: SizeInt;
  end;
var
  live: array[0..LIVE_SLOTS - 1] of TLiveSlot;
  dying: LongInt;

procedure AwaitDeath;
begin
  repeat Sleep(1000) until False;
end;

function RegisterLive(const path: RawByteString; created: Boolean): Integer;
var i: Integer; n: SizeInt; {$ifdef MSWINDOWS} u: UnicodeString; {$endif}
begin
  {$ifdef MSWINDOWS} u := W(path); n := Length(u); {$else} n := Length(path); {$endif}
  for i := 0 to LIVE_SLOTS - 1 do
    if InterlockedCompareExchange(live[i].state, 1, 0) = 0 then begin
      if live[i].cap < n + 1 then begin
        ReallocMem(live[i].name, (n + 1) * SizeOf(live[i].name^));
        live[i].cap := n + 1;
      end;
      {$ifdef MSWINDOWS}
      if n > 0 then Move(u[1], live[i].name^, n * SizeOf(WideChar));
      {$else}
      if n > 0 then Move(path[1], live[i].name^, n);
      {$endif}
      live[i].name[n] := #0;
      InterlockedExchange(live[i].state, 2);
      if InterlockedCompareExchange(dying, 0, 0) <> 0 then begin
        if created then DeleteEntry(path);
        AwaitDeath;
      end;
      Exit(i);
    end;
  Result := -1;
end;

procedure ReleaseLive(slot: Integer);
begin
  if slot < 0 then Exit;
  if InterlockedCompareExchange(live[slot].state, 0, 2) <> 2 then AwaitDeath;
end;

procedure DeleteLive;
var i: Integer;
begin
  InterlockedExchange(dying, 1);
  for i := 0 to LIVE_SLOTS - 1 do
    if InterlockedCompareExchange(live[i].state, 3, 2) = 2 then
      {$ifdef MSWINDOWS} DeleteFileW(live[i].name); {$else} fpUnlink(live[i].name); {$endif}
end;

{$ifdef MSWINDOWS}
const
  STATUS_CONTROL_C_EXIT_ = $C000013A;

function OnConsoleEvent(ev: DWORD): WINBOOL; stdcall;
begin
  case ev of
    CTRL_C_EVENT, CTRL_BREAK_EVENT, CTRL_CLOSE_EVENT, CTRL_LOGOFF_EVENT, CTRL_SHUTDOWN_EVENT: begin
      DeleteLive;
      ExitProcess(UINT(STATUS_CONTROL_C_EXIT_));
    end;
  end;
  Result := False;
end;

procedure InstallInterruptCleanup;
begin
  SetConsoleCtrlHandler(@OnConsoleEvent, True);
end;
{$else}
procedure OnSignal(sig: LongInt; si: PSigInfo; ctx: PSigContext); cdecl;
var act: SigActionRec; mask: TSigSet;
begin
  DeleteLive;
  FillChar(act, SizeOf(act), 0);
  act.sa_handler := SigActionHandler(Pointer(PtrUInt(SIG_DFL)));
  fpSigAction(sig, @act, nil);
  fpSigEmptySet(mask);
  fpSigAddSet(mask, sig);
  fpSigProcMask(SIG_UNBLOCK, @mask, nil);
  fpKill(fpGetPid, sig);
  fpExit(128 + sig);
end;

procedure InstallInterruptCleanup;
const SIGS: array[0..3] of cint = (SIGINT, SIGTERM, SIGHUP, SIGPIPE);
var act, old: SigActionRec; i: Integer;
begin
  FillChar(act, SizeOf(act), 0);
  act.sa_handler := SigActionHandler(@OnSignal);
  fpSigEmptySet(act.sa_mask);
  for i := 0 to High(SIGS) do fpSigAddSet(act.sa_mask, SIGS[i]);
  act.sa_flags := SA_SIGINFO or SA_RESTART;
  for i := 0 to High(SIGS) do begin
    FillChar(old, SizeOf(old), 0);
    if fpSigAction(SIGS[i], nil, @old) <> 0 then Continue;
    if Pointer(old.sa_handler) = Pointer(PtrUInt(SIG_IGN)) then Continue;
    fpSigAction(SIGS[i], @act, nil);
  end;
end;
{$endif}

{ ------------------------------------------------------------------------ }

function TempName(n: Integer): RawByteString;
begin
  Result := '.plzo-tmp-' + IntToStr(OwnPid) + '-' + IntToStr(n);
end;

function Digits(const s: RawByteString; maxLen: Integer): Boolean;
var i: SizeInt;
begin
  Result := (Length(s) >= 1) and (Length(s) <= maxLen) and ((Length(s) = 1) or (s[1] <> '0'));
  if Result then
    for i := 1 to Length(s) do if not (s[i] in ['0'..'9']) then Exit(False);
end;

function IsTempName(const name: RawByteString; out pid: Int64): Boolean;
var rest: RawByteString; k: SizeInt;
begin
  pid := 0; Result := False;
  if Copy(name, 1, 10) <> '.plzo-tmp-' then Exit;
  rest := Copy(name, 11, MaxInt);
  k := Pos('-', rest);
  if (k = 0) or not Digits(Copy(rest, 1, k - 1), 10) or not Digits(Copy(rest, k + 1, MaxInt), 3) then Exit;
  pid := StrToInt64(Copy(rest, 1, k - 1));
  Result := (pid >= 1) and (pid <= High(LongWord));
end;

destructor TOutFile.Destroy;
begin
  CloseIt;
  inherited Destroy;
end;

procedure TOutFile.CloseIt;
begin
  FreeAndNil(fStream);
  if fd <> THandle(-1) then begin CloseHandleOf(fd); fd := THandle(-1); end;
end;

function OutBegin(const fileName: RawByteString; out o: TOutFile): TFsResult;
var p, t: RawByteString; code: LongInt; n: Integer; f: THandle;
begin
  o := nil;
  if Pos(#0, fileName) > 0 then Exit(FsFail(feIo, -1));
  if Parent(fileName, p) then
    if not MakeDirs(p, code) then Exit(FsFail(feIo, code));
  for n := 0 to 999 do begin
    t := DirPrefix(fileName) + TempName(n);
    { registered before it exists: no instant is left uncovered (the name
      has our pid: the handler never deletes another's file) }
    o := TOutFile.Create;
    o.fd := THandle(-1);
    o.slot := RegisterLive(t, False);
    if CreateNew(t, f) then begin
      o.fd := f; o.path := fileName; o.tmp := t;
      o.fStream := THandleStream.Create(f);
      Exit(FsFail(feNone, 0));
    end;
    code := LastError;
    ReleaseLive(o.slot);
    o.slot := -1;
    FreeAndNil(o);
    { a taken name (another job's temporary): the next one }
    if (code <> E_EXISTS) and not EntryExists(t) then Exit(FsFail(feIo, code));
  end;
  Result := FsFail(feIo, -1);
end;

procedure OutAbort(o: TOutFile);
begin
  if o = nil then Exit;
  o.CloseIt;
  DeleteEntry(o.tmp);
  ReleaseLive(o.slot);
  o.Free;
end;

function OutCommit(o: TOutFile; overwrite: Boolean; mtime: Int64; mode: LongInt): TFsResult;
var code: LongInt; path, tmp: RawByteString; slot: Integer;
begin
  path := o.path; tmp := o.tmp; slot := o.slot;
  SetMeta(o.fd, tmp, mtime, mode);
  if not SyncFile(o.fd) then begin
    code := LastError;
    OutAbort(o);
    Exit(FsFail(feIo, code));
  end;
  o.CloseIt;
  o.Free;
  if not overwrite then begin
    if EntryExists(path) then begin
      DeleteEntry(tmp); ReleaseLive(slot);
      Exit(FsFail(feIo, E_EXISTS));
    end;
    if not MoveNoReplace(tmp, path, code) then begin
      if code = E_EXISTS then begin
        DeleteEntry(tmp); ReleaseLive(slot);
        Exit(FsFail(feIo, code));
      end;
      { no hard links nor renameat2 here (FAT): the name was free a moment
        ago, a plain rename gives it }
      if EntryExists(path) or not RenameEntry(tmp, path) then begin
        if EntryExists(path) then code := E_EXISTS else code := LastError;
        DeleteEntry(tmp); ReleaseLive(slot);
        Exit(FsFail(feIo, code));
      end;
    end;
  end else if not RenameEntry(tmp, path) then begin
    code := LastError;
    DeleteEntry(tmp); ReleaseLive(slot);
    Exit(FsFail(feIo, code));
  end;
  ReleaseLive(slot);
  if not SyncDir(DirPrefix(path), code) then Exit(FsFail(feNotSynced, code));
  Result := FsFail(feNone, 0);
end;

function OutKeep(o: TOutFile; out kept: RawByteString): TFsResult;
var code: LongInt; path, tmp, other: RawByteString; slot: Integer; i: Integer;
begin
  kept := '';
  code := -1;
  path := o.path; tmp := o.tmp; slot := o.slot;
  SyncFile(o.fd);
  o.CloseIt;
  o.Free;
  for i := 1 to 2 do begin
    if i = 1 then begin
      if not FreeCorruptPath(path, other) then Break;
    end else if not FreeCorruptPath(DirPrefix(path) + 'plzo', other) then Break;
    if MoveNoReplace(tmp, other, code) or (not EntryExists(other) and RenameEntry(tmp, other)) then begin
      ReleaseLive(slot);
      kept := other;
      if not SyncDir(DirPrefix(other), code) then Exit(FsFail(feNotSynced, code));
      Exit(FsFail(feNone, 0));
    end;
    code := LastError;
    if not TooLong(code) then Break;
  end;
  DeleteEntry(tmp);
  ReleaseLive(slot);
  Result := FsFail(feCouldNotKeep, code);
end;

function WriteWhole(const fileName: RawByteString; const data: TBytes; overwrite: Boolean): TFsResult;
var o: TOutFile;
begin
  if not overwrite and EntryExists(fileName) then Exit(FsFail(feIo, E_EXISTS));
  Result := OutBegin(fileName, o);
  if not Result.Ok then Exit;
  try
    if Length(data) > 0 then o.Stream.WriteBuffer(data[0], Length(data));
  except
    OutAbort(o);
    Exit(FsFail(feIo, -1));
  end;
  Result := OutCommit(o, overwrite, -1, -1);
end;

{ ------------------------------------------------------------------------
  Leftovers of an interrupted run. }

type TNames = array of RawByteString;

var
  scanLock: TRTLCriticalSection;
  scanned: TNames;

function FirstLook(const dir: RawByteString): Boolean;
var i: SizeInt;
begin
  EnterCriticalSection(scanLock);
  try
    for i := 0 to High(scanned) do if scanned[i] = dir then Exit(False);
    SetLength(scanned, Length(scanned) + 1);
    scanned[High(scanned)] := dir;
    Result := True;
  finally
    LeaveCriticalSection(scanLock);
  end;
end;

procedure AddName(var names: TNames; const s: RawByteString);
begin
  SetLength(names, Length(names) + 1);
  names[High(names)] := s;
end;

function Orphan(pid: Int64): Boolean;
begin
  Result := (pid <> OwnPid) and not PidAlive(pid);
end;

{$ifdef MSWINDOWS}
const FILE_ATTRIBUTE_REPARSE_POINT_ = $400;
function ListLeftovers(const dir: RawByteString): TNames;
var h: THandle; fd: WIN32_FIND_DATAW; name: RawByteString; pid: Int64; now: TFileTime; t, n: QWord;
begin
  Result := nil;
  h := FindFirstFileW(PWideChar(W(dir + '*')), fd);
  if h = INVALID_HANDLE_VALUE then Exit;
  GetSystemTimeAsFileTime(now);
  n := (QWord(now.dwHighDateTime) shl 32) or now.dwLowDateTime;
  repeat
    name := UTF8Encode(UnicodeString(PWideChar(@fd.cFileName[0])));
    if not IsTempName(name, pid) then Continue;
    if (fd.dwFileAttributes and (FILE_ATTRIBUTE_DIRECTORY or FILE_ATTRIBUTE_REPARSE_POINT_)) <> 0 then Continue;
    t := (QWord(fd.ftLastWriteTime.dwHighDateTime) shl 32) or fd.ftLastWriteTime.dwLowDateTime;
    if (t > n) or (n - t < QWord(LEFTOVER_AGE) * 10000000) then Continue;
    if Orphan(pid) then AddName(Result, dir + name);
  until not FindNextFileW(h, fd);
  Windows.FindClose(h);
end;
{$else}
function ListLeftovers(const dir: RawByteString): TNames;
var d: PDir; e: PDirent; name, path: RawByteString; st: Stat; pid: Int64; now: Int64;
begin
  Result := nil;
  if dir = '' then d := fpOpendir(PChar('.')) else d := fpOpendir(PChar(dir));
  if d = nil then Exit;
  now := fpTime;
  repeat
    e := fpReaddir(d^);
    if e = nil then Break;
    name := StrPas(PChar(@e^.d_name[0]));
    if not IsTempName(name, pid) then Continue;
    path := dir + name;
    if (fpLstat(PChar(path), st) <> 0) or not fpS_ISREG(st.st_mode) then Continue;
    if Int64(st.st_mtime) > now - LEFTOVER_AGE then Continue;
    if Orphan(pid) then AddName(Result, path);
  until False;
  fpClosedir(d^);
end;
{$endif}

function CheckLeftovers(const fileName: RawByteString; clean: Boolean): RawByteString;
var dir, list, failed: RawByteString; names: TNames; i, gone: Integer; code: LongInt;

  function Count(n: Integer): RawByteString;
  begin
    if n = 1 then Result := '1 leftover temporary' else Result := IntToStr(n) + ' leftover temporaries';
  end;

begin
  Result := '';
  if Pos(#0, fileName) > 0 then Exit;
  dir := DirPrefix(fileName);
  if not FirstLook(dir) then Exit;
  names := ListLeftovers(dir);
  if Length(names) = 0 then Exit;
  if not clean then begin
    list := '';
    for i := 0 to High(names) do
      if i < 3 then begin
        if i > 0 then list := list + ', ';
        list := list + names[i];
      end;
    if Length(names) > 3 then list := list + ' and ' + IntToStr(Length(names) - 3) + ' more';
    if Length(names) = 1 then list := list + '; --clean-temps deletes it'
    else list := list + '; --clean-temps deletes them';
    Exit('found ' + Count(Length(names)) + ' of an interrupted run: ' + list);
  end;
  gone := 0; failed := ''; code := 0;
  for i := 0 to High(names) do
    if DeleteEntry(names[i]) or (LastError = E_NOT_FOUND) then Inc(gone)
    else if failed = '' then begin code := LastError; failed := names[i]; end;
  Result := 'deleted ' + Count(gone) + ' of an interrupted run';
  if dir <> '' then Result := Result + ' in ' + dir;
  if failed <> '' then
    Result := Result + '; could not delete ' + IntToStr(Length(names) - gone) + ', ' + failed + ': ' +
              SysErrorMessage(code);
end;

initialization
  InitCriticalSection(scanLock);
  {$ifdef UNIX}
  procUmask := fpUmask(&022);
  fpUmask(procUmask);
  {$endif}
finalization
  DoneCriticalSection(scanLock);
end.
