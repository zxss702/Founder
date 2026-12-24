#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>
#include "FileSystemService.h"

namespace FounderCore
{
    class ZipService
    {
    public:
        static constexpr wchar_t const* kZipScheme = L"zip://";

        // Path helpers
        static bool IsZipVirtualPath(std::wstring const& path);
        static bool IsZipFilePath(std::wstring const& path);
        static bool IsExecutableExtension(std::wstring const& pathOrName);
        static std::wstring MakeZipVirtualPath(std::wstring const& zipFilePath, std::wstring const& internalRelPath = L"");
        static bool ParseZipVirtualPath(std::wstring const& virtualPath, std::wstring& outZipFilePath, std::wstring& outInternalRelPath);
        static std::wstring GetParentPath(std::wstring const& virtualPath);
        static std::wstring GetDisplayName(std::wstring const& virtualPath);
        static std::vector<std::pair<std::wstring, std::wstring>> GetBreadcrumbs(std::wstring const& virtualPath);

        // Browsing & metadata (fast: Central Directory only, cached in memory)
        static std::vector<FileEntry> ListDirectory(std::wstring const& virtualPath, bool showExtensions);
        static DetailedFileInfo GetDetailedInfo(std::wstring const& virtualPath);
        static void ComputeFolderStats(std::wstring const& virtualPath, std::atomic<bool> const& cancelFlag, uint64_t& outBytes, uint64_t& outItemCount);

        // On-demand single-entry extraction to deterministic %TEMP%\Founder\ZipCache\<hash>\...
        static bool ExtractEntryToTempCache(std::wstring const& virtualPath, std::wstring& outExtractedPath, std::wstring* outError = nullptr);

        // Full archive extraction with progress & cancellation
        using ProgressCallback = std::function<void(uint64_t doneItems, uint64_t totalItems, std::wstring const& currentName)>;
        static bool ExtractAll(
            std::wstring const& zipFilePath,
            std::wstring const& destDir,
            std::atomic<bool> const& cancelFlag,
            ProgressCallback onProgress = nullptr,
            std::wstring* outError = nullptr);

        // Default destination folder for Extract All (<zip_parent>\<zip_stem>)
        static std::wstring GetDefaultExtractDestination(std::wstring const& zipFilePath);

        // Clear in-memory Central Directory index cache
        static void ClearCache();
    };
}
