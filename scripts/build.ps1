param(
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Release',
    [string]$WorkDir = '',
    [string]$LogPath = '',
    [string]$MSBuildPath = ''
)

$ErrorActionPreference = 'Stop'
$RepoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))

function Fail([string]$Message) {
    Write-Error "build: $Message"
    exit 1
}

if (-not $MSBuildPath) {
    $cmd = Get-Command msbuild.exe -ErrorAction SilentlyContinue
    if ($cmd) {
        $MSBuildPath = $cmd.Source
    }
    else {
        $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
        if (Test-Path -LiteralPath $vswhere) {
            $found = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' 2>$null
            if ($found) { $MSBuildPath = @($found)[0] }
        }
    }
}
if (-not $MSBuildPath -or -not (Test-Path -LiteralPath $MSBuildPath)) {
    Fail 'msbuild.exe not found; pass -MSBuildPath or run from a Developer prompt'
}

if (-not $WorkDir) {
    $WorkDir = Join-Path ([System.IO.Path]::GetTempPath()) 'ets2dc-m0-build'
}
$WorkDir = [System.IO.Path]::GetFullPath($WorkDir)
$ConfigDir = Join-Path $WorkDir $Configuration
$OutDir = Join-Path $ConfigDir 'bin\'
$IntDir = Join-Path $ConfigDir 'obj\'
$NoSteam = Join-Path $ConfigDir 'deploy-disabled\steam'
$NoRetail = Join-Path $ConfigDir 'deploy-disabled\retail'
if (-not $LogPath) {
    $LogPath = Join-Path $ConfigDir ("build-$Configuration-full.log")
}
$LogPath = [System.IO.Path]::GetFullPath($LogPath)
$ConciseLogPath = Join-Path $ConfigDir ("build-$Configuration.log")

New-Item -ItemType Directory -Path $ConfigDir -Force | Out-Null
foreach ($absent in @($NoSteam, $NoRetail)) {
    if (Test-Path -LiteralPath $absent) {
        Remove-Item -LiteralPath $absent -Recurse -Force
    }
}

$KieroStatusBefore = (& git -C (Join-Path $RepoRoot 'kiero') status --porcelain 2>$null) -join "`n"
$OldCL = $env:CL
$ExitCode = 1
try {
    # /showIncludes exposes the compiler's effective include trace through the
    # CL environment variable without modifying project options.
    $env:CL = '/showIncludes'
    $argsList = @(
        (Join-Path $RepoRoot 'ETS2DataCapture.sln'),
        "/p:Configuration=$Configuration",
        '/p:Platform=x64',
        "/p:OutDir=$OutDir",
        "/p:IntDir=$IntDir",
        "/p:ETS_STEAM_PROGRAM_FOLDER=$NoSteam",
        "/p:ETS_PROGRAM_FOLDER=$NoRetail",
        '/t:Rebuild',
        '/m:1',
        '/v:minimal',
        '/nologo'
    )
    & $MSBuildPath @argsList *> $LogPath
    $ExitCode = $LASTEXITCODE
}
finally {
    if ($null -eq $OldCL) { Remove-Item Env:CL -ErrorAction SilentlyContinue } else { $env:CL = $OldCL }
}

if (Test-Path -LiteralPath $LogPath) {
    Get-Content -LiteralPath $LogPath | Where-Object { $_ -notmatch 'Note: including file:' } | ForEach-Object { Write-Host $_ }
}
if ($ExitCode -ne 0) {
    Fail "MSBuild $Configuration|x64 failed with exit code $ExitCode; log: $LogPath"
}

$DllPath = Join-Path $OutDir 'ETS2DataCapture.dll'
if (-not (Test-Path -LiteralPath $DllPath -PathType Leaf)) {
    Fail "expected DLL not produced: $DllPath"
}
$TestExePath = Join-Path $OutDir 'CaptureWriterTests.exe'
if (-not (Test-Path -LiteralPath $TestExePath -PathType Leaf)) {
    Fail "expected test executable not produced: $TestExePath"
}
$AdapterTestExePath = Join-Path $OutDir 'AdapterIntegrationTests.exe'
if (-not (Test-Path -LiteralPath $AdapterTestExePath -PathType Leaf)) {
    Fail "expected adapter integration test executable not produced: $AdapterTestExePath"
}

