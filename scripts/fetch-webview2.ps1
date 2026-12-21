# Downloads the Microsoft WebView2 SDK (NuGet package) into external/webview2.
# JUCE links WebView2 statically from this package, so the plugin needs no extra DLL.
# Run once after cloning. The folder is gitignored.

$ErrorActionPreference = 'Stop'

# Version JUCE 9 asks for (see external/JUCE/extras/Build/CMake/FindWebView2.cmake)
$version = '1.0.3485.44'

$root    = Split-Path -Parent $PSScriptRoot
$destDir = Join-Path $root "external\webview2\Microsoft.Web.WebView2.$version"

if (Test-Path (Join-Path $destDir 'build\native\include\WebView2.h')) {
    Write-Host "WebView2 SDK $version already present."
    exit 0
}

New-Item -ItemType Directory -Force $destDir | Out-Null
$zip = Join-Path $env:TEMP "Microsoft.Web.WebView2.$version.zip"

Write-Host "Downloading WebView2 SDK $version from nuget.org..."
Invoke-WebRequest "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/$version" -OutFile $zip
Expand-Archive $zip -DestinationPath $destDir -Force
Remove-Item $zip

Write-Host "WebView2 SDK extracted to $destDir"
