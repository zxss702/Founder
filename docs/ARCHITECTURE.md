# Architecture Overview

Founder is written in **pure C++20 / C++/WinRT** with **WinUI 3 (Windows App SDK)** — with zero C#, zero .NET runtime, and zero Electron/WebView overhead in the core browsing and preview experience.

## Design Goals

1. **Instant Folder Opening** — Directory navigation never blocks on thumbnail decoding. The UI switches immediately with cached icons or O(1) extension defaults while background workers populate high-DPI thumbnails.
2. **Native Windows 11 Fidelity** — Uses WinUI 3 Mica backdrops, Composition animations (`140ms` cubic-bezier easing), native Windows Shell APIs, and modern Windows 11 context menus.
3. **macOS Finder Ergonomics** — Faithful 4-view model, Miller Columns, Quick Look (`Space`), multi-tag organization, and macOS-style sidebar drag-and-drop.

## Repository Layout

```text
founder/
├── Founder.sln                 # Visual Studio 2022 solution (x64)
├── package-release.bat         # End-to-end Release build + Portable ZIP + Self-Signed MSIX
├── scripts/msix/               # Self-signed RSA-3072 cert & MSIX packaging scripts
├── docs/                       # Technical documentation & screenshots
└── src/Founder/
    ├── App.xaml(.h/.cpp)       # Application lifecycle & single-instance/window routing
    ├── Assets/                 # App icons (Founder.ico, Founder-512.png)
    ├── Models/                 # WinRT runtime classes (FileItem, SidebarItem, TagItem)
    ├── Views/
    │   ├── MainWindow.*        # 4 views, Mica sidebar, drag-and-drop, Go to Folder, search
    │   ├── QuickLookWindow.*   # Frameless Quick Look (images, video, PDF, Office, Markdown)
    │   ├── GetInfoWindow.*     # macOS-style Get Info with Open With & Windows attributes
    │   └── SettingsWindow.*    # General, Tags, Sidebar, and Advanced settings
    └── Services/
        ├── FileSystemService.* # Win32/Shell directory enumeration, copy/move/trash, drives
        ├── ThumbnailCache.*    # 6–12 thread LRU thumbnail decoder + Direct2D Markdown thumbs
        ├── SettingsStore.*     # Local persistence for settings, favorites & multi-tags
        ├── PreviewHost.*       # Native media/document preview helpers
        ├── OfficePreviewParser.* # Lightweight DOCX/XLSX/PPTX text extraction
        ├── Win11ContextMenuService.* # Shell context menu bridge
        ├── SystemIntegration.* # In-app default file manager registration & restoration
        ├── UndoManager.*       # Multi-step file operation undo stack
        ├── FluentMotion.*      # Composition animation helpers
        └── WindowManager.*     # Multi-window & Get Info horizontal tiling coordinator
```

## Key Subsystems

### 1. Non-Blocking Thumbnail Pipeline (`ThumbnailCache`)
- **Memory LRU Cache**: Up to 2048 decoded BGRA thumbnails keyed by normalized path, bucket size, modification time, and tag tint.
- **Instant First Paint**: Opening a directory immediately binds items using cached thumbnails or per-extension default icons.
- **Priority Multi-Threaded Decode**: 6–12 worker threads prioritize visible items, cancel stale directory generations immediately on navigation, and batch UI updates back to the `DispatcherQueue`.
- **Native Markdown & Tinted Folder Thumbnails**: `.md` files are rendered directly via Direct2D/DirectWrite into crisp miniature page previews; tagged folders apply non-premultiplied RGB Multiply blending to preserve folder highlights and shadows.

### 2. Native Quick Look (`QuickLookWindow`)
- Pure WinUI 3 window with system transitions, content-aware auto-sizing (with minimum bounds and screen-ratio caps), and rounded-rectangle clipping.
- **Images**: 1:1 pt-aware initial sizing with aspect-preserving fit and zoom gestures.
- **Video**: Transparent Mica stage with exact aspect-ratio container sizing to eliminate black letterbox bars.
- **Markdown**: Pure WinUI native rendering (headings, bold/italic, inline code, fenced code blocks, lists, blockquotes, horizontal rules, tables) — no WebView2 process required.

### 3. Multi-Tag Engine (`SettingsStore`)
- Supports multiple tags per file/folder with custom names, colors, sidebar visibility, and an independently persisted favorite tags list.
- Overlapping 3-dot tag indicators rendered inline in Icon, List, and Column views, plus virtual `TAG:<name>` views in the sidebar.
