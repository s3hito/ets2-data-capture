param(
    [Parameter(Mandatory = $true)][string]$RepoRoot,
    [Parameter(Mandatory = $true)][string]$StageDir,
    [Parameter(Mandatory = $true)][string]$PatchFile
)

$ErrorActionPreference = 'Stop'

function Fail([string]$Message) {
    Write-Error "stage_kiero: $Message"
    exit 1
}

$RepoRoot = [System.IO.Path]::GetFullPath($RepoRoot)
$StageDir = [System.IO.Path]::GetFullPath($StageDir)
$PatchFile = [System.IO.Path]::GetFullPath($PatchFile)

if (-not (Test-Path -LiteralPath $PatchFile -PathType Leaf)) {
    Fail "patch file not found: $PatchFile"
}

# The pinned revisions come from the superproject/submodule gitlinks, never
# from dirty working submodule files. Submodules are only read via git archive.
function Get-PinnedGitlink([string]$GitDir, [string]$Treeish, [string]$Path, [string]$Label) {
    $line = (& git -C $GitDir ls-tree $Treeish $Path 2>$null)
    if ($LASTEXITCODE -ne 0 -or $null -eq $line) {
        Fail "could not read pinned $Label gitlink from $GitDir"
    }
    $match = [regex]::Match($line.Trim(), '^160000 commit ([0-9a-f]{40})\s+' + [regex]::Escape($Path) + '$')
    if (-not $match.Success) {
        Fail "unexpected gitlink entry for ${Label}: $line"
    }
    return $match.Groups[1].Value
}

function Assert-SubmoduleAtPin([string]$SubmoduleDir, [string]$PinnedRevision, [string]$Label) {
    if (-not (Test-Path -LiteralPath (Join-Path $SubmoduleDir '.git'))) {
        Fail "$Label submodule is not initialized; run 'git submodule update --init --recursive'"
    }
    $head = (& git -C $SubmoduleDir rev-parse HEAD 2>$null)
    if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace($head)) {
        Fail "could not read $Label submodule HEAD"
    }
    $head = $head.Trim()
    if ($head -ne $PinnedRevision) {
        Fail "$Label submodule HEAD $head does not match pinned gitlink $PinnedRevision; run 'git submodule update --init --recursive'"
    }
}

function Expand-GitArchive([string]$GitDir, [string]$Revision, [string[]]$Paths, [string]$Destination) {
    $archive = Join-Path ([System.IO.Path]::GetTempPath()) ("kiero-stage-" + [guid]::NewGuid().ToString('N') + ".zip")
    try {
        & git -C $GitDir archive --format=zip --output=$archive $Revision @Paths
        if ($LASTEXITCODE -ne 0) {
            Fail "git archive failed in $GitDir for revision $Revision"
        }
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $zip = [System.IO.Compression.ZipFile]::OpenRead($archive)
        try {
            $destFull = [System.IO.Path]::GetFullPath($Destination).TrimEnd('\') + '\'
            foreach ($entry in $zip.Entries) {
                if ([string]::IsNullOrEmpty($entry.Name)) { continue }
                $relative = $entry.FullName -replace '/', '\'
                $target = [System.IO.Path]::GetFullPath((Join-Path $Destination $relative))
                if (-not $target.StartsWith($destFull, [System.StringComparison]::OrdinalIgnoreCase)) {
                    Fail "archive entry escapes staging directory: $($entry.FullName)"
                }
                $parent = Split-Path -Parent $target
                if ($parent -and -not (Test-Path -LiteralPath $parent)) {
                    New-Item -ItemType Directory -Path $parent -Force | Out-Null
                }
                [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $target, $true)
            }
        }
        finally {
            $zip.Dispose()
        }
    }
    finally {
        if (Test-Path -LiteralPath $archive) {
            Remove-Item -LiteralPath $archive -Force
        }
    }
}

$PinnedRevision = Get-PinnedGitlink $RepoRoot 'HEAD' 'kiero' 'kiero'
$SubmoduleDir = Join-Path $RepoRoot 'kiero'
Assert-SubmoduleAtPin $SubmoduleDir $PinnedRevision 'kiero'

$PinnedMinHookRevision = Get-PinnedGitlink $SubmoduleDir $PinnedRevision 'minhook' 'MinHook'
$MinHookDir = Join-Path $SubmoduleDir 'minhook'
Assert-SubmoduleAtPin $MinHookDir $PinnedMinHookRevision 'MinHook'

# Always rebuild the staging tree so stale staged headers cannot survive a
# repeated build. This only deletes the intermediate staging directory.
if (Test-Path -LiteralPath $StageDir) {
    Remove-Item -LiteralPath $StageDir -Recurse -Force
}
New-Item -ItemType Directory -Path $StageDir -Force | Out-Null
$StagedMinHookDir = Join-Path $StageDir 'minhook'
New-Item -ItemType Directory -Path $StagedMinHookDir -Force | Out-Null

Expand-GitArchive $SubmoduleDir $PinnedRevision @('kiero.h', 'kiero.cpp', 'LICENSE') $StageDir
Expand-GitArchive $MinHookDir $PinnedMinHookRevision @('include', 'src', 'LICENSE.txt') $StagedMinHookDir

# Apply the reviewed patch strictly: git apply --check rejects any unexpected
# input or context mismatch before changing the staged copy.
Push-Location -LiteralPath $StageDir
try {
    & git apply --check $PatchFile
    if ($LASTEXITCODE -ne 0) {
        Fail "kiero patch does not apply cleanly to pinned revision $PinnedRevision"
    }
    & git apply $PatchFile
    if ($LASTEXITCODE -ne 0) {
        Fail "kiero patch application failed"
    }
}
finally {
    Pop-Location
}

$HeaderPath = Join-Path $StageDir 'kiero.h'
if (-not (Test-Path -LiteralPath $HeaderPath -PathType Leaf)) {
    Fail "staged kiero header missing: $HeaderPath"
}
$HeaderLines = Get-Content -LiteralPath $HeaderPath

function Get-RequiredDefine([string]$Name) {
    $foundDefs = @($HeaderLines | Select-String -Pattern ("^\s*#define\s+" + [regex]::Escape($Name) + "\s+(\S+)"))
    if ($foundDefs.Count -ne 1) {
        Fail "expected exactly one #define $Name in $HeaderPath, found $($foundDefs.Count)"
    }
    return $foundDefs[0].Matches[0].Groups[1].Value
}

$IncludeD3D11 = Get-RequiredDefine 'KIERO_INCLUDE_D3D11'
$UseMinHook = Get-RequiredDefine 'KIERO_USE_MINHOOK'
if ($IncludeD3D11 -ne '1' -or $UseMinHook -ne '1') {
    Fail "invalid effective kiero flags: KIERO_INCLUDE_D3D11=$IncludeD3D11 KIERO_USE_MINHOOK=$UseMinHook (expected 1/1)"
}

Write-Host "stage_kiero: staged kiero $PinnedRevision and MinHook $PinnedMinHookRevision into $StageDir (KIERO_INCLUDE_D3D11=$IncludeD3D11, KIERO_USE_MINHOOK=$UseMinHook)"
