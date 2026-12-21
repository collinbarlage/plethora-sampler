# One-step build: WebView2 SDK -> React UI -> plugin.
# Usually run through ..\build.cmd, which passes -ExecutionPolicy Bypass
# (Windows blocks .ps1 files by default).
#
#   .\scripts\build.ps1                 # Debug build
#   .\scripts\build.ps1 -Preset release
#   .\scripts\build.ps1 -SkipUI         # C++ only, reuse ui/dist
#
# Works from a normal PowerShell: it loads the Visual Studio build tools itself.

param(
    [ValidateSet('debug', 'release', 'ui-dev')]
    [string]$Preset = 'debug',
    [switch]$SkipUI
)

# Not 'Stop': Windows PowerShell 5.1 turns any stderr output from npm/cmake
# (even warnings) into a fatal error. Failures are caught via $LASTEXITCODE instead.
$ErrorActionPreference = 'Continue'
$root = Split-Path -Parent $PSScriptRoot

# 1. WebView2 SDK
& (Join-Path $PSScriptRoot 'fetch-webview2.ps1')

# 2. UI
if (-not $SkipUI) {
    Push-Location (Join-Path $root 'ui')
    try {
        if (-not (Test-Path 'node_modules')) { npm install; if ($LASTEXITCODE) { throw 'npm install failed' } }
        npm run build; if ($LASTEXITCODE) { throw 'UI build failed' }
    } finally { Pop-Location }
}

# 3. Visual Studio developer environment (cl, cmake, ninja)
if (-not (Get-Command cl -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) { throw 'Visual Studio with the C++ workload was not found.' }
    $env:PATH += ";" + (Split-Path $vswhere)   # VsDevCmd calls vswhere internally
    Import-Module (Join-Path $vsPath 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
    Enter-VsDevShell -VsInstallPath $vsPath -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
}

# 4. Plugin
Push-Location $root
try {
    cmake --preset $Preset;        if ($LASTEXITCODE) { throw 'CMake configure failed' }
    cmake --build --preset $Preset; if ($LASTEXITCODE) { throw 'Build failed' }
} finally { Pop-Location }

$vst3 = Join-Path $root "build\$Preset\plugin\PlethoraSampler_artefacts"
Write-Host "`nBuilt. Plugin files are under $vst3"
