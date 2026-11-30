param()
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$lock = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'toolchain.lock.json') | ConvertFrom-Json
# Fetch pinned public tools/sources only. SDK installation and WSL restart are separate.
& (Join-Path $projectRoot 'scripts/bootstrap.ps1')
if ($LASTEXITCODE -ne 0) { throw 'Base tools bootstrap failed' }
$starlet = Join-Path $projectRoot 'research/gc-recomp/third_party/starlet'
& git -C $starlet submodule update --init third_party/zstd
if ($LASTEXITCODE -ne 0) { throw 'Zstandard checkout failed' }
if ((& git -C (Join-Path $starlet 'third_party/zstd') rev-parse HEAD).Trim() -ne $lock.zstd) { throw 'Zstandard pin mismatch' }
$dolphin = Join-Path $projectRoot 'research/dolphin-ax'
if (!(Test-Path -LiteralPath $dolphin)) {
    & git clone --filter=blob:none --sparse 'https://github.com/dolphin-emu/dolphin' $dolphin
    if ($LASTEXITCODE -ne 0) { throw 'Dolphin sparse clone failed' }
    & git -C $dolphin sparse-checkout set Source/Core/Core/HW/DSPHLE/UCodes Source/Core/Core/DSP docs/DSP/free_dsp_rom Data/Sys/GC
    if ($LASTEXITCODE -ne 0) { throw 'Dolphin source selection failed' }
    & git -C $dolphin checkout --detach $lock.dolphin_ax
    if ($LASTEXITCODE -ne 0) { throw 'Dolphin pinned checkout failed' }
}
if ((& git -C $dolphin rev-parse HEAD).Trim() -ne $lock.dolphin_ax) { throw 'Existing Dolphin revision differs from reviewed pin' }
Write-Output 'Pinned public sources ready. Provide the next game separately and create its own profile.'
