<#
.SYNOPSIS
    Restores Windows File Explorer as the default folder handler by removing Founder's HKCU overrides.
#>
$ErrorActionPreference = "SilentlyContinue"

foreach ($cls in @("Directory", "Drive")) {
    Remove-Item -Path "HKCU:\Software\Classes\$cls\shell\open" -Recurse -Force
    Remove-Item -Path "HKCU:\Software\Classes\$cls\shell\OpenInFounder" -Recurse -Force
    $shellKey = "HKCU:\Software\Classes\$cls\shell"
    if (Test-Path $shellKey) {
        Remove-ItemProperty -Path $shellKey -Name "(default)" -ErrorAction SilentlyContinue
    }
}

Remove-Item -Path "HKCU:\Software\Microsoft\Windows\CurrentVersion\App Paths\founder.exe" -Recurse -Force
Write-Host "Windows File Explorer has been restored as the default folder handler."