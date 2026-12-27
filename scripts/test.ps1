param(
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Debug',
    [string]$WorkDir = '',
    [string]$Session12Dir = '',
    [string]$LogPath = '',
    [string]$MSBuildPath = ''
)

$ErrorActionPreference = 'Stop'
$RepoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))

function Fail([string]$Message) {
    Write-Error "test: $Message"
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
    $WorkDir = Join-Path ([System.IO.Path]::GetTempPath()) 'ets2dc-m0-tests'
}
$WorkDir = [System.IO.Path]::GetFullPath($WorkDir)
$ConfigDir = Join-Path $WorkDir $Configuration
$OutDir = Join-Path $ConfigDir 'bin\'
$IntDir = Join-Path $ConfigDir 'obj\'
if (-not $LogPath) {
    $LogPath = Join-Path $ConfigDir ("tests-build-$Configuration.log")
}
$LogPath = [System.IO.Path]::GetFullPath($LogPath)
New-Item -ItemType Directory -Path $ConfigDir -Force | Out-Null

$argsList = @(
    (Join-Path $RepoRoot 'tests\CaptureWriterTests.vcxproj'),
    "/p:Configuration=$Configuration",
    '/p:Platform=x64',
    "/p:OutDir=$OutDir",
    "/p:IntDir=$IntDir",
    '/m:1',
    '/v:minimal',
    '/nologo'
)
& $MSBuildPath @argsList *> $LogPath
$BuildExit = $LASTEXITCODE
Get-Content -LiteralPath $LogPath | ForEach-Object { Write-Host $_ }
if ($BuildExit -ne 0) {
    Fail "test project build failed with exit code $BuildExit; log: $LogPath"
}

$ExePath = Join-Path $OutDir 'CaptureWriterTests.exe'
if (-not (Test-Path -LiteralPath $ExePath -PathType Leaf)) {
    Fail "test executable missing: $ExePath"
}

$testArgs = @('--golden-dir', (Join-Path $RepoRoot 'tests\fixtures\legacy'))
if ($Session12Dir) {
    $testArgs += @('--session12-dir', $Session12Dir)
}

$TestLogPath = Join-Path $ConfigDir ("tests-$Configuration.log")
$TestOutput = @(& $ExePath @testArgs 2>&1 | ForEach-Object { $_.ToString() })
$TestExit = $LASTEXITCODE
foreach ($line in $TestOutput) { Write-Host $line }
Set-Content -LiteralPath $TestLogPath -Value $TestOutput -Encoding UTF8
if ($TestExit -ne 0) {
    Fail "CaptureWriterTests failed with exit code $TestExit; log: $TestLogPath"
}
Write-Host "test: log=$TestLogPath"
exit 0
