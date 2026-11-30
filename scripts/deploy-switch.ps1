<#
.SYNOPSIS
  Sube el port a una Switch conectada por USB/MTP (DBI, Haze...) y opcionalmente trae sus logs.

.DESCRIPTION
  MTP no tiene letra de unidad e ignora "sobrescribir" al copiar, asi que cada archivo que ya
  existe en la consola primero se MUEVE al PC (carpeta temporal que se borra; con -KeepBackup a
  private/deploy-backups/<fecha>/); despues se copia el nuevo y se verifica su tamano.
  Solo toca el NRO y shader-cache/programs-base.list: nunca toca game.rvz, saves/, extra.ini,
  imports/ ni el programs.list de la consola (shaders aprendidos jugando).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\deploy-switch.ps1
    Sube la ultima version empaquetada (private/release/lostkingdoms2-native-X.Y.Z).
.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\deploy-switch.ps1 -Build
    Compila el NRO en WSL (scripts/build-full-switch.sh) y sube esa compilacion.
.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\deploy-switch.ps1 -PullLogs -NoUpload
    Solo trae runtime.log, logs/ y programs.list a private/hardware-evidence/logs-<fecha>/.
#>
[CmdletBinding()]
param(
    [string]$Version,                 # p. ej. 0.8.7; vacio = la mas alta en private/release
    [switch]$FromBuild,               # sube private/switch-runtime/lostkingdoms2-switch.nro (sin empaquetar)
    [string]$NroPath,                 # con -FromBuild: otro NRO local (herramientas de prueba)
    [string]$ExtraDir,                # carpeta local extra a subir (p. ej. private\deko3d-poc\pack)
    [string]$ExtraTarget = "deko3d",  # carpeta destino dentro de switch/<AppFolder>
    [switch]$ExtraFilter,             # solo .dksh y .refl
    [switch]$Build,                   # compila primero en WSL (implica -FromBuild)
    [switch]$PullLogs,                # trae los logs de la consola tras subir (o solo, con -NoUpload)
    [switch]$NoUpload,
    [string]$AppFolder = "lostkingdoms2",
    [string]$NroName = "lostkingdoms2-switch.nro",
    [string]$ReleasePrefix = "lostkingdoms2-native",
    [string]$DeviceName = "Nintendo Switch",
    [switch]$SkipVerify,              # skip pulling the NRO back to compare its SHA-256
    [switch]$KeepBackup,              # guarda el NRO reemplazado en private/deploy-backups (por defecto se borra)
    [switch]$ForcePatch,              # sube todo el parche aunque la consola ya lo tenga
    [int]$TimeoutSeconds = 300
)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$Private = Join-Path $Root "private"
$Stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$CopyFlags = 4 + 16 + 1024   # sin barra de progreso, si a todo, sin dialogos de error

function Write-Step($text) { Write-Host "==> $text" -ForegroundColor Cyan }

