# Build the host previewer with MSVC. Output: sim\build\sim_main.exe
# Usage: powershell -ExecutionPolicy Bypass -File sim\build_sim.ps1
#
# Note: vcvars64.bat is NOT used - it spawns reg.exe which the sandbox blocks.
# INCLUDE/LIB/PATH are set by hand instead (equivalent result).
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$vsRoot = "C:\Program Files\Microsoft Visual Studio\2022"
$msvcRoot = Get-ChildItem $vsRoot -Directory -ErrorAction SilentlyContinue |
            ForEach-Object { Join-Path $_.FullName "VC\Tools\MSVC" } |
            Where-Object { Test-Path $_ } |
            ForEach-Object { Get-ChildItem $_ -Directory | Sort-Object Name -Descending | Select-Object -First 1 } |
            Select-Object -First 1 -ExpandProperty FullName
if (-not $msvcRoot) { throw "MSVC toolset not found" }

$sdkIncRoot = "C:\Program Files (x86)\Windows Kits\10\Include"
$sdkInc = Get-ChildItem $sdkIncRoot -Directory |
          Sort-Object Name -Descending | Select-Object -First 1 -ExpandProperty FullName
$sdkVer = Split-Path $sdkInc -Leaf
$sdkLib = "C:\Program Files (x86)\Windows Kits\10\Lib\$sdkVer"

$bin = Join-Path $msvcRoot "bin\Hostx64\x64"
$env:Path = "$bin;$env:Path"
$env:INCLUDE = (@(
    (Join-Path $msvcRoot "include"),
    (Join-Path $sdkInc "ucrt"),
    (Join-Path $sdkInc "shared"),
    (Join-Path $sdkInc "um")
) -join ";")
$env:LIB = (@(
    (Join-Path $msvcRoot "lib\x64"),
    (Join-Path $sdkLib "ucrt\x64"),
    (Join-Path $sdkLib "um\x64")
) -join ";")

$out = Join-Path $root "sim\build"
New-Item -ItemType Directory -Force -Path $out | Out-Null

$src = @()
$src += Get-ChildItem "components\lumen\core\*.c"      | ForEach-Object { $_.FullName }
$src += Get-ChildItem "components\lumen\widget\*.c"    | ForEach-Object { $_.FullName }
$src += Get-ChildItem "components\lumen\fonts\*.c"     | ForEach-Object { $_.FullName }
# u8g2_fonts.c holds every built-in font (several MB); the preview only needs the subset.
$src += Get-ChildItem "components\lumen\u8g2\csrc\*.c" | Where-Object { $_.Name -ne "u8g2_fonts.c" } | ForEach-Object { $_.FullName }
$src += Get-ChildItem "main\apps\*.c"                  | ForEach-Object { $_.FullName }
$src += @(
    (Join-Path $root "sim\host_port.c"),
    (Join-Path $root "sim\sim_main.c"),
    (Join-Path $root "sim\stub_sc7a20.c"),
    (Join-Path $root "sim\stub_net.c"),
    (Join-Path $root "components\weather\weather_codes.c")
)

$lines = @(
    "/nologo", "/std:c11", "/utf-8", "/O2", "/W1", "/DLUMEN_HOST_SIM",
    "/I$root\components\lumen\core",
    "/I$root\components\lumen\widget",
    "/I$root\components\lumen\fonts",
    "/I$root\components\lumen\u8g2\csrc",
    "/I$root\components\netmgr\include",
    "/I$root\components\weather\include",
    "/I$root\main",
    "/I$root\main\apps",
    "/I$root\components\sc7a20\include",
    "/I$root\sim\include",
    "/Fe:$out\sim_main.exe",
    "/Fo:$out\"
) + ($src | ForEach-Object { "`"$_`"" })

$rsp = Join-Path $out "cl.rsp"
Set-Content -Path $rsp -Value $lines -Encoding ASCII

Write-Output "MSVC: $msvcRoot"
Write-Output "SDK : $sdkInc"
Write-Output "sources: $($src.Count), compiling ..."
$sw = [System.Diagnostics.Stopwatch]::StartNew()
& (Join-Path $bin "cl.exe") "@$rsp" 2>&1 | ForEach-Object { $_ } | Select-String -Pattern "error|sim_main\.exe" | Select-Object -First 40 | ForEach-Object { $_.Line }
$code = $LASTEXITCODE
Write-Output ("---- cl exit=$code elapsed={0:N0}s ----" -f $sw.Elapsed.TotalSeconds)
if ($code -ne 0) { exit $code }

Get-Item (Join-Path $out "sim_main.exe") | Select-Object FullName, @{n='KB';e={[int]($_.Length/1KB)}} | Format-List
