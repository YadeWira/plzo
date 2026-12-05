{ What the command says about itself and the machine (--version, report,
  bench): from PJA (pas/pjasysinfo.pas), MIT. The paths are those of the
  LZO1X decoder: plain (the Pascal code) and, in an x86-64 or AArch64 build
  made with the assembly object (make cli), asm. }
unit plzosysinfo;

{$I plzocli.inc}
{$ifopt R-}{$fatal plzosysinfo: range checks ($R+) are mandatory}{$endif}
{$ifopt Q-}{$fatal plzosysinfo: overflow checks ($Q+) are mandatory}{$endif}

interface

uses SysUtils, plzoinfo, plzo1x, plzolz6, plzocm;

const
  PLZO_VERSION = '0.2.0';
  ISSUES_URL = 'https://github.com/YadeWira/plzo/issues';

var
  { set by the program, which is compiled every time }
  BuildCommit: string = '';
  BuildDate: string = '';

{ the LZO1X decoder's path in use (plain or asm), and every one of this build }
function CpuPath: string;
function CpuPathsSupported: string;
function TargetName: string;
function FpcVersion: string;
function CpuName: string;
function CpuFeatures: string;
{ AVX2 (with the system saving its registers), BMI2 and POPCNT: what the
  AVX2 copy of lzocm is built for (plzocm) }
function HasAvx2Bmi2Popcnt: Boolean;
function SystemName: string;
{ the processors this process may use, and the threads by default (up to 8) }
function DefaultThreads: Integer;
procedure DescribeSystem(n: TInfoNode);
{ "name: value" a line; withVersion: the first line plzo's version }
function SystemText(withVersion: Boolean): string;

implementation

uses
  {$ifdef UNIX} BaseUnix, {$endif}
  {$ifdef MSWINDOWS} Windows, {$endif}
  Classes, plzocpu;

{$ifdef CPUX86_64}
{$asmmode intel}
procedure CpuId(leaf, sub: LongWord; out a, b, c, d: LongWord);
var ra, rb, rc, rd: LongWord;
begin
  asm
    push rbx
    mov eax, leaf
    mov ecx, sub
    cpuid
    mov ra, eax
    mov rb, ebx
    mov rc, ecx
    mov rd, edx
    pop rbx
  end ['rax', 'rcx', 'rdx'];
  a := ra; b := rb; c := rc; d := rd;
end;

function XGetBv0: LongWord;
var r: LongWord;
begin
  asm
    xor ecx, ecx
    xgetbv
    mov r, eax
  end ['rax', 'rcx', 'rdx'];
  Result := r;
end;
{$endif}

function HasSse41: Boolean;
{$ifdef CPUX86_64} var a, b, c, d: LongWord; {$endif}
begin
  Result := False;
  {$ifdef CPUX86_64}
  CpuId(1, 0, a, b, c, d);
  Result := c and (1 shl 19) <> 0;
  {$endif}
end;

{ AVX2, and the system saving the 256-bit registers }
function HasAvx2: Boolean;
{$ifdef CPUX86_64} var a, b, c, d, top: LongWord; {$endif}
begin
  Result := False;
  {$ifdef CPUX86_64}
  CpuId(0, 0, top, b, c, d);
  if top < 7 then Exit;
  CpuId(1, 0, a, b, c, d);
  if (c and (1 shl 27) = 0) or (c and (1 shl 28) = 0) then Exit;
  if XGetBv0 and 6 <> 6 then Exit;
  CpuId(7, 0, a, b, c, d);
  Result := b and (1 shl 5) <> 0;
  {$endif}
end;

function HasAvx2Bmi2Popcnt: Boolean;
{$ifdef CPUX86_64} var a, b, c, d: LongWord; {$endif}
begin
  Result := False;
  {$ifdef CPUX86_64}
  if not HasAvx2 then Exit;
  CpuId(1, 0, a, b, c, d);
  if c and (1 shl 23) = 0 then Exit;
  CpuId(7, 0, a, b, c, d);
  Result := b and (1 shl 8) <> 0;
  {$endif}
end;

function CpuName: string;
{$ifdef CPUX86_64} var b, c, d, top: LongWord; leaf: LongWord; i: Integer; regs: array[0..3] of LongWord;
                   raw: array[0..47] of Char; {$endif}
{$ifdef LINUX} var f: TStringList; k: Integer; {$endif}
begin
  Result := '';
  {$ifdef CPUX86_64}
  CpuId($80000000, 0, top, b, c, d);
  if top >= $80000004 then begin
    for leaf := $80000002 to $80000004 do begin
      CpuId(leaf, 0, regs[0], regs[1], regs[2], regs[3]);
      for i := 0 to 3 do Move(regs[i], raw[(leaf - $80000002) * 16 + i * 4], 4);
    end;
    for i := 0 to 47 do
      if raw[i] = #0 then Break
      else if raw[i] in [#32..#126] then Result := Result + raw[i];
    Result := Trim(Result);
  end;
  {$endif}
  {$ifdef LINUX}
  if Result = '' then begin
    f := TStringList.Create;
    try
      try
        f.LoadFromFile('/proc/cpuinfo');
        for k := 0 to f.Count - 1 do
          if (Pos('model name', f[k]) = 1) or (Pos('Model', f[k]) = 1) or (Pos('Hardware', f[k]) = 1) then begin
            Result := Trim(Copy(f[k], Pos(':', f[k]) + 1, MaxInt));
            if Result <> '' then Break;
          end;
      except
        Result := '';
      end;
    finally
      f.Free;
    end;
  end;
  {$endif}
end;

function CpuFeatures: string;
begin
  Result := '';
  {$ifdef CPUX86_64}
  Result := 'sse2';
  if HasSse41 then Result := Result + ' sse4.1';
  if HasAvx2 then Result := Result + ' avx2';
  {$else}
  {$ifdef CPUI386} Result := 'x86 (32-bit: the plain path only)'; {$endif}
  {$endif}
  if Result = '' then Result := 'none used';
end;

function CpuPath: string;
begin
  if Lzo1xUseAsm then Result := 'asm' else Result := 'plain';
end;

function CpuPathsSupported: string;
begin
  if LZO1X_ASM = '' then Result := 'plain' else Result := 'plain asm';
end;

function TargetName: string;
begin
  Result := LowerCase({$I %FPCTARGETCPU%} + '-' + {$I %FPCTARGETOS%});
end;

function FpcVersion: string;
begin
  Result := {$I %FPCVERSION%};
end;

{$ifdef MSWINDOWS}
type
  { RTL_OSVERSIONINFOW is OSVERSIONINFOW }
  TRtlGetVersion = function(var v: TOSVersionInfoW): LongInt; stdcall;
{$endif}

function SystemName: string;
{$ifdef UNIX} var u: UtsName; {$endif}
{$ifdef MSWINDOWS} var v: TOSVersionInfoA; w: TOSVersionInfoW; get: TRtlGetVersion; {$endif}
begin
  Result := '';
  {$ifdef UNIX}
  if fpUname(u) = 0 then
    Result := StrPas(PChar(@u.sysname[0])) + ' ' + StrPas(PChar(@u.release[0])) + ' ' + StrPas(PChar(@u.machine[0]));
  {$endif}
  {$ifdef MSWINDOWS}
  FillChar(v, SizeOf(v), 0);
  v.dwOSVersionInfoSize := SizeOf(v);
  FillChar(w, SizeOf(w), 0);
  w.dwOSVersionInfoSize := SizeOf(w);
  { GetVersionEx says 6.2 on any Windows past 8 to a program without a
    manifest: ntdll's RtlGetVersion tells the truth (on XP too) }
  get := TRtlGetVersion(GetProcAddress(GetModuleHandle('ntdll.dll'), 'RtlGetVersion'));
  if (@get <> nil) and (get(w) = 0) then begin
    v.dwMajorVersion := w.dwMajorVersion; v.dwMinorVersion := w.dwMinorVersion; v.dwBuildNumber := w.dwBuildNumber;
  end;
  if (w.dwMajorVersion <> 0) or GetVersionExA(@v) then
    Result := 'Windows ' + IntToStr(v.dwMajorVersion) + '.' + IntToStr(v.dwMinorVersion) + ' build ' +
              IntToStr(v.dwBuildNumber)
  else Result := 'Windows';
  {$endif}
  if Result = '' then Result := {$I %FPCTARGETOS%};
end;

function DefaultThreads: Integer;
begin
  Result := CpuCount;
  if Result > 8 then Result := 8;
  if Result < 1 then Result := 1;
end;

procedure DescribeSystem(n: TInfoNode);
begin
  n.Str('plzo', PLZO_VERSION);
  n.Str('commit', BuildCommit);
  n.Str('built', BuildDate);
  n.Str('fpc', FpcVersion);
  if Lz6Built and CmBuilt then n.Str('c_compiler', 'lz6 ' + LZ6_VENDORED + ' (vendor/lz6, for rr) and lzocm (c/plzo_cm.c, for r) only')
  else if Lz6Built then n.Str('c_compiler', 'lz6 ' + LZ6_VENDORED + ' only (vendor/lz6, for rr)')
  else if CmBuilt then n.Str('c_compiler', 'lzocm only (c/plzo_cm.c, for r)')
  else n.Str('c_compiler', 'none (Pascal only)');
  n.Str('target', TargetName);
  n.Str('system', SystemName);
  n.Str('cpu', CpuName);
  n.Str('cpu_features', CpuFeatures);
  n.Str('cpu_path', CpuPath);
  n.Str('cpu_paths_supported', CpuPathsSupported);
  if LZO1X_ASM = '' then n.Str('asm_decoder', 'none')
  else n.Str('asm_decoder', 'LZO1X, ' + LZO1X_ASM);
  if Lz6Built then n.Str('lz6', LZ6_VENDORED + ' (rr, levels ' + IntToStr(LZ6_LEVEL_MIN) + ' .. ' + IntToStr(LZ6_LEVEL_MAX) + ')')
  else n.Str('lz6', 'none (built with NOLZ6=1: no rr)');
  if CmBuilt then
    n.Str('cm', 'lzocm (r, levels ' + IntToStr(CM_LEVEL_MIN) + ' .. ' + IntToStr(CM_LEVEL_MAX) + '; path ' + CmPath + ')')
  else n.Str('cm', 'none (built with NOCM=1: no r)');
  n.Num('processors', CpuCount);
  n.Num('default_threads', DefaultThreads);
end;

function SystemText(withVersion: Boolean): string;
var n: TInfoNode; sl: TStringList; k: Integer;
begin
  Result := '';
  n := TInfoNode.Create(ikObject);
  sl := TStringList.Create;
  try
    DescribeSystem(n);
    n.Render(sl);
    for k := 0 to sl.Count - 1 do
      if withVersion or (k > 0) then Result := Result + sl[k] + LineEnding;
  finally
    sl.Free;
    n.Free;
  end;
end;

end.
