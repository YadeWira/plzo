{ plzo - differential test of the native Pascal port (pas/*.pas) against the
  C library build/libplzo.so (loaded with dynlibs; test-only).
  usage: pas_diff [corpus_dir [max_files [fuzz_scale]]]
    corpus_dir default /mnt/IA_LAB/agentes/plzo/corpus, files cut to 200 KB
    env PLZO_LIB = path of libplzo.so (default build/libplzo.so)
  Prints identical/total per item; exit code 1 if anything differs.
  SPDX-License-Identifier: MIT }
program pas_diff;

{$mode objfpc}{$H+}{$pointermath on}{$R-}{$Q-}

uses SysUtils, Classes, Math, StrUtils, dynlibs, plzo1x, plzocheck, plzodec, plzo999, plzo1bc,
  plzo1, plzo1f, plzo2a, plzoopt, plzolzop, plzo;

type
  TCDec  = function(src: PByte; n: SizeUInt; dst: PByte; dlen: PSizeUInt; safe: Integer): Integer; cdecl;
  TCDecD = function(src: PByte; n: SizeUInt; dst: PByte; dlen: PSizeUInt; dict: PByte; dictlen: SizeUInt; safe: Integer): Integer; cdecl;
  TCCompW = function(src: PByte; n: SizeUInt; dst: PByte; dlen: PSizeUInt; wrk: Pointer): Integer; cdecl;
  TCCompBits = function(src: PByte; n: SizeUInt; dst: PByte; dlen: PSizeUInt; wrk: Pointer; bits: LongWord): Integer; cdecl;
  TCCompLvl = function(src: PByte; n: SizeUInt; dst: PByte; dlen: PSizeUInt; level: Integer): Integer; cdecl;
  TCCompWL = function(src: PByte; n: SizeUInt; dst: PByte; dlen: PSizeUInt; wrk: Pointer; level: Integer): Integer; cdecl;
  TCComp = function(src: PByte; n: SizeUInt; dst: PByte; dlen: PSizeUInt): Integer; cdecl;
  TCOpt = function(c: PByte; clen: SizeUInt; orig: PByte; olen: SizeUInt): Integer; cdecl;
  TCSum = function(v: LongWord; buf: Pointer; n: SizeUInt): LongWord; cdecl;
  TCRead = function(ctx: Pointer; buf: Pointer; n: SizeUInt): SizeUInt; cdecl;
  TCWrite = function(ctx: Pointer; buf: Pointer; n: SizeUInt): Integer; cdecl;
  TCLzopC = function(h: PLzopHeader; rd: TCRead; rctx: Pointer; wr: TCWrite; wctx: Pointer): Integer; cdecl;
  TCLzopD = function(rd: TCRead; rctx: Pointer; wr: TCWrite; wctx: Pointer; opts: LongWord;
    first: PLzopHeader; members, warnings: PLongWord): Integer; cdecl;
  TCHdrInit = function(h: PLzopHeader; level: Integer): Integer; cdecl;
  TLzoW = function(src: PByte; n: SizeUInt; dst: PByte; dlen: PSizeUInt; wrk: Pointer): Integer; cdecl;
  TLzoDictW = function(src: PByte; n: SizeUInt; dst: PByte; dlen: PSizeUInt; wrk: Pointer; dict: PByte; dictlen: SizeUInt): Integer; cdecl;

  TCompKind = (ck1x1, ck1y1, ck1x999, ck1y999, ck1z999, ck1b, ck1c, ck1c999, ck1, ck1a, ck1_99, ck1a_99,
    ck1f1, ck1f999, ck2a999);
  TCompItem = record
    kind: TCompKind;
    level: Integer;
    name: string;
    eq, tot, rtbad: Integer;
  end;

var
  lib, sys: TLibHandle;
  items: array of TCompItem;
  wrkC: array of Byte;
  rs: QWord = 88172645463325252;
  anyDiff: Boolean = False;
  c_1x1: TCCompBits; c_1y1: TCCompW;
  c_1x999, c_1y999, c_1z999: TCCompLvl;
  c_1b, c_1c: TCCompWL;
  c_1c999, c_2a999: TCComp;
  c_1, c_1a, c_1_99, c_1a_99, c_1f1, c_1f999: TCCompW;
  c_d1b, c_d1c, c_d1f, c_d1, c_d1a, c_d2a: TCDec;
  c_d1x, c_d1y, c_d1z: TCDecD;
  c_opt, c_opty: TCOpt;
  c_adler, c_crc: TCSum;
  c_lzopc: TCLzopC; c_lzopd: TCLzopD; c_hinit: TCHdrInit;
  s_1z999: TLzoW;
  s_1x999d, s_1y999d, s_1z999d: TLzoDictW;
  sysWrk: array of Byte;

function Rnd: LongWord;
begin
  rs := rs xor (rs shl 13); rs := rs xor (rs shr 7); rs := rs xor (rs shl 17);
  Result := LongWord(rs);
end;

function RndN(n: SizeUInt): SizeUInt;
begin
  if n = 0 then exit(0);
  Result := ((QWord(Rnd) shl 32) or Rnd) mod n;
end;

procedure Report(const name: string; eq, tot: Integer; const extra: string = '');
begin
  WriteLn(Format('%-26s %8d/%-8d identical%s', [name, eq, tot, extra]));
  if eq <> tot then anyDiff := True;
end;

function Sym(h: TLibHandle; const n: string): Pointer;
begin
  Result := GetProcAddress(h, n);
  if Result = nil then begin WriteLn('missing symbol ', n); Halt(2); end;
end;

procedure LoadC;
var
  path: string;
begin
  path := GetEnvironmentVariable('PLZO_LIB');
  if path = '' then path := ExpandFileName('build/libplzo.so');
  lib := LoadLibrary(path);
  if lib = NilHandle then begin WriteLn('cannot load ', path); Halt(2); end;
  c_1x1 := TCCompBits(Sym(lib, 'plzo_1x_1_compress_bits'));
  c_1y1 := TCCompW(Sym(lib, 'plzo_1y_1_compress'));
  c_1x999 := TCCompLvl(Sym(lib, 'plzo_1x_999_compress_level'));
  c_1y999 := TCCompLvl(Sym(lib, 'plzo_1y_999_compress_level'));
  c_1z999 := TCCompLvl(Sym(lib, 'plzo_1z_999_compress_level'));
  c_1b := TCCompWL(Sym(lib, 'plzo_1b_compress'));
  c_1c := TCCompWL(Sym(lib, 'plzo_1c_compress'));
  c_1c999 := TCComp(Sym(lib, 'plzo_1c_999_compress'));
  c_2a999 := TCComp(Sym(lib, 'plzo_2a_999_compress'));
  c_1 := TCCompW(Sym(lib, 'plzo_1_compress'));
  c_1a := TCCompW(Sym(lib, 'plzo_1a_compress'));
  c_1_99 := TCCompW(Sym(lib, 'plzo_1_99_compress'));
  c_1a_99 := TCCompW(Sym(lib, 'plzo_1a_99_compress'));
  c_1f1 := TCCompW(Sym(lib, 'plzo_1f_1_compress'));
  c_1f999 := TCCompW(Sym(lib, 'plzo_1f_999_compress'));
  c_d1b := TCDec(Sym(lib, 'plzo_1b_decode'));
  c_d1c := TCDec(Sym(lib, 'plzo_1c_decode'));
  c_d1f := TCDec(Sym(lib, 'plzo_1f_decode'));
  c_d1 := TCDec(Sym(lib, 'plzo_1_decode'));
  c_d1a := TCDec(Sym(lib, 'plzo_1a_decode'));
  c_d2a := TCDec(Sym(lib, 'plzo_2a_decode'));
  c_d1x := TCDecD(Sym(lib, 'plzo_1x_decode'));
  c_d1y := TCDecD(Sym(lib, 'plzo_1y_decode'));
  c_d1z := TCDecD(Sym(lib, 'plzo_1z_decode'));
  c_opt := TCOpt(Sym(lib, 'plzo_1x_optimize'));
  c_opty := TCOpt(Sym(lib, 'plzo_1y_optimize'));
  c_adler := TCSum(Sym(lib, 'plzo_adler32'));
  c_crc := TCSum(Sym(lib, 'plzo_crc32'));
  c_lzopc := TCLzopC(Sym(lib, 'plzo_lzop_compress'));
  c_lzopd := TCLzopD(Sym(lib, 'plzo_lzop_decompress'));
  c_hinit := TCHdrInit(Sym(lib, 'plzo_lzop_header_init'));
  { optional: system liblzo2, only used to generate LZO1Z / dictionary
    streams as decoder test input }
  sys := LoadLibrary('liblzo2.so.2');
  if sys <> NilHandle then
  begin
    s_1z999 := TLzoW(GetProcAddress(sys, 'lzo1z_999_compress'));
    s_1x999d := TLzoDictW(GetProcAddress(sys, 'lzo1x_999_compress_dict'));
    s_1y999d := TLzoDictW(GetProcAddress(sys, 'lzo1y_999_compress_dict'));
    s_1z999d := TLzoDictW(GetProcAddress(sys, 'lzo1z_999_compress_dict'));
    SetLength(sysWrk, 1 shl 20);
  end;
  SetLength(wrkC, 1 shl 18);
end;

{ ------------------------------------------------------------------ }
{ compressors }

procedure AddItem(k: TCompKind; lvl: Integer; const nm: string);
var
  n: Integer;
begin
  n := Length(items); SetLength(items, n + 1);
  items[n].kind := k; items[n].level := lvl; items[n].name := nm;
  items[n].eq := 0; items[n].tot := 0; items[n].rtbad := 0;
end;

procedure BuildItems;
var
  l: Integer;
begin
  AddItem(ck1x1, 14, 'lzo1x_1'); AddItem(ck1x1, 11, 'lzo1x_1_11');
  AddItem(ck1x1, 12, 'lzo1x_1_12'); AddItem(ck1x1, 13, 'lzo1x_1_15');
  AddItem(ck1y1, 0, 'lzo1y_1');
  for l := 1 to 9 do AddItem(ck1x999, l, 'lzo1x_999 L' + IntToStr(l));
  for l := 1 to 9 do AddItem(ck1y999, l, 'lzo1y_999 L' + IntToStr(l));
  for l := 1 to 9 do AddItem(ck1z999, l, 'lzo1z_999 L' + IntToStr(l));
  for l := 1 to 9 do AddItem(ck1b, l, 'lzo1b_' + IntToStr(l));
  AddItem(ck1b, 99, 'lzo1b_99'); AddItem(ck1b, 999, 'lzo1b_999');
  for l := 1 to 9 do AddItem(ck1c, l, 'lzo1c_' + IntToStr(l));
  AddItem(ck1c, 99, 'lzo1c_99'); AddItem(ck1c999, 0, 'lzo1c_999');
  AddItem(ck1, 0, 'lzo1'); AddItem(ck1a, 0, 'lzo1a');
  AddItem(ck1_99, 0, 'lzo1_99'); AddItem(ck1a_99, 0, 'lzo1a_99');
  AddItem(ck1f1, 0, 'lzo1f_1'); AddItem(ck1f999, 0, 'lzo1f_999');
  AddItem(ck2a999, 0, 'lzo2a_999');
end;

function RunC(const it: TCompItem; src: PByte; n: SizeUInt; dst: PByte; var dlen: SizeUInt): Integer;
begin
  case it.kind of
    ck1x1: Result := c_1x1(src, n, dst, @dlen, @wrkC[0], it.level);
    ck1y1: Result := c_1y1(src, n, dst, @dlen, @wrkC[0]);
    ck1x999: Result := c_1x999(src, n, dst, @dlen, it.level);
    ck1y999: Result := c_1y999(src, n, dst, @dlen, it.level);
    ck1z999: Result := c_1z999(src, n, dst, @dlen, it.level);
    ck1b: Result := c_1b(src, n, dst, @dlen, nil, it.level);
    ck1c: Result := c_1c(src, n, dst, @dlen, nil, it.level);
    ck1c999: Result := c_1c999(src, n, dst, @dlen);
    ck1: Result := c_1(src, n, dst, @dlen, nil);
    ck1a: Result := c_1a(src, n, dst, @dlen, nil);
    ck1_99: Result := c_1_99(src, n, dst, @dlen, nil);
    ck1a_99: Result := c_1a_99(src, n, dst, @dlen, nil);
    ck1f1: Result := c_1f1(src, n, dst, @dlen, nil);
    ck1f999: Result := c_1f999(src, n, dst, @dlen, nil);
    ck2a999: Result := c_2a999(src, n, dst, @dlen);
  else
    Result := -100;
  end;
end;

{ through the façade (it calls the individual units) }
function RunP(const it: TCompItem; src: PByte; n: SizeUInt; dst: PByte; var dlen: SizeUInt;
  out v: TPlzoVariant): Integer;
var
  m: TPlzoMethod;
begin
  case it.kind of
    ck1x1: case it.level of 14: m := pm1X_1; 11: m := pm1X_1_11; 12: m := pm1X_1_12; else m := pm1X_1_15; end;
    ck1y1: m := pm1Y_1;
    ck1x999: m := pm1X_999;
    ck1y999: m := pm1Y_999;
    ck1z999: m := pm1Z_999;
    ck1b: m := pm1B;
    ck1c: m := pm1C;
    ck1c999: m := pm1C_999;
    ck1: m := pm1;
    ck1a: m := pm1A;
    ck1_99: m := pm1_99;
    ck1a_99: m := pm1A_99;
    ck1f1: m := pm1F_1;
    ck1f999: m := pm1F_999;
  else
    m := pm2A_999;
  end;
  v := PlzoMethodVariant(m);
  Result := PlzoCompress(m, src, n, dst, dlen, it.level);
end;

var
  bufA, bufB, bufR: array of Byte;

procedure CompareComp(var it: TCompItem; src: PByte; n: SizeUInt);
var
  l1, l2, lr, cap: SizeUInt;
  r1, r2, rr: Integer;
  v: TPlzoVariant;
begin
  cap := n + n div 8 + 1024;
  if SizeUInt(Length(bufA)) < cap then
  begin
    SetLength(bufA, cap); SetLength(bufB, cap); SetLength(bufR, cap);
  end;
  l1 := cap; l2 := cap;
  r1 := RunC(it, src, n, @bufA[0], l1);
  r2 := RunP(it, src, n, @bufB[0], l2, v);
  Inc(it.tot);
  if (r1 = r2) and (l1 = l2) and ((r1 <> 0) or CompareMem(@bufA[0], @bufB[0], l1)) then Inc(it.eq)
  else if GetEnvironmentVariable('V') <> '' then
    WriteLn('  diff ', it.name, ' n=', n, ' rc ', r1, '/', r2, ' len ', l1, '/', l2);
  if r2 = 0 then
  begin
    lr := n + 16;
    rr := PlzoDecode(v, @bufB[0], l2, @bufR[0], lr);
    if (rr <> 0) or (lr <> n) or ((n > 0) and not CompareMem(@bufR[0], src, n)) then Inc(it.rtbad);
  end;
end;

{ structured random data: literals from a small alphabet, copies at short
  and far distances, zero runs }
procedure GenData(var d: array of Byte; n: SizeUInt);
var
  i, k, len, off: SizeUInt;
  alpha, mode: LongWord;
begin
  alpha := 1 + Rnd mod 256;
  mode := Rnd mod 4;
  i := 0;
  while i < n do
  begin
    case Rnd mod 8 of
      0..2:
        begin
          d[i] := Byte(Rnd mod alpha); Inc(i);
        end;
      3..5:
        if i > 2 then
        begin
          len := 2 + RndN(40); if Rnd mod 16 = 0 then len := 2 + RndN(3000);
          case mode of
            0: off := 1 + RndN(64);
            1: off := 1 + RndN(4096);
          else
            if Rnd mod 2 = 0 then off := 1 + RndN(70000) else off := 1 + RndN(20000);
          end;
          if off > i then off := 1 + RndN(i);
          k := 0;
          while (k < len) and (i < n) do begin d[i] := d[i - off]; Inc(i); Inc(k); end;
        end
        else begin d[i] := Byte(Rnd); Inc(i); end;
      6:
        begin
          len := 1 + RndN(300);
          k := 0;
          while (k < len) and (i < n) do begin d[i] := 0; Inc(i); Inc(k); end;
        end;
    else
      begin
        len := 1 + RndN(64);
        k := 0;
        while (k < len) and (i < n) do begin d[i] := Byte(Rnd); Inc(i); Inc(k); end;
      end;
    end;
  end;
end;

function FuzzSize: SizeUInt;
begin
  case Rnd mod 10 of
    0: Result := RndN(32);
    1..5: Result := RndN(4096);
    6..8: Result := RndN(40000);
  else
    Result := 60000 + RndN(80000);
  end;
end;

var
  corpus: TStringList;
  maxFiles, fuzzScale: Integer;

procedure TestCompressors;
var
  i, f, it: Integer;
  ms: TMemoryStream;
  n: SizeUInt;
  data: array of Byte;
  rcs: array[0..6] of Integer;
  l1, l2: SizeUInt;
  ok, tot: Integer;
  t0: QWord;
begin
  BuildItems;
  t0 := GetTickCount64;
  ms := TMemoryStream.Create;
  for f := 0 to corpus.Count - 1 do
  begin
    ms.LoadFromFile(corpus[f]);
    n := ms.Size; if n > 200 * 1024 then n := 200 * 1024;
    for i := 0 to High(items) do CompareComp(items[i], ms.Memory, n);
  end;
  ms.Free;
  WriteLn('--- compressors on ', corpus.Count, ' corpus files (first <= 200 KB), ',
    (GetTickCount64 - t0) div 1000, ' s');
  for i := 0 to High(items) do
  begin
    Report(items[i].name, items[i].eq, items[i].tot,
      IfThen(items[i].rtbad <> 0, Format('  (%d Pascal round-trip failures)', [items[i].rtbad]), ''));
    items[i].eq := 0; items[i].tot := 0; items[i].rtbad := 0;
  end;

  t0 := GetTickCount64;
  SetLength(data, 140000);
  for it := 1 to 150 * fuzzScale do
  begin
    n := FuzzSize;
    GenData(data, n);
    for i := 0 to High(items) do
      if (items[i].kind in [ck1x999, ck1y999, ck1z999]) and (items[i].level >= 8) and (n > 40000) and (it mod 4 <> 0) then
        continue   { keep the run time bounded }
      else
        CompareComp(items[i], @data[0], n);
  end;
  WriteLn('--- compressors on fuzz inputs, ', (GetTickCount64 - t0) div 1000, ' s');
  for i := 0 to High(items) do
    Report(items[i].name, items[i].eq, items[i].tot,
      IfThen(items[i].rtbad <> 0, Format('  (%d Pascal round-trip failures)', [items[i].rtbad]), ''));

  { invalid levels: same return code }
  ok := 0; tot := 0;
  SetLength(bufA, 4096); SetLength(bufB, 4096);
  for i := 0 to 6 do rcs[i] := 0;
  for it := 0 to 5 do
  begin
    l1 := 4096; l2 := 4096;
    case it of
      0: begin rcs[0] := c_1x999(@data[0], 100, @bufA[0], @l1, 0); rcs[1] := Lzo1x999Compress(@data[0], 100, @bufB[0], l2, 0); end;
      1: begin rcs[0] := c_1y999(@data[0], 100, @bufA[0], @l1, 10); rcs[1] := Lzo1y999Compress(@data[0], 100, @bufB[0], l2, 10); end;
      2: begin rcs[0] := c_1b(@data[0], 100, @bufA[0], @l1, nil, 10); rcs[1] := Lzo1bCompress(@data[0], 100, @bufB[0], l2, 10); end;
      3: begin rcs[0] := c_1c(@data[0], 100, @bufA[0], @l1, nil, 999); rcs[1] := Lzo1cCompress(@data[0], 100, @bufB[0], l2, 999); end;
      4: begin rcs[0] := c_1c(@data[0], 100, @bufA[0], @l1, nil, 0); rcs[1] := Lzo1cCompress(@data[0], 100, @bufB[0], l2, 0); end;
      5: begin rcs[0] := c_1b(@data[0], 100, @bufA[0], @l1, nil, 100); rcs[1] := Lzo1bCompress(@data[0], 100, @bufB[0], l2, 100); end;
    end;
    Inc(tot); if rcs[0] = rcs[1] then Inc(ok);
  end;
  Report('invalid levels (rc)', ok, tot);
end;

{ ------------------------------------------------------------------ }
{ decoders }

type
  TDecVar = (dv1, dv1a, dv1b, dv1c, dv1f, dv1x, dv1y, dv1z, dv2a);

const
  DecNames: array[TDecVar] of string = ('lzo1', 'lzo1a', 'lzo1b', 'lzo1c', 'lzo1f',
    'lzo1x', 'lzo1y', 'lzo1z', 'lzo2a');
  DecPv: array[TDecVar] of TPlzoVariant = (pv1, pv1A, pv1B, pv1C, pv1F, pv1X, pv1Y, pv1Z, pv2A);

{ a valid stream of variant v for raw[0..n) (with dict for X/Y/Z if given) }
function MakeStream(v: TDecVar; raw: PByte; n: SizeUInt; comp: PByte; dict: PByte; dictlen: SizeUInt): SizeUInt;
var
  l: SizeUInt;
  lvl: Integer;
begin
  l := n + n div 8 + 1024;
  lvl := 1 + Integer(Rnd mod 9);
  case v of
    dv1: if Rnd mod 2 = 0 then c_1(raw, n, comp, @l, nil) else c_1_99(raw, n, comp, @l, nil);
    dv1a: if Rnd mod 2 = 0 then c_1a(raw, n, comp, @l, nil) else c_1a_99(raw, n, comp, @l, nil);
    dv1b: if Rnd mod 4 = 0 then c_1b(raw, n, comp, @l, nil, 999) else c_1b(raw, n, comp, @l, nil, lvl);
    dv1c: if Rnd mod 4 = 0 then c_1c999(raw, n, comp, @l) else c_1c(raw, n, comp, @l, nil, lvl);
    dv1f: if Rnd mod 2 = 0 then c_1f1(raw, n, comp, @l, nil) else c_1f999(raw, n, comp, @l, nil);
    dv1x:
      if (dict <> nil) and Assigned(s_1x999d) then s_1x999d(raw, n, comp, @l, @sysWrk[0], dict, dictlen)
      else if Rnd mod 2 = 0 then c_1x1(raw, n, comp, @l, @wrkC[0], 14)
      else c_1x999(raw, n, comp, @l, lvl);
    dv1y:
      if (dict <> nil) and Assigned(s_1y999d) then s_1y999d(raw, n, comp, @l, @sysWrk[0], dict, dictlen)
      else if Rnd mod 2 = 0 then c_1y1(raw, n, comp, @l, @wrkC[0])
      else c_1y999(raw, n, comp, @l, lvl);
    dv1z:
      if (dict <> nil) and Assigned(s_1z999d) then s_1z999d(raw, n, comp, @l, @sysWrk[0], dict, dictlen)
      else if Assigned(s_1z999) then s_1z999(raw, n, comp, @l, @sysWrk[0])
      else c_1x999(raw, n, comp, @l, lvl);
    dv2a: c_2a999(raw, n, comp, @l);
  end;
  Result := l;
end;

function CallCDec(v: TDecVar; src: PByte; n: SizeUInt; dst: PByte; var dlen: SizeUInt;
  dict: PByte; dictlen: SizeUInt): Integer;
begin
  case v of
    dv1: Result := c_d1(src, n, dst, @dlen, 1);
    dv1a: Result := c_d1a(src, n, dst, @dlen, 1);
    dv1b: Result := c_d1b(src, n, dst, @dlen, 1);
    dv1c: Result := c_d1c(src, n, dst, @dlen, 1);
    dv1f: Result := c_d1f(src, n, dst, @dlen, 1);
    dv1x: Result := c_d1x(src, n, dst, @dlen, dict, dictlen, 1);
    dv1y: Result := c_d1y(src, n, dst, @dlen, dict, dictlen, 1);
    dv1z: Result := c_d1z(src, n, dst, @dlen, dict, dictlen, 1);
  else
    Result := c_d2a(src, n, dst, @dlen, 1);
  end;
end;

procedure TestDecoders;
var
  v: TDecVar;
  raw, comp, o1, o2, dict: array of Byte;
  it, iters, i, eq, valid, okc: Integer;
  n, clen, cap, l1, l2, dl, k: SizeUInt;
  r1, r2: Integer;
  pd: PByte;
  t0: QWord;
begin
  SetLength(raw, 70000); SetLength(comp, 90000); SetLength(o1, 80000); SetLength(o2, 80000);
  SetLength(dict, 50000);
  iters := 4000 * fuzzScale;
  t0 := GetTickCount64;
  WriteLn('--- decoders (random / mutated / truncated streams, random capacities)');
  for v := Low(TDecVar) to High(TDecVar) do
  begin
    eq := 0; valid := 0; okc := 0;
    for it := 1 to iters do
    begin
      if Rnd mod 8 = 0 then n := RndN(65000) else n := RndN(6000);
      GenData(raw, n);
      pd := nil; dl := 0;
      if (v in [dv1x, dv1y, dv1z]) and (Rnd mod 4 = 0) then
      begin
        dl := 1 + RndN(Length(dict) - 1);
        GenData(dict, dl);
        { make the data refer to the dictionary }
        k := 0;
        while k + 64 < n do
        begin
          if Rnd mod 4 = 0 then Move(dict[RndN(dl - 1)], raw[k], 1 + RndN(Min(64, dl - 1 - 0)));
          Inc(k, 64);
        end;
        pd := @dict[0];
      end;
      if Rnd mod 10 = 0 then
      begin                                         { pure random stream }
        clen := RndN(3000);
        for i := 0 to Integer(clen) - 1 do comp[i] := Byte(Rnd);
        if Rnd mod 2 = 0 then for i := 0 to Integer(clen) - 1 do comp[i] := comp[i] and $3f;
      end
      else
      begin
        clen := MakeStream(v, @raw[0], n, @comp[0], pd, dl);
        case Rnd mod 6 of
          0, 1: ;                                   { valid }
          2: for i := 1 to 1 + Integer(Rnd mod 4) do
               if clen > 0 then comp[RndN(clen)] := Byte(Rnd);
          3: clen := RndN(clen + 1);
          4: if clen > 0 then comp[RndN(clen)] := comp[RndN(clen)] xor Byte(1 shl (Rnd mod 8));
        else
          begin
            for i := 1 to 1 + Integer(Rnd mod 3) do
              if clen > 0 then comp[RndN(clen)] := Byte(Rnd);
            clen := RndN(clen + 1);
          end;
        end;
      end;
      case Rnd mod 4 of
        0: cap := RndN(n + 2);
        1: cap := RndN(64);
      else
        cap := n + RndN(3);
      end;
      if cap > SizeUInt(Length(o1)) then cap := Length(o1);
      FillChar(o1[0], cap, 0); FillChar(o2[0], cap, 0);
      l1 := cap; l2 := cap;
      r1 := CallCDec(v, @comp[0], clen, @o1[0], l1, pd, dl);
      r2 := PlzoDecode(DecPv[v], @comp[0], clen, @o2[0], l2, pd, dl);
      if (r1 = r2) and (l1 = l2) and CompareMem(@o1[0], @o2[0], cap) then Inc(eq)
      else if GetEnvironmentVariable('V') <> '' then
        WriteLn('  diff ', DecNames[v], ' clen=', clen, ' cap=', cap, ' rc ', r1, '/', r2, ' len ', l1, '/', l2);
      if r1 = 0 then Inc(okc);
      Inc(valid);
    end;
    Report(DecNames[v] + ' decoder', eq, valid, Format('  (%d decoded OK)', [okc]));
  end;
  WriteLn('    decoders took ', (GetTickCount64 - t0) div 1000, ' s');
end;

{ ------------------------------------------------------------------ }
{ optimize + checksums }

procedure TestOptimize;
var
  ms: TMemoryStream;
  f, lv, it, eq, tot, chg, i: Integer;
  n, cl, cap, off, bl: SizeUInt;
  src: PByte;
  ca, cb: array of Byte;
  data: array of Byte;
  r1, r2: Integer;
begin
  eq := 0; tot := 0; chg := 0;
  ms := TMemoryStream.Create;
  for f := 0 to corpus.Count - 1 do
  begin
    ms.LoadFromFile(corpus[f]);
    n := ms.Size; if n > 200 * 1024 then n := 200 * 1024;
    src := ms.Memory;
    cap := n + n div 8 + 1024;
    if SizeUInt(Length(ca)) < cap then begin SetLength(ca, cap); SetLength(cb, cap); end;
    for lv := 7 to 9 do
    begin
      cl := cap;
      c_1x999(src, n, @ca[0], @cl, lv);
      Move(ca[0], cb[0], cl);
      r1 := c_opt(@ca[0], cl, src, n);
      r2 := Lzo1xOptimize(@cb[0], cl, src, n);
      Inc(tot);
      if (r1 = r2) and CompareMem(@ca[0], @cb[0], cl) then Inc(eq);
      c_1x999(src, n, @cb[0], @cl, lv);
      if not CompareMem(@ca[0], @cb[0], cl) then Inc(chg);
    end;
  end;
  ms.Free;
  Report('lzo1x_optimize corpus', eq, tot, Format('  (%d streams changed by the pass)', [chg]));

  { lzo1y: the C pass is byte-exact against liblzo2 (tests/cmp_opt.c, Y=1) }
  eq := 0; tot := 0;
  ms := TMemoryStream.Create;
  for f := 0 to corpus.Count - 1 do
  begin
    ms.LoadFromFile(corpus[f]);
    n := ms.Size; if n > 200 * 1024 then n := 200 * 1024;
    src := ms.Memory;
    cap := n + n div 8 + 1024;
    if SizeUInt(Length(ca)) < cap then begin SetLength(ca, cap); SetLength(cb, cap); end;
    lv := 7 + f mod 3;
    cl := cap;
    c_1y999(src, n, @ca[0], @cl, lv);
    Move(ca[0], cb[0], cl);
    r1 := c_opty(@ca[0], cl, src, n);
    r2 := Lzo1yOptimize(@cb[0], cl, src, n);
    Inc(tot);
    if (r1 = r2) and CompareMem(@ca[0], @cb[0], cl) then Inc(eq);
  end;
  ms.Free;
  Report('lzo1y_optimize corpus', eq, tot);

  { fuzz: valid streams (maybe with mutations, wrong orig length) }
  eq := 0; tot := 0;
  SetLength(data, 70000); SetLength(ca, 90000); SetLength(cb, 90000);
  for it := 1 to 3000 * fuzzScale do
  begin
    n := RndN(20000);
    GenData(data, n);
    cl := 90000;
    if Rnd mod 2 = 0 then c_1x999(@data[0], n, @ca[0], @cl, 1 + Integer(Rnd mod 9))
    else c_1x1(@data[0], n, @ca[0], @cl, @wrkC[0], 14);
    case Rnd mod 5 of
      0: if cl > 0 then ca[RndN(cl)] := Byte(Rnd);
      1: cl := RndN(cl + 1);
    end;
    bl := n;
    if Rnd mod 8 = 0 then bl := RndN(n + 2);
    Move(ca[0], cb[0], cl);
    r1 := c_opt(@ca[0], cl, @data[0], bl);
    r2 := Lzo1xOptimize(@cb[0], cl, @data[0], bl);
    Inc(tot);
    if (r1 = r2) and CompareMem(@ca[0], @cb[0], cl) then Inc(eq);
  end;
  Report('lzo1x_optimize fuzz', eq, tot);

  { checksums }
  eq := 0; tot := 0;
  for it := 1 to 2000 do
  begin
    n := RndN(Length(data));
    for i := 0 to Integer(n) - 1 do data[i] := Byte(Rnd);
    off := Rnd;
    Inc(tot, 2);
    if c_adler(LongWord(off), @data[0], n) = plzocheck.PlzoAdler32(LongWord(off), @data[0], n) then Inc(eq);
    if c_crc(LongWord(off), @data[0], n) = plzocheck.PlzoCrc32(LongWord(off), @data[0], n) then Inc(eq);
  end;
  Inc(tot, 2);
  if c_adler(5, nil, 10) = plzocheck.PlzoAdler32(5, nil, 10) then Inc(eq);
  if c_crc(5, nil, 10) = plzocheck.PlzoCrc32(5, nil, 10) then Inc(eq);
  Report('adler32 / crc32', eq, tot);
end;

{ ------------------------------------------------------------------ }
{ lzop container }

type
  TMemRd = record
    p: PByte;
    n, pos: SizeUInt;
  end;
  PMemRd = ^TMemRd;

function CRd(ctx: Pointer; buf: Pointer; n: SizeUInt): SizeUInt; cdecl;
var
  m: PMemRd;
begin
  m := ctx;
  Result := m^.n - m^.pos;
  if Result > n then Result := n;
  Move(m^.p[m^.pos], buf^, Result);
  Inc(m^.pos, Result);
end;

function CWr(ctx: Pointer; buf: Pointer; n: SizeUInt): Integer; cdecl;
begin
  TMemoryStream(ctx).WriteBuffer(buf^, n);
  Result := 0;
end;

function HdrEqual(const a, b: TLzopHeader): Boolean;
begin
  Result := (a.version = b.version) and (a.lib_version = b.lib_version) and
    (a.version_needed = b.version_needed) and (a.method = b.method) and (a.level = b.level) and
    (a.flags = b.flags) and (a.filter = b.filter) and (a.mode = b.mode) and (a.mtime = b.mtime) and
    (a.name_len = b.name_len) and CompareMem(@a.name[0], @b.name[0], a.name_len + 1) and
    (a.extra_len = b.extra_len);
end;

var
  rdEq, rdTot: Integer;

{ read `data` with C and Pascal (opts), compare everything }
function CompareRead(p: PByte; n: SizeUInt; opts: LongWord; count: Boolean = True): Boolean;
var
  mr: TMemRd;
  o1, o2: TMemoryStream;
  inS: TMemoryStream;
  h1, h2: TLzopHeader;
  m1, w1, m2, w2: LongWord;
  r1, r2: Integer;
begin
  FillChar(h1, SizeOf(h1), $5a); FillChar(h2, SizeOf(h2), $5a);
  o1 := TMemoryStream.Create; o2 := TMemoryStream.Create;
  mr.p := p; mr.n := n; mr.pos := 0;
  m1 := 0; w1 := 0;
  r1 := c_lzopd(@CRd, @mr, @CWr, o1, opts, @h1, @m1, @w1);
  inS := TMemoryStream.Create;
  if n > 0 then inS.WriteBuffer(p^, n);
  inS.Position := 0;
  r2 := LzopDecompress(inS, o2, opts, @h2, m2, w2);
  inS.Free;
  Result := (r1 = r2) and (m1 = m2) and (w1 = w2) and (o1.Size = o2.Size) and
    CompareMem(o1.Memory, o2.Memory, o1.Size) and
    (((m1 = 0) and CompareMem(@h1, @h2, SizeOf(h1))) or ((m1 > 0) and HdrEqual(h1, h2)));
  if (not Result) and (GetEnvironmentVariable('V') <> '') then
    WriteLn('  lzop read diff rc ', r1, '/', r2, ' members ', m1, '/', m2, ' warn ', w1, '/', w2,
      ' out ', o1.Size, '/', o2.Size);
  o1.Free; o2.Free;
  if count then begin Inc(rdTot); if Result then Inc(rdEq); end;
end;

procedure TestLzop;
var
  inputs: array of TMemoryStream;
  opts: array of TPlzoLzopOptions;
  ms, w1, w2, inS, big: TMemoryStream;
  f, i, j, k, it, eqW, totW, eqH, totH, eqF, totF: Integer;
  o: TPlzoLzopOptions;
  h, hc, hp: TLzopHeader;
  mr: TMemRd;
  r1, r2, r3: Integer;
  buf: array of Byte;
  n, pos: SizeUInt;
  lname: RawByteString;
  t0: QWord;

  procedure AddOpt(const x: TPlzoLzopOptions);
  begin
    SetLength(opts, Length(opts) + 1); opts[High(opts)] := x;
  end;

  procedure AddInput(p: Pointer; len: SizeUInt);
  var
    s: TMemoryStream;
  begin
    s := TMemoryStream.Create;
    if len > 0 then s.WriteBuffer(p^, len);
    SetLength(inputs, Length(inputs) + 1); inputs[High(inputs)] := s;
  end;

begin
  t0 := GetTickCount64;
  { header_init equivalence }
  eqH := 0; totH := 0;
  for i := -1 to 11 do
  begin
    FillChar(hc, SizeOf(hc), $77); FillChar(hp, SizeOf(hp), $77);
    r1 := c_hinit(@hc, i); r2 := LzopHeaderInit(hp, i);
    Inc(totH); if (r1 = r2) and CompareMem(@hc, @hp, SizeOf(hc)) then Inc(eqH);
  end;
  Report('lzop header_init', eqH, totH, Format('  (record size %d)', [SizeOf(TLzopHeader)]));

  { writer with raw headers: invalid fields, defaults filled in, cleared flags }
  eqH := 0; totH := 0;
  SetLength(buf, 5000); GenData(buf, 5000);
  w1 := TMemoryStream.Create; w2 := TMemoryStream.Create; inS := TMemoryStream.Create;
  inS.WriteBuffer(buf[0], 5000);
  for i := 0 to 15 do
  begin
    LzopHeaderInit(h, 3);
    case i of
      0: h.method := 0;
      1: h.method := 4;
      2: h.level := 10;
      3: begin h.method := LZOP_M_LZO1X_999; h.level := 0; end;
      4: h.filter := 17;
      5: h.flags := (h.flags or LZOP_F_ADLER32_C) and not LongWord(LZOP_F_ADLER32_D);
      6: h.flags := h.flags or LZOP_F_CRC32_C;
      7: h.flags := h.flags or $4000;
      8: begin h.version := 0; h.lib_version := 0; end;
      9: h.version_needed := $0123;
      10: h.flags := h.flags or LZOP_F_EXTRA_FIELD or LZOP_F_FILTER;
      11: begin h.flags := h.flags or LZOP_F_H_PATH; h.name_len := 3; h.name[0] := 'a'; h.name[1] := '/'; h.name[2] := 'b'; end;
      12: begin h.method := LZOP_M_LZO1X_999; h.level := 7; h.filter := 3; end;
      13: begin h.method := LZOP_M_LZO1X_1_15; h.level := 0; end;
      14: h.flags := h.flags or LZOP_F_CHARSET or LZOP_F_MULTIPART;
      15: h.mtime := QWord($FFFFFFFFFFFFFFFF);
    end;
    w1.Clear; w2.Clear;
    mr.p := inS.Memory; mr.n := inS.Size; mr.pos := 0;
    r1 := c_lzopc(@h, @CRd, @mr, @CWr, w1);
    inS.Position := 0;
    r2 := PlzoLzopWriteHeader(inS, w2, h);
    Inc(totH);
    if (r1 = r2) and (w1.Size = w2.Size) and CompareMem(w1.Memory, w2.Memory, w1.Size) then Inc(eqH);
  end;
  w1.Free; w2.Free; inS.Free;
  Report('lzop write raw headers', eqH, totH);

  { option sets }
  for i := 1 to 9 do AddOpt(PlzoLzopDefaults(i));
  o := PlzoLzopDefaults(3); o.Checks := [lcCrc32D]; o.HeaderCrc32 := True; AddOpt(o);
  o := PlzoLzopDefaults(3); o.Checks := [lcAdler32D, lcAdler32C]; AddOpt(o);
  o := PlzoLzopDefaults(7); o.Checks := [lcAdler32D, lcAdler32C, lcCrc32D, lcCrc32C]; o.Filter := 4;
  o.Name := 'dir/sub/file.txt'; o.NameIsPath := True; o.Mode := $81a4; o.MTime := $123456789; AddOpt(o);
  o := PlzoLzopDefaults(1); o.Checks := []; o.Filter := 1; AddOpt(o);
  o := PlzoLzopDefaults(9); o.Checks := [lcCrc32D, lcCrc32C]; o.Filter := 16; o.HeaderCrc32 := True; AddOpt(o);
  SetLength(lname, 300); for i := 1 to 300 do lname[i] := AnsiChar(Ord('a') + i mod 26);
  o := PlzoLzopDefaults(2); o.Name := lname; o.ExtraFlags := LZOP_F_STDIN or LZOP_F_STDOUT; o.Mode := $8180;
  o.MTime := 1700000000; AddOpt(o);
  o := PlzoLzopDefaults(8); o.Checks := []; o.OSFlags := 0; AddOpt(o);
  o := PlzoLzopDefaults(5); o.Checks := [lcAdler32D, lcCrc32D, lcCrc32C]; o.Filter := 7; o.Name := 'x'; AddOpt(o);

  { inputs: corpus files, a multi-block input, empty, exactly one block }
  ms := TMemoryStream.Create;
  big := TMemoryStream.Create;
  for f := 0 to corpus.Count - 1 do
  begin
    if (f mod Max(1, corpus.Count div 12)) <> 0 then continue;
    ms.LoadFromFile(corpus[f]);
    n := ms.Size; if n > 200 * 1024 then n := 200 * 1024;
    AddInput(ms.Memory, n);
    if big.Size < 700 * 1024 then big.WriteBuffer(ms.Memory^, n);
  end;
  AddInput(big.Memory, big.Size);
  AddInput(nil, 0);
  SetLength(buf, LZOP_BLOCK_SIZE + 1);
  GenData(buf, Length(buf));
  AddInput(@buf[0], LZOP_BLOCK_SIZE);
  AddInput(@buf[0], LZOP_BLOCK_SIZE + 1);
  ms.Free; big.Free;

  eqW := 0; totW := 0;
  rdEq := 0; rdTot := 0;
  eqF := 0; totF := 0;
  w1 := TMemoryStream.Create; w2 := TMemoryStream.Create;
  for i := 0 to High(inputs) do
    for j := 0 to High(opts) do
    begin
      { big inputs only with a few option sets (time) }
      if (inputs[i].Size > 300 * 1024) and (j mod 3 <> 0) then continue;
      w1.Clear; w2.Clear;
      r3 := PlzoLzopMakeHeader(opts[j], h);
      mr.p := inputs[i].Memory; mr.n := inputs[i].Size; mr.pos := 0;
      if r3 = 0 then r1 := c_lzopc(@h, @CRd, @mr, @CWr, w1) else r1 := r3;
      inputs[i].Position := 0;
      r2 := PlzoLzopWrite(inputs[i], w2, opts[j]);
      Inc(totW);
      if (r1 = r2) and (w1.Size = w2.Size) and CompareMem(w1.Memory, w2.Memory, w1.Size) then Inc(eqW)
      else if GetEnvironmentVariable('V') <> '' then
        WriteLn('  lzop write diff input ', i, ' opt ', j, ' rc ', r1, '/', r2, ' size ', w1.Size, '/', w2.Size);
      if r1 <> 0 then continue;
      { reads: plain, single, no-dcheck, trailing zeros, garbage, two members }
      CompareRead(w1.Memory, w1.Size, 0);
      CompareRead(w1.Memory, w1.Size, LZOP_O_NO_DCHECK);
      ms := TMemoryStream.Create;
      ms.WriteBuffer(w1.Memory^, w1.Size);
      buf[0] := 0;
      for k := 1 to 20 do ms.WriteBuffer(buf[0], 1);
      CompareRead(ms.Memory, ms.Size, 0);
      buf[0] := 7; ms.WriteBuffer(buf[0], 1);
      CompareRead(ms.Memory, ms.Size, 0);
      ms.Clear;
      ms.WriteBuffer(w1.Memory^, w1.Size); ms.WriteBuffer(w1.Memory^, w1.Size);
      CompareRead(ms.Memory, ms.Size, 0);
      CompareRead(ms.Memory, ms.Size, LZOP_O_SINGLE);
      ms.Free;
      { mutated / truncated files }
      if w1.Size < 2 * 1024 * 1024 then
        for it := 1 to 20 * fuzzScale do
        begin
          ms := TMemoryStream.Create;
          ms.WriteBuffer(w1.Memory^, w1.Size);
          n := ms.Size;
          case Rnd mod 4 of
            0: begin pos := RndN(Min(n, 80)); PByte(ms.Memory)[pos] := Byte(Rnd); end;   { header }
            1: begin pos := RndN(n); PByte(ms.Memory)[pos] := PByte(ms.Memory)[pos] xor Byte(1 shl (Rnd mod 8)); end;
            2: ms.Size := RndN(n + 1);
          else
            begin
              for k := 1 to 1 + Integer(Rnd mod 4) do PByte(ms.Memory)[RndN(n)] := Byte(Rnd);
              ms.Size := RndN(n + 1);
            end;
          end;
          Inc(totF);
          if CompareRead(ms.Memory, ms.Size, Rnd mod 4, False) then Inc(eqF);
          ms.Free;
        end;
    end;
  { non-lzop / empty input }
  buf[0] := $89;
  CompareRead(@buf[0], 0, 0);
  CompareRead(@buf[0], 1, 0);
  w1.Free; w2.Free;
  for i := 0 to High(inputs) do inputs[i].Free;
  WriteLn('--- lzop container (', Length(opts), ' option sets), ', (GetTickCount64 - t0) div 1000, ' s');
  Report('lzop write (bytes)', eqW, totW);
  Report('lzop read', rdEq, rdTot);
  Report('lzop read mutated', eqF, totF);
end;

{ ------------------------------------------------------------------ }

procedure LoadCorpus(const dir: string);
var
  sr: TSearchRec;
  all: TStringList;
  i, step: Integer;
begin
  all := TStringList.Create; all.Sorted := True;
  if FindFirst(IncludeTrailingPathDelimiter(dir) + '*', faAnyFile, sr) = 0 then
  begin
    repeat
      if (sr.Attr and faDirectory) = 0 then all.Add(IncludeTrailingPathDelimiter(dir) + sr.Name);
    until FindNext(sr) <> 0;
    FindClose(sr);
  end;
  corpus := TStringList.Create;
  if (maxFiles > 0) and (maxFiles < all.Count) then
  begin
    step := all.Count div maxFiles;
    for i := 0 to maxFiles - 1 do corpus.Add(all[i * step]);
  end
  else corpus.Assign(all);
  all.Free;
end;

var
  dir, what: string;
begin
  dir := '/mnt/IA_LAB/agentes/plzo/corpus';
  maxFiles := 0; fuzzScale := 1;
  if ParamCount >= 1 then dir := ParamStr(1);
  if ParamCount >= 2 then maxFiles := StrToInt(ParamStr(2));
  if ParamCount >= 3 then fuzzScale := StrToInt(ParamStr(3));
  what := GetEnvironmentVariable('ONLY');   { c = compressors, d = decoders, o = optimize, l = lzop }
  if what = '' then what := 'cdol';
  LoadC;
  LoadCorpus(dir);
  WriteLn('pas_diff: ', corpus.Count, ' corpus files from ', dir);
  if Pos('d', what) > 0 then TestDecoders;
  if Pos('o', what) > 0 then TestOptimize;
  if Pos('l', what) > 0 then TestLzop;
  if Pos('c', what) > 0 then TestCompressors;
  if anyDiff then begin WriteLn('RESULT: DIFFERENCES FOUND'); Halt(1); end;
  WriteLn('RESULT: all identical');
end.
