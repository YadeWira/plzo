{ From PJA (pas/pjacpu.pas), MIT. }
{ How many processors this process may use. FreePascal 3.2's
  TThread.ProcessorCount says 1 on every Unix, so the command's default
  (every processor, up to 8) was one thread on Linux and macOS: here Linux
  counts the CPUs of the process's affinity mask (what a container or
  taskset leaves it), other Unixes ask sysconf, and Windows keeps the RTL's
  answer, which is right there. }
unit plzocpu;
{$I plzocli.inc}

interface

function CpuCount: Integer;
{ the machine's physical memory in bytes (0: not known) }
function PhysicalMemory: QWord;

implementation

uses Classes {$ifdef UNIX}, ctypes{$endif} {$ifdef MSWINDOWS}, Windows{$endif};

{$ifdef UNIX}
function sysconf(name: cint): clong; cdecl; external 'c';
{$ifdef LINUX}
function sched_getaffinity(pid: cint; size: csize_t; mask: Pointer): cint; cdecl; external 'c';
const SC_NPROCESSORS_ONLN = 84;
const SC_PAGESIZE = 30; SC_PHYS_PAGES = 85;
{$else}
{ macOS and the BSDs }
const SC_NPROCESSORS_ONLN = 58;
{$endif}
{$endif}

function CpuCount: Integer;
{$ifdef LINUX}
var mask: array[0..127] of Byte; i, b: Integer;
{$endif}
begin
  Result := 0;
  {$ifdef LINUX}
  FillChar(mask, SizeOf(mask), 0);
  if sched_getaffinity(0, SizeOf(mask), @mask) = 0 then
    for i := 0 to High(mask) do
      for b := 0 to 7 do
        if mask[i] and (1 shl b) <> 0 then Inc(Result);
  {$endif}
  {$ifdef UNIX}
  if Result < 1 then Result := sysconf(SC_NPROCESSORS_ONLN);
  {$else}
  Result := TThread.ProcessorCount;
  {$endif}
  if Result < 1 then Result := 1;
end;

{$ifdef MSWINDOWS}
type
  TMemoryStatusEx = record
    dwLength, dwMemoryLoad: DWORD;
    ullTotalPhys, ullAvailPhys, ullTotalPageFile, ullAvailPageFile, ullTotalVirtual, ullAvailVirtual,
      ullAvailExtendedVirtual: QWord;
  end;
function GlobalMemoryStatusEx(var m: TMemoryStatusEx): BOOL; stdcall; external 'kernel32.dll';
{$endif}

function PhysicalMemory: QWord;
{$ifdef LINUX} var pages, size: clong; {$endif}
{$ifdef MSWINDOWS} var m: TMemoryStatusEx; {$endif}
begin
  Result := 0;
  {$ifdef LINUX}
  pages := sysconf(SC_PHYS_PAGES); size := sysconf(SC_PAGESIZE);
  if (pages > 0) and (size > 0) then Result := QWord(pages) * QWord(size);
  {$endif}
  {$ifdef MSWINDOWS}
  FillChar(m, SizeOf(m), 0);
  m.dwLength := SizeOf(m);
  if GlobalMemoryStatusEx(m) then Result := m.ullTotalPhys;
  {$endif}
end;

end.