$StageDir = [System.IO.Path]::GetFullPath((Join-Path $IntDir 'kiero_stage'))
$StagedHeader = Join-Path $StageDir 'kiero.h'
if (-not (Test-Path -LiteralPath $StagedHeader -PathType Leaf)) {
    Fail "staged kiero header missing after build: $StagedHeader"
}
$HeaderLines = Get-Content -LiteralPath $StagedHeader
foreach ($name in @('KIERO_INCLUDE_D3D11', 'KIERO_USE_MINHOOK')) {
    $defs = @($HeaderLines | Select-String -Pattern ("^\s*#define\s+" + [regex]::Escape($name) + "\s+(\S+)"))
    if ($defs.Count -ne 1 -or $defs[0].Matches[0].Groups[1].Value -ne '1') {
        Fail "effective staged header $StagedHeader does not define $name as 1"
    }
}

$IncludeTrace = @()
if (Test-Path -LiteralPath $LogPath) {
    $IncludeTrace = @(Get-Content -LiteralPath $LogPath | Where-Object { $_ -match 'Note: including file:\s*(.+)$' } | ForEach-Object {
        [regex]::Match($_, 'Note: including file:\s*(.+)$').Groups[1].Value.Trim()
    })
}
$KieroIncludes = @($IncludeTrace | Where-Object { [System.IO.Path]::GetFileName($_) -ieq 'kiero.h' } | ForEach-Object { [System.IO.Path]::GetFullPath($_) } | Sort-Object -Unique)
if ($KieroIncludes.Count -eq 0) {
    Fail "no kiero.h entry found in compiler include trace; log: $LogPath"
}
$StagePrefix = $StageDir.TrimEnd('\') + '\'
foreach ($include in $KieroIncludes) {
    if (-not $include.StartsWith($StagePrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
        Fail "compiler included kiero.h outside staged tree: $include (expected under $StageDir)"
    }
}
$MinHookIncludes = @($IncludeTrace | Where-Object { [System.IO.Path]::GetFileName($_) -ieq 'MinHook.h' } | ForEach-Object { [System.IO.Path]::GetFullPath($_) } | Sort-Object -Unique)
if ($MinHookIncludes.Count -eq 0) {
    Fail "no MinHook.h entry found in compiler include trace; log: $LogPath"
}
foreach ($include in $MinHookIncludes) {
    if (-not $include.StartsWith($StagePrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
        Fail "compiler included MinHook.h outside staged tree: $include (expected under $StageDir)"
    }
}

foreach ($absent in @($NoSteam, $NoRetail)) {
    if (Test-Path -LiteralPath $absent) {
        Fail "deployment path unexpectedly created: $absent"
    }
}
$KieroStatusAfter = (& git -C (Join-Path $RepoRoot 'kiero') status --porcelain 2>$null) -join "`n"
if ($KieroStatusAfter -ne $KieroStatusBefore) {
    Fail "kiero submodule working tree changed during build"
}

$ExportLogPath = Join-Path $ConfigDir ("exports-$Configuration.log")
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'check_exports.ps1') -DllPath $DllPath -OutputPath $ExportLogPath
if ($LASTEXITCODE -ne 0) {
    Fail "DLL export comparison failed; report: $ExportLogPath"
}

$KieroPinLine = (& git -C $RepoRoot ls-tree HEAD kiero 2>$null)
$KieroPin = if ($KieroPinLine -match 'commit ([0-9a-f]{40})') { $Matches[1] } else { 'unknown' }
$SummaryPath = Join-Path $ConfigDir ("build-summary-$Configuration.log")
$SummaryLines = @(
    "build: $Configuration|x64 OK",
    "build: DLL=$DllPath",
    "build: tests=$TestExePath",
    "build: adapter_tests=$AdapterTestExePath",
    "build: staged kiero=$StageDir",
    "build: staged kiero pinned=$KieroPin",
    "build: effective flags KIERO_INCLUDE_D3D11=1 KIERO_USE_MINHOOK=1",
    "build: include trace verified - kiero.h from $($KieroIncludes -join '; ') (plus MinHook.h from staged tree)",
    "build: exports verified - exactly scs_telemetry_init and scs_telemetry_shutdown",
    "build: export report=$ExportLogPath",
    "build: log=$LogPath",
    "build: concise log=$ConciseLogPath",
    "build: deployment disabled, no plugin install and no kiero submodule diff"
)
$FilteredBuildLines = @()
if (Test-Path -LiteralPath $LogPath) {
    $FilteredBuildLines = @(Get-Content -LiteralPath $LogPath | Where-Object { $_ -notmatch 'Note: including file:' })
}
Set-Content -LiteralPath $ConciseLogPath -Value (@($FilteredBuildLines) + @('') + $SummaryLines) -Encoding UTF8
Set-Content -LiteralPath $SummaryPath -Value $SummaryLines -Encoding UTF8
foreach ($line in $SummaryLines) { Write-Host $line }
Write-Host "build: summary=$SummaryPath"
exit 0
