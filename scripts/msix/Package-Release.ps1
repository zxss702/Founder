[CmdletBinding()]
param(
    [Parameter(Position = 0)]
    [string]$Version = '1.0.0.0',
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2

$cleanVersion = $Version.Trim().TrimStart('v', 'V')
if ($cleanVersion -notmatch '^\d+\.\d+(\.\d+){0,2}$') {
    throw "Version must be 2 to 4 dot-separated numbers (e.g. 1.0.1 or 1.0.1.0). Got: $Version"
}
$verParts = @($cleanVersion.Split('.'))
while ($verParts.Count -lt 4) { $verParts += '0' }
$msixVersion = $verParts -join '.'
$Version = $cleanVersion

$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$releaseDir = $repoRoot
$workRoot = Join-Path $repoRoot '.build\msix'
$stateBase = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'Founder\MSIX'

$hasher = [Security.Cryptography.SHA256]::Create()
try {
    $stateKey = ([BitConverter]::ToString($hasher.ComputeHash([Text.Encoding]::UTF8.GetBytes($repoRoot.ToUpperInvariant())))).Replace('-', '').Substring(0, 16)
} finally {
    $hasher.Dispose()
}
$stateRoot = Join-Path $stateBase $stateKey
$statePath = Join-Path $stateRoot 'publisher.json'

function Invoke-CheckedTool {
    param(
        [Parameter(Mandatory)][string]$FilePath,
        [Parameter(Mandatory)][string[]]$Arguments
    )
    Write-Host "> $FilePath $($Arguments -join ' ')"
    & $FilePath @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Tool failed (exit $LASTEXITCODE): $FilePath"
    }
}

function New-ResizedPng {
    param(
        [Parameter(Mandatory)][string]$SourcePng,
        [Parameter(Mandatory)][string]$DestPng,
        [Parameter(Mandatory)][int]$Size
    )
    Add-Type -AssemblyName System.Drawing
    $src = [System.Drawing.Image]::FromFile($SourcePng)
    try {
        $bmp = New-Object System.Drawing.Bitmap($Size, $Size)
        try {
            $g = [System.Drawing.Graphics]::FromImage($bmp)
            try {
                $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
                $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
                $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
                $g.Clear([System.Drawing.Color]::Transparent)
                $g.DrawImage($src, 0, 0, $Size, $Size)
            } finally {
                $g.Dispose()
            }
            [void][IO.Directory]::CreateDirectory((Split-Path $DestPng -Parent))
            $bmp.Save($DestPng, [System.Drawing.Imaging.ImageFormat]::Png)
        } finally {
            $bmp.Dispose()
        }
    } finally {
        $src.Dispose()
    }
}

[void][IO.Directory]::CreateDirectory($workRoot)
[void][IO.Directory]::CreateDirectory($stateRoot)

# 1. Locate Windows SDK x64 tools (makeappx, makepri, signtool)
$sdkRoot = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
if (-not (Test-Path -LiteralPath $sdkRoot)) {
    throw 'Windows 10/11 SDK not found under Program Files (x86)\Windows Kits\10\bin.'
}
$sdk = Get-ChildItem -LiteralPath $sdkRoot -Directory |
    Where-Object { $_.Name -match '^10\.0\.\d+\.\d+$' } |
    Sort-Object { [version]$_.Name } -Descending |
    Where-Object {
        $x64 = Join-Path $_.FullName 'x64'
        (Test-Path -LiteralPath (Join-Path $x64 'makeappx.exe')) -and
        (Test-Path -LiteralPath (Join-Path $x64 'signtool.exe')) -and
        (Test-Path -LiteralPath (Join-Path $x64 'makepri.exe'))
    } | Select-Object -First 1

if (-not $sdk) {
    throw 'No Windows SDK x64 folder containing makeappx.exe, makepri.exe, and signtool.exe was found.'
}
$sdkBin = Join-Path $sdk.FullName 'x64'
Write-Host "Using Windows SDK: $($sdk.Name)"

# 2. Build Release|x64 unless -SkipBuild
if (-not $SkipBuild) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $vswhere)) {
        throw 'vswhere.exe not found. Install Visual Studio 2022 with Desktop development with C++.'
    }
    $msbuild = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
    if (-not $msbuild -or -not (Test-Path -LiteralPath $msbuild)) {
        throw 'MSBuild.exe not found via vswhere.'
    }
    Write-Host "Building Founder Release|x64 ($Version)..."
    Invoke-CheckedTool -FilePath $msbuild -Arguments @(
        (Join-Path $repoRoot 'Founder.sln'),
        '/p:Configuration=Release',
        '/p:Platform=x64',
        '/m',
        '/v:minimal'
    )
}

