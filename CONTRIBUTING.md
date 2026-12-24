# Contributing to Founder

Thank you for your interest in contributing to **Founder**! Whether you are reporting a bug, suggesting a feature, improving documentation, or submitting a C++20/WinUI 3 pull request, your help is welcome.

## Reporting Bugs

Before opening a new issue, please search existing issues to avoid duplicates. When reporting a bug, include:

- **Windows 11 version & build** (run `winver`)
- **Founder version** (Portable ZIP, MSIX, or commit hash)
- **Clear steps to reproduce**
- **Expected vs. actual behavior** (screenshots or short screen recordings are especially helpful)

## Suggesting Features

Founder aims to stay fast, clean, and true to macOS Finder ergonomics on Windows 11. When proposing a feature:

- Explain the user workflow and why it belongs in Founder.
- Describe how macOS Finder (or Windows 11) handles the interaction if applicable.

## Local Development Setup

See [docs/BUILDING.md](docs/BUILDING.md) for Visual Studio 2022, Windows SDK, and MSBuild setup instructions.

## Coding Guidelines

To keep Founder lean, predictable, and maintainable, please follow these rules:

1. **Pure C++20 / C++/WinRT + WinUI 3 Only** — Do not introduce C# (`.cs`/`.csproj`), .NET runtime dependencies, or Electron/WebView2 dependencies for core UI.
2. **Straight ASCII Quotes in Source Code** — Never use curly/typographic quotes (`“”`, `「」`, `『』`) in C++ or XAML source files. Always use straight ASCII quotes (`"`).
3. **Never Block the UI Thread** — All filesystem enumeration, thumbnail decoding, and heavy I/O must run off the UI thread and marshal results back via `DispatcherQueue`.
4. **Clean Build Requirement** — All changes must compile cleanly in `Release | x64` with **0 errors** before opening a PR.
5. **Respect User System State** — Do not silently modify Windows registry keys or default file manager settings during builds or tests.

## Pull Request Workflow

1. Fork the repository and create a topic branch from `main` (e.g. `fix/sidebar-drag-gap` or `feat/quicklook-svg`).
2. Keep commits focused and descriptive.
3. Verify your changes build cleanly in `Release | x64` and test the affected views/interactions on Windows 11.
4. Open a Pull Request describing **what changed**, **why**, and **how you tested it** (attach before/after screenshots or clips for UI changes).

## License

By contributing to Founder, you agree that your contributions will be licensed under the **GNU General Public License v3.0 (GPL-3.0)**, as specified in [LICENSE](LICENSE).
