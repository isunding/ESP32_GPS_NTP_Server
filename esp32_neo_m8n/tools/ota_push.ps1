param(
  [string]$Ip = "10.0.0.101",
  [string]$Bin = "",
  [int]$Port = 3232,
  [string]$Pass = "gpsota"
)
# OTA push helper: espota (ArduinoOTA) upload, then waits for device reboot and verifies /api/status.
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
if (-not $Bin) { $Bin = Join-Path $root ".pio\build_gps\esp32dev\firmware.bin" }
if (-not (Test-Path $Bin)) { Write-Host "firmware.bin not found: $Bin"; exit 1 }

$esp = Join-Path $env:USERPROFILE ".platformio\packages\framework-arduinoespressif32\tools\espota.py"
$venvPy = Join-Path $env:USERPROFILE ".platformio_venv\Scripts\python.exe"
if (Test-Path $venvPy) { $py = $venvPy } else { $py = "python" }
if (-not (Test-Path $esp)) {
  $pio = Get-Command pio -ErrorAction SilentlyContinue
  if (-not $pio) { Write-Host "espota.py not found: $esp"; exit 2 }
  $pkg = Join-Path $env:USERPROFILE ".platformio\packages"
  $esp = (Get-ChildItem $pkg -Recurse -Filter espota.py -ErrorAction SilentlyContinue | Select-Object -First 1).FullName
  if (-not $esp) { Write-Host "espota.py not found"; exit 2 }
}

Write-Host "[ota] start $(Get-Date -Format HH:mm:ss)  $Ip  $(Split-Path -Leaf $Bin)  $([math]::Round((Get-Item $Bin).Length/1024)) KB"
$t0 = Get-Date
& $py -u $esp -i $Ip -p $Port -f $Bin --auth=$Pass --timeout=60
$code = $LASTEXITCODE
$dt = [math]::Round(((Get-Date) - $t0).TotalSeconds, 1)
Write-Host "[ota] espota exit=$code elapsed=${dt}s  $(Get-Date -Format HH:mm:ss)"
if ($code -ne 0) { exit $code }

# wait for reboot & verify
Start-Sleep 4
$ok = $false
for ($i = 1; $i -le 30; $i++) {
  try {
    $r = Invoke-WebRequest -Uri "http://$Ip/api/status" -TimeoutSec 6 -UseBasicParsing
    $j = $r.Content | ConvertFrom-Json
    Write-Host "[ota] up after reboot: up=$($j.sys.up)s cpu=$($j.sys.cpuMHz) wifiPs=$($j.wifi.wifiPs) ip=$($j.wifi.ip)"
    $ok = $true; break
  } catch { Start-Sleep 2 }
}
if ($ok) { Write-Host "[ota] DONE $(Get-Date -Format HH:mm:ss)" } else { Write-Host "[ota] device not responding after upload"; exit 3 }