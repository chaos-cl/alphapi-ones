# ============================================================
#  LUMEN firmware flasher for this board (chunked, verified).
#
#  Why not `idf.py flash`:
#    The CH571F USB-UART bridge cannot take a 1.5 MB transfer - it dies
#    around 30% with "Lost connection" and the port goes dead until the
#    cable is pulled. So the image is split into CHUNK-sized pieces and
#    each piece gets its own esptool run.
#
#  Why read back afterwards:
#    Once every chunk reported "Hash of data verified" and the board still
#    ran the OLD image, because this script read the .bin while idf.py was
#    still writing it. The last step therefore reads the whole app region
#    back and compares it with the local file byte for byte.
#
#  Note: DTR/RTS resetting does not work on this board, so the chip is left
#        in download mode after flashing. UNPLUG/REPLUG to actually boot.
#
#  Usage:
#    powershell -ExecutionPolicy Bypass -File tools\flash.ps1
#    powershell -ExecutionPolicy Bypass -File tools\flash.ps1 -Port COM7
# ============================================================
param(
    [string]$Port = "COM6",
    [string]$Project = "idf-lumen",
    [int]$ChunkKB = 192,
    [int]$Baud = 115200
)
$ErrorActionPreference = "Stop"

function Say([string]$msg) { [Console]::WriteLine($msg) }

$root = Split-Path -Parent $PSScriptRoot

# env.ps1 lives in the outer workspace's tools\ folder, not inside this repo.
# Walk up until we find it; if it is missing, fall back to IDF defaults so the
# script still works from a plain checkout.
$envScript = $null
for ($d = $PSScriptRoot; $d; $d = Split-Path -Parent $d) {
    $cand = Join-Path $d "tools\env.ps1"
    if (Test-Path $cand) { $envScript = $cand; break }
    if (-not (Split-Path -Parent $d)) { break }
}
if ($envScript) {
    . $envScript
} else {
    if (-not $env:IDF_PATH) {
        $env:IDF_PATH = "C:\Espressif\frameworks\esp-idf-v5.5.6"
    }
    if (-not $env:IDF_TOOLS_PATH) {
        $env:IDF_TOOLS_PATH = Join-Path $env:USERPROFILE ".espressif"
    }
    Say "note: tools\env.ps1 not found - using IDF_PATH=$env:IDF_PATH"
}

$proj = $root
if (-not (Test-Path (Join-Path $proj "CMakeLists.txt"))) {
    $proj = Join-Path $root $Project
}
if (-not (Test-Path (Join-Path $proj "CMakeLists.txt"))) { throw "project not found: $proj" }

$ports = [System.IO.Ports.SerialPort]::GetPortNames()
if ($ports -notcontains $Port) {
    throw "port $Port not found - available: $($ports -join ', '); replug the USB cable."
}

$py = Join-Path $env:IDF_TOOLS_PATH "python_env\idf5.5_py3.12_env\Scripts\python.exe"
if (-not (Test-Path $py)) { $py = "python" }

$build = Join-Path $proj "build"
$appBin = Join-Path $build "lumen_demo.bin"
if (-not (Test-Path $appBin)) { throw "lumen_demo.bin not built yet - run idf.py build first" }

$APP_OFFSET = [long]0x10000
$chunkSize = [long]$ChunkKB * 1024

# ---- split the app image into chunks ----
$tmp = Join-Path $env:TEMP "lumen_chunks"
New-Item -ItemType Directory -Force -Path $tmp | Out-Null
Get-ChildItem $tmp -Filter "p*.bin" -ErrorAction SilentlyContinue | Remove-Item -Force
Get-ChildItem $tmp -Filter "r*.bin" -ErrorAction SilentlyContinue | Remove-Item -Force

$bytes = [System.IO.File]::ReadAllBytes($appBin)
$appLen = [long]$bytes.Length
$appMd5 = (& $py -c "import hashlib,sys;print(hashlib.md5(open(sys.argv[1],'rb').read()).hexdigest())" $appBin).Trim()

# Guard: once this script read a .bin that idf.py was still writing, and every
# chunk "verified" while the board kept running the previous image.
Start-Sleep -Milliseconds 400
if ((Get-Item $appBin).Length -ne $appLen) {
    throw "lumen_demo.bin changed while reading - a build is probably still running."
}

$parts = @()
for ($off = [long]0; $off -lt $appLen; $off += $chunkSize) {
    $n = [long][Math]::Min($chunkSize, $appLen - $off)
    $slice = New-Object byte[] $n
    [Array]::Copy($bytes, [int]$off, $slice, 0, [int]$n)
    $path = Join-Path $tmp ("p{0:D2}.bin" -f $parts.Count)
    [System.IO.File]::WriteAllBytes($path, $slice)
    $parts += [pscustomobject]@{ File = $path; Offset = ($APP_OFFSET + $off); Size = $n }
}

Say ("app {0} bytes  md5={1}  -> {2} chunks of {3}KB @{4}" -f $appLen, $appMd5, $parts.Count, $ChunkKB, $Baud)

