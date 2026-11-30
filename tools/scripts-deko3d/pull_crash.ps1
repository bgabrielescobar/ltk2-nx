$ErrorActionPreference = "Stop"
$dest = "C:\Users\Usuario\Documents\port\serenia\lostkingdoms2-switch\private\hardware-evidence\crash-reports"
New-Item -ItemType Directory -Force $dest | Out-Null
$shell = New-Object -ComObject Shell.Application
$device = $shell.Namespace(17).Items() | Where-Object { $_.Name -eq "Nintendo Switch" } | Select-Object -First 1
$sd = $device.GetFolder.Items() | Where-Object { $_.Name -match "SD" } | Select-Object -First 1
$atmo = $sd.GetFolder.Items() | Where-Object { $_.Name -eq "atmosphere" } | Select-Object -First 1
$reports = $atmo.GetFolder.Items() | Where-Object { $_.Name -eq "crash_reports" } | Select-Object -First 1
if (-not $reports) { "sin crash_reports"; exit 0 }
$items = @($reports.GetFolder.Items() | Where-Object { $_.Name -like "*.log" } | Sort-Object Name)
"reportes: " + $items.Count
foreach ($item in ($items | Select-Object -Last 3)) {
    $target = Join-Path $dest $item.Name
    if (-not (Test-Path $target)) {
        $shell.Namespace($dest).CopyHere($item, 4 + 16 + 1024)
        for ($i = 0; $i -lt 60 -and -not (Test-Path $target); $i++) { Start-Sleep -Milliseconds 250 }
    }
    $item.Name
}
