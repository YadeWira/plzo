{ plzo selftest (doc/CLI.md): every LZO method of the library, compressed
  and decoded back on generated data (the same generator, sizes and order
  as tests/selftest.c), and a digest of every compressed byte: a build
  that prints another digest than 555F67FB writes other bytes (CI checks
  it on every platform). Then the lzop container: the same data through
  a's writer, its check and x's reader, and r's .plpc of each .lzo rebuilt
  by x. Every decode is done on each path of the LZO1X decoder (plain,
  and asm when the build has it), or on the one --cpu chose; on asm, a
  truncated stream must also give what the plain decoder gives.
  SPDX-License-Identifier: MIT }
unit plzoselftest;

{$I plzocli.inc}
{ the generator and the digest wrap around on purpose, as in C }
{$R-}{$Q-}

interface

{ 0 when every check passed, 1 otherwise. allPaths: decode on every path of
  this build (else only on the one in use, plzo1x.Lzo1xUseAsm) }
function RunSelftest(quiet: Boolean; allPaths: Boolean = True): Integer;

implementation

uses SysUtils, Classes, plzo, plzotool, plzo1x, plzosysinfo, plzoplpc;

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

{ the container: each level and option of a, checked by a's own check and
  read back by x's reader }
function ContainerChecks(quiet: Boolean): Integer;
const LEVELS: array[0..4] of Integer = (1, 3, 6, 7, 9);
  VARIANT: array[0..2] of string = ('', '--crc32', '--filter=3');
var data: TBytes; n, k, f, fails: Integer; o: TPlzoLzopOptions; src, again: TBytesStream; outS, back: TMemoryStream;
    r: TCompressResult; written: QWord; warn: LongWord; err: string;

  { pc on the .lzo, checked by its own rebuild, then x on the .plpc: the same .lzo }
  function PlpcRoundTrip(lzo: TMemoryStream): Boolean;
  var a, b, plpc, lzo2: TMemoryStream; rr: TRecompressResult; w: QWord; e: string;
  begin
    a := TMemoryStream.Create; b := TMemoryStream.Create; plpc := TMemoryStream.Create; lzo2 := TMemoryStream.Create;
    try
      a.CopyFrom(lzo, 0); b.CopyFrom(lzo, 0); a.Position := 0; b.Position := 0;
      rr := PlpcRecompressV(a, b, plpc);
      plpc.Position := 0;
      Result := rr.ok and (rr.rebuilt = rr.blocks) and (PlpcExtract(plpc, lzo2, High(QWord), w, e) = PLPC_OK) and
                (lzo2.Size = lzo.Size) and CompareMem(lzo2.Memory, lzo.Memory, lzo.Size);
      if not Result then Writeln('FAIL .plpc of the lzop container: ', rr.error, e);
    finally
      a.Free; b.Free; plpc.Free; lzo2.Free;
    end;
  end;

begin
  fails := 0;
  n := 600000;
  SetLength(data, n);
  rs := 2463534242;
  Gen(@data[0], n, 3);
  for k := 0 to High(LEVELS) do
    for f := 0 to 2 do begin
      o := PlzoLzopDefaults(LEVELS[k]);
      if f = 1 then begin o.Checks := [lcCrc32D, lcCrc32C]; o.HeaderCrc32 := True; end;
      if f = 2 then o.Filter := 3;
      o.Name := 'selftest';
      src := TBytesStream.Create(data); again := TBytesStream.Create(data);
      outS := TMemoryStream.Create; back := TMemoryStream.Create;
      try
        r := LzopCompressV(src, again, outS, o);
        outS.Position := 0;
        if r.ok and (LzopExtract(outS, back, High(QWord), written, warn, err) = LZOP_OK) and (back.Size = n) and
           CompareMem(back.Memory, @data[0], n) and PlpcRoundTrip(outS) then begin
          if not quiet then Writeln(Format('lzop -%d %-10s     ok, and its .plpc', [LEVELS[k], VARIANT[f]]));
        end else begin
          Inc(fails);
          Writeln('FAIL lzop container -', LEVELS[k], ' variant ', f, ': ', r.error, err);
        end;
      finally
        src.Free; again.Free; outS.Free; back.Free;
      end;
    end;
  Result := fails;
end;

function RunSelftest(quiet: Boolean; allPaths: Boolean): Integer;
const
  SIZES: array[0..8] of SizeUInt = (0, 1, 5, 31, 32, 100, 4096, 70000, 200000);
  B1: array[0..3] of TPlzoMethod = (pm1X_1, pm1X_1_11, pm1X_1_12, pm1X_1_15);
  LB: array[0..10] of Integer = (1, 2, 3, 4, 5, 6, 7, 8, 9, 99, 999);
  LC: array[0..9] of Integer = (1, 2, 3, 4, 5, 6, 7, 8, 9, 99);
var
  inb, cb, ob: array of Byte; id, kind, si, rc, rd, runs, fails, lv, cf, pi, np, ra, rp: Integer;
  n, cl, ol, cut, la, lp: SizeUInt; m: TPlzoMethod; dg, digest: LongWord;
  paths: array[0..1] of Boolean; chosen: Boolean;
begin
  SetLength(inb, 200000); SetLength(cb, PlzoCompressBound(200000)); SetLength(ob, 200064);
  digest := 1; runs := 0; fails := 0; cf := 0;
  chosen := Lzo1xUseAsm;
  if allPaths then begin
    np := 1; paths[0] := False;
    if LZO1X_ASM <> '' then begin paths[1] := True; np := 2; end;
  end else begin
    np := 1; paths[0] := chosen;
  end;
  if not quiet then
    if allPaths then Writeln('cpu_paths: ', CpuPathsSupported, ' (each one checked)')
    else Writeln('cpu_path: ', CpuPath);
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
        for pi := 0 to np - 1 do
        begin
          Lzo1xUseAsm := paths[pi]; ol := n;
          rd := PlzoDecode(PlzoMethodVariant(m), @cb[0], cl, @ob[0], ol);
          Inc(runs);
          if (rc <> 0) or (rd <> 0) or (ol <> n) or ((n > 0) and not CompareMem(@inb[0], @ob[0], n)) then
          begin
            Inc(fails); WriteLn('FAIL ', PlzoMethodName(m, lv), ' (', CpuPath, ') kind=', kind, ' n=', n, ' rc=', rc, ' drc=', rd);
          end;
          if Lzo1xUseAsm and (PlzoMethodVariant(m) = pv1X) and (cl > 0) then
          begin
            { truncated: the assembly decoder and the Pascal one agree }
            cut := cl - 1; if cl > 7 then cut := cut - cl mod 7;
            la := n; ra := PlzoDecode(pv1X, @cb[0], cut, @ob[0], la);
            Lzo1xUseAsm := False;
            lp := n; rp := PlzoDecode(pv1X, @cb[0], cut, @ob[0], lp);
            Lzo1xUseAsm := True;
            if (ra <> rp) or (la <> lp) then
            begin
              Inc(fails); WriteLn('FAIL asm truncated ', PlzoMethodName(m, lv), ' kind=', kind, ' n=', n,
                ': asm ', ra, '/', la, ', plain ', rp, '/', lp);
            end;
          end;
        end;
        dg := PlzoCrc32(dg, @cb[0], cl);
      end;
    if not quiet then WriteLn(Format('%-14s %.8x', [PlzoMethodName(m, lv), dg]));
    digest := PlzoCrc32(digest, @dg, 4);
  end;
  for pi := 0 to np - 1 do
  begin
    Lzo1xUseAsm := paths[pi];
    cf := cf + ContainerChecks(quiet);
  end;
  Lzo1xUseAsm := chosen;
  WriteLn(Format('selftest: %d runs, %d failures, digest %.8x', [runs + 15 * np, fails + cf, digest]));
  if fails + cf > 0 then Result := 1 else Result := 0;
end;

end.
