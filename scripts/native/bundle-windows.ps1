<#
  Windows で配る一式を作る: ostiarius-native.exe と、Windows に最初から入っていない DLL の全部 (OpenSSL、
  Lorica の契約、Visual C++ のランタイム)。会場の PC に何も入れずに、フォルダを置くだけで動くようにする。

    scripts/native/bundle-windows.ps1 -Executable build-native/Release/ostiarius-native.exe -Output native-bundle [-OpenSslRoot ...]

  DLL は名前で決め打ちせず、exe と DLL の import を dumpbin で順にたどる。出どころの分からない DLL があれば止まる。
#>
param(
  [Parameter(Mandatory)] [string] $Executable,
  [Parameter(Mandatory)] [string] $Output,
  [string] $OpenSslRoot = $env:OPENSSL_ROOT_DIR
)
$ErrorActionPreference = 'Stop'
if (Test-Path $Output) { throw "$Output が既にある" }
if (-not $OpenSslRoot) { throw 'OpenSSL の場所 (-OpenSslRoot か OPENSSL_ROOT_DIR) が要る' }

$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
if (-not $vs) { throw 'Visual Studio が見つからない' }
$dumpbin = Get-ChildItem "$vs\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe" | Sort-Object FullName | Select-Object -Last 1
$crt = Get-ChildItem "$vs\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" -Directory | Sort-Object FullName | Select-Object -Last 1
if (-not $dumpbin -or -not $crt) { throw 'dumpbin か Visual C++ の再頒布フォルダが見つからない' }
$sources = @((Split-Path $Executable -Parent), (Join-Path $OpenSslRoot 'bin'), $crt.FullName)

function Get-Imports([string] $file) {
  & $dumpbin.FullName /nologo /dependents $file | ForEach-Object { $_.Trim() } | Where-Object { $_ -match '^[\w.+-]+\.dll$' }
}

New-Item -ItemType Directory $Output | Out-Null
Copy-Item $Executable $Output
$queue = [System.Collections.Generic.Queue[string]]::new()
$queue.Enqueue((Join-Path $Output (Split-Path $Executable -Leaf)))
$bundled = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
while ($queue.Count -gt 0) {
  foreach ($name in Get-Imports $queue.Dequeue()) {
    if ($bundled.Contains($name)) { continue }
    $source = $sources | ForEach-Object { Join-Path $_ $name } | Where-Object { Test-Path $_ } | Select-Object -First 1
    if ($source) {
      Copy-Item $source $Output
      [void] $bundled.Add($name)
      $queue.Enqueue((Join-Path $Output $name))
    } elseif ($name -match '^(msvcp|vcruntime|concrt|libcrypto|libssl|lorica)') {
      throw "$name は配る必要があるのに見つからない"
    } elseif ($name -notmatch '^api-ms-win-' -and -not (Test-Path (Join-Path "$env:SystemRoot\System32" $name))) {
      throw "$name の出どころが分からない"
    }
  }
}
$license = Get-ChildItem $OpenSslRoot -File | Where-Object { $_.Name -match '^licen[sc]e' } | Select-Object -First 1
if ($license) { Copy-Item $license.FullName (Join-Path $Output 'OpenSSL-LICENSE.txt') } else { Write-Warning 'OpenSSL のライセンス文が見つからない' }

# 会場で「どの commit の一式か」「コピーで壊れていないか」を確かめるための控え。
$files = Get-ChildItem $Output -File | Sort-Object Name | ForEach-Object {
  [ordered]@{ name = $_.Name; bytes = $_.Length; sha256 = (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant() }
}
$versions = & (Join-Path $Output (Split-Path $Executable -Leaf)) version | ConvertFrom-Json
[ordered]@{ commit = (git rev-parse HEAD); versions = $versions; files = @($files) } | ConvertTo-Json -Depth 5 |
  Out-File (Join-Path $Output 'MANIFEST.json') -Encoding utf8NoBOM
Get-Content (Join-Path $Output 'MANIFEST.json')
