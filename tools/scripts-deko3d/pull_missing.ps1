$ErrorActionPreference = "Stop"
$dest = "C:\Users\Usuario\Documents\port\serenia\lostkingdoms2-switch\private\deko3d-poc\missing"
New-Item -ItemType Directory -Force $dest | Out-Null
$shell = New-Object -ComObject Shell.Application
$device = $shell.Namespace(17).Items() | Where-Object { $_.Name -eq "Nintendo Switch" } | Select-Object -First 1
if (-not $device) { throw "Switch no conectada" }
$sd = $device.GetFolder.Items() | Where-Object { $_.Name -match "SD" } | Select-Object -First 1
$app = ($sd.GetFolder.Items() | Where-Object { $_.Name -eq "switch" }).GetFolder.Items() | Where-Object { $_.Name -eq "lostkingdoms2" }
$missing = $app.GetFolder.Items() | Where-Object { $_.Name -eq "deko3d-missing" } | Select-Object -First 1
if (-not $missing) { "sin carpeta deko3d-missing"; exit 0 }
foreach ($item in $missing.GetFolder.Items()) {
    $target = Join-Path $dest $item.Name
    if (Test-Path $target) { continue }
    $shell.Namespace($dest).CopyHere($item, 4 + 16 + 1024)
    for ($i = 0; $i -lt 40 -and -not (Test-Path $target); $i++) { Start-Sleep -Milliseconds 250 }
}
Get-ChildItem $dest | Select-Object Name, Length