$binDir = Join-Path $repoRoot 'build\bin\x64\Release'
$exePath = Join-Path $binDir 'Founder.exe'
if (-not (Test-Path -LiteralPath $exePath)) {
    throw "Founder.exe not found at $exePath. Run without -SkipBuild first."
}

$stage = Join-Path $workRoot ([Guid]::NewGuid().ToString('N'))
$msixPayload = Join-Path $stage 'msix-payload'
[void][IO.Directory]::CreateDirectory($msixPayload)

try {
    # 3. Copy runtime payload (exclude debug symbols / build intermediates)
    $excludeExt = @('.pdb', '.lib', '.exp', '.ilk', '.iobj', '.ipdb', '.obj', '.log')
    foreach ($item in Get-ChildItem -LiteralPath $binDir -Force) {
        if (-not $item.PSIsContainer -and ($excludeExt -contains $item.Extension.ToLowerInvariant())) {
            continue
        }
        Copy-Item -LiteralPath $item.FullName -Destination $msixPayload -Recurse -Force
    }

    # 5. Prepare MSIX manifest & visual assets
    $iconPng = Join-Path $repoRoot 'src\Founder\Assets\Founder-512.png'
    if (-not (Test-Path -LiteralPath $iconPng)) {
        throw "App icon PNG not found: $iconPng"
    }
    # Generate shell icons into an isolated PRI root so makepri indexes ONLY the icons.
    # Windows 11 taskbar/Start use the unplated / light-unplated targetsize variants
    # (transparent background). Without resources.pri listing those qualifiers, the
    # shell falls back to the plated tile and paints an accent-colored square behind the icon.
    $priRoot = Join-Path $stage 'pri'
    $assetsDir = Join-Path $priRoot 'Assets'
    [void][IO.Directory]::CreateDirectory($assetsDir)
    New-ResizedPng -SourcePng $iconPng -DestPng (Join-Path $assetsDir 'StoreLogo.png') -Size 50
    New-ResizedPng -SourcePng $iconPng -DestPng (Join-Path $assetsDir 'Square44x44Logo.png') -Size 44
    New-ResizedPng -SourcePng $iconPng -DestPng (Join-Path $assetsDir 'Square150x150Logo.png') -Size 150
    foreach ($scale in @{ '100' = 44; '125' = 55; '150' = 66; '200' = 88; '400' = 176 }.GetEnumerator()) {
        New-ResizedPng -SourcePng $iconPng -DestPng (Join-Path $assetsDir ("Square44x44Logo.scale-" + $scale.Key + ".png")) -Size $scale.Value
    }
    foreach ($ts in @(16, 24, 32, 48, 256)) {
        New-ResizedPng -SourcePng $iconPng -DestPng (Join-Path $assetsDir ("Square44x44Logo.targetsize-" + $ts + "_altform-unplated.png")) -Size $ts
        New-ResizedPng -SourcePng $iconPng -DestPng (Join-Path $assetsDir ("Square44x44Logo.targetsize-" + $ts + "_altform-lightunplated.png")) -Size $ts
    }

    [xml]$manifest = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'AppxManifest.xml') -Raw -Encoding UTF8
    $manifest.Package.Identity.Version = $msixVersion
    $manifest.Save((Join-Path $msixPayload 'AppxManifest.xml'))

    # 6. Reuse or create persistent self-signed code-signing certificate (matching LogorythiaUI pattern)
    $state = if (Test-Path -LiteralPath $statePath) {
        Get-Content -LiteralPath $statePath -Raw -Encoding UTF8 | ConvertFrom-Json
    } else { $null }

    $certificate = $null
    $x509Store = New-Object System.Security.Cryptography.X509Certificates.X509Store('My', 'CurrentUser')
    try {
        $x509Store.Open([System.Security.Cryptography.X509Certificates.OpenFlags]::ReadOnly)
        if ($state -and $state.Thumbprint) {
            $byThumb = @($x509Store.Certificates | Where-Object {
                $_.Thumbprint -eq $state.Thumbprint -and $_.HasPrivateKey -and $_.NotAfter -gt (Get-Date)
            })
            if ($byThumb.Count -ge 1) { $certificate = $byThumb[0] }
        }
        if (-not $certificate) {
            $existing = @($x509Store.Certificates | Where-Object {
                $_.Subject -eq 'CN=Founder' -and $_.FriendlyName -eq 'Founder MSIX signing' -and $_.HasPrivateKey -and $_.NotAfter -gt (Get-Date)
            })
            if ($existing.Count -ge 1) { $certificate = $existing[0] }
        }
    } finally {
        $x509Store.Close()
    }

    if (-not $certificate) {
        Write-Host 'Creating new persistent self-signed MSIX code-signing certificate (CN=Founder)...'
        $certParams = @{
            Type = 'Custom'
            Subject = 'CN=Founder'
            FriendlyName = 'Founder MSIX signing'
            KeyUsage = 'DigitalSignature'
            KeyAlgorithm = 'RSA'
            KeyLength = 3072
            HashAlgorithm = 'SHA256'
            KeyExportPolicy = 'Exportable'
            CertStoreLocation = 'Cert:\CurrentUser\My'
            NotAfter = (Get-Date).AddYears(5)
            TextExtension = @('2.5.29.37={text}1.3.6.1.5.5.7.3.3', '2.5.29.19={text}')
        }
        $certificate = New-SelfSignedCertificate @certParams
    }

    if (-not $certificate.HasPrivateKey -or $certificate.NotAfter -le (Get-Date)) {
        throw 'Signing certificate is missing a private key or has expired.'
    }

    $newState = [pscustomobject]@{
        Thumbprint = $certificate.Thumbprint
        LastVersion = $Version
    }
    [IO.File]::WriteAllText($statePath, ($newState | ConvertTo-Json), [Text.UTF8Encoding]::new($false))

    # 7. Export .cer, pack .msix, and sign with signtool.exe
    $cerName = "Founder-$Version-win-x64.cer"
    $msixName = "Founder-$Version-win-x64.msix"
    $cerPath = Join-Path $releaseDir $cerName
    $msixPath = Join-Path $releaseDir $msixName

    [IO.File]::WriteAllBytes($cerPath, $certificate.Export([System.Security.Cryptography.X509Certificates.X509ContentType]::Cert))
    # Build resources.pri that maps the icon variants (scale + targetsize altform-unplated/lightunplated).
    $priConfig = Join-Path $stage 'priconfig.xml'
    $makePri = Join-Path $sdkBin 'makepri.exe'
    Invoke-CheckedTool -FilePath $makePri -Arguments @('createconfig', '/cf', $priConfig, '/dq', 'en-US', '/pv', '10.0.0', '/o')
    [xml]$priCfg = [IO.File]::ReadAllText($priConfig)
    $packagingNode = $priCfg.SelectSingleNode('//packaging')
    if ($packagingNode) { [void]$packagingNode.ParentNode.RemoveChild($packagingNode) }
    $priCfg.Save($priConfig)
    # Merge the WinUI build's compiled PRI (XAML/XBF resources such as App.xbf and
    # Views\MainWindow.xbf) into the package resources.pri. An unpackaged WinUI build
    # (WindowsPackageType=None) names it Founder.pri; a packaged build names it
    # resources.pri. Without these resources the packaged app crashes at startup in
    # Microsoft.UI.Xaml.dll with 0xc000027b.
    $existingPri = Join-Path $msixPayload 'resources.pri'
    $appPri = Join-Path $msixPayload 'Founder.pri'
    if (Test-Path -LiteralPath $existingPri) {
        Move-Item -LiteralPath $existingPri -Destination (Join-Path $priRoot 'resources.pri') -Force
    } elseif (Test-Path -LiteralPath $appPri) {
        Copy-Item -LiteralPath $appPri -Destination (Join-Path $priRoot 'Founder.pri') -Force
    } else {
        throw 'Neither resources.pri nor Founder.pri was found in the build output; cannot package WinUI XAML resources.'
    }
    Invoke-CheckedTool -FilePath $makePri -Arguments @('new', '/pr', $priRoot, '/cf', $priConfig, '/in', 'Founder.FileManager', '/of', (Join-Path $msixPayload 'resources.pri'), '/o')
    if (Test-Path -LiteralPath (Join-Path $msixPayload 'Assets')) { Remove-Item -LiteralPath (Join-Path $msixPayload 'Assets') -Recurse -Force }
    Move-Item -LiteralPath $assetsDir -Destination $msixPayload
    if (-not (Test-Path -LiteralPath (Join-Path $msixPayload 'resources.pri'))) { throw 'resources.pri was not generated.' }
    $priDump = Join-Path $stage 'resources.pri.dump.xml'
    Invoke-CheckedTool -FilePath $makePri -Arguments @('dump', '/if', (Join-Path $msixPayload 'resources.pri'), '/of', $priDump, '/o')
    $priDumpText = [IO.File]::ReadAllText($priDump)
    if (-not $priDumpText.Contains('name="App.xbf"')) { throw 'Packaged resources.pri is missing the WinUI XAML resources (App.xbf).' }
    if (-not $priDumpText.Contains('altform-unplated') -or -not $priDumpText.Contains('altform-lightunplated')) { throw 'Packaged resources.pri is missing the unplated taskbar icon variants.' }

    Invoke-CheckedTool -FilePath (Join-Path $sdkBin 'makeappx.exe') -Arguments @('pack', '/d', $msixPayload, '/p', $msixPath, '/h', 'SHA256', '/o')
    Invoke-CheckedTool -FilePath (Join-Path $sdkBin 'signtool.exe') -Arguments @('sign', '/fd', 'SHA256', '/s', 'My', '/sha1', $certificate.Thumbprint, $msixPath)

    $sig = Get-AuthenticodeSignature -LiteralPath $msixPath
    if (-not $sig.SignerCertificate -or $sig.SignerCertificate.Thumbprint -ne $certificate.Thumbprint) {
        throw 'Signed MSIX verification failed.'
    }

    # 8. Generate self-signed MSIX installer helper (Install.bat + Install.ps1)
    $msixSha256 = (Get-FileHash -LiteralPath $msixPath -Algorithm SHA256).Hash
    $installPs1 = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'Install.template.ps1') -Raw -Encoding UTF8
    $installPs1 = $installPs1.Replace('@@THUMBPRINT@@', $certificate.Thumbprint)
    $installPs1 = $installPs1.Replace('@@MSIX_NAME@@', $msixName)
    $installPs1 = $installPs1.Replace('@@CER_NAME@@', $cerName)
    $installPs1 = $installPs1.Replace('@@MSIX_SHA256@@', $msixSha256)
    $releaseName = "Founder-$Version-win-x64"
    $distribution = Join-Path $stage $releaseName
    [void][IO.Directory]::CreateDirectory($distribution)
    Move-Item -LiteralPath $msixPath -Destination (Join-Path $distribution $msixName) -Force
    Move-Item -LiteralPath $cerPath -Destination (Join-Path $distribution $cerName) -Force
    [IO.File]::WriteAllText((Join-Path $distribution 'Install.ps1'), $installPs1, [Text.UTF8Encoding]::new($false))
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Install.bat') -Destination (Join-Path $distribution 'Install.bat') -Force

    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $finalZip = Join-Path $repoRoot "$releaseName.zip"
    $temporaryZip = Join-Path $stage "$releaseName.zip"
    [IO.Compression.ZipFile]::CreateFromDirectory($distribution, $temporaryZip, [IO.Compression.CompressionLevel]::Optimal, $true)
    $zipCheck = [IO.Compression.ZipFile]::OpenRead($temporaryZip)
    try {
        $entryNames = @($zipCheck.Entries | ForEach-Object { $_.FullName.Replace('\', '/') })
    } finally {
        $zipCheck.Dispose()
    }
    foreach ($required in @("$releaseName/Install.bat", "$releaseName/Install.ps1", "$releaseName/$msixName", "$releaseName/$cerName")) {
        if ($entryNames -notcontains $required) { throw "Release ZIP is missing $required" }
    }
    if (Test-Path -LiteralPath $finalZip) { Remove-Item -LiteralPath $finalZip -Force }
    [IO.File]::Move($temporaryZip, $finalZip)
    foreach ($oldZip in Get-ChildItem -LiteralPath $repoRoot -File -Filter 'Founder-*-win-x64.zip') {
        if ($oldZip.FullName -ne $finalZip -and $oldZip.Name -match '^Founder-[0-9]+([.][0-9]+){1,3}-win-x64[.]zip$') {
            Remove-Item -LiteralPath $oldZip.FullName -Force
        }
    }

    Write-Host ''
    Write-Host '=== Founder Release Packaging Complete ==='
    Write-Host "Release ZIP  : $finalZip"
    Write-Host "Signed MSIX  : $releaseName/$msixName (inside the ZIP)"
    Write-Host "Certificate  : $releaseName/$cerName (Thumbprint: $($certificate.Thumbprint))"
    Write-Host "Installer    : $releaseName/Install.bat (inside the ZIP)"
} finally {
    if (Test-Path -LiteralPath $stage) {
        Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue
    }
}
