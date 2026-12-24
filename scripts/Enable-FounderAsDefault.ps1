<#
.SYNOPSIS
    Safely registers Founder as the default folder handler for the current user (HKCU only).
    Backs up existing HKCU Directory/Drive shell handlers before making any change.
#>
param(
    [string]$FounderExe = (Join-Path $PSScriptRoot "..\build\bin\x64\Release\Founder.exe")
)

$ErrorActionPreference = "Stop"
$FounderExe = (Resolve-Path $FounderExe).Path
if (-not (Test-Path $FounderExe)) { throw "Founder.exe not found at: $FounderExe" }

$backupDir = Join-Path $env:LOCALAPPDATA "Founder\registry-backup"
New-Item -ItemType Directory -Force -Path $backupDir | Out-Null
$backupFile = Join-Path $backupDir "explorer_handlers_backup.json"

$keysToBackup = @(
    "HKCU:\Software\Classes\Directory\shell",
    "HKCU:\Software\Classes\Directory\shell\open\command",
    "HKCU:\Software\Classes\Drive\shell",
    "HKCU:\Software\Classes\Drive\shell\open\command",
    "HKCU:\Software\Microsoft\Windows\CurrentVersion\App Paths\founder.exe"
)

if (-not (Test-Path $backupFile)) {
    $backup = @{}
    foreach ($k in $keysToBackup) {
        if (Test-Path $k) {
            $props = Get-ItemProperty -Path $k
            $backup[$k] = @{ Exists = $true; Default = $props.'(default)' }
        } else {
            $backup[$k] = @{ Exists = $false }
        }
    }
    $backup | ConvertTo-Json -Depth 4 | Set-Content -Path $backupFile -Encoding UTF8
    Write-Host "Backed up existing HKCU handlers to $backupFile"
}

$appPathKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\App Paths\founder.exe"
New-Item -Path $appPathKey -Force | Out-Null
Set-ItemProperty -Path $appPathKey -Name "(default)" -Value $FounderExe
Set-ItemProperty -Path $appPathKey -Name "Path" -Value (Split-Path $FounderExe -Parent)

foreach ($cls in @("Directory", "Drive")) {
    $shellKey = "HKCU:\Software\Classes\$cls\shell"
    $cmdKey   = "$shellKey\open\command"
    New-Item -Path $cmdKey -Force | Out-Null
    Set-ItemProperty -Path $shellKey -Name "(default)" -Value "open"
    Set-ItemProperty -Path $cmdKey -Name "(default)" -Value "`"$FounderExe`" `"%1`""
    Remove-ItemProperty -Path $cmdKey -Name "DelegateExecute" -ErrorAction SilentlyContinue

    $ctxKey = "$shellKey\OpenInFounder"
    $ctxCmd = "$ctxKey\command"
    New-Item -Path $ctxCmd -Force | Out-Null
    Set-ItemProperty -Path $ctxKey -Name "(default)" -Value "在 Founder 中打开"
    Set-ItemProperty -Path $ctxKey -Name "Icon" -Value $FounderExe
    Set-ItemProperty -Path $ctxCmd -Name "(default)" -Value "`"$FounderExe`" `"%1`""
}

Write-Host "Founder has been registered as the default folder handler for the current user."
Write-Host "Run scripts\Restore-WindowsExplorer.ps1 at any time to restore Windows File Explorer."