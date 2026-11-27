{ differential test of pas/plzo1x.pas against the system liblzo2 (test-only, dynamic load) }
program pas_test1x;
{$mode objfpc}{$H+}
uses SysUtils, Classes, dynlibs, plzo1x;
type
  TComp = function(src: PByte; n: SizeUInt; dst: PByte; dlen: PSizeUInt; wrk: Pointer): Integer; cdecl;
  TDec  = function(src: PByte; n: SizeUInt; dst: PByte; dlen: PSizeUInt; wrk: Pointer): Integer; cdecl;
var
  h: TLibHandle; wrk1, wrk2: array of Byte;
  rs: QWord = 88172645463325252;
function Rnd: LongWord; begin rs := rs xor (rs shl 13); rs := rs xor (rs shr 7); rs := rs xor (rs shl 17); Result := LongWord(rs); end;
procedure TestFile(const fn: string; var eq, tot: array of Integer);
const names: array[0..4] of string = ('lzo1x_1_compress','lzo1x_1_11_compress','lzo1x_1_12_compress','lzo1x_1_15_compress','lzo1y_1_compress');
      bits: array[0..4] of Integer = (14, 11, 12, 13, 14);
var ms: TMemoryStream; n, l1, l2: SizeUInt; o1, o2: array of Byte; k: Integer; f: TComp;
begin
  ms := TMemoryStream.Create; ms.LoadFromFile(fn); n := ms.Size; if n > 300000 then n := 300000;
  SetLength(o1, n + n div 8 + 1024); SetLength(o2, n + n div 8 + 1024);
  for k := 0 to 4 do
  begin
    f := TComp(GetProcAddress(h, names[k])); l1 := Length(o1); l2 := Length(o2);
    f(ms.Memory, n, @o1[0], @l1, @wrk1[0]);
    if k = 4 then Lzo1y1Compress(ms.Memory, n, @o2[0], l2, @wrk2[0])
    else Lzo1x1Compress(ms.Memory, n, @o2[0], l2, @wrk2[0], bits[k]);
    Inc(tot[k]); if (l1 = l2) and CompareMem(@o1[0], @o2[0], l1) then Inc(eq[k]);
  end;
  ms.Free;
end;
procedure FuzzDecode(v: TLzo1xVariant; const cname, dname: string; iters: Integer);
var raw, comp, o1, o2: array of Byte; it, i, bad: Integer; n, clen, cap, l1, l2: SizeUInt; r1, r2: Integer; c: TComp; d: TDec;
begin
  c := TComp(GetProcAddress(h, cname)); d := TDec(GetProcAddress(h, dname)); bad := 0;
  SetLength(raw, 20000); SetLength(comp, 30000); SetLength(o1, 25000); SetLength(o2, 25000);
  for it := 1 to iters do
  begin
    n := Rnd mod 20000;
    for i := 0 to Integer(n) - 1 do if (i > 50) and (Rnd mod 4 <> 0) then raw[i] := raw[i - 1 - Integer(Rnd mod 50)] else raw[i] := Rnd and $1f;
    clen := Length(comp); c(@raw[0], n, @comp[0], @clen, @wrk1[0]);
    for i := 1 to Rnd mod 4 do
      case Rnd mod 3 of 0: if clen > 0 then comp[Rnd mod clen] := Rnd; 1: clen := Rnd mod (clen + 1); 2: if clen > 0 then comp[Rnd mod clen] := comp[Rnd mod clen] xor 1; end;
    if Rnd mod 3 = 0 then cap := Rnd mod (n + 2) else cap := n + Rnd mod 3;
    l1 := cap; l2 := cap;
    r1 := d(@comp[0], clen, @o1[0], @l1, nil);
    r2 := Lzo1xDecode(v, @comp[0], clen, @o2[0], l2);
    if (r1 <> r2) or (l1 <> l2) or ((l1 > 0) and not CompareMem(@o1[0], @o2[0], l1)) then Inc(bad);
  end;
  WriteLn(dname, ': ', iters, ' fuzz cases, ', bad, ' mismatches');
end;
var eq, tot: array[0..4] of Integer; i: Integer; sr: TSearchRec;
begin
  h := LoadLibrary('liblzo2.so.2'); SetLength(wrk1, 1 shl 22); SetLength(wrk2, 1 shl 16);
  FillChar(eq, SizeOf(eq), 0); FillChar(tot, SizeOf(tot), 0);
  if FindFirst(ParamStr(1) + '/*', faAnyFile, sr) = 0 then
  repeat if (sr.Attr and faDirectory) = 0 then TestFile(ParamStr(1) + '/' + sr.Name, eq, tot); until FindNext(sr) <> 0;
  FindClose(sr);
  for i := 0 to 4 do WriteLn('compressor ', i, ': ', eq[i], '/', tot[i], ' identical');
  FuzzDecode(lvX, 'lzo1x_999_compress', 'lzo1x_decompress_safe', 20000);
  FuzzDecode(lvY, 'lzo1y_999_compress', 'lzo1y_decompress_safe', 20000);
  FuzzDecode(lvZ, 'lzo1z_999_compress', 'lzo1z_decompress_safe', 20000);
end.