# ---------- MTP ----------
$Shell = New-Object -ComObject Shell.Application
function Get-Child($folder, [string]$name) { $folder.Items() | Where-Object { $_.Name -eq $name } | Select-Object -First 1 }
function Get-OrCreateFolder($folder, [string]$name) {
    $item = Get-Child $folder $name
    if (-not $item) {
        $folder.NewFolder($name)
        for ($i = 0; $i -lt 40 -and -not $item; $i++) { Start-Sleep -Milliseconds 250; $item = Get-Child $folder $name }
        if (-not $item) { throw "No se pudo crear '$name' en la consola." }
    }
    return $item.GetFolder
}
function Get-DeviceAppFolder {
    $device = $Shell.Namespace(17).Items() | Where-Object { $_.Name -eq $DeviceName } | Select-Object -First 1
    if (-not $device) {
        throw "'$DeviceName' no aparece en Este equipo. Conecta la consola por USB y abre DBI > 'Run MTP responder' (o Haze) y vuelve a intentar."
    }
    $storage = $device.GetFolder.Items() | Where-Object { $_.Name -match "SD" } | Select-Object -First 1
    if (-not $storage) { throw "El dispositivo MTP no muestra la microSD (activa 'SD Card' en el modo MTP de DBI)." }
    $switchDir = Get-OrCreateFolder $storage.GetFolder "switch"
    return Get-OrCreateFolder $switchDir $AppFolder
}
function Wait-Size($folder, [string]$name, [int64]$size, [int]$seconds) {
    $deadline = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $deadline) {
        $item = Get-Child $folder $name
        if ($item -and [int64]$item.ExtendedProperty("System.Size") -eq $size) { return $true }
        Start-Sleep -Milliseconds 500
    }
    return $false
}
function Wait-Gone($folder, [string]$name, [int]$seconds) {
    $deadline = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $deadline) {
        if (-not (Get-Child $folder $name)) { return $true }
        Start-Sleep -Milliseconds 250
    }
    return $false
}
# localPath ya debe tener el nombre final (CopyHere conserva el nombre de origen).
function Send-File($folder, [string]$localPath, [string]$backupDir) {
    $name = Split-Path $localPath -Leaf
    $size = (Get-Item $localPath).Length
    $existing = Get-Child $folder $name
    if ($existing) {
        New-Item -ItemType Directory -Force $backupDir | Out-Null
        $Shell.Namespace($backupDir).MoveHere($existing, $CopyFlags)
        if (-not (Wait-Gone $folder $name $TimeoutSeconds)) { throw "No se pudo retirar el '$name' anterior de la consola." }
        Write-Host "    copia anterior guardada en $backupDir\$name"
    }
    $folder.CopyHere($localPath, $CopyFlags)
    if (-not (Wait-Size $folder $name $size $TimeoutSeconds)) {
        throw "La copia de '$name' no termino en $TimeoutSeconds s (se esperaban $size bytes). Revisa el cable o DBI."
    }
    Write-Host ("    {0} OK ({1:N0} bytes)" -f $name, $size)
}
function Receive-File($folder, [string]$name, [string]$destDir) {
    $item = Get-Child $folder $name
    if (-not $item) { return $false }
    New-Item -ItemType Directory -Force $destDir | Out-Null
    $size = [int64]$item.ExtendedProperty("System.Size")
    $Shell.Namespace($destDir).CopyHere($item, $CopyFlags)
    $target = Join-Path $destDir $name
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-Date) -lt $deadline) {
        if ((Test-Path $target) -and (Get-Item $target).Length -eq $size) { return $true }
        Start-Sleep -Milliseconds 300
    }
    return (Test-Path $target)
}

# ---------- que subir ----------
$nro = $null; $baseList = $null; $label = $null; $hash = $null
if (-not $NoUpload) {
    if ($Build) {
        Write-Step "Compilando el NRO en WSL (varios minutos)"
        $env:MSYS_NO_PATHCONV = "1"
        $wslRoot = "/mnt/" + $Root.Substring(0,1).ToLower() + ($Root.Substring(2) -replace "\\", "/")
        wsl -d Ubuntu-24.04 -- bash "$wslRoot/scripts/build-full-switch.sh"
        if ($LASTEXITCODE -ne 0) { throw "La compilacion fallo (ver private/switch-runtime/build.log)." }
        $FromBuild = $true
    }
    if ($FromBuild) {
        # -NroPath sube otro NRO (p. ej. tools\deko3d-poc\lk2-deko3d-poc.nro con -AppFolder lk2-deko3d-poc).
        $nro = if ($NroPath) { (Resolve-Path $NroPath).Path } else { Join-Path $Private "switch-runtime\$NroName" }
        $label = "compilacion actual (sin empaquetar)"
    } else {
        $releases = Get-ChildItem (Join-Path $Private "release") -Directory |
            Where-Object { $_.Name -match ('^' + [regex]::Escape($ReleasePrefix) + '-(\d+\.\d+\.\d+)$') } |
            Sort-Object { [version]($_.Name -replace ('^' + [regex]::Escape($ReleasePrefix) + '-'), '') }
        if ($Version) { $releases = $releases | Where-Object { $_.Name -eq "$ReleasePrefix-$Version" } }
        $release = $releases | Select-Object -Last 1
        if (-not $release) { throw "No hay paquete en private/release (pedido: '$Version')." }
        $app = Join-Path $release.FullName "switch\$AppFolder"
        $nro = Join-Path $app $NroName
        $candidate = Join-Path $app "shader-cache\programs-base.list"
        if (Test-Path $candidate) { $baseList = $candidate }
        $label = $release.Name
    }
    if (-not (Test-Path $nro)) { throw "No existe el NRO: $nro" }
    $hash = (Get-FileHash $nro -Algorithm SHA256).Hash.ToLower()
    Write-Step "Subiendo $label"
    Write-Host "    NRO $nro"
    Write-Host "    SHA-256 $hash"
}

