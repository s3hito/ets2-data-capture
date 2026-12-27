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
New-Item -ItemType Directory -Path $ConfigDir -Force | Out-Null

$cpuArgs = @('--golden-dir', (Join-Path $RepoRoot 'tests\fixtures\legacy'))
if ($Session12Dir) {
    $cpuArgs += @('--session12-dir', $Session12Dir)
}

$Suites = @(
    @{
        Name = 'CaptureWriterTests'
        Project = (Join-Path $RepoRoot 'tests\CaptureWriterTests.vcxproj')
        Exe = 'CaptureWriterTests.exe'
        BuildLog = if ($LogPath) { $LogPath } else { Join-Path $ConfigDir ("tests-build-$Configuration.log") }
        RunLog = Join-Path $ConfigDir ("tests-$Configuration.log")
        Args = $cpuArgs
    },
    @{
        Name = 'AdapterIntegrationTests'
        Project = (Join-Path $RepoRoot 'tests\AdapterIntegrationTests.vcxproj')
        Exe = 'AdapterIntegrationTests.exe'
        BuildLog = Join-Path $ConfigDir ("adapter-tests-build-$Configuration.log")
        RunLog = Join-Path $ConfigDir ("adapter-tests-$Configuration.log")
        Args = @()
    }
)

foreach ($suite in $Suites) {
    $buildLog = [System.IO.Path]::GetFullPath($suite.BuildLog)
    $runLog = [System.IO.Path]::GetFullPath($suite.RunLog)
    $msbuildArgs = @(
        $suite.Project,
        "/p:Configuration=$Configuration",
        '/p:Platform=x64',
        "/p:OutDir=$OutDir",
        "/p:IntDir=$IntDir",
        '/m:1',
        '/v:minimal',
        '/nologo'
    )
    & $MSBuildPath @msbuildArgs *> $buildLog
    $buildExit = $LASTEXITCODE
    Get-Content -LiteralPath $buildLog | ForEach-Object { Write-Host $_ }
    if ($buildExit -ne 0) {
        Fail "$($suite.Name) build failed with exit code $buildExit; log: $buildLog"
    }

    $exePath = Join-Path $OutDir $suite.Exe
    if (-not (Test-Path -LiteralPath $exePath -PathType Leaf)) {
        Fail "$($suite.Name) executable missing: $exePath"
    }

    $output = @(& $exePath @($suite.Args) 2>&1 | ForEach-Object { $_.ToString() })
    $exitCode = $LASTEXITCODE
    foreach ($line in $output) { Write-Host $line }
    Set-Content -LiteralPath $runLog -Value $output -Encoding UTF8
    if ($exitCode -ne 0) {
        Fail "$($suite.Name) failed with exit code $exitCode; log: $runLog"
    }
    Write-Host "test: $($suite.Name) log=$runLog"
}
exit 0
