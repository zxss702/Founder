<div align="center">
  <img src="docs/screenshots/hero-banner.jpg" alt="Founder - 无脑疾的 Windows 版访达" width="100%" />

  <br />

  <p><a href="README.md">English</a> | 简体中文</p>

  <p><strong>无脑疾的 Windows 版访达</strong> - 基于纯 C++20 与 WinUI 3 打造的 Windows 11 原生类 macOS 访达文件管理器。</p>

  <p>
    <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPL--3.0-blue.svg" alt="License: GPL-3.0" /></a>
    <img src="https://img.shields.io/badge/Platform-Windows%2011%20x64-0078D6.svg" alt="Platform: Windows 11 x64" />
    <img src="https://img.shields.io/badge/Built%20with-C%2B%2B20%20%7C%20WinUI%203-7B42BC.svg" alt="C++20 / WinUI 3" />
    <a href="https://github.com/zxss702/Founder/releases/latest"><img src="https://img.shields.io/github/v/release/zxss702/Founder" alt="Latest release" /></a>
  </p>

  <p>
    <a href="#核心特性">核心特性</a> &middot;
    <a href="#界面截图">界面截图</a> &middot;
    <a href="#安装方式">安装方式</a> &middot;
    <a href="#设为默认文件管理器">默认文件管理器</a> &middot;
    <a href="#文档">文档</a> &middot;
    <a href="CONTRIBUTING.md">参与贡献</a>
  </p>
</div>

---

# Founder：Windows 11 文件管理器

Founder 是一款开源的 Windows 11 文件管理器，也是 Windows 文件资源管理器的替代选择。它借鉴 macOS Finder，使用 C++20 和 WinUI 3 构建，提供快速查看、分栏视图和彩色标签等功能。

## 常见问题

### Founder 支持哪些 Windows 版本？

Founder 需要 Windows 11 x64，版本 22000 或更高。

### 如何安装 Founder？

从 GitHub Releases 下载 ZIP，解压后以管理员身份运行 Install.bat，以信任自签名证书并安装应用。

### Founder 可以设为默认文件管理器吗？

可以。在应用中将 Founder 设为默认文件管理器，也可以随时切换回 Windows 文件资源管理器。

---

## 核心特性

- **4 种经典 macOS 视图** - 通过分段工具栏或 `Ctrl+1`-`4` 在**图标**、**列表**（支持内联展开文件夹树）、**分栏**（Miller Columns，带实时预览面板）和**画廊**（大图舞台、元数据检查器与底部胶片条）之间无缝切换。
- **即时快速查看（`Space`）** - 按一下 `Space` 即可预览图片、视频、音频、PDF、Office 文档、源代码和**原生 Markdown**，并可用方向键在文件间切换。
- **原汁原味的 macOS 多标签** - 为每个文件或文件夹分配多个彩色标签，支持右键菜单中的常用标签行、标签浮层、文件夹着色、拖放到侧边栏打标签以及虚拟标签视图。
- **前往文件夹（`Ctrl+Shift+G`）** - 通过路径自动补全和最近文件夹历史瞬间跳转到任意位置。
- **中英文界面（i18n）** - 支持英文与简体中文界面，自动检测系统语言，并可在 **Founder 设置 -> 通用 -> 语言** 中实时切换。
- **Windows 11 原生集成** - Mica 背景、Windows 11 现代右键菜单、回收站与磁盘拖放、多窗口显示简介（`Ctrl+I`）及"打开方式"支持，以及完整撤销（`Ctrl+Z`）。
- **纯 C++20 性能** - 无 C#/.NET 运行时，无 Electron。文件夹即时打开，多线程后台流水线全速解码缩略图。

---

## 界面截图

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/list-view.png" alt="列表视图" /><br />
      <sub><b>列表视图</b> - 内联展开文件夹树与可排序列</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/column-view.png" alt="分栏视图" /><br />
      <sub><b>分栏视图</b> - Miller Columns 分栏与实时预览面板</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/gallery-view.png" alt="画廊视图" /><br />
      <sub><b>画廊视图</b> - 大图预览舞台、文件检查器与底部胶片条</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/go-to-folder.png" alt="前往文件夹" /><br />
      <sub><b>前往文件夹（<code>Ctrl+Shift+G</code>）</b> - 带路径建议的即时跳转</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/icon-view.png" alt="图标视图" /><br />
      <sub><b>图标视图</b> - 简洁的 Mica 侧边栏、可拖拽排序的个人收藏与清晰图标</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/settings-general.png" alt="Founder 通用设置" /><br />
      <sub><b>Founder 设置</b> - 默认文件管理器开关、语言与启动选项</sub>
    </td>
  </tr>
</table>

---

## 安装方式

> **系统要求：** Windows 11（x64，build 22000 或更高版本）。

### 方式一：从 GitHub Releases 下载安装（使用 `Install.bat` 安装自签名 MSIX 版本）

1. 从 [GitHub Releases](../../releases) 页面下载 `Founder-<version>-win-x64.zip`。
2. 解压该 ZIP。
3. 右键 `Install.bat`，选择**以管理员身份运行**，信任自签名证书并安装 Founder。
4. 从开始菜单启动 **Founder**。

### 方式二：自行从源码编译

克隆仓库并自行编译，前置条件与编译命令见[从源码构建](docs/BUILDING.md)。

---

## 设为默认文件管理器

你可以随时在应用内于 Founder 与 Windows 文件资源管理器之间切换：

1. 打开 **Founder 设置**（点击工具栏中的 `...` -> **Founder 设置**，或按 `Ctrl+,`）。
2. 进入**通用**。
3. 勾选**设为 Windows 默认文件管理器**，即可将 Founder 设为默认文件管理器。
4. 随时取消勾选**设为 Windows 默认文件管理器**即可恢复 Windows 文件资源管理器。

---

## 文档

- [架构概览](docs/ARCHITECTURE.md) - 纯 C++20/WinRT + WinUI 3 设计、缩略图流水线、快速查看与标签引擎
- [从源码构建](docs/BUILDING.md) - Visual Studio 2022 环境、MSBuild 命令与发布打包
- [键盘快捷键](docs/SHORTCUTS.md) - 完整的 macOS 风格快捷键参考

---

## 参与贡献

欢迎提交贡献、问题反馈和功能建议！提交 Issue 或 Pull Request 前请先阅读 [CONTRIBUTING.md](CONTRIBUTING.md)。

---

## 协议

Founder 是基于 **GNU 通用公共许可证 v3.0（GPL-3.0）** 发布的自由开源软件。完整协议文本见 [LICENSE](LICENSE)。