# ---------- consola ----------
Write-Step "Buscando '$DeviceName' por MTP"
$appDir = Get-DeviceAppFolder
Write-Host "    encontrada: SD/switch/$AppFolder"

if (-not $NoUpload) {
    $stage = Join-Path $env:TEMP "port-deploy-$Stamp"
    # Without -KeepBackup the replaced files are moved into the temporary stage and deleted with it.
    $backup = if ($KeepBackup) { Join-Path $Private "deploy-backups\$Stamp" } else { Join-Path $stage "replaced" }
    New-Item -ItemType Directory -Force $stage | Out-Null
    try {
        Copy-Item $nro (Join-Path $stage $NroName)
        Send-File $appDir (Join-Path $stage $NroName) $backup
        if (-not $SkipVerify) {
            # Every build has the same size, so the size check alone cannot tell versions apart.
            $check = Join-Path $stage "verify"
            if (-not (Receive-File $appDir $NroName $check)) { throw "No se pudo leer de vuelta el NRO para verificarlo." }
            $remote = (Get-FileHash (Join-Path $check $NroName) -Algorithm SHA256).Hash.ToLower()
            if ($remote -ne $hash) { throw "El NRO en la consola no coincide (SHA-256 $remote, esperado $hash)." }
            Write-Host "    verificado en la consola: SHA-256 coincide"
        }
        if ($baseList) {
            $cacheDir = Get-OrCreateFolder $appDir "shader-cache"
            Send-File $cacheDir $baseList (Join-Path $backup "shader-cache")
        }
        # Translation / data overlay: every file under the package's patch/ folder, same paths.
        if (-not $FromBuild) {
            $patchRoot = Join-Path $app "patch"
            if (Test-Path $patchRoot) {
                # Only files that changed: patch/manifest.txt on the console lists "path<TAB>sha256" of
                # what the last complete upload sent (written last, so an interrupted upload leaves
                # the old one). Without a manifest, a file of the same size counts as present.
                # -ForcePatch sends everything (210 MB for the Spanish patch).
                $patchDir = Get-OrCreateFolder $appDir "patch"
                $remote = @{}
                $manifestCopy = Join-Path $stage "patch-manifest"
                $hasManifest = (-not $ForcePatch) -and (Receive-File $patchDir "manifest.txt" $manifestCopy)
                if ($hasManifest) {
                    foreach ($line in Get-Content -Encoding utf8 (Join-Path $manifestCopy "manifest.txt")) {
                        $cols = $line.Split("`t"); if ($cols.Count -eq 2) { $remote[$cols[0]] = $cols[1] }
                    }
                }
                $manifest = @(); $sent = 0; $kept = 0
                Get-ChildItem $patchRoot -Recurse -File | Where-Object { $_.Name -ne "manifest.txt" } | ForEach-Object {
                    $relative = $_.FullName.Substring($patchRoot.Length + 1)
                    $sha = (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower()
                    $manifest += "$relative`t$sha"
                    $folder = $patchDir
                    $parts = $relative.Split('\')
                    for ($i = 0; $i -lt $parts.Count - 1; $i++) { $folder = Get-OrCreateFolder $folder $parts[$i] }
                    $same = $false
                    if ($hasManifest) { $same = $remote[$relative] -eq $sha }
                    elseif (-not $ForcePatch) {
                        $existing = Get-Child $folder $_.Name
                        $same = $existing -and ([int64]$existing.ExtendedProperty("System.Size") -eq $_.Length)
                    }
                    if ($same) { $kept++ }
                    else { Send-File $folder $_.FullName (Join-Path $backup ("patch\" + (Split-Path $relative -Parent))); $sent++ }
                }
                $manifestFile = Join-Path $stage "manifest.txt"
                Set-Content -Encoding utf8 -Path $manifestFile -Value $manifest
                Send-File $patchDir $manifestFile (Join-Path $backup "patch")
                Write-Host ("    parche: {0} archivos subidos, {1} sin cambios" -f $sent, $kept)
            }
        }
        # -ExtraDir <local> -ExtraTarget <carpeta>: sube los archivos de una carpeta local a
        # switch/<AppFolder>/<carpeta> (p. ej. el paquete de shaders deko3d); salta los del mismo tamano.
        if ($ExtraDir) {
            $extraFolder = Get-OrCreateFolder $appDir $ExtraTarget
            $present = @{}
            foreach ($item in $extraFolder.Items()) { $present[$item.Name] = $item.Size }
            $sentExtra = 0; $keptExtra = 0
            Get-ChildItem $ExtraDir -File | Where-Object { $_.Extension -in ".dksh", ".refl" -or -not $ExtraFilter } | ForEach-Object {
                if (-not $ForcePatch -and $present.ContainsKey($_.Name) -and [int64]$present[$_.Name] -eq $_.Length) { $keptExtra++ }
                else { Send-File $extraFolder $_.FullName (Join-Path $backup $ExtraTarget); $sentExtra++ }
            }
            Write-Host ("    {0}: {1} archivos subidos, {2} sin cambios" -f $ExtraTarget, $sentExtra, $keptExtra)
        }
    } finally {
        Remove-Item -Recurse -Force $stage -ErrorAction SilentlyContinue
    }
    $record = [ordered]@{ fecha = (Get-Date).ToString("s"); origen = $label; nro = $nro; sha256 = $hash; respaldo = $(if ($KeepBackup) { $backup } else { "ninguno" }) }
    New-Item -ItemType Directory -Force (Join-Path $Private "deploy-backups") | Out-Null
    ($record | ConvertTo-Json -Compress) | Add-Content -Encoding utf8 (Join-Path $Private "deploy-backups\deploys.jsonl")
    Write-Step "Subida completa. Abre hbmenu en modo aplicacion (manten R al abrir un juego) e inicia el port."
}

if ($PullLogs) {
    $dest = Join-Path $Private "hardware-evidence\logs-$Stamp"
    Write-Step "Trayendo logs a $dest"
    $got = @()
    if (Receive-File $appDir "runtime.log" $dest) { $got += "runtime.log" }
    $logs = Get-Child $appDir "logs"
    if ($logs) {
        foreach ($item in $logs.GetFolder.Items()) {
            if (Receive-File $logs.GetFolder $item.Name (Join-Path $dest "logs")) { $got += "logs/$($item.Name)" }
        }
    }
    $cache = Get-Child $appDir "shader-cache"
    if ($cache -and (Receive-File $cache.GetFolder "programs.list" (Join-Path $dest "shader-cache"))) { $got += "shader-cache/programs.list" }
    if ($got.Count) { $got | ForEach-Object { Write-Host "    $_" } } else { Write-Host "    (no hay logs en la consola)" }
}