function Invoke-Esptool([string[]]$eargs, [string]$label, [switch]$Quiet) {
    if (-not $Quiet) { Say ("  " + $label) }
    foreach ($before in @("default_reset", "no_reset")) {
        # esptool writes errors to stderr and "Stop" turns that into a
        # terminating error, so relax it here and judge by exit code only.
        $old = $ErrorActionPreference
        $ErrorActionPreference = "Continue"
        try {
            $out = & $py -m esptool --chip esp32s2 -p $Port -b $Baud --before $before --after no_reset @eargs 2>&1
            $code = $LASTEXITCODE
        } finally {
            $ErrorActionPreference = $old
        }
        $lines = @($out | ForEach-Object { $_.ToString() })
        if ($code -eq 0) {
            if (-not $Quiet) {
                $lines | Select-String -Pattern "Hash of data verified|Read \d+ bytes" |
                    Select-Object -Last 1 | ForEach-Object { Say ("    " + $_.Line.Trim()) }
            }
            return $true
        }
        if (-not $Quiet) {
            $lines | Select-String -Pattern "Lost connection|fatal|Failed to connect|usage:|invalid|error:" |
                Select-Object -Last 2 | ForEach-Object { Say ("    FAIL: " + $_.Line.Trim()) }
        }
        # esptool's handle is sometimes still closing when the next run starts
        # ("port is busy"); give it a moment before the no_reset retry.
        Start-Sleep -Milliseconds 800
    }
    return $false
}

# ---- 1. bootloader + partition table (tiny, one shot) ----
Say "===== bootloader + partition table ====="
$okHeader = Invoke-Esptool -eargs @(
    "write_flash", "--flash_mode", "dio", "--flash_freq", "80m", "--flash_size", "8MB",
    "0x1000", (Join-Path $build "bootloader\bootloader.bin"),
    "0x8000", (Join-Path $build "partition_table\partition-table.bin")
) -label "header blocks"
if (-not $okHeader) {
    Say "header write failed - unplug/replug the USB cable and run again."
    exit 2
}

# ---- 2. erase the app region first ----
# write_flash erases per sector anyway, but erasing up front removes any doubt
# about whether the flash holds the new image or leftovers of the old one.
$eraseLen = [long]([Math]::Ceiling([double]$appLen / 4096.0)) * 4096
if ($eraseLen -le 0) { throw "bad erase length $eraseLen (app $appLen bytes)" }
Say ("===== erase app region 0x{0:X} + {1} KB =====" -f $APP_OFFSET, [long]($eraseLen / 1024))
$okErase = Invoke-Esptool -eargs @(
    "erase_region", ("0x{0:X}" -f $APP_OFFSET), ("0x{0:X}" -f $eraseLen)
) -label "erase"
if (-not $okErase) {
    Say "erase failed - unplug/replug the USB cable and run again."
    exit 2
}

# ---- 3. write chunk by chunk ----
$bad = @()
for ($i = 0; $i -lt $parts.Count; $i++) {
    $p = $parts[$i]
    Say ("===== chunk {0}/{1}  @0x{2:X}  {3}KB =====" -f ($i + 1), $parts.Count, [long]$p.Offset, [long]($p.Size / 1024))
    $ok = $false
    foreach ($try in 1..2) {
        if (Invoke-Esptool -eargs @(
                "write_flash", "--flash_mode", "dio", "--flash_freq", "80m", "--flash_size", "8MB",
                ("0x{0:X}" -f $p.Offset), $p.File
            ) -label "write (try $try)") { $ok = $true; break }
    }
    if (-not $ok) { $bad += ($i + 1) }
}

if ($bad.Count -gt 0) {
    Say ""
    Say ("Failed chunks: {0}" -f ($bad -join ', '))
    Say "Replug the USB cable and run this again - finished chunks stay written."
    exit 2
}

# ---- 4. read the whole app region back and compare ----
Say "===== read back and verify ====="
$mismatch = @()
for ($i = 0; $i -lt $parts.Count; $i++) {
    $p = $parts[$i]
    $rfile = Join-Path $tmp ("r{0:D2}.bin" -f $i)
    if (Test-Path $rfile) { Remove-Item $rfile -Force }

    $got = $false
    foreach ($try in 1..2) {
        if (Invoke-Esptool -eargs @("read_flash", ("0x{0:X}" -f $p.Offset), ("0x{0:X}" -f $p.Size), $rfile) `
                           -label "read $($i + 1) (try $try)" -Quiet) { $got = $true; break }
    }
    if (-not $got) { Say ("  chunk {0}: READ FAILED" -f ($i + 1)); $mismatch += ($i + 1); continue }

    $a = [System.IO.File]::ReadAllBytes($p.File)
    $b = [System.IO.File]::ReadAllBytes($rfile)
    if ($a.Length -ne $b.Length) {
        Say ("  chunk {0}: SIZE {1} vs {2}" -f ($i + 1), $a.Length, $b.Length)
        $mismatch += ($i + 1)
        continue
    }
    $firstDiff = -1
    for ($k = 0; $k -lt $a.Length; $k++) {
        if ($a[$k] -ne $b[$k]) { $firstDiff = $k; break }
    }
    if ($firstDiff -lt 0) {
        Say ("  chunk {0}/{1}: OK" -f ($i + 1), $parts.Count)
    } else {
        Say ("  chunk {0}/{1}: MISMATCH at +0x{2:X} (local 0x{3:X2} flash 0x{4:X2})" -f ($i + 1), $parts.Count, $firstDiff, $a[$firstDiff], $b[$firstDiff])
        $mismatch += ($i + 1)
    }
}

Say ""
if ($mismatch.Count -eq 0) {
    Say "VERIFIED - flash matches lumen_demo.bin ($appMd5) byte for byte."
    Say "Now UNPLUG and REPLUG the USB cable: the chip sits in download mode and"
    Say "this board's DTR/RTS cannot reset it, so the screen stays black until then."
    exit 0
}

Say ("Mismatched chunks: {0}" -f ($mismatch -join ', '))
Say "Run this script again - it erases and rewrites from scratch."
exit 3
