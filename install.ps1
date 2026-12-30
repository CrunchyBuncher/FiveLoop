# Copies the built plugin into the standard VST3 folder, where FL Studio and Ableton look.
# That folder is protected, so Windows will ask for permission.
# Close the plugin in your DAW first, otherwise Windows keeps the old file locked.
$ErrorActionPreference = 'Stop'
$src = Join-Path $PSScriptRoot 'build\FiveLoop_artefacts\Release\VST3\FiveLoop.vst3'
$dst = Join-Path $env:CommonProgramFiles 'VST3'
if (-not (Test-Path $src)) { throw "Build the plugin first: $src not found" }

$me = New-Object Security.Principal.WindowsPrincipal ([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $me.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    $p = Start-Process powershell -Verb RunAs -Wait -PassThru -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    if ($p.ExitCode -ne 0) { throw 'Install failed. Is the plugin still open in your DAW?' }
    Write-Host "Installed to $dst\FiveLoop.vst3"
    return
}
try { Copy-Item $src $dst -Recurse -Force } catch { exit 1 }
