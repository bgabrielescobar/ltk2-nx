$ErrorActionPreference = "Stop"
$dest = "C:\Users\Usuario\Documents\port\serenia\lostkingdoms2-switch\private\hardware-evidence\recent-logs"
New-Item -ItemType Directory -Force $dest | Out-Null
$shell = New-Object -ComObject Shell.Application
$device = $shell.Namespace(17).Items() | Where-Object { $_.Name -eq "Nintendo Switch" } | Select-Object -First 1
if (-not $device) { throw "Switch no conectada" }
$sd = $device.GetFolder.Items() | Where-Object { $_.Name -match "SD" } | Select-Object -First 1
$app = ($sd.GetFolder.Items() | Where-Object { $_.Name -eq "switch" }).GetFolder.Items() | Where-Object { $_.Name -eq "lostkingdoms2" }
$logs = $app.GetFolder.Items() | Where-Object { $_.Name -eq "logs" } | Select-Object -First 1
$items = @($logs.GetFolder.Items() | Sort-Object Name)
"total en consola: " + $items.Count
foreach ($item in ($items | Select-Object -Last 6)) {
    $target = Join-Path $dest $item.Name
    if (Test-Path $target) { Remove-Item $target -Force }
    $shell.Namespace($dest).CopyHere($item, 4 + 16 + 1024)
    for ($i = 0; $i -lt 60 -and -not (Test-Path $target); $i++) { Start-Sleep -Milliseconds 250 }
    $item.Name
}
