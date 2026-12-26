<div align="center">
  <img src="docs/screenshots/hero-banner.jpg" alt="Founder - Finder for Windows, Without the Headache." width="100%" />

  <br />

  <p>English | <a href="README.zh-CN.md">简体中文</a></p>

  <p><strong>Finder for Windows, Without the Headache.</strong> A fast, native macOS Finder-inspired file manager built in pure C++20 &amp; WinUI 3 for Windows 11.</p>

  <p>
    <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPL--3.0-blue.svg" alt="License: GPL-3.0" /></a>
    <img src="https://img.shields.io/badge/Platform-Windows%2011%20x64-0078D6.svg" alt="Platform: Windows 11 x64" />
    <img src="https://img.shields.io/badge/Built%20with-C%2B%2B20%20%7C%20WinUI%203-7B42BC.svg" alt="C++20 / WinUI 3" />
    <a href="https://github.com/zxss702/Founder/releases/latest"><img src="https://img.shields.io/github/v/release/zxss702/Founder" alt="Latest release" /></a>
  </p>

  <p>
    <a href="#key-features">Features</a> &middot;
    <a href="#screenshots">Screenshots</a> &middot;
    <a href="#installation">Installation</a> &middot;
    <a href="#set-as-default-file-manager">Default File Manager</a> &middot;
    <a href="#documentation">Docs</a> &middot;
    <a href="CONTRIBUTING.md">Contributing</a>
  </p>
</div>

# Founder: Windows 11 File Manager

Founder is an open-source file manager and File Explorer alternative for Windows 11, inspired by macOS Finder. Built with C++20 and WinUI 3, it includes Quick Look, Column View and color tags.

## Common questions

### Which Windows version does Founder support?
Founder requires Windows 11 x64, build 22000 or later.

### How do I install Founder?
Download the ZIP from GitHub Releases, extract it, and run Install.bat as administrator to trust the self-signed certificate and install the app.

### Can Founder be the default file manager?
Yes. You can set Founder as the default file manager in the app and switch back to File Explorer at any time.


---

## Key Features

- **4 Classic macOS Views** - Switch seamlessly between **Icon**, **List** (with inline expandable folder trees), **Column** (Miller Columns with live preview pane), and **Gallery** (large stage, metadata inspector, and filmstrip) via the segmented toolbar or `Ctrl+1`-`4`.
- **Instant Quick Look (`Space`)** - Preview images, videos, audio, PDFs, Office documents, source code, and **native Markdown** with a single press of `Space`, and step through files with the arrow keys.
- **Authentic macOS Multi-Tags** - Assign multiple colored tags per file or folder, with quick-access favorite tag rows in the context menu, tag popovers, folder tinting, drag-and-drop sidebar tagging, and virtual tag views.
- **Go to Folder (`Ctrl+Shift+G`)** - Jump anywhere instantly with path autocomplete and recent folder history.
- **Multilingual UI (i18n)** - English and Simplified Chinese interface, with automatic system language detection and live switching in **Founder Settings -> General -> Language**.
- **Windows 11 Native Integration** - Mica backdrop, modern Windows 11 context menus, Recycle Bin and drive drag-and-drop, multi-window Get Info (`Ctrl+I`) with "Open With" support, and full Undo (`Ctrl+Z`).
- **Pure C++20 Performance** - No C#/.NET runtime and no Electron. Folders open instantly while a multi-threaded background pipeline decodes thumbnails.

---

## Screenshots

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/list-view.png" alt="List View with Expandable Folder Tree" /><br />
      <sub><b>List View</b> - Inline expandable folder trees with sortable columns</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/column-view.png" alt="Miller Column View with Live Preview" /><br />
      <sub><b>Column View</b> - Miller Columns with live preview pane</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/gallery-view.png" alt="Gallery View with Filmstrip and Metadata Inspector" /><br />
      <sub><b>Gallery View</b> - Large preview stage, file inspector and bottom filmstrip</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/go-to-folder.png" alt="Go to Folder Overlay" /><br />
      <sub><b>Go to Folder (<code>Ctrl+Shift+G</code>)</b> - Instant path jumping with suggestions</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/icon-view.png" alt="Icon View with Mica Sidebar" /><br />
      <sub><b>Icon View</b> - Clean Mica sidebar, drag-reorderable Favorites and crisp icons</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/settings-general.png" alt="Founder General Settings" /><br />
      <sub><b>Founder Settings</b> - Default file manager toggle, language and startup options</sub>
    </td>
  </tr>
</table>

---

## Installation

> **Requirements:** Windows 11 (x64, build 22000 or later).

### Option 1: Install from GitHub Releases (Self-Signed MSIX via `Install.bat`)

1. Download `Founder-<version>-win-x64.zip` from the [GitHub Releases](../../releases) page.
2. Extract the ZIP.
3. Right-click `Install.bat` and choose **Run as administrator** to trust the self-signed certificate and install Founder.
4. Launch **Founder** from the Start Menu.

### Option 2: Build from Source

Clone the repository and compile it yourself. See [Building from Source](docs/BUILDING.md) for prerequisites and build commands.

---

## Set as Default File Manager

You can switch between Founder and Windows File Explorer at any time directly inside the app:

1. Open **Founder Settings** (click `...` in the toolbar -> **Founder Settings**, or press `Ctrl+,`).
2. Go to **General**.
3. Check **Set as Windows default file manager** to make Founder your default file manager.
4. Uncheck **Set as Windows default file manager** at any time to restore Windows File Explorer.

---

## Documentation

- [Architecture Overview](docs/ARCHITECTURE.md) - Pure C++20/WinRT + WinUI 3 design, thumbnail pipeline, Quick Look, and tag engine
- [Building from Source](docs/BUILDING.md) - Visual Studio 2022 setup, MSBuild commands, and release packaging
- [Keyboard Shortcuts](docs/SHORTCUTS.md) - Complete macOS-style shortcut reference

---

## Contributing

Contributions, bug reports, and feature ideas are welcome! Please read [CONTRIBUTING.md](CONTRIBUTING.md) before opening an issue or pull request.

---

## License

Founder is free and open-source software licensed under the **GNU General Public License v3.0 (GPL-3.0)**. See [LICENSE](LICENSE) for the full license text.
