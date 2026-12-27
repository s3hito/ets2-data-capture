param(
    [Parameter(Mandatory = $true)][string]$DllPath,
    [Parameter(Mandatory = $true)][string]$OutputPath
)

$ErrorActionPreference = 'Stop'

function Fail([string]$Message) {
    Write-Error "check_exports: $Message"
    exit 1
}

$DllPath = [System.IO.Path]::GetFullPath($DllPath)
$OutputPath = [System.IO.Path]::GetFullPath($OutputPath)
if (-not (Test-Path -LiteralPath $DllPath -PathType Leaf)) {
    Fail "DLL not found: $DllPath"
}
New-Item -ItemType Directory -Path (Split-Path -Parent $OutputPath) -Force | Out-Null

$Dumpbin = ''
$cmd = Get-Command dumpbin.exe -ErrorAction SilentlyContinue
if ($cmd) {
    $Dumpbin = $cmd.Source
}
else {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $installation = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
        if ($installation) {
            $msvcRoot = Join-Path @($installation)[0] 'VC\Tools\MSVC'
            if (Test-Path -LiteralPath $msvcRoot) {
                $candidate = Get-ChildItem -LiteralPath $msvcRoot -Directory |
                    Sort-Object Name -Descending |
                    ForEach-Object { Join-Path $_.FullName 'bin\Hostx64\x64\dumpbin.exe' } |
                    Where-Object { Test-Path -LiteralPath $_ } |
                    Select-Object -First 1
                if ($candidate) { $Dumpbin = $candidate }
            }
        }
    }
}
if (-not $Dumpbin -or -not (Test-Path -LiteralPath $Dumpbin)) {
    Fail 'dumpbin.exe not found; run from a Visual Studio Developer prompt or install VC tools'
}

$Raw = @(& $Dumpbin /nologo /EXPORTS $DllPath 2>&1 | ForEach-Object { $_.ToString() })
$DumpExit = $LASTEXITCODE
$Expected = @('scs_telemetry_init', 'scs_telemetry_shutdown')
$Observed = @($Raw |
    ForEach-Object {
        $match = [regex]::Match($_, '^\s*\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+(scs_telemetry_[A-Za-z0-9_]+)\s*=')
        if ($match.Success) { $match.Groups[1].Value }
    } |
    Sort-Object -Unique)
$CompareOk = ($DumpExit -eq 0 -and $Observed.Count -eq $Expected.Count -and
    (@($Observed | Where-Object { $Expected -notcontains $_ }).Count -eq 0) -and
    (@($Expected | Where-Object { $Observed -notcontains $_ }).Count -eq 0))
$Hash = (Get-FileHash -LiteralPath $DllPath -Algorithm SHA256).Hash

$Report = @()
$Report += 'DLL export comparison'
$Report += "DLL: $DllPath"
$Report += "SHA256: $Hash"
$Report += "dumpbin exit: $DumpExit"
$Report += "Expected exports: $($Expected -join ', ')"
$Report += "Observed exports: $($Observed -join ', ')"
$Report += "Result: $(if ($CompareOk) { 'PASS' } else { 'FAIL' })"
$Report += ''
$Report += '--- dumpbin /EXPORTS output ---'
$Report += $Raw
Set-Content -LiteralPath $OutputPath -Value $Report -Encoding UTF8

if (-not $CompareOk) {
    Fail "export table mismatch (expected $($Expected -join ', '); observed $($Observed -join ', ')); report: $OutputPath"
}
Write-Host "check_exports: exactly $($Expected -join ' and ') verified; report=$OutputPath"
exit 0
