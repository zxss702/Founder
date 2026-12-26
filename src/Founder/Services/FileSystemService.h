#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include <functional>
#include <atomic>
#include <thread>
#include <winrt/Microsoft.UI.Xaml.Media.h>

namespace FounderCore
{
    struct FileEntry
    {
        std::wstring name;
        std::wstring fullPath;
        std::wstring kind;
        std::wstring extension;
        std::wstring sizeText;
        std::wstring dateModifiedText;
        std::wstring dateCreatedText;
        std::wstring iconGlyph;
        uint64_t sizeBytes{ 0 };
        int64_t modifiedTicks{ 0 };
        int64_t createdTicks{ 0 };
        int64_t accessedTicks{ 0 };
        bool isDirectory{ false };
        bool isHidden{ false };
    };

    struct DriveEntry
    {
        std::wstring rootPath;
        std::wstring displayName;
        std::wstring volumeLabel;
        uint64_t freeBytes{ 0 };
        uint64_t totalBytes{ 0 };
        UINT driveType{ DRIVE_FIXED };
    };

    struct DetailedFileInfo
    {
        std::wstring name;
        std::wstring fullPath;
        std::wstring kind;
        std::wstring defaultAppName;
        uint64_t sizeBytes{ 0 };
        std::wstring sizeText;
        std::wstring createdText;
        std::wstring modifiedText;
        std::wstring accessedText;
        bool isDirectory{ false };
        bool isReadOnly{ false };
        bool isHidden{ false };
    };


    struct ItemCapabilities
    {
        bool isDriveRoot{ false };
        bool isReadOnlyVolume{ false };
        bool isProtectedKnownFolder{ false };
        bool isVirtual{ false };
        bool canRename{ true };
        bool canDelete{ true };
        bool canModifyInPlace{ true };
        bool canEject{ false };
    };

    class FileSystemService
    {
    public:
        static std::wstring GetKnownFolder(REFKNOWNFOLDERID rfid);
        static std::wstring GetDefaultStartFolder();
        static std::wstring GetLocalizedFolderName(std::wstring const& folderPath, DWORD attrs = INVALID_FILE_ATTRIBUTES);
        static std::vector<DriveEntry> GetDrives();
        static std::vector<FileEntry> ListDirectory(std::wstring const& path, bool showHidden, bool showExtensions, bool showDotFiles = false);
        static std::vector<FileEntry> ListShellVirtualFolder(REFKNOWNFOLDERID rfid, bool isRecycleBin);
        static std::vector<FileEntry> ListTagVirtualFolder(std::wstring const& tagName, bool showExtensions);
        static std::vector<FileEntry> SearchDirectory(
            std::wstring const& rootPath,
            std::wstring const& query,
            bool recursive,
            std::atomic<bool> const& cancelFlag,
            size_t maxResults = 300,
            bool showHidden = false,
            bool showDotFiles = false,
            std::function<void(std::vector<FileEntry>)> onProgress = nullptr);

        static std::wstring FormatSize(uint64_t bytes);
        static std::wstring FormatFileTime(FILETIME const& ft);
        static std::wstring FormatFileTimeDetailed(FILETIME const& ft);
        static std::wstring GetFileKind(std::wstring const& path, bool isDirectory);
        static std::wstring GetDefaultAppFriendlyName(std::wstring const& path);
        static std::wstring GetGlyphForExtension(std::wstring const& ext, bool isDirectory);
        static std::wstring GetFreeSpaceText(std::wstring const& folderPath);
        static DetailedFileInfo GetDetailedInfo(std::wstring const& path);
        static uint64_t ComputeFolderSize(std::wstring const& path, std::atomic<bool> const& cancelFlag);
        static void ComputeFolderStats(std::wstring const& path, std::atomic<bool> const& cancelFlag, uint64_t& outBytes, uint64_t& outItemCount);
        static std::wstring GetFilePermissionsSummary(std::wstring const& path);
        static bool SetFileAttributesFlags(std::wstring const& path, bool readOnly, bool hidden);

        // Shell thumbnail / icon -> WinUI ImageSource (must be called on UI thread or create SoftwareBitmapSource on UI thread)
        static winrt::Microsoft::UI::Xaml::Media::ImageSource GetShellThumbnail(std::wstring const& path, int sizePx);

        // Real Shell File Operations
        static bool OpenItem(std::wstring const& path);
        static bool OpenWithDialog(HWND hwnd, std::wstring const& path);
        static bool ShowPropertiesDialog(HWND hwnd, std::wstring const& path);
        static bool OpenInTerminal(std::wstring const& folderPath);
        static bool CreateNewFolder(std::wstring const& parentDir, std::wstring& outCreatedPath, bool recordUndo = true);
        static bool CreateNewTextFile(std::wstring const& parentDir, std::wstring& outCreatedPath);
        static bool RevealInExplorer(std::wstring const& path);
        static bool RenameItem(std::wstring const& fullPath, std::wstring const& newName, std::wstring& outNewPath, bool recordUndo = true);
        static bool DeleteItems(HWND hwnd, std::vector<std::wstring> const& paths, bool permanent, bool recordUndo = true);
        static bool EmptyRecycleBin(HWND hwnd, bool showConfirm);
        static uint64_t GetRecycleBinItemCount();
        static bool RestoreRecycleBinItem(HWND hwnd, std::wstring const& parsingPath);
        static bool DeleteRecycleBinItemPermanently(HWND hwnd, std::wstring const& parsingPath);
        static bool CopyOrMoveItems(HWND hwnd, std::vector<std::wstring> const& sourcePaths, std::wstring const& destFolder, bool move, bool recordUndo = true);
        static bool DuplicateItems(HWND hwnd, std::vector<std::wstring> const& paths);
        static bool CreateAliasShortcut(std::wstring const& targetPath, std::wstring& outCreatedPath);
        static bool EjectVolume(std::wstring const& driveRoot);
        // Native disk image mounting (.iso / .img / .vhd / .vhdx) via virtdisk.dll
        static bool IsMountableDiskImage(std::wstring const& path);
        // Mounts (or finds the existing mount of) a disk image; returns drive root like L"E:\\" or empty. Call on a background thread.
        static std::wstring MountDiskImageAndGetDriveRoot(std::wstring const& imagePath);
        static ItemCapabilities GetItemCapabilities(std::wstring const& path);
        static bool CompressToZip(std::vector<std::wstring> const& paths, std::wstring const& parentDir);
        static bool ExtractZip(std::wstring const& zipPath);

        // Win32 Clipboard CF_HDROP
        static bool CopyPathsToClipboard(std::vector<std::wstring> const& paths, bool isCut);
        static bool PasteFromClipboard(HWND hwnd, std::wstring const& destFolder);
        static bool HasClipboardFiles();
        static void CopyTextToClipboard(std::wstring const& text);
    };

    class DirectoryWatcher
    {
    public:
        DirectoryWatcher() = default;
        ~DirectoryWatcher();

        void Watch(std::wstring const& path, std::function<void()> onChange);
        void Stop();

    private:
        std::atomic<bool> m_running{ false };
        HANDLE m_stopEvent{ nullptr };
        std::thread m_thread;
    };
}
