# Building Founder from Source

## Prerequisites

- **OS**: Windows 11 (x64, build 22000 or later)
- **IDE**: Visual Studio 2022 (17.8+) with the following workloads/components:
  - **Desktop development with C++** (MSVC v143 x64 build tools)
  - **Windows 11 SDK** (10.0.22621.0 or newer)
  - **C++/WinRT** support
  - **Windows App SDK** NuGet packages (restored automatically by MSBuild/Visual Studio)

## Clone & Build

### Visual Studio 2022

1. Clone the repository:
   ```powershell
   git clone https://github.com/<your-org>/founder.git
   cd founder
   ```
2. Open `Founder.sln` in Visual Studio 2022.
3. Select **Release** and **x64**.
4. Build and run (`F5` or `Ctrl+F5`).

### Command Line (MSBuild)

```powershell
$vswhere = "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
$msbuild = & $vswhere -latest -requires Microsoft.Component.MSBuild -find "MSBuild\**\Bin\MSBuild.exe" | Select-Object -First 1

& $msbuild Founder.sln /p:Configuration=Release /p:Platform=x64 /m /v:minimal
```

The compiled binary is placed at:
```text
build\bin\x64\Release\Founder.exe
```

## Packaging a Release (Self-Signed MSIX)

Founder includes a one-step release script at the repository root:

```bat
:: Double-click or run with no arguments to enter a version interactively:
package-release.bat

:: Or pass a version directly (supports 1.0.1, v1.0.1, or 1.0.1.0):
package-release.bat 1.0.1
```

This script:
1. Builds `Founder.sln` in `Release | x64` (pass `-SkipBuild` to reuse an existing build).
2. Generates the Windows 11 unplated taskbar icon variants and `resources.pri`.
3. Generates or reuses a persistent RSA-3072 SHA-256 self-signed code-signing certificate.
4. Packages and signs `Founder-<version>-win-x64.msix`.
5. Writes a single release archive, `Founder-<version>-win-x64.zip`, directly next to `package-release.bat` in the repository root. The ZIP contains one top-level folder with the signed `.msix`, the `.cer` certificate, `Install.bat`, and `Install.ps1`. No `release\` folder is created.

Upload `Founder-<version>-win-x64.zip` to the GitHub Releases page.
