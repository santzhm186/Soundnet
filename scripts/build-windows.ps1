[CmdletBinding()]
param(
    [string]$BuildDirectory = "build/windows",
    [ValidateSet("Debug", "Release", "RelWithDebInfo")]
    [string]$Configuration = "RelWithDebInfo",
    [ValidateSet("x64", "ARM64")]
    [string]$Architecture = "x64",
    [string]$Generator,
    [ValidateRange(1,256)]
    [int]$Jobs = [Math]::Min([Environment]::ProcessorCount, 6),
    [switch]$Test,
    [switch]$NodeTests,
    [switch]$Package,
    [switch]$Sanitize,
    [switch]$SkipWasapi,
    [switch]$SkipPortableTests,
    [switch]$SkipWindowsGui
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$Root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if ($SkipPortableTests -and ($NodeTests -or $Test)) {
    throw "Choose -SkipPortableTests or -Test/-NodeTests."
}
if ($Package -and ($Sanitize -or $Configuration -eq 'Debug')) {
    throw "Use a non-sanitized Release or RelWithDebInfo build for the Windows ZIP."
}
if ($Sanitize -and -not $PSBoundParameters.ContainsKey('BuildDirectory')) {
    $BuildDirectory = 'build/portable-sanitize'
}
$Build = if ([IO.Path]::IsPathRooted($BuildDirectory)) {
    [IO.Path]::GetFullPath($BuildDirectory)
} else {
    [IO.Path]::GetFullPath((Join-Path $Root $BuildDirectory))
}

# A standard VS installation includes CMake but does not put it on PATH.
$VsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$Installations = @()
if (Test-Path -LiteralPath $VsWhere) {
    $Installations = @(& $VsWhere -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath)
}
$CMake = (Get-Command cmake.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source)
if (-not $CMake) {
    foreach ($vs in $Installations) {
        $candidate = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
        if (Test-Path -LiteralPath $candidate) { $CMake = $candidate; break }
    }
}
if (-not $CMake) {
    throw "Install CMake 3.21+ or Visual Studio's C++ CMake tools for Windows."
}
$CTest = Join-Path (Split-Path -Parent $CMake) 'ctest.exe'
$Cache = Join-Path $Build 'CMakeCache.txt'
if (-not $Generator -and (Test-Path -LiteralPath $Cache)) {
    $Generator = (Get-Content -LiteralPath $Cache | Where-Object { $_ -match '^CMAKE_GENERATOR:INTERNAL=' }) -replace '^CMAKE_GENERATOR:INTERNAL=', ''
}
if (-not $Generator) {
    # Prefer the same toolset as the presets. Ninja requires a configured developer shell.
    if ($Installations.Count -and (& $VsWhere -products '*' -version '[18,19)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath) -and
        -not (& $VsWhere -products '*' -version '[17,18)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath)) {
        $Generator = 'Visual Studio 18 2026'
    } else {
        $Generator = 'Visual Studio 17 2022'
    }
}

$configure = @(
    "-S", $Root,
    "-B", $Build,
    "-G", $Generator,
    "-DSOUNDNET_BUILD_PORTABLE_CLI=ON",
    "-DSOUNDNET_BUILD_PORTABLE_TESTS=$(-not $SkipPortableTests)",
    "-DSOUNDNET_BUILD_PORTABLE_NODE_TESTS=$([bool]$NodeTests)",
    "-DSOUNDNET_BUILD_WASAPI=$(-not $SkipWasapi)",
    "-DSOUNDNET_ENABLE_SANITIZERS=$([bool]$Sanitize)",
    "-DSOUNDNET_BUILD_WINDOWS_GUI=$(-not $SkipWindowsGui)"
)
if ($Generator -match '^Visual Studio') {
    $configure += @("-A", $Architecture)
} else {
    $configure += "-DCMAKE_BUILD_TYPE=$Configuration"
}

Write-Host "== configure portable Soundnet: $Build"
& $CMake @configure
if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed ($LASTEXITCODE)." }

Write-Host "== build portable Soundnet"
& $CMake --build $Build --config $Configuration --parallel $Jobs
if ($LASTEXITCODE -ne 0) { throw "Portable build failed ($LASTEXITCODE)." }

$bin = Join-Path $Build 'bin'
if (Select-String -LiteralPath $Cache -Pattern '^CMAKE_CONFIGURATION_TYPES:' -Quiet) {
    $bin = Join-Path $bin $Configuration
}
$cli = Join-Path $bin 'soundnet-portable.exe'
if (-not (Test-Path -LiteralPath $cli)) {
    throw "Build completed but soundnet-portable.exe was not found under $Build."
}

Write-Host "== portable health check"
& $cli --self-test
if ($LASTEXITCODE -ne 0) { throw "Portable health check failed ($LASTEXITCODE)." }

if ($Test -or $NodeTests) {
    Write-Host "== portable C++ tests"
    & $CTest --test-dir $Build --build-config $Configuration --output-on-failure --no-tests=error
    if ($LASTEXITCODE -ne 0) { throw "Portable tests failed ($LASTEXITCODE)." }
}

if ($Package) {
    $CPack = Join-Path (Split-Path -Parent $CMake) 'cpack.exe'
    & $CPack --config (Join-Path $Build 'CPackConfig.cmake') -C $Configuration -B $Build
    if ($LASTEXITCODE -ne 0) { throw "Windows ZIP packaging failed ($LASTEXITCODE)." }
}

Write-Host "PASS: Windows portable Soundnet build"
Write-Host "CLI: $cli"
if (-not $SkipWindowsGui) { Write-Host "Studio: $(Join-Path $bin 'soundnet-studio.exe')" }
