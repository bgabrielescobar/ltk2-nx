param(
    [string]$VisualStudioRoot = 'C:\BuildTools2022'
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$sourceRoot = Join-Path $projectRoot 'research/gc-recomp'
$expectedCommit = '5224b8cf0f3fb6611377ab9a3738c6388968d121'
$actualCommit = (& git -C $sourceRoot rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $actualCommit -ne $expectedCommit) {
    throw "Unexpected gc-recomp source revision: $actualCommit"
}
$vcvars = Join-Path $VisualStudioRoot 'VC/Auxiliary/Build/vcvars64.bat'
if (!(Test-Path -LiteralPath $vcvars)) {
    throw "MSVC environment script missing: $vcvars. Pass -VisualStudioRoot with the installation directory."
}
$buildDir = Join-Path $PSScriptRoot 'compiler-build'
$binDir = Join-Path $PSScriptRoot 'bin'
New-Item -ItemType Directory -Force -Path $buildDir, $binDir | Out-Null
$originalLocation = Get-Location
try {
    Set-Location -LiteralPath $buildDir
    # All source/output arguments are repository-relative literal names. Only the
    # validated VS installation path is interpolated into the cmd environment step.
    if ($vcvars -match '["&|<>^%!\r\n]') { throw 'Unsupported VS path characters' }
    $command = 'call "' + $vcvars + '" >nul && cl /nologo /std:c++17 /EHsc /O2 /Fe:..\bin\gcrecomp.exe ..\..\research\gc-recomp\recompiler\main.cpp ..\..\research\gc-recomp\recompiler\emit.cpp ..\..\research\gc-recomp\recompiler\image.cpp ..\..\research\gc-recomp\recompiler\ppc.cpp'
    & cmd.exe /d /c $command
    if ($LASTEXITCODE -ne 0) { throw "gcrecomp build failed: $LASTEXITCODE" }
} finally {
    Set-Location -LiteralPath $originalLocation
}
Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $binDir 'gcrecomp.exe')
