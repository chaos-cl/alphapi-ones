# Render every page with the host previewer and build out/sheet.png
# Usage: powershell -ExecutionPolicy Bypass -File sim\run_preview.ps1 [-Zoom 3]
param([int]$Zoom = 3)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$exe = Join-Path $root "sim\build\sim_main.exe"
if (-not (Test-Path $exe)) { throw "sim_main.exe not found - run sim\build_sim.ps1 first" }

$out = Join-Path $root "sim\build\out"
New-Item -ItemType Directory -Force -Path $out | Out-Null
Remove-Item "$out\*.pgm" -ErrorAction SilentlyContinue
Remove-Item "$out\*.png" -ErrorAction SilentlyContinue

foreach ($p in @("boot", "home", "clock", "weather", "weather_hour", "weather_day", "portal", "music", "monitor", "sensor", "settings", "about")) {
    & $exe $p "sim\build\out" | Out-Null
}

# 需要 Python 3 + Pillow：python -m pip install pillow
$py = (Get-Command python -ErrorAction SilentlyContinue).Source
if (-not $py) { throw "python not found in PATH" }

& $py sim\render.py $out --zoom $Zoom --sheet --cols 3 | Out-Null
& $py sim\render.py $out --zoom 6 --outdir (Join-Path $out "big") | Out-Null

Write-Output "pages -> $out"
Write-Output "sheet -> $out\sheet.png"
