{ From PJA (pas/pjainfo.pas), MIT: a description as a tree that prints as
  indented text or as one line of JSON, for info, list, report, --json and
  --version. }
unit plzoinfo;

{$I plzocli.inc}
{$ifopt R-}{$fatal plzoinfo: range checks ($R+) are mandatory}{$endif}
{$ifopt Q-}{$fatal plzoinfo: overflow checks ($Q+) are mandatory}{$endif}

interface

uses SysUtils, Classes;

type
  TInfoKind = (ikObject, ikList, ikText, ikNumber, ikBool);

  TInfoNode = class
  public
    kind: TInfoKind;
    { its name in the object that holds it ('' in a list) }
    key: string;
    { text, a number written out, or true / false }
    value: string;
    { an object in a list: how it prints as text, on one line ('' prints
      its fields under a dash) }
    line: string;
    items: array of TInfoNode;
    constructor Create(k: TInfoKind; const name: string = '');
    destructor Destroy; override;
    function Add(n: TInfoNode): TInfoNode;
    { an object or a list under this object (or, with name '', an item of
      this list) }
    function Obj(const name: string = ''): TInfoNode;
    function List(const name: string): TInfoNode;
    procedure Str(const name, v: string);
    procedure Num(const name: string; v: Int64);
    procedure Fixed(const name: string; v: Double; digits: Integer = 2);
    procedure Bool(const name: string; v: Boolean);
    { the child of that name, or nil }
    function Find(const name: string): TInfoNode;
    { JSON, on one line }
    function Json: string;
    { indented text, one line per field }
    procedure Render(lines: TStrings; indent: Integer = 0);
  end;

{ a string for JSON, quoted; bytes that are not UTF-8 go as \u00XX }
function JsonString(const s: string): string;
function HexBytes(const b: array of Byte): string;
{ "1748 B", "15.3 KB", "12.0 MB" }
function HumanSize(n: QWord): string;
{ a number with a dot, whatever the locale }
function DotNumber(v: Double; digits: Integer): string;

implementation

function DotNumber(v: Double; digits: Integer): string;
var fs: TFormatSettings;
begin
  fs := DefaultFormatSettings;
  fs.DecimalSeparator := '.';
  fs.ThousandSeparator := #0;
  Result := FloatToStrF(v, ffFixed, 18, digits, fs);
end;

function HumanSize(n: QWord): string;
begin
  if n >= 10 * 1024 * 1024 then Result := DotNumber(n / (1024 * 1024), 1) + ' MB'
  else if n >= 10 * 1024 then Result := DotNumber(n / 1024, 1) + ' KB'
  else Result := IntToStr(n) + ' B';
end;

function HexBytes(const b: array of Byte): string;
var i: Integer;
begin
  Result := '';
  for i := 0 to High(b) do Result := Result + LowerCase(IntToHex(b[i], 2));
end;

{ the length of the UTF-8 sequence at s[i], 0 if there is none }
function Utf8Len(const s: string; i: Integer): Integer;
var c: Byte; k, n: Integer;
begin
  c := Ord(s[i]);
  if c < $80 then Exit(1);
  if (c >= $C2) and (c <= $DF) then n := 2
  else if (c >= $E0) and (c <= $EF) then n := 3
  else if (c >= $F0) and (c <= $F4) then n := 4
  else Exit(0);
  if i + n - 1 > Length(s) then Exit(0);
  for k := 1 to n - 1 do
    if Ord(s[i + k]) and $C0 <> $80 then Exit(0);
  Result := n;
end;

function JsonString(const s: string): string;
var i, n: Integer; c: Char;
begin
  Result := '"';
  i := 1;
  while i <= Length(s) do begin
    c := s[i];
    case c of
      '"': Result := Result + '\"';
      '\': Result := Result + '\\';
      #8: Result := Result + '\b';
      #9: Result := Result + '\t';
      #10: Result := Result + '\n';
      #12: Result := Result + '\f';
      #13: Result := Result + '\r';
      #0..#7, #11, #14..#31, #127: Result := Result + '\u00' + LowerCase(IntToHex(Ord(c), 2));
    else
      n := Utf8Len(s, i);
      if n = 0 then Result := Result + '\u00' + LowerCase(IntToHex(Ord(c), 2))
      else begin
        Result := Result + Copy(s, i, n);
        Inc(i, n);
        Continue;
      end;
    end;
    Inc(i);
  end;
  Result := Result + '"';
