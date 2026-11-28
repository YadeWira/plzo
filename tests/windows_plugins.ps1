# Windows check of the 7-Zip and zpaq-std plugins (run in a VM): the folder holds data\,
# the 7-Zip 25.01 installers, plzo7z64.dll / plzo7z32.dll, bin64\ and bin32\ (zpaq-std.exe + codecs\plzo.dll).
# Result on Windows 10 (2026-11-28): every line "identical=True".
$ErrorActionPreference = 'Continue'
$W = 'C:\Users\ia\plzo_work'
Set-Location $W
function Hash($d) { Get-ChildItem $d -File | Sort-Object Name | ForEach-Object { (Get-FileHash $_.FullName -Algorithm SHA256).Hash } }
$ref = Hash "$W\data"
# 7-Zip x64 and x86 with the plugin
Start-Process -Wait "$W\7z2501-x64.exe" -ArgumentList "/S","/D=$W\7z64"
Start-Process -Wait "$W\7z2501.exe" -ArgumentList "/S","/D=$W\7z32"
foreach ($b in @(@{n='64';dll='plzo7z64.dll'}, @{n='32';dll='plzo7z32.dll'})) {
  $z = "$W\7z$($b.n)"
  New-Item -ItemType Directory -Force "$z\Codecs" | Out-Null
  Copy-Item "$W\$($b.dll)" "$z\Codecs\plzo7z.dll"
  foreach ($mx in 1, 9) {
    $a = "t$($b.n)_$mx.7z"; Remove-Item $a -ErrorAction SilentlyContinue
    & "$z\7z.exe" a -m0=LZO1X "-mx=$mx" $a ".\data\*" | Out-Null
    $rc = $LASTEXITCODE
    $o = "$W\o$($b.n)_$mx"; Remove-Item -Recurse $o -ErrorAction SilentlyContinue
    & "$z\7z.exe" x "-o$o" $a | Out-Null
    $same = ((Hash $o) -join ',') -eq ($ref -join ',')
    "7-Zip x$($b.n) -mx=$mx : add rc=$rc, size=$((Get-Item $a).Length), extract identical=$same"
  }
}
# zpaq-std x64 and x86 with the plugin: -ma and -sa
foreach ($n in '64', '32') {
  $zs = "$W\bin$n\zpaq-std.exe"
  foreach ($m in @('-mae:plzo:lzo1x:5', '-sat:plzo:lzop0 -m5')) {
    $a = "$W\z$n.zpaq"; Remove-Item $a -ErrorAction SilentlyContinue
    $args = @('a', $a, "$W\data") + $m.Split(' ')
    & $zs @args *> "$W\zlog$n.txt"
    $rc = $LASTEXITCODE
    $o = "$W\zo$n"; Remove-Item -Recurse $o -ErrorAction SilentlyContinue; New-Item -ItemType Directory $o | Out-Null
    & $zs x $a -to $o *> $null
    $got = Get-ChildItem -Recurse $o -File | Where-Object { $_.Directory.Name -eq 'data' } | Sort-Object Name | ForEach-Object { (Get-FileHash $_.FullName -Algorithm SHA256).Hash }
    "zpaq-std x$n $m : add rc=$rc, size=$((Get-Item $a).Length), extract identical=$(($got -join ',') -eq ($ref -join ','))"
  }
}
