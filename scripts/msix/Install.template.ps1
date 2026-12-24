[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2

$expectedThumbprint = '@@THUMBPRINT@@'
$msixName = '@@MSIX_NAME@@'
$cerName = '@@CER_NAME@@'
$expectedSha256 = '@@MSIX_SHA256@@'

$cerPath = Join-Path $PSScriptRoot $cerName
$msixPath = Join-Path $PSScriptRoot $msixName

if (-not (Test-Path -LiteralPath $cerPath)) { throw "Missing certificate file: $cerPath" }
if (-not (Test-Path -LiteralPath $msixPath)) { throw "Missing MSIX package: $msixPath" }

$actualSha256 = (Get-FileHash -LiteralPath $msixPath -Algorithm SHA256).Hash
if ($actualSha256 -ne $expectedSha256) {
    throw "MSIX SHA-256 mismatch. Expected $expectedSha256, got $actualSha256."
}

$sig = Get-AuthenticodeSignature -LiteralPath $msixPath
if (-not $sig.SignerCertificate -or $sig.SignerCertificate.Thumbprint -ne $expectedThumbprint) {
    throw "MSIX signer thumbprint mismatch."
}

$trusted = Get-ChildItem -Path Cert:\LocalMachine\TrustedPeople -ErrorAction SilentlyContinue |
    Where-Object { $_.Thumbprint -eq $expectedThumbprint }

if (-not $trusted) {
    Write-Host "Importing self-signed publisher certificate ($expectedThumbprint) into TrustedPeople (admin prompt required once)..."
    $cmd = "Import-Certificate -FilePath '$cerPath' -CertStoreLocation 'Cert:\LocalMachine\TrustedPeople' | Out-Null; Import-Certificate -FilePath '$cerPath' -CertStoreLocation 'Cert:\LocalMachine\Root' | Out-Null"
    $psExe = "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe"
    $proc = Start-Process -FilePath $psExe -ArgumentList @('-NoLogo', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-Command', $cmd) -Verb RunAs -Wait -PassThru
    if ($proc.ExitCode -ne 0) {
        throw "Certificate import failed with exit code $($proc.ExitCode)."
    }
}

Write-Host "Installing $msixName..."
Add-AppxPackage -Path $msixPath -ForceApplicationShutdown
Write-Host "Founder installed successfully! You can now launch Founder from the Start Menu."
