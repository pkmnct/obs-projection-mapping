<#
.SYNOPSIS
Builds the OBS plugin SDK (libobs and obs-frontend-api) into .deps.

.DESCRIPTION
Downloads the OBS Studio source pinned in buildspec.json and the prebuilt
obs-deps and Qt6 packages that release uses, builds only libobs and
obs-frontend-api, and installs them to .deps/obs-sdk. It records the CMake
prefix paths in .deps/prefix-path.txt, which CMakeLists.txt picks up, so
`cmake --preset windows-x64` works without a full OBS build.

Rerunning it is a no-op once the SDK matches buildspec.json.

-Buildspec names another spec file, such as ci/buildspec-obs33.json, to build
the SDK of a different OBS release (CI checks the plugin against the newest
OBS with it).
#>
[CmdletBinding()]
param(
    [string]$DepsDir,
    [string]$Configuration = 'RelWithDebInfo',
    [string]$Buildspec
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

function Get-VerifiedFile([string]$Url, [string]$Path, [string]$Hash) {
    if (-not (Test-Path $Path)) {
        Write-Host "Downloading $Url"
        curl.exe -fsSL --retry 3 -o "$Path.tmp" $Url
        if ($LASTEXITCODE) { throw "Download failed: $Url" }
        Move-Item "$Path.tmp" $Path
    }
    $actual = (Get-FileHash $Path -Algorithm SHA256).Hash.ToLower()
    if ($actual -ne $Hash) {
        Remove-Item $Path
        throw "Hash mismatch for ${Path}: expected $Hash, got $actual"
    }
}

# Extracts into a staging directory and moves it into place, so an interrupted
# run never leaves a partial tree that a rerun would mistake for complete.
function Expand-Tar([string]$Archive, [string]$Destination) {
    $staging = "$Destination.partial"
    if (Test-Path $staging) { Remove-Item -Recurse -Force $staging }
    New-Item -ItemType Directory -Force $staging | Out-Null
    # -m skips restoring timestamps; CMake 4.x's own extractor fails on the
    # obs-deps zips with "Can't restore time".
    # Windows' bsdtar by full path: Git's GNU tar may come first on PATH, and
    # it reads drive letters as remote hosts.
    & "$env:SystemRoot/System32/tar.exe" -xmf $Archive -C $staging
    if ($LASTEXITCODE) { throw "Extract failed: $Archive" }
    Move-Item $staging $Destination
}

function Invoke-Native([string]$Exe, [string[]]$Arguments) {
    & $Exe @Arguments
    if ($LASTEXITCODE) { throw "$Exe failed with exit code $LASTEXITCODE" }
}

# Windows PowerShell leaves $PSScriptRoot empty in parameter defaults under
# -File, so the default directory is resolved here.
$root = Split-Path $PSScriptRoot -Parent
if (-not $DepsDir) { $DepsDir = Join-Path $root '.deps' }
if (-not $Buildspec) { $Buildspec = Join-Path $root 'buildspec.json' }
$spec = (Get-Content $Buildspec -Raw | ConvertFrom-Json).'obs-studio'
$DepsDir = (New-Item -ItemType Directory -Force $DepsDir).FullName
$sdkDir = Join-Path $DepsDir 'obs-sdk'
$stampFile = Join-Path $sdkDir 'buildspec.stamp'
$prefixFile = Join-Path $DepsDir 'prefix-path.txt'
$stamp = "$($spec.version) $($spec.commit) $Configuration"

if ((Test-Path $stampFile) -and (Test-Path $prefixFile) -and
    ((Get-Content $stampFile -Raw).Trim() -eq $stamp)) {
    Write-Host "OBS SDK $($spec.version) is up to date in $sdkDir"
    return
}

# OBS source, a shallow clone of the release tag checked against the pinned
# commit. Configuring an x64 OBS always configures its 32-bit capture helpers
# too, and those need the libdshowcapture submodule, which GitHub's source
# archives leave out.
$srcDir = Join-Path $DepsDir "obs-studio-$($spec.version)"
$staging = "$srcDir.partial"

# Trust the clone for every git call this script and OBS's configure make.
# Drives that don't record ownership (exFAT, some network shares) otherwise
# make git refuse to work in it. Environment config only reaches child
# processes of this script.
$env:GIT_CONFIG_COUNT = '2'
$env:GIT_CONFIG_KEY_0 = 'safe.directory'
$env:GIT_CONFIG_VALUE_0 = $srcDir -replace '\\', '/'
$env:GIT_CONFIG_KEY_1 = 'safe.directory'
$env:GIT_CONFIG_VALUE_1 = $staging -replace '\\', '/'

if (-not (Test-Path $srcDir)) {
    if (Test-Path $staging) { Remove-Item -Recurse -Force $staging }
    Invoke-Native git @('-c', 'advice.detachedHead=false', 'clone', '--depth', '1', '--branch', $spec.version, $spec.repository, $staging)
    Invoke-Native git @('-C', $staging, 'submodule', 'update', '--init', '--recursive', '--depth', '1', 'deps/libdshowcapture/src')
    Move-Item $staging $srcDir
}
$commit = (git -C $srcDir rev-parse HEAD).Trim()
if ($commit -ne $spec.commit) {
    throw "OBS $($spec.version) in $srcDir is at commit $commit, expected $($spec.commit)"
}

# Prebuilt dependencies, at the versions and hashes this OBS release pins.
# They go where OBS's configure step looks for them, with the hash markers it
# checks, so it skips downloading them itself.
$obsPresets = Get-Content (Join-Path $srcDir 'CMakePresets.json') -Raw | ConvertFrom-Json
$depSpecs = ($obsPresets.configurePresets | Where-Object name -eq 'dependencies').vendor.'obsproject.com/obs-studio'.dependencies
$obsDepsDir = Join-Path $srcDir '.deps'
New-Item -ItemType Directory -Force $obsDepsDir | Out-Null
$prefixPaths = @($sdkDir)
foreach ($dep in @(
        @{ Name = 'prebuilt'; File = 'windows-deps'; Dest = 'obs-deps' },
        @{ Name = 'qt6'; File = 'windows-deps-qt6'; Dest = 'obs-deps-qt6' })) {
    $d = $depSpecs.($dep.Name)
    $revision = if ($d.revision -and $d.revision.'windows-x64') { "-v$($d.revision.'windows-x64')" } else { '' }
    $file = "$($dep.File)-$($d.version)-x64$revision.zip"
    $dest = Join-Path $obsDepsDir "$($dep.Dest)-$($d.version)-x64"
    $hash = $d.hashes.'windows-x64'
    Get-VerifiedFile "$($d.baseUrl)/$($d.version)/$file" (Join-Path $obsDepsDir $file) $hash
    if (-not (Test-Path $dest)) { Expand-Tar (Join-Path $obsDepsDir $file) $dest }
    Set-Content -NoNewline -Path (Join-Path $obsDepsDir ".dependency_$($dep.Name)_x64.sha256") -Value $hash
    $prefixPaths += $dest
}

# Build and install just the SDK.
Push-Location $srcDir
try {
    Invoke-Native cmake @('--preset', 'windows-x64',
        '-DENABLE_PLUGINS=OFF', '-DENABLE_FRONTEND=OFF', '-DENABLE_BROWSER=OFF', '-DENABLE_SCRIPTING=OFF',
        "-DOBS_VERSION_OVERRIDE=$($spec.version)",
        # OBS builds with warnings as errors; a newer compiler than OBS was
        # tested with (MSVC 19.52) warns in libobs and stops the build. This
        # only builds the SDK we link against, so its warnings don't matter.
        '-DCMAKE_COMPILE_WARNING_AS_ERROR=OFF')
    Invoke-Native cmake @('--build', 'build_x64', '--config', $Configuration, '--target', 'obs-frontend-api', '--parallel')
    if (Test-Path $sdkDir) { Remove-Item -Recurse -Force $sdkDir }
    Invoke-Native cmake @('--install', 'build_x64', '--config', $Configuration, '--component', 'Development', '--prefix', $sdkDir)
} finally {
    Pop-Location
}

Set-Content -Path $prefixFile -Value (($prefixPaths | ForEach-Object { $_ -replace '\\', '/' }) -join "`n")
Set-Content -Path $stampFile -Value $stamp
Write-Host "OBS SDK $($spec.version) installed to $sdkDir"