end;

{ ---------- TInfoNode ---------- }

constructor TInfoNode.Create(k: TInfoKind; const name: string);
begin
  inherited Create;
  kind := k;
  key := name;
end;

destructor TInfoNode.Destroy;
var i: Integer;
begin
  for i := 0 to High(items) do items[i].Free;
  inherited Destroy;
end;

function TInfoNode.Add(n: TInfoNode): TInfoNode;
var k: Integer;
begin
  { a field given twice keeps the last value }
  if (kind = ikObject) and (n.key <> '') then
    for k := 0 to High(items) do
      if items[k].key = n.key then begin
        items[k].Free;
        items[k] := n;
        Exit(n);
      end;
  SetLength(items, Length(items) + 1);
  items[High(items)] := n;
  Result := n;
end;

function TInfoNode.Obj(const name: string): TInfoNode;
begin
  Result := Add(TInfoNode.Create(ikObject, name));
end;

function TInfoNode.List(const name: string): TInfoNode;
begin
  Result := Add(TInfoNode.Create(ikList, name));
end;

procedure TInfoNode.Str(const name, v: string);
begin
  Add(TInfoNode.Create(ikText, name)).value := v;
end;

procedure TInfoNode.Num(const name: string; v: Int64);
begin
  Add(TInfoNode.Create(ikNumber, name)).value := IntToStr(v);
end;

procedure TInfoNode.Fixed(const name: string; v: Double; digits: Integer);
begin
  Add(TInfoNode.Create(ikNumber, name)).value := DotNumber(v, digits);
end;

procedure TInfoNode.Bool(const name: string; v: Boolean);
begin
  if v then Add(TInfoNode.Create(ikBool, name)).value := 'true'
  else Add(TInfoNode.Create(ikBool, name)).value := 'false';
end;

function TInfoNode.Find(const name: string): TInfoNode;
var k: Integer;
begin
  Result := nil;
  for k := 0 to High(items) do
    if items[k].key = name then Exit(items[k]);
end;

function TInfoNode.Json: string;
var k: Integer;
begin
  case kind of
    ikText: Result := JsonString(value);
    ikNumber, ikBool: Result := value;
    ikList: begin
      Result := '[';
      for k := 0 to High(items) do begin
        if k > 0 then Result := Result + ',';
        Result := Result + items[k].Json;
      end;
      Result := Result + ']';
    end;
  else
    Result := '{';
    for k := 0 to High(items) do begin
      if k > 0 then Result := Result + ',';
      Result := Result + JsonString(items[k].key) + ':' + items[k].Json;
    end;
    Result := Result + '}';
  end;
end;

procedure TInfoNode.Render(lines: TStrings; indent: Integer);
var k: Integer; pad: string; it: TInfoNode;
begin
  pad := StringOfChar(' ', indent);
  for k := 0 to High(items) do begin
    it := items[k];
    if kind = ikList then begin
      if (it.kind = ikObject) and (it.line = '') then begin
        lines.Add(pad + '-');
        it.Render(lines, indent + 2);
      end else if it.kind = ikObject then lines.Add(pad + '- ' + it.line)
      else if it.kind in [ikObject, ikList] then begin
        lines.Add(pad + '-');
        it.Render(lines, indent + 2);
      end else lines.Add(pad + '- ' + it.value);
    end else if it.kind in [ikObject, ikList] then begin
      if (it.kind = ikObject) and (it.line <> '') then lines.Add(pad + it.key + ': ' + it.line)
      else if Length(it.items) = 0 then lines.Add(pad + it.key + ': (none)')
      else begin
        lines.Add(pad + it.key + ':');
        it.Render(lines, indent + 2);
      end;
    end else lines.Add(pad + it.key + ': ' + it.value);
  end;
end;

end.
