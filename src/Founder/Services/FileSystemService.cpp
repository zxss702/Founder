#include "pch.h"
#include <winioctl.h>
#include <virtdisk.h>
#include "FileSystemService.h"
#include "I18n.h"
#include "UndoManager.h"
#include <propkey.h>
#include "SettingsStore.h"
#include "ZipService.h"

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;

namespace FounderCore
{
    namespace
    {
        std::wstring ToLower(std::wstring s)
        {
            std::transform(s.begin(), s.end(), s.begin(), ::towlower);
            return s;
        }

        std::wstring BuildDoubleNullList(std::vector<std::wstring> const& paths)
        {
            std::wstring res;
            for (auto const& p : paths)
            {
                res += p;
                res.push_back(L'\0');
            }
            res.push_back(L'\0');
            return res;
        }
    }

    std::wstring FileSystemService::GetKnownFolder(REFKNOWNFOLDERID rfid)
    {
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(rfid, 0, nullptr, &p)))
        {
            std::wstring res(p);
            CoTaskMemFree(p);
            return res;
        }
        return {};
    }

    std::wstring FileSystemService::GetLocalizedFolderName(std::wstring const& folderPath, DWORD attrs)
    {
        if (folderPath.empty()) return L"";
        if (folderPath.size() <= 3 && folderPath.size() >= 2 && folderPath[1] == L':')
            return L"";

        if (attrs == INVALID_FILE_ATTRIBUTES)
            attrs = GetFileAttributesW(folderPath.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY))
            return L"";
        // Fast-path check matching Windows Explorer: only folders with READONLY or SYSTEM may have desktop.ini localized names
        if ((attrs & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM)) == 0)
            return L"";

        std::wstring key = folderPath;
        std::transform(key.begin(), key.end(), key.begin(), ::towlower);
        static std::mutex s_locMutex;
        static std::unordered_map<std::wstring, std::wstring> s_locCache;
        {
            std::lock_guard<std::mutex> lock(s_locMutex);
            auto it = s_locCache.find(key);
            if (it != s_locCache.end())
                return it->second;
        }

        std::wstring resolved;
        wchar_t resModule[MAX_PATH * 2]{};
        int resId = 0;
        if (SUCCEEDED(SHGetLocalizedName(folderPath.c_str(), resModule, ARRAYSIZE(resModule), &resId)) && resModule[0] != L'\0')
        {
            std::wstring indirect = L"@" + std::wstring(resModule) + L",-" + std::to_wstring(resId);
            wchar_t outBuf[512]{};
            if (SUCCEEDED(SHLoadIndirectString(indirect.c_str(), outBuf, ARRAYSIZE(outBuf), nullptr)) && outBuf[0] != L'\0')
                resolved = outBuf;
        }

        if (resolved.empty())
        {
            SHFILEINFOW sfi{};
            if (SHGetFileInfoW(folderPath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_DISPLAYNAME) && sfi.szDisplayName[0] != L'\0')
            {
                std::wstring realFn = std::filesystem::path(folderPath).filename().wstring();
                if (_wcsicmp(sfi.szDisplayName, realFn.c_str()) != 0)
                    resolved = sfi.szDisplayName;
            }
        }

        {
            std::lock_guard<std::mutex> lock(s_locMutex);
            if (s_locCache.size() > 2048) s_locCache.clear();
            s_locCache[key] = resolved;
        }
        return resolved;
    }

    std::wstring FileSystemService::GetDefaultStartFolder()
    {
        auto const& pref = SettingsStore::Instance().Get().newWindowFolder;
        if (pref == L"THIS_PC") return L"THIS_PC";
        if (pref == L"DESKTOP") return GetKnownFolder(FOLDERID_Desktop);
        if (pref == L"DOWNLOADS") return GetKnownFolder(FOLDERID_Downloads);
        if (pref == L"DOCUMENTS") return GetKnownFolder(FOLDERID_Documents);
        if (pref == L"RECENTS") return L"RECENTS";
        if (!pref.empty() && std::filesystem::exists(pref)) return pref;
        auto home = GetKnownFolder(FOLDERID_Profile);
        return home.empty() ? L"C:\\" : home;
    }

    std::vector<DriveEntry> FileSystemService::GetDrives()
    {
        std::vector<DriveEntry> result;
        DWORD mask = GetLogicalDrives();
        for (int i = 0; i < 26; ++i)
        {
            if (!(mask & (1u << i))) continue;
            wchar_t root[4] = { static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0' };
            UINT type = GetDriveTypeW(root);
            if (type == DRIVE_UNKNOWN || type == DRIVE_NO_ROOT_DIR) continue;

            DriveEntry d;
            d.rootPath = root;
            d.driveType = type;

            wchar_t volName[MAX_PATH] = {};
            if (GetVolumeInformationW(root, volName, MAX_PATH, nullptr, nullptr, nullptr, nullptr, 0))
            {
                d.volumeLabel = volName;
            }
            if (d.volumeLabel.empty())
            {
                d.volumeLabel = (type == DRIVE_REMOVABLE) ? I18n::Tr(L"可移动磁盘", L"Removable Disk") : ((type == DRIVE_CDROM) ? I18n::Tr(L"光盘驱动器", L"Optical Drive") : I18n::Tr(L"本地磁盘", L"Local Disk"));
            }
            d.displayName = d.volumeLabel + L" (" + std::wstring(1, static_cast<wchar_t>(L'A' + i)) + L":)";

            ULARGE_INTEGER freeBytes{}, totalBytes{};
            if (GetDiskFreeSpaceExW(root, &freeBytes, &totalBytes, nullptr))
            {
                d.freeBytes = freeBytes.QuadPart;
                d.totalBytes = totalBytes.QuadPart;
            }
            result.push_back(std::move(d));
        }
        return result;
    }

    std::wstring FileSystemService::FormatSize(uint64_t bytes)
    {
        static const wchar_t* units[] = { L"B", L"KB", L"MB", L"GB", L"TB" };
        double val = static_cast<double>(bytes);
        int idx = 0;
        while (val >= 1024.0 && idx < 4)
        {
            val /= 1024.0;
            ++idx;
        }
        std::wstringstream ss;
        if (idx == 0) ss << bytes << L" B";
        else ss << std::fixed << std::setprecision(val >= 100.0 ? 0 : 1) << val << L" " << units[idx];
        return ss.str();
    }

    std::wstring FileSystemService::FormatFileTime(FILETIME const& ft)
    {
        FILETIME localFt{};
        SYSTEMTIME st{};
        if (!FileTimeToLocalFileTime(&ft, &localFt) || !FileTimeToSystemTime(&localFt, &st))
            return L"--";
        wchar_t buf[64]{};
        swprintf_s(buf, L"%04u/%02u/%02u %02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
        return buf;
    }

    std::wstring FileSystemService::FormatFileTimeDetailed(FILETIME const& ft)
    {
        FILETIME localFt{};
        SYSTEMTIME st{};
        if (!FileTimeToLocalFileTime(&ft, &localFt) || !FileTimeToSystemTime(&localFt, &st))
            return L"--";
        wchar_t buf[96]{};
        if (I18n::IsChinese()) swprintf_s(buf, L"%u年%u月%u日 %02u:%02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        else swprintf_s(buf, L"%04u-%02u-%02u %02u:%02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        return buf;
    }

    std::wstring FileSystemService::GetFileKind(std::wstring const& path, bool isDirectory)
    {
        if (isDirectory) return I18n::Tr(L"文件夹", L"Folder");
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(path.c_str(), FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi), SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES))
        {
            if (sfi.szTypeName[0] != L'\0') return sfi.szTypeName;
        }
        return I18n::Tr(L"文稿", L"Document");
    }

    std::wstring FileSystemService::GetDefaultAppFriendlyName(std::wstring const& path)
    {
        std::filesystem::path p(path);
        std::wstring ext = p.extension().wstring();
        if (ext.empty()) return I18n::Tr(L"默认应用", L"Default App");
        wchar_t buf[256]{};
        DWORD len = 256;
        if (SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_FRIENDLYAPPNAME, ext.c_str(), nullptr, buf, &len)) && buf[0] != L'\0')
        {
            return buf;
        }
        return I18n::Tr(L"默认应用", L"Default App");
    }

    std::wstring FileSystemService::GetGlyphForExtension(std::wstring const& ext, bool isDirectory)
    {
        if (isDirectory) return L"\uE8B7"; // Folder
        auto e = ToLower(ext);
        if (e == L".png" || e == L".jpg" || e == L".jpeg" || e == L".gif" || e == L".bmp" || e == L".webp" || e == L".ico" || e == L".svg" || e == L".heic")
            return L"\uEB9F"; // Picture
        if (e == L".mp4" || e == L".mkv" || e == L".mov" || e == L".avi" || e == L".wmv" || e == L".webm")
            return L"\uE714"; // Video
        if (e == L".mp3" || e == L".wav" || e == L".flac" || e == L".m4a" || e == L".ogg")
            return L"\uE8D6"; // Music
        if (e == L".pdf")
            return L"\uEA90"; // PDF
        if (e == L".zip" || e == L".rar" || e == L".7z" || e == L".tar" || e == L".gz")
            return L"\uF012"; // Archive
        if (e == L".doc" || e == L".docx" || e == L".txt" || e == L".md" || e == L".rtf")
            return L"\uE8A5"; // Document
        if (e == L".xls" || e == L".xlsx" || e == L".csv")
            return L"\uE9F9"; // Table
        if (e == L".ppt" || e == L".pptx")
            return L"\uE8A1"; // Presentation
        if (e == L".cpp" || e == L".h" || e == L".c" || e == L".hpp" || e == L".swift" || e == L".py" || e == L".js" || e == L".ts" || e == L".json" || e == L".xml" || e == L".xaml" || e == L".m")
            return L"\uE943"; // Code
        if (e == L".exe" || e == L".msi")
            return L"\uE756"; // App
        return L"\uE7C3"; // Generic page
    }

    std::vector<FileEntry> FileSystemService::ListShellVirtualFolder(REFKNOWNFOLDERID rfid, bool isRecycleBin)
    {
        std::vector<FileEntry> items;
        HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        bool didInit = SUCCEEDED(hrInit);

        winrt::com_ptr<IShellItem> folderItem;
        if (SUCCEEDED(SHGetKnownFolderItem(rfid, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(folderItem.put()))) && folderItem)
        {
            winrt::com_ptr<IEnumShellItems> enumerator;
            if (SUCCEEDED(folderItem->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(enumerator.put()))) && enumerator)
            {
                winrt::com_ptr<IShellItem> child;
                ULONG fetched = 0;
                while (enumerator->Next(1, child.put(), &fetched) == S_OK && fetched == 1)
                {
                    FileEntry fe;
                    PWSTR dispName = nullptr;
                    if (SUCCEEDED(child->GetDisplayName(SIGDN_NORMALDISPLAY, &dispName)) && dispName)
                    {
                        fe.name = dispName;
                        CoTaskMemFree(dispName);
                    }
                    if (isRecycleBin && (fe.name.find(L'\\') != std::wstring::npos || fe.name.find(L'/') != std::wstring::npos))
                    {
                        std::wstring leaf = std::filesystem::path(fe.name).filename().wstring();
                        if (!leaf.empty()) fe.name = leaf;
                    }
                    PWSTR parseName = nullptr;
                    if (SUCCEEDED(child->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &parseName)) && parseName)
                    {
                        fe.fullPath = parseName;
                        CoTaskMemFree(parseName);
                    }
                    if (fe.fullPath.empty())
                    {
                        PWSTR fsPath = nullptr;
                        if (SUCCEEDED(child->GetDisplayName(SIGDN_FILESYSPATH, &fsPath)) && fsPath)
                        {
                            fe.fullPath = fsPath;
                            CoTaskMemFree(fsPath);
                        }
                    }

                    SFGAOF attrs = 0;
                    child->GetAttributes(SFGAO_FOLDER | SFGAO_STREAM, &attrs);
                    fe.isDirectory = ((attrs & SFGAO_FOLDER) != 0) && ((attrs & SFGAO_STREAM) == 0);
                    if (isRecycleBin)
                    {
                        fe.kind = fe.isDirectory ? I18n::Tr(L"文件夹 (回收站)", L"Folder (Recycle Bin)") : I18n::Tr(L"文件 (回收站)", L"File (Recycle Bin)");
                    }
                    else
                    {
                        fe.kind = fe.isDirectory ? I18n::Tr(L"网络位置", L"Network Location") : I18n::Tr(L"网络项目", L"Network Item");
                    }

                    if (auto item2 = child.try_as<IShellItem2>())
                    {
                        ULONGLONG sz = 0;
                        if (SUCCEEDED(item2->GetUInt64(PKEY_Size, &sz)) && !fe.isDirectory)
                        {
                            fe.sizeBytes = sz;
                            fe.sizeText = FormatSize(sz);
                        }
                        FILETIME ft{};
                        if (SUCCEEDED(item2->GetFileTime(PKEY_DateModified, &ft)))
                        {
                            ULARGE_INTEGER mt{};
                            mt.LowPart = ft.dwLowDateTime;
                            mt.HighPart = ft.dwHighDateTime;
                            fe.modifiedTicks = static_cast<int64_t>(mt.QuadPart);
                            fe.dateModifiedText = FormatFileTime(ft);
                        }
                    }
                    if (fe.sizeText.empty()) fe.sizeText = fe.isDirectory ? L"--" : L"--";
                    if (fe.dateModifiedText.empty()) fe.dateModifiedText = L"--";
                    fe.iconGlyph = isRecycleBin ? (fe.isDirectory ? L"\uE8B7" : L"\uE7C3") : L"\uE968";

                    if (!fe.name.empty() && !fe.fullPath.empty())
                        items.push_back(std::move(fe));
                    child = nullptr;
                }
            }
        }

        if (didInit) CoUninitialize();
        return items;
    }

    std::vector<FileEntry> FileSystemService::ListDirectory(std::wstring const& path, bool showHidden, bool showExtensions, bool showDotFiles)
    {
        std::vector<FileEntry> items;
        if (ZipService::IsZipVirtualPath(path))
        {
            return ZipService::ListDirectory(path, showExtensions);
        }
        if (path == L"founder://recyclebin")
        {
            return ListShellVirtualFolder(FOLDERID_RecycleBinFolder, true);
        }
        if (path == L"founder://network")
        {
            return ListShellVirtualFolder(FOLDERID_NetworkFolder, false);
        }
        if (path == L"THIS_PC")
        {
            for (auto const& d : GetDrives())
            {
                FileEntry fe;
                fe.name = d.displayName;
                fe.fullPath = d.rootPath;
                fe.kind = (d.driveType == DRIVE_REMOVABLE) ? I18n::Tr(L"可移动磁盘", L"Removable Disk") : I18n::Tr(L"本地磁盘", L"Local Disk");
                fe.isDirectory = true;
                fe.sizeBytes = d.totalBytes;
                fe.sizeText = FormatSize(d.freeBytes) + I18n::Tr(L" 可用 / ", L" free / ") + FormatSize(d.totalBytes);
                fe.dateModifiedText = L"--";
                fe.iconGlyph = L"\uEDA2";
                items.push_back(std::move(fe));
            }
            return items;
        }

        if (path.rfind(L"TAG:", 0) == 0)
        {
            return ListTagVirtualFolder(path.substr(4), showExtensions);
        }

        if (path == L"RECENTS")
        {
            std::vector<std::wstring> roots = {
                GetKnownFolder(FOLDERID_Desktop),
                GetKnownFolder(FOLDERID_Downloads),
                GetKnownFolder(FOLDERID_Documents)
            };
            for (auto const& r : roots)
            {
                if (r.empty() || !std::filesystem::exists(r)) continue;
                auto sub = ListDirectory(r, false, showExtensions, showDotFiles);
                for (auto& fe : sub)
                {
                    if (!fe.isDirectory) items.push_back(std::move(fe));
                }
            }
            std::sort(items.begin(), items.end(), [](auto const& a, auto const& b) {
                return a.modifiedTicks > b.modifiedTicks;
            });
            if (items.size() > 80) items.resize(80);
            return items;
        }

        if (path == L"APPS")
        {
            auto pf = GetKnownFolder(FOLDERID_ProgramFiles);
            if (!pf.empty() && std::filesystem::exists(pf))
                return ListDirectory(pf, showHidden, showExtensions, showDotFiles);
            return items;
        }

        std::wstring search = path;
        if (!search.empty() && search.back() != L'\\' && search.back() != L'/')
            search += L'\\';
        search += L"*";

        WIN32_FIND_DATAW fd{};
        HANDLE hFind = FindFirstFileExW(search.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (hFind == INVALID_HANDLE_VALUE) return items;

        std::wstring base = path;
        if (!base.empty() && base.back() != L'\\' && base.back() != L'/')
            base += L'\\';

        do
        {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
                continue;
            bool isDotFile = (fd.cFileName[0] == L'.');
            if (isDotFile && !showDotFiles)
                continue;
            bool isHidden = (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;
            if (isHidden && !showHidden)
                continue;

            FileEntry fe;
            fe.isDirectory = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            fe.isHidden = isHidden;
            fe.fullPath = base + fd.cFileName;

            std::filesystem::path fp(fe.fullPath);
            fe.extension = fe.isDirectory ? L"" : fp.extension().wstring();
            if (fe.isDirectory && (fd.dwFileAttributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM)) != 0)
            {
                std::wstring loc = GetLocalizedFolderName(fe.fullPath, fd.dwFileAttributes);
                fe.name = loc.empty() ? std::wstring(fd.cFileName) : std::move(loc);
            }
            else if (!showExtensions && !fe.isDirectory && !fe.extension.empty())
                fe.name = fp.stem().wstring();
            else
                fe.name = fd.cFileName;

            fe.kind = GetFileKind(fe.fullPath, fe.isDirectory);
            ULARGE_INTEGER sz{};
            sz.LowPart = fd.nFileSizeLow;
            sz.HighPart = fd.nFileSizeHigh;
            fe.sizeBytes = fe.isDirectory ? 0 : sz.QuadPart;
            fe.sizeText = fe.isDirectory ? L"--" : FormatSize(fe.sizeBytes);

            ULARGE_INTEGER mt{};
            mt.LowPart = fd.ftLastWriteTime.dwLowDateTime;
            mt.HighPart = fd.ftLastWriteTime.dwHighDateTime;
            fe.modifiedTicks = static_cast<int64_t>(mt.QuadPart);
            ULARGE_INTEGER ct{}, at{};
            ct.LowPart = fd.ftCreationTime.dwLowDateTime; ct.HighPart = fd.ftCreationTime.dwHighDateTime;
            at.LowPart = fd.ftLastAccessTime.dwLowDateTime; at.HighPart = fd.ftLastAccessTime.dwHighDateTime;
            fe.createdTicks = static_cast<int64_t>(ct.QuadPart);
            fe.accessedTicks = static_cast<int64_t>(at.QuadPart);
            fe.dateModifiedText = FormatFileTime(fd.ftLastWriteTime);
            fe.dateCreatedText = FormatFileTime(fd.ftCreationTime);
            fe.iconGlyph = GetGlyphForExtension(fe.extension, fe.isDirectory);

            items.push_back(std::move(fe));
        } while (FindNextFileW(hFind, &fd));

        FindClose(hFind);
        return items;
    }

    std::vector<FileEntry> FileSystemService::ListTagVirtualFolder(std::wstring const& tagName, bool showExtensions)
    {
        std::vector<FileEntry> items;
        auto paths = SettingsStore::Instance().GetPathsWithTag(tagName);
        for (auto const& full : paths)
        {
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (!GetFileAttributesExW(full.c_str(), GetFileExInfoStandard, &fad)) continue;
            FileEntry fe;
            fe.fullPath = full;
            fe.isDirectory = (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            fe.isHidden = (fad.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0;
            std::filesystem::path fp(full);
            fe.extension = fe.isDirectory ? L"" : fp.extension().wstring();
            fe.name = (!showExtensions && !fe.isDirectory && !fe.extension.empty()) ? fp.stem().wstring() : fp.filename().wstring();
            fe.kind = GetFileKind(full, fe.isDirectory);
            ULARGE_INTEGER sz{};
            sz.LowPart = fad.nFileSizeLow;
            sz.HighPart = fad.nFileSizeHigh;
            fe.sizeBytes = fe.isDirectory ? 0 : sz.QuadPart;
            fe.sizeText = fe.isDirectory ? L"--" : FormatSize(fe.sizeBytes);
            ULARGE_INTEGER mt{};
            mt.LowPart = fad.ftLastWriteTime.dwLowDateTime;
            mt.HighPart = fad.ftLastWriteTime.dwHighDateTime;
            fe.modifiedTicks = static_cast<int64_t>(mt.QuadPart);
            ULARGE_INTEGER ct{}, at{};
            ct.LowPart = fad.ftCreationTime.dwLowDateTime; ct.HighPart = fad.ftCreationTime.dwHighDateTime;
            at.LowPart = fad.ftLastAccessTime.dwLowDateTime; at.HighPart = fad.ftLastAccessTime.dwHighDateTime;
            fe.createdTicks = static_cast<int64_t>(ct.QuadPart);
            fe.accessedTicks = static_cast<int64_t>(at.QuadPart);
            fe.dateModifiedText = FormatFileTime(fad.ftLastWriteTime);
            fe.dateCreatedText = FormatFileTime(fad.ftCreationTime);
            fe.iconGlyph = GetGlyphForExtension(fe.extension, fe.isDirectory);
            items.push_back(std::move(fe));
        }
        return items;
    }

    std::vector<FileEntry> FileSystemService::SearchDirectory(
        std::wstring const& rootPath,
        std::wstring const& query,
        bool recursive,
        std::atomic<bool> const& cancelFlag,
        size_t maxResults,
        bool showHidden,
        bool showDotFiles,
        std::function<void(std::vector<FileEntry>)> onProgress)
    {
        std::vector<FileEntry> out;
        if (query.empty()) return out;
        auto qLower = ToLower(query);

        // Breadth-first traversal so immediate/shallow matches appear in milliseconds
        // instead of getting stuck deep inside nested cache/build trees.
        std::deque<std::pair<std::wstring, int>> queue;
        if (rootPath == L"THIS_PC")
        {
            for (auto const& d : GetDrives()) queue.emplace_back(d.rootPath, 0);
        }
        else if (!rootPath.empty() && rootPath.rfind(L"founder://", 0) != 0 && rootPath.rfind(L"TAG:", 0) != 0)
        {
            queue.emplace_back(rootPath, 0);
        }

        uint64_t startMs = GetTickCount64();
        uint64_t lastReportMs = startMs;
        size_t lastReportedCount = 0;
        size_t visitedDirs = 0;
        constexpr size_t kMaxVisitedDirs = 12000;
        constexpr uint64_t kMaxSearchMs = 8000;

        while (!queue.empty() && !cancelFlag.load() && out.size() < maxResults && visitedDirs < kMaxVisitedDirs)
        {
            uint64_t nowMs = GetTickCount64();
            if (nowMs - startMs > kMaxSearchMs) break;

            auto [dir, depth] = std::move(queue.front());
            queue.pop_front();
            ++visitedDirs;

            std::wstring search = dir;
            if (!search.empty() && search.back() != L'\\') search += L'\\';
            std::wstring base = search;
            search += L"*";

            WIN32_FIND_DATAW fd{};
            HANDLE hFind = FindFirstFileExW(search.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (hFind == INVALID_HANDLE_VALUE) continue;

            do
            {
                if (cancelFlag.load() || out.size() >= maxResults) break;
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;

                bool isHiddenOrSys = (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;
                bool isDot = (fd.cFileName[0] == L'.');
                if (!showHidden && isHiddenOrSys) continue;
                if (!showDotFiles && isDot) continue;

                bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                std::wstring full = base + fd.cFileName;

                if (ToLower(fd.cFileName).find(qLower) != std::wstring::npos)
                {
                    FileEntry fe;
                    fe.name = fd.cFileName;
                    fe.fullPath = full;
                    fe.isDirectory = isDir;
                    fe.extension = isDir ? L"" : std::filesystem::path(full).extension().wstring();
                    fe.kind = GetFileKind(full, isDir);
                    ULARGE_INTEGER sz{};
                    sz.LowPart = fd.nFileSizeLow;
                    sz.HighPart = fd.nFileSizeHigh;
                    fe.sizeBytes = isDir ? 0 : sz.QuadPart;
                    fe.sizeText = isDir ? L"--" : FormatSize(fe.sizeBytes);
                    fe.dateModifiedText = FormatFileTime(fd.ftLastWriteTime);
                    fe.dateCreatedText = FormatFileTime(fd.ftCreationTime);
                    ULARGE_INTEGER mt{}, ct{}, at{};
                    mt.LowPart = fd.ftLastWriteTime.dwLowDateTime;
                    mt.HighPart = fd.ftLastWriteTime.dwHighDateTime;
                    ct.LowPart = fd.ftCreationTime.dwLowDateTime;
                    ct.HighPart = fd.ftCreationTime.dwHighDateTime;
                    at.LowPart = fd.ftLastAccessTime.dwLowDateTime;
                    at.HighPart = fd.ftLastAccessTime.dwHighDateTime;
                    fe.modifiedTicks = static_cast<int64_t>(mt.QuadPart);
                    fe.createdTicks = static_cast<int64_t>(ct.QuadPart);
                    fe.accessedTicks = static_cast<int64_t>(at.QuadPart);
                    fe.iconGlyph = GetGlyphForExtension(fe.extension, isDir);
                    out.push_back(std::move(fe));
                }

                if (recursive && isDir && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                {
                    // Skip massive system/dependency/build trees for snappy Finder-like search
                    if (_wcsicmp(fd.cFileName, L"Windows") != 0 &&
                        _wcsicmp(fd.cFileName, L"WinSxS") != 0 &&
                        _wcsicmp(fd.cFileName, L"$Recycle.Bin") != 0 &&
                        _wcsicmp(fd.cFileName, L"node_modules") != 0 &&
                        _wcsicmp(fd.cFileName, L".git") != 0 &&
                        (showHidden || _wcsicmp(fd.cFileName, L"AppData") != 0))
                    {
                        queue.emplace_back(std::move(full), depth + 1);
                    }
                }
            } while (FindNextFileW(hFind, &fd));

            FindClose(hFind);

            // Stream progressive updates: immediately after depth 0 or every ~140ms when new matches arrive
            if (onProgress && !cancelFlag.load() && out.size() > lastReportedCount)
            {
                uint64_t tNow = GetTickCount64();
                if (depth == 0 || (tNow - lastReportMs) >= 140)
                {
                    lastReportedCount = out.size();
                    lastReportMs = tNow;
                    onProgress(out);
                }
            }
        }
        return out;
    }

    std::wstring FileSystemService::GetFreeSpaceText(std::wstring const& folderPath)
    {
        if (folderPath.size() < 2 || folderPath == L"THIS_PC" || folderPath.rfind(L"TAG:", 0) == 0)
            return L"";
        ULARGE_INTEGER freeBytes{}, totalBytes{};
        if (GetDiskFreeSpaceExW(folderPath.c_str(), &freeBytes, &totalBytes, nullptr))
        {
            return I18n::IsChinese() ? (L"可用 " + FormatSize(freeBytes.QuadPart)) : (FormatSize(freeBytes.QuadPart) + L" available");
        }
        return L"";
    }

    DetailedFileInfo FileSystemService::GetDetailedInfo(std::wstring const& path)
    {
        if (ZipService::IsZipVirtualPath(path))
        {
            return ZipService::GetDetailedInfo(path);
        }
        DetailedFileInfo info;
        info.fullPath = path;
        std::filesystem::path fp(path);
        info.name = fp.filename().wstring();
        if (info.name.empty()) info.name = path;

        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad))
        {
            info.isDirectory = (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            info.isReadOnly = (fad.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
            info.isHidden = (fad.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0;
            ULARGE_INTEGER sz{};
            sz.LowPart = fad.nFileSizeLow;
            sz.HighPart = fad.nFileSizeHigh;
            info.sizeBytes = info.isDirectory ? 0 : sz.QuadPart;
            info.sizeText = info.isDirectory ? I18n::Tr(L"正在计算...", L"Calculating...") : FormatSize(info.sizeBytes);
            info.createdText = FormatFileTimeDetailed(fad.ftCreationTime);
            info.modifiedText = FormatFileTimeDetailed(fad.ftLastWriteTime);
            info.accessedText = FormatFileTimeDetailed(fad.ftLastAccessTime);
        }
        info.kind = GetFileKind(path, info.isDirectory);
        info.defaultAppName = info.isDirectory ? L"Founder" : GetDefaultAppFriendlyName(path);
        return info;
    }

    uint64_t FileSystemService::ComputeFolderSize(std::wstring const& path, std::atomic<bool> const& cancelFlag)
    {
        uint64_t total = 0;
        std::vector<std::wstring> stack{ path };
        while (!stack.empty() && !cancelFlag.load())
        {
            auto dir = std::move(stack.back());
            stack.pop_back();
            std::wstring search = dir;
            if (!search.empty() && search.back() != L'\\') search += L'\\';
            std::wstring base = search;
            search += L"*";
            WIN32_FIND_DATAW fd{};
            HANDLE h = FindFirstFileExW(search.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (h == INVALID_HANDLE_VALUE) continue;
            do
            {
                if (cancelFlag.load()) break;
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                {
                    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                        stack.push_back(base + fd.cFileName);
                }
                else
                {
                    ULARGE_INTEGER sz{};
                    sz.LowPart = fd.nFileSizeLow;
                    sz.HighPart = fd.nFileSizeHigh;
                    total += sz.QuadPart;
                }
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        return total;
    }

    ImageSource FileSystemService::GetShellThumbnail(std::wstring const& path, int sizePx)
    {
        com_ptr<IShellItemImageFactory> factory;
        if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(factory.put()))))
            return nullptr;

        HBITMAP hbmp = nullptr;
        SIZE sz{ sizePx, sizePx };
        HRESULT hr = factory->GetImage(sz, SIIGBF_RESIZETOFIT | SIIGBF_BIGGERSIZEOK, &hbmp);
        if (FAILED(hr) || !hbmp)
        {
            hr = factory->GetImage(sz, SIIGBF_ICONONLY, &hbmp);
            if (FAILED(hr) || !hbmp) return nullptr;
        }

        BITMAP bm{};
        GetObjectW(hbmp, sizeof(bm), &bm);
        int w = bm.bmWidth;
        int h = bm.bmHeight;
        if (w <= 0 || h <= 0)
        {
            DeleteObject(hbmp);
            return nullptr;
        }

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h; // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        WriteableBitmap wb(w, h);
        auto pixelBuf = wb.PixelBuffer();
        uint8_t* dst = pixelBuf.data();

        HDC hdc = GetDC(nullptr);
        GetDIBits(hdc, hbmp, 0, h, dst, &bmi, DIB_RGB_COLORS);
        ReleaseDC(nullptr, hdc);
        DeleteObject(hbmp);

        // Fix opaque bitmaps where alpha channel might be all 0
        bool anyAlpha = false;
        size_t totalBytes = static_cast<size_t>(w) * h * 4;
        for (size_t i = 3; i < totalBytes; i += 4)
        {
            if (dst[i] != 0) { anyAlpha = true; break; }
        }
        if (!anyAlpha)
        {
            for (size_t i = 3; i < totalBytes; i += 4) dst[i] = 255;
        }

        wb.Invalidate();
        return wb;
    }

    bool FileSystemService::OpenItem(std::wstring const& path)
    {
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_FLAG_NO_UI;
        sei.lpVerb = L"open";
        sei.lpFile = path.c_str();
        sei.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&sei))
            return true;

        DWORD err = GetLastError();
        if (err == ERROR_NO_ASSOCIATION || err == ERROR_FILE_NOT_FOUND ||
            reinterpret_cast<INT_PTR>(sei.hInstApp) == SE_ERR_NOASSOC ||
            reinterpret_cast<INT_PTR>(sei.hInstApp) == SE_ERR_ASSOCINCOMPLETE)
        {
            return OpenWithDialog(GetActiveWindow(), path);
        }
        // Fallback: retry with default UI or OpenWithDialog for unknown file types
        if (!std::filesystem::is_directory(path))
            return OpenWithDialog(GetActiveWindow(), path);
        return false;
    }

    bool FileSystemService::OpenWithDialog(HWND hwnd, std::wstring const& path)
    {
        OPENASINFO oai{};
        oai.pcszFile = path.c_str();
        oai.oaifInFlags = OAIF_ALLOW_REGISTRATION | OAIF_EXEC;
        return SUCCEEDED(SHOpenWithDialog(hwnd, &oai));
    }

    bool FileSystemService::ShowPropertiesDialog(HWND hwnd, std::wstring const& path)
    {
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.hwnd = hwnd;
        sei.lpVerb = L"properties";
        sei.lpFile = path.c_str();
        sei.nShow = SW_SHOW;
        sei.fMask = SEE_MASK_INVOKEIDLIST;
        return ShellExecuteExW(&sei) != FALSE;
    }

    bool FileSystemService::OpenInTerminal(std::wstring const& folderPath)
    {
        std::wstring args = L"-d \"" + folderPath + L"\"";
        HINSTANCE r = ShellExecuteW(nullptr, L"open", L"wt.exe", args.c_str(), folderPath.c_str(), SW_SHOWNORMAL);
        if ((INT_PTR)r <= 32)
        {
            r = ShellExecuteW(nullptr, L"open", L"cmd.exe", nullptr, folderPath.c_str(), SW_SHOWNORMAL);
        }
        return (INT_PTR)r > 32;
    }

    bool FileSystemService::CreateNewFolder(std::wstring const& parentDir, std::wstring& outCreatedPath, bool recordUndo)
    {
        std::filesystem::path base(parentDir);
        std::wstring name = I18n::Tr(L"未命名文件夹", L"Untitled Folder");
        std::filesystem::path candidate = base / name;
        int idx = 2;
        while (std::filesystem::exists(candidate))
        {
            candidate = base / (name + L" " + std::to_wstring(idx++));
        }
        std::error_code ec;
        if (std::filesystem::create_directory(candidate, ec))
        {
            outCreatedPath = candidate.wstring();
            return true;
        }
        return false;
    }

    bool FileSystemService::CreateNewTextFile(std::wstring const& parentDir, std::wstring& outCreatedPath)
    {
        std::filesystem::path base(parentDir);
        std::wstring stem = I18n::Tr(L"新建文本文档", L"New Text Document");
        std::filesystem::path candidate = base / (stem + L".txt");
        int idx = 2;
        while (std::filesystem::exists(candidate))
        {
            candidate = base / (stem + L" " + std::to_wstring(idx++) + L".txt");
        }
        HANDLE h = CreateFileW(candidate.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE)
        {
            CloseHandle(h);
            outCreatedPath = candidate.wstring();
            return true;
        }
        return false;
    }

    bool FileSystemService::RevealInExplorer(std::wstring const& path)
    {
        std::wstring args = L"/select,\"" + path + L"\"";
        HINSTANCE r = ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
        return (INT_PTR)r > 32;
    }

    bool FileSystemService::RenameItem(std::wstring const& fullPath, std::wstring const& newName, std::wstring& outNewPath, bool recordUndo)
    {
        if (newName.empty()) return false;
        std::filesystem::path src(fullPath);
        std::filesystem::path dst = src.parent_path() / newName;
        if (src == dst) { outNewPath = fullPath; return true; }
        std::error_code ec;
        std::filesystem::rename(src, dst, ec);
        if (!ec)
        {
            outNewPath = dst.wstring();
            if (recordUndo) UndoManager::Instance().RecordRename(fullPath, outNewPath);
            return true;
        }
        return false;
    }

    bool FileSystemService::DeleteItems(HWND hwnd, std::vector<std::wstring> const& paths, bool permanent, bool recordUndo)
    {
        std::vector<std::wstring> validPaths;
        validPaths.reserve(paths.size());
        for (auto const& raw : paths)
        {
            if (raw.empty()) continue;
            std::wstring p = raw;
            std::replace(p.begin(), p.end(), L'/', L'\\');
            while (p.size() > 3 && p.back() == L'\\') p.pop_back();
            if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES)
                validPaths.push_back(std::move(p));
        }
        if (validPaths.empty()) return false;

        bool ok = false;
        bool usedFileOp = false;

        HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        bool shouldUninit = (hrCom == S_OK || hrCom == S_FALSE);
        if (SUCCEEDED(hrCom))
        {
            winrt::com_ptr<IFileOperation> fileOp;
            if (SUCCEEDED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(fileOp.put()))) && fileOp)
            {
                DWORD flags = permanent
                    ? 0u
                    : (FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOFX_RECYCLEONDELETE);
                fileOp->SetOperationFlags(flags);
                if (hwnd) fileOp->SetOwnerWindow(hwnd);

                bool addedAny = false;
                for (auto const& p : validPaths)
                {
                    winrt::com_ptr<IShellItem> item;
                    if (SUCCEEDED(SHCreateItemFromParsingName(p.c_str(), nullptr, IID_PPV_ARGS(item.put()))) && item)
                    {
                        if (SUCCEEDED(fileOp->DeleteItem(item.get(), nullptr)))
                            addedAny = true;
                    }
                }
                if (addedAny)
                {
                    usedFileOp = true;
                    HRESULT hrPerf = fileOp->PerformOperations();
                    BOOL aborted = FALSE;
                    fileOp->GetAnyOperationsAborted(&aborted);
                    ok = SUCCEEDED(hrPerf) && !aborted;
                }
            }
            if (shouldUninit) CoUninitialize();
        }

        if (!usedFileOp)
        {
            auto from = BuildDoubleNullList(validPaths);
            SHFILEOPSTRUCTW op{};
            op.hwnd = hwnd;
            op.wFunc = FO_DELETE;
            op.pFrom = from.c_str();
            op.fFlags = permanent ? 0 : (FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI);
            ok = (SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted);
        }

        if (ok && !permanent && recordUndo)
            UndoManager::Instance().RecordDeleteToRecycleBin(validPaths);
        return ok;
    }

    bool FileSystemService::CopyOrMoveItems(HWND hwnd, std::vector<std::wstring> const& sourcePaths, std::wstring const& destFolder, bool move, bool recordUndo)
    {
        if (sourcePaths.empty() || destFolder.empty()) return false;

        std::unordered_set<std::wstring> beforeNames;
        std::error_code ec;
        if (recordUndo && std::filesystem::is_directory(destFolder, ec))
        {
            for (auto const& e : std::filesystem::directory_iterator(destFolder, ec))
            {
                if (ec) break;
                std::wstring n = e.path().filename().wstring();
                std::transform(n.begin(), n.end(), n.begin(), ::towlower);
                beforeNames.insert(std::move(n));
            }
        }

        auto from = BuildDoubleNullList(sourcePaths);
        auto to = BuildDoubleNullList({ destFolder });
        SHFILEOPSTRUCTW op{};
        op.hwnd = hwnd;
        op.wFunc = move ? FO_MOVE : FO_COPY;
        op.pFrom = from.c_str();
        op.pTo = to.c_str();
        op.fFlags = FOF_ALLOWUNDO | FOF_RENAMEONCOLLISION;
        bool ok = (SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted);

        if (ok && recordUndo)
        {
            std::vector<std::pair<std::wstring, std::wstring>> pairs;
            std::vector<std::wstring> newlyCreated;
            if (std::filesystem::is_directory(destFolder, ec))
            {
                for (auto const& e : std::filesystem::directory_iterator(destFolder, ec))
                {
                    if (ec) break;
                    std::wstring n = e.path().filename().wstring();
                    std::wstring lower = n;
                    std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
                    if (!beforeNames.count(lower))
                        newlyCreated.push_back(e.path().wstring());
                }
            }

            size_t fallbackIdx = 0;
            for (auto const& src : sourcePaths)
            {
                auto expected = (std::filesystem::path(destFolder) / std::filesystem::path(src).filename()).wstring();
                std::wstring expLower = std::filesystem::path(expected).filename().wstring();
                std::transform(expLower.begin(), expLower.end(), expLower.begin(), ::towlower);

                if (!beforeNames.count(expLower) && std::filesystem::exists(expected, ec))
                {
                    pairs.emplace_back(src, expected);
                }
                else if (fallbackIdx < newlyCreated.size())
                {
                    pairs.emplace_back(src, newlyCreated[fallbackIdx++]);
                }
            }

            if (!pairs.empty())
            {
                if (move) UndoManager::Instance().RecordMove(std::move(pairs));
                else UndoManager::Instance().RecordCopy(std::move(pairs));
            }
        }
        return ok;
    }

    bool FileSystemService::DuplicateItems(HWND hwnd, std::vector<std::wstring> const& paths)
    {
        bool ok = true;
        for (auto const& p : paths)
        {
            std::filesystem::path src(p);
            auto parent = src.parent_path();
            auto stem = src.stem().wstring();
            auto ext = src.extension().wstring();
            std::filesystem::path dst = parent / (stem + I18n::Tr(L" 拷贝", L" copy") + ext);
            int idx = 2;
            while (std::filesystem::exists(dst))
                dst = parent / (stem + I18n::Tr(L" 拷贝 ", L" copy ") + std::to_wstring(idx++) + ext);
            auto from = BuildDoubleNullList({ src.wstring() });
            auto to = BuildDoubleNullList({ dst.wstring() });
            SHFILEOPSTRUCTW op{};
            op.hwnd = hwnd;
            op.wFunc = FO_COPY;
            op.pFrom = from.c_str();
            op.pTo = to.c_str();
            op.fFlags = FOF_ALLOWUNDO | FOF_SILENT;
            if (SHFileOperationW(&op) != 0) ok = false;
            else UndoManager::Instance().RecordCopy({ { src.wstring(), dst.wstring() } });
        }
        return ok;
    }

    bool FileSystemService::CompressToZip(std::vector<std::wstring> const& paths, std::wstring const& parentDir)
    {
        if (paths.empty()) return false;
        std::filesystem::path first(paths[0]);
        std::wstring zipName = (paths.size() == 1 ? first.stem().wstring() : I18n::Tr(L"归档", L"Archive")) + L".zip";
        std::filesystem::path zipPath = std::filesystem::path(parentDir) / zipName;
        int idx = 2;
        while (std::filesystem::exists(zipPath))
            zipPath = std::filesystem::path(parentDir) / ((paths.size() == 1 ? first.stem().wstring() : I18n::Tr(L"归档", L"Archive")) + L" " + std::to_wstring(idx++) + L".zip");

        std::wstring args = L"-a -c -f \"" + zipPath.wstring() + L"\"";
        for (auto const& p : paths)
        {
            args += L" \"" + std::filesystem::path(p).filename().wstring() + L"\"";
        }
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpFile = L"tar.exe";
        sei.lpParameters = args.c_str();
        sei.lpDirectory = parentDir.c_str();
        sei.nShow = SW_HIDE;
        if (ShellExecuteExW(&sei) && sei.hProcess)
        {
            WaitForSingleObject(sei.hProcess, 30000);
            CloseHandle(sei.hProcess);
            return true;
        }
        return false;
    }

    bool FileSystemService::ExtractZip(std::wstring const& zipPath)
    {
        std::atomic<bool> cancel{ false };
        return ZipService::ExtractAll(zipPath, ZipService::GetDefaultExtractDestination(zipPath), cancel);
    }

    bool FileSystemService::CopyPathsToClipboard(std::vector<std::wstring> const& paths, bool isCut)
    {
        if (paths.empty() || !OpenClipboard(nullptr)) return false;
        EmptyClipboard();

        auto list = BuildDoubleNullList(paths);
        size_t bytes = sizeof(DROPFILES) + list.size() * sizeof(wchar_t);
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
        if (!hMem) { CloseClipboard(); return false; }

        auto* df = static_cast<DROPFILES*>(GlobalLock(hMem));
        df->pFiles = sizeof(DROPFILES);
        df->fWide = TRUE;
        memcpy(reinterpret_cast<uint8_t*>(df) + sizeof(DROPFILES), list.data(), list.size() * sizeof(wchar_t));
        GlobalUnlock(hMem);
        SetClipboardData(CF_HDROP, hMem);

        UINT fmtEffect = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
        HGLOBAL hEff = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
        if (hEff)
        {
            auto* eff = static_cast<DWORD*>(GlobalLock(hEff));
            *eff = isCut ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
            GlobalUnlock(hEff);
            SetClipboardData(fmtEffect, hEff);
        }

        CloseClipboard();
        return true;
    }

    bool FileSystemService::HasClipboardFiles()
    {
        return IsClipboardFormatAvailable(CF_HDROP) != FALSE;
    }

    bool FileSystemService::PasteFromClipboard(HWND hwnd, std::wstring const& destFolder)
    {
        if (!OpenClipboard(nullptr)) return false;
        HANDLE hDrop = GetClipboardData(CF_HDROP);
        if (!hDrop) { CloseClipboard(); return false; }

        bool isMove = false;
        UINT fmtEffect = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
        if (HANDLE hEff = GetClipboardData(fmtEffect))
        {
            if (auto* eff = static_cast<DWORD*>(GlobalLock(hEff)))
            {
                isMove = (*eff & DROPEFFECT_MOVE) != 0;
                GlobalUnlock(hEff);
            }
        }

        std::vector<std::wstring> files;
        UINT count = DragQueryFileW(static_cast<HDROP>(hDrop), 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; ++i)
        {
            UINT len = DragQueryFileW(static_cast<HDROP>(hDrop), i, nullptr, 0);
            std::wstring path(len, L'\0');
            DragQueryFileW(static_cast<HDROP>(hDrop), i, path.data(), len + 1);
            files.push_back(std::move(path));
        }
        CloseClipboard();
        return CopyOrMoveItems(hwnd, files, destFolder, isMove);
    }

    void FileSystemService::CopyTextToClipboard(std::wstring const& text)
    {
        if (!OpenClipboard(nullptr)) return;
        EmptyClipboard();
        size_t bytes = (text.size() + 1) * sizeof(wchar_t);
        if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes))
        {
            memcpy(GlobalLock(h), text.c_str(), bytes);
            GlobalUnlock(h);
            SetClipboardData(CF_UNICODETEXT, h);
        }
        CloseClipboard();
    }

    // ---------------- DirectoryWatcher ----------------

    void FileSystemService::ComputeFolderStats(std::wstring const& path, std::atomic<bool> const& cancelFlag, uint64_t& outBytes, uint64_t& outItemCount)
    {
        outBytes = 0;
        outItemCount = 0;
        if (ZipService::IsZipVirtualPath(path))
        {
            ZipService::ComputeFolderStats(path, cancelFlag, outBytes, outItemCount);
            return;
        }
        std::error_code ec;
        std::vector<std::filesystem::path> stack;
        stack.push_back(path);
        while (!stack.empty() && !cancelFlag.load())
        {
            auto cur = std::move(stack.back());
            stack.pop_back();
            for (auto const& entry : std::filesystem::directory_iterator(cur, std::filesystem::directory_options::skip_permission_denied, ec))
            {
                if (cancelFlag.load()) break;
                outItemCount++;
                if (entry.is_directory(ec))
                {
                    stack.push_back(entry.path());
                }
                else if (entry.is_regular_file(ec))
                {
                    auto sz = entry.file_size(ec);
                    if (!ec) outBytes += sz;
                }
            }
        }
    }

    std::wstring FileSystemService::GetFilePermissionsSummary(std::wstring const& path)
    {
        DWORD attrs = GetFileAttributesW(path.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) return I18n::Tr(L"无法读取权限信息", L"Unable to read permissions");
        bool readOnly = (attrs & FILE_ATTRIBUTE_READONLY) != 0;
        bool hidden = (attrs & FILE_ATTRIBUTE_HIDDEN) != 0;
        bool system = (attrs & FILE_ATTRIBUTE_SYSTEM) != 0;

        wchar_t userName[256]{};
        DWORD userLen = 256;
        GetUserNameW(userName, &userLen);

        std::wstring summary = I18n::Tr(L"当前用户 (", L"Current User (");
        summary += (userLen > 1 ? userName : I18n::Tr(L"本机用户", L"Local User"));
        summary += readOnly ? I18n::Tr(L")：只读\n", L"): Read only\n") : I18n::Tr(L")：读与写\n", L"): Read & Write\n");
        summary += I18n::Tr(L"Administrators：读与写\n", L"Administrators: Read & Write\n");
        summary += I18n::Tr(L"SYSTEM：完全控制", L"SYSTEM: Full Control");
        if (hidden || system)
        {
            summary += I18n::Tr(L"\n属性：", L"\nAttributes: ");
            if (hidden) summary += I18n::Tr(L"隐藏 ", L"Hidden ");
            if (system) summary += I18n::Tr(L"系统", L"System");
        }
        return summary;
    }

    bool FileSystemService::SetFileAttributesFlags(std::wstring const& path, bool readOnly, bool hidden)
    {
        DWORD attrs = GetFileAttributesW(path.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) return false;
        if (readOnly) attrs |= FILE_ATTRIBUTE_READONLY;
        else attrs &= ~FILE_ATTRIBUTE_READONLY;
        if (hidden) attrs |= FILE_ATTRIBUTE_HIDDEN;
        else attrs &= ~FILE_ATTRIBUTE_HIDDEN;
        return SetFileAttributesW(path.c_str(), attrs) != FALSE;
    }

    bool FileSystemService::EmptyRecycleBin(HWND hwnd, bool showConfirm)
    {
        // The confirmation is always Founder's own WinUI 3 ContentDialog, so the
        // legacy Windows confirmation and progress dialogs are never shown.
        (void)showConfirm;
        DWORD flags = SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND;
        HRESULT hr = SHEmptyRecycleBinW(hwnd, nullptr, flags);
        return SUCCEEDED(hr);
    }

    uint64_t FileSystemService::GetRecycleBinItemCount()
    {
        SHQUERYRBINFO info{};
        info.cbSize = sizeof(info);
        if (FAILED(SHQueryRecycleBinW(nullptr, &info))) return 0;
        return info.i64NumItems > 0 ? static_cast<uint64_t>(info.i64NumItems) : 0;
    }

    bool FileSystemService::RestoreRecycleBinItem(HWND hwnd, std::wstring const& parsingPath)
    {
        if (parsingPath.empty()) return false;
        winrt::com_ptr<IShellItem> item;
        if (FAILED(SHCreateItemFromParsingName(parsingPath.c_str(), nullptr, IID_PPV_ARGS(item.put()))) || !item)
            return false;
        winrt::com_ptr<IContextMenu> cm;        if (FAILED(item->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(cm.put()))) || !cm)
            return false;

        HMENU hMenu = CreatePopupMenu();
        if (!hMenu) return false;
        HRESULT hr = cm->QueryContextMenu(hMenu, 0, 1, 0x7FFF, CMF_NORMAL);
        bool ok = false;
        if (SUCCEEDED(hr))
        {
            CMINVOKECOMMANDINFOEX ici{};
            ici.cbSize = sizeof(ici);
            ici.fMask = CMIC_MASK_UNICODE;
            ici.hwnd = hwnd;
            ici.lpVerb = "undelete";
            ici.lpVerbW = L"undelete";
            ici.nShow = SW_SHOWNORMAL;
            ok = SUCCEEDED(cm->InvokeCommand(reinterpret_cast<LPCMINVOKECOMMANDINFO>(&ici)));
        }
        DestroyMenu(hMenu);
        return ok;
    }

    bool FileSystemService::DeleteRecycleBinItemPermanently(HWND hwnd, std::wstring const& parsingPath)
    {
        if (parsingPath.empty()) return false;
        winrt::com_ptr<IShellItem> item;
        if (FAILED(SHCreateItemFromParsingName(parsingPath.c_str(), nullptr, IID_PPV_ARGS(item.put()))) || !item)
            return false;
        winrt::com_ptr<IContextMenu> cm;
        if (FAILED(item->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(cm.put()))) || !cm)
            return false;

        HMENU hMenu = CreatePopupMenu();
        if (!hMenu) return false;
        HRESULT hr = cm->QueryContextMenu(hMenu, 0, 1, 0x7FFF, CMF_NORMAL);
        bool ok = false;
        if (SUCCEEDED(hr))
        {
            CMINVOKECOMMANDINFOEX ici{};
            ici.cbSize = sizeof(ici);
            ici.fMask = CMIC_MASK_UNICODE;
            ici.hwnd = hwnd;
            ici.lpVerb = "delete";
            ici.lpVerbW = L"delete";
            ici.nShow = SW_SHOWNORMAL;
            ok = SUCCEEDED(cm->InvokeCommand(reinterpret_cast<LPCMINVOKECOMMANDINFO>(&ici)));
        }
        DestroyMenu(hMenu);
        return ok;
    }

    DirectoryWatcher::~DirectoryWatcher()
    {
        Stop();
    }

    void DirectoryWatcher::Stop()
    {
        m_running.store(false);
        if (m_stopEvent) SetEvent(m_stopEvent);
        if (m_thread.joinable()) m_thread.join();
        if (m_stopEvent)
        {
            CloseHandle(m_stopEvent);
            m_stopEvent = nullptr;
        }
    }

    void DirectoryWatcher::Watch(std::wstring const& path, std::function<void()> onChange)
    {
        Stop();
        if (path.empty() || path == L"THIS_PC" || path == L"RECENTS" || path == L"APPS" ||
            path.rfind(L"TAG:", 0) == 0 || path.rfind(L"founder://", 0) == 0 ||
            ZipService::IsZipVirtualPath(path))
            return;

        m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!m_stopEvent) return;
        m_running.store(true);

        m_thread = std::thread([this, path, onChange = std::move(onChange)]()
        {
            HANDLE hDir = CreateFileW(
                path.c_str(),
                FILE_LIST_DIRECTORY,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr,
                OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
                nullptr);
            if (hDir == INVALID_HANDLE_VALUE) return;

            HANDLE hIoEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!hIoEvent) { CloseHandle(hDir); return; }

            alignas(DWORD) uint8_t buffer[16384];
            // Strictly watch REAL structural changes (NO FILE_NOTIFY_CHANGE_LAST_ACCESS!) so reading thumbnails NEVER triggers a refresh loop!
            constexpr DWORD kNotifyFilter =
                FILE_NOTIFY_CHANGE_FILE_NAME |
                FILE_NOTIFY_CHANGE_DIR_NAME |
                FILE_NOTIFY_CHANGE_SIZE |
                FILE_NOTIFY_CHANGE_LAST_WRITE;

            while (m_running.load())
            {
                ResetEvent(hIoEvent);
                OVERLAPPED ov{};
                ov.hEvent = hIoEvent;
                DWORD bytesReturned = 0;

                if (!ReadDirectoryChangesW(hDir, buffer, sizeof(buffer), FALSE, kNotifyFilter, &bytesReturned, &ov, nullptr))
                    break;

                HANDLE handles[2] = { m_stopEvent, hIoEvent };
                DWORD waitRes = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                if (waitRes != WAIT_OBJECT_0 + 1 || !m_running.load())
                {
                    CancelIo(hDir);
                    break;
                }

                if (!GetOverlappedResult(hDir, &ov, &bytesReturned, FALSE) || bytesReturned == 0)
                    continue;

                // Ignore transient temp/system files (desktop.ini, ~$*, *.tmp)
                bool meaningful = false;
                auto* info = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(buffer);
                while (true)
                {
                    std::wstring fn(info->FileName, info->FileNameLength / sizeof(wchar_t));
                    std::wstring lower = fn;
                    std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
                    if (lower != L"desktop.ini" && lower != L"thumbs.db" &&
                        lower.rfind(L"~$", 0) != 0 &&
                        (lower.size() < 4 || lower.substr(lower.size() - 4) != L".tmp"))
                    {
                        meaningful = true;
                        break;
                    }
                    if (info->NextEntryOffset == 0) break;
                    info = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(reinterpret_cast<uint8_t*>(info) + info->NextEntryOffset);
                }

                if (meaningful && m_running.load())
                {
                    // 500ms debounce so rapid bursts coalesce cleanly
                    if (WaitForSingleObject(m_stopEvent, 500) == WAIT_TIMEOUT && m_running.load() && onChange)
                    {
                        onChange();
                    }
                }
            }

            CloseHandle(hIoEvent);
            CloseHandle(hDir);
        });
    }

    ItemCapabilities FileSystemService::GetItemCapabilities(std::wstring const& path)
    {
        ItemCapabilities cap{};
        if (path.empty() || path == L"THIS_PC" || path == L"RECENTS" || path == L"APPS" ||
            path.rfind(L"founder://", 0) == 0 || path.rfind(L"TAG:", 0) == 0 ||
            ZipService::IsZipVirtualPath(path))
        {
            cap.isVirtual = true;
            cap.canRename = false;
            cap.canDelete = false;
            cap.canModifyInPlace = false;
            return cap;
        }

        // Normalize path for drive root & volume check
        std::wstring norm = path;
        while (norm.size() > 3 && (norm.back() == L'\\' || norm.back() == L'/'))
            norm.pop_back();

        if ((norm.size() == 2 && iswalpha(norm[0]) && norm[1] == L':') ||
            (norm.size() == 3 && iswalpha(norm[0]) && norm[1] == L':' && (norm[2] == L'\\' || norm[2] == L'/')))
        {
            cap.isDriveRoot = true;
            cap.canRename = false;
            cap.canDelete = false;
            cap.canModifyInPlace = false;
            std::wstring root = std::wstring(1, static_cast<wchar_t>(towupper(norm[0]))) + L":\\";
            UINT dt = GetDriveTypeW(root.c_str());
            cap.canEject = (dt == DRIVE_REMOVABLE || dt == DRIVE_CDROM);
            cap.isReadOnlyVolume = (dt == DRIVE_CDROM);
            return cap;
        }

        // Check volume read-only status (e.g. mounted ISO DRIVE_CDROM or FILE_READ_ONLY_VOLUME)
        if (norm.size() >= 2 && iswalpha(norm[0]) && norm[1] == L':')
        {
            std::wstring volRoot = std::wstring(1, static_cast<wchar_t>(towupper(norm[0]))) + L":\\";
            UINT dt = GetDriveTypeW(volRoot.c_str());
            DWORD fsFlags = 0;
            bool roFlag = GetVolumeInformationW(volRoot.c_str(), nullptr, 0, nullptr, nullptr, &fsFlags, nullptr, 0)
                && ((fsFlags & FILE_READ_ONLY_VOLUME) != 0);
            if (dt == DRIVE_CDROM || roFlag)
            {
                cap.isReadOnlyVolume = true;
                cap.canRename = false;
                cap.canDelete = false;
                cap.canModifyInPlace = false;
            }
        }

        // Check protected Windows Known Folders
        static const KNOWNFOLDERID kProtectedFolders[] = {
            FOLDERID_Desktop,
            FOLDERID_Documents,
            FOLDERID_Downloads,
            FOLDERID_Pictures,
            FOLDERID_Music,
            FOLDERID_Videos,
            FOLDERID_SavedGames,
            FOLDERID_Favorites,
            FOLDERID_Contacts,
            FOLDERID_Links,
            FOLDERID_SavedSearches
        };
        for (auto const& fid : kProtectedFolders)
        {
            std::wstring kf = GetKnownFolder(fid);
            while (kf.size() > 3 && (kf.back() == L'\\' || kf.back() == L'/'))
                kf.pop_back();
            if (!kf.empty() && _wcsicmp(norm.c_str(), kf.c_str()) == 0)
            {
                cap.isProtectedKnownFolder = true;
                cap.canRename = false;
                cap.canDelete = false;
                break;
            }
        }

        // Query Shell IShellItem::GetAttributes(SFGAO_CANRENAME | SFGAO_CANDELETE)
        winrt::com_ptr<IShellItem> shellItem;
        if (SUCCEEDED(SHCreateItemFromParsingName(norm.c_str(), nullptr, IID_PPV_ARGS(shellItem.put()))) && shellItem)
        {
            SFGAOF attrs = 0;
            if (SUCCEEDED(shellItem->GetAttributes(SFGAO_CANRENAME | SFGAO_CANDELETE, &attrs)))
            {
                if ((attrs & SFGAO_CANRENAME) == 0) cap.canRename = false;
                if ((attrs & SFGAO_CANDELETE) == 0) cap.canDelete = false;
            }
        }

        return cap;
    }

    bool FileSystemService::CreateAliasShortcut(std::wstring const& targetPath, std::wstring& outCreatedPath)
    {
        outCreatedPath.clear();
        if (targetPath.empty()) return false;

        std::filesystem::path src(targetPath);
        if (!src.has_parent_path()) return false;
        std::filesystem::path parent = src.parent_path();

        bool isDir = std::filesystem::is_directory(src);
        std::wstring baseName = isDir ? src.filename().wstring() : src.stem().wstring();
        if (baseName.empty()) baseName = src.filename().wstring();
        if (baseName.empty()) return false;

        std::filesystem::path candidate = parent / (baseName + I18n::Tr(L" 替身.lnk", L" alias.lnk"));
        int counter = 2;
        std::error_code ec;
        while (std::filesystem::exists(candidate, ec))
        {
            candidate = parent / (baseName + I18n::Tr(L" 替身 ", L" alias ") + std::to_wstring(counter++) + L".lnk");
        }

        winrt::com_ptr<IShellLinkW> link;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))) || !link)
            return false;

        link->SetPath(targetPath.c_str());
        if (!isDir)
            link->SetWorkingDirectory(parent.wstring().c_str());

        winrt::com_ptr<IPersistFile> pf;
        if (FAILED(link->QueryInterface(IID_PPV_ARGS(pf.put()))) || !pf)
            return false;

        std::wstring lnkPath = candidate.wstring();
        if (FAILED(pf->Save(lnkPath.c_str(), TRUE)))
            return false;

        outCreatedPath = lnkPath;
        return true;
    }

    bool FileSystemService::EjectVolume(std::wstring const& driveRoot)
    {
        if (driveRoot.size() < 2 || !iswalpha(driveRoot[0]) || driveRoot[1] != L':')
            return false;

        wchar_t letter = static_cast<wchar_t>(towupper(driveRoot[0]));
        std::wstring root = std::wstring(1, letter) + L":\\";
        UINT driveType = GetDriveTypeW(root.c_str());

        // 1. Try Win32 DeviceIoControl lock + dismount + eject
        std::wstring devPath = L"\\\\.\\" + std::wstring(1, letter) + L":";
        HANDLE hVol = CreateFileW(
            devPath.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr);

        if (hVol == INVALID_HANDLE_VALUE)
        {
            hVol = CreateFileW(
                devPath.c_str(),
                GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr,
                OPEN_EXISTING,
                0,
                nullptr);
        }

        bool ioctlEjected = false;
        if (hVol != INVALID_HANDLE_VALUE)
        {
            DWORD bytesReturned = 0;
            DeviceIoControl(hVol, FSCTL_LOCK_VOLUME, nullptr, 0, nullptr, 0, &bytesReturned, nullptr);
            DeviceIoControl(hVol, FSCTL_DISMOUNT_VOLUME, nullptr, 0, nullptr, 0, &bytesReturned, nullptr);

            PREVENT_MEDIA_REMOVAL pmr{};
            pmr.PreventMediaRemoval = FALSE;
            DeviceIoControl(hVol, IOCTL_STORAGE_MEDIA_REMOVAL, &pmr, sizeof(pmr), nullptr, 0, &bytesReturned, nullptr);

            if (DeviceIoControl(hVol, IOCTL_STORAGE_EJECT_MEDIA, nullptr, 0, nullptr, 0, &bytesReturned, nullptr))
            {
                ioctlEjected = true;
            }
            CloseHandle(hVol);
        }

        // Check if drive actually disappeared (mounted Windows ISOs on DRIVE_CDROM often need the Shell "eject" verb!)
        auto isDriveStillPresent = [letter]() -> bool
        {
            DWORD mask = GetLogicalDrives();
            return (mask & (1u << (letter - L'A'))) != 0;
        };

        if (ioctlEjected && !isDriveStillPresent())
            return true;

        // 2. Fallback: Shell IShellFolder::GetUIObjectOf -> IContextMenu::InvokeCommand("eject")
        // This invokes Windows' exact native "Eject" verb that cleanly dismounts mounted .iso images!
        HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        bool didInit = SUCCEEDED(hrInit);
        bool shellOk = false;

        PIDLIST_ABSOLUTE pidlFull = nullptr;
        if (SUCCEEDED(SHParseDisplayName(root.c_str(), nullptr, &pidlFull, 0, nullptr)) && pidlFull)
        {
            winrt::com_ptr<IShellFolder> parentFolder;
            PCUITEMID_CHILD childPidl = nullptr;
            if (SUCCEEDED(SHBindToParent(pidlFull, IID_PPV_ARGS(parentFolder.put()), &childPidl)) && parentFolder && childPidl)
            {
                winrt::com_ptr<IContextMenu> ctxMenu;
                if (SUCCEEDED(parentFolder->GetUIObjectOf(nullptr, 1, &childPidl, IID_IContextMenu, nullptr, reinterpret_cast<void**>(ctxMenu.put()))) && ctxMenu)
                {
                    HMENU hMenu = CreatePopupMenu();
                    if (hMenu)
                    {
                        if (SUCCEEDED(ctxMenu->QueryContextMenu(hMenu, 0, 1, 0x7FFF, CMF_NORMAL)))
                        {
                            CMINVOKECOMMANDINFO ici{};
                            ici.cbSize = sizeof(ici);
                            ici.fMask = CMIC_MASK_FLAG_NO_UI;
                            ici.lpVerb = "eject";
                            ici.nShow = SW_SHOWNORMAL;
                            if (SUCCEEDED(ctxMenu->InvokeCommand(&ici)))
                            {
                                shellOk = true;
                            }
                        }
                        DestroyMenu(hMenu);
                    }
                }
            }
            CoTaskMemFree(pidlFull);
        }

        if (didInit) CoUninitialize();
        return ioctlEjected || shellOk || (driveType == DRIVE_CDROM && !isDriveStillPresent());
    }

    namespace
    {
        struct VirtDiskApi
        {
            using PFN_Open = DWORD(WINAPI*)(PVIRTUAL_STORAGE_TYPE, PCWSTR, VIRTUAL_DISK_ACCESS_MASK, OPEN_VIRTUAL_DISK_FLAG, POPEN_VIRTUAL_DISK_PARAMETERS, PHANDLE);
            using PFN_Attach = DWORD(WINAPI*)(HANDLE, PSECURITY_DESCRIPTOR, ATTACH_VIRTUAL_DISK_FLAG, ULONG, PATTACH_VIRTUAL_DISK_PARAMETERS, LPOVERLAPPED);
            using PFN_GetPhysicalPath = DWORD(WINAPI*)(HANDLE, PULONG, PWSTR);
            HMODULE module{ nullptr };
            PFN_Open open{ nullptr };
            PFN_Attach attach{ nullptr };
            PFN_GetPhysicalPath getPhysicalPath{ nullptr };

            VirtDiskApi()
            {
                module = LoadLibraryW(L"virtdisk.dll");
                if (!module) return;
                open = reinterpret_cast<PFN_Open>(GetProcAddress(module, "OpenVirtualDisk"));
                attach = reinterpret_cast<PFN_Attach>(GetProcAddress(module, "AttachVirtualDisk"));
                getPhysicalPath = reinterpret_cast<PFN_GetPhysicalPath>(GetProcAddress(module, "GetVirtualDiskPhysicalPath"));
            }
            bool Ok() const { return open && attach && getPhysicalPath; }
        };

        VirtDiskApi& GetVirtDiskApi()
        {
            static VirtDiskApi api;
            return api;
        }

        std::wstring LowerExt(std::wstring const& path)
        {
            std::wstring ext = std::filesystem::path(path).extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
            return ext;
        }

        bool GetStorageDeviceNumber(std::wstring const& devicePath, STORAGE_DEVICE_NUMBER& out)
        {
            HANDLE h = CreateFileW(devicePath.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h == INVALID_HANDLE_VALUE) return false;
            DWORD bytes = 0;
            BOOL ok = DeviceIoControl(h, IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, &out, sizeof(out), &bytes, nullptr);
            CloseHandle(h);
            return ok != FALSE;
        }

        std::wstring LetterRoot(int index)
        {
            return std::wstring(1, static_cast<wchar_t>(L'A' + index)) + L":\\";
        }

        // Finds the drive letter whose volume lives on the given physical device (e.g. \\.\PhysicalDrive5 / \\.\CdRom1).
        std::wstring FindDriveRootForPhysicalPath(std::wstring const& physicalPath)
        {
            if (physicalPath.empty()) return L"";
            STORAGE_DEVICE_NUMBER target{};
            bool haveTarget = GetStorageDeviceNumber(physicalPath, target);
            DWORD mask = GetLogicalDrives();
            for (int i = 0; i < 26; ++i)
            {
                if (!(mask & (1u << i))) continue;
                std::wstring dev = L"\\\\.\\" + std::wstring(1, static_cast<wchar_t>(L'A' + i)) + L":";
                if (_wcsicmp(dev.c_str(), physicalPath.c_str()) == 0)
                    return LetterRoot(i);
                if (!haveTarget) continue;
                STORAGE_DEVICE_NUMBER dn{};
                if (GetStorageDeviceNumber(dev, dn) &&
                    dn.DeviceType == target.DeviceType &&
                    dn.DeviceNumber == target.DeviceNumber)
                {
                    return LetterRoot(i);
                }
            }
            return L"";
        }

        std::wstring QueryVirtualDiskPhysicalPath(VirtDiskApi& api, HANDLE hDisk)
        {
            wchar_t buf[MAX_PATH]{};
            ULONG size = sizeof(buf);
            if (api.getPhysicalPath(hDisk, &size, buf) != ERROR_SUCCESS) return L"";
            return buf;
        }

        std::wstring FindNewDriveRoot(DWORD beforeMask)
        {
            DWORD now = GetLogicalDrives();
            DWORD added = now & ~beforeMask;
            // Prefer CD-ROM / removable letters (mounted ISO images appear as CD-ROM drives).
            for (int pass = 0; pass < 2; ++pass)
            {
                for (int i = 0; i < 26; ++i)
                {
                    if (!(added & (1u << i))) continue;
                    std::wstring root = LetterRoot(i);
                    UINT t = GetDriveTypeW(root.c_str());
                    if (pass == 0 && t != DRIVE_CDROM && t != DRIVE_REMOVABLE) continue;
                    return root;
                }
            }
            return L"";
        }

        std::wstring MountViaShellVerb(std::wstring const& imagePath)
        {
            DWORD before = GetLogicalDrives();
            SHELLEXECUTEINFOW sei{};
            sei.cbSize = sizeof(sei);
            sei.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
            sei.lpVerb = L"mount";
            sei.lpFile = imagePath.c_str();
            sei.nShow = SW_HIDE;
            if (!ShellExecuteExW(&sei)) return L"";
            for (int i = 0; i < 40; ++i)
            {
                std::wstring root = FindNewDriveRoot(before);
                if (!root.empty()) return root;
                Sleep(150);
            }
            return L"";
        }
    }

    bool FileSystemService::IsMountableDiskImage(std::wstring const& path)
    {
        if (path.empty()) return false;
        std::wstring ext = LowerExt(path);
        if (ext != L".iso" && ext != L".img" && ext != L".vhd" && ext != L".vhdx") return false;
        std::error_code ec;
        return std::filesystem::is_regular_file(path, ec);
    }

    std::wstring FileSystemService::MountDiskImageAndGetDriveRoot(std::wstring const& imagePath)
    {
        std::wstring ext = LowerExt(imagePath);
        bool isOptical = (ext == L".iso" || ext == L".img");
        VirtDiskApi& api = GetVirtDiskApi();
        std::wstring result;

        if (api.Ok())
        {
            VIRTUAL_STORAGE_TYPE storage{};
            storage.VendorId = GUID{ 0xec984aec, 0xa0f9, 0x47e9, { 0x90, 0x1f, 0x71, 0x41, 0x5a, 0x66, 0x34, 0x5b } }; // MICROSOFT
            storage.DeviceId = isOptical ? VIRTUAL_STORAGE_TYPE_DEVICE_ISO
                              : (ext == L".vhdx" ? VIRTUAL_STORAGE_TYPE_DEVICE_VHDX : VIRTUAL_STORAGE_TYPE_DEVICE_VHD);

            OPEN_VIRTUAL_DISK_PARAMETERS openParams{};
            openParams.Version = OPEN_VIRTUAL_DISK_VERSION_1;
            openParams.Version1.RWDepth = OPEN_VIRTUAL_DISK_RW_DEPTH_DEFAULT;

            VIRTUAL_DISK_ACCESS_MASK access = static_cast<VIRTUAL_DISK_ACCESS_MASK>(
                (isOptical ? VIRTUAL_DISK_ACCESS_ATTACH_RO : VIRTUAL_DISK_ACCESS_ATTACH_RW) | VIRTUAL_DISK_ACCESS_GET_INFO);

            HANDLE hDisk = INVALID_HANDLE_VALUE;
            DWORD err = api.open(&storage, imagePath.c_str(), access, OPEN_VIRTUAL_DISK_FLAG_NONE, &openParams, &hDisk);
            if (err != ERROR_SUCCESS && !isOptical)
            {
                // Read-only VHD/VHDX files can still be attached read-only.
                access = static_cast<VIRTUAL_DISK_ACCESS_MASK>(VIRTUAL_DISK_ACCESS_ATTACH_RO | VIRTUAL_DISK_ACCESS_GET_INFO);
                err = api.open(&storage, imagePath.c_str(), access, OPEN_VIRTUAL_DISK_FLAG_NONE, &openParams, &hDisk);
            }

            if (err == ERROR_SUCCESS && hDisk != INVALID_HANDLE_VALUE)
            {
                DWORD before = GetLogicalDrives();
                // Already attached? Then its physical device already maps to a drive letter.
                std::wstring physical = QueryVirtualDiskPhysicalPath(api, hDisk);
                if (!physical.empty())
                    result = FindDriveRootForPhysicalPath(physical);

                if (result.empty())
                {
                    ATTACH_VIRTUAL_DISK_FLAG flags = static_cast<ATTACH_VIRTUAL_DISK_FLAG>(
                        ATTACH_VIRTUAL_DISK_FLAG_PERMANENT_LIFETIME | (isOptical ? ATTACH_VIRTUAL_DISK_FLAG_READ_ONLY : 0));
                    DWORD aerr = api.attach(hDisk, nullptr, flags, 0, nullptr, nullptr);
                    if (aerr != ERROR_SUCCESS && !isOptical &&
                        (aerr == ERROR_ACCESS_DENIED || aerr == ERROR_WRITE_PROTECT))
                    {
                        flags = static_cast<ATTACH_VIRTUAL_DISK_FLAG>(ATTACH_VIRTUAL_DISK_FLAG_PERMANENT_LIFETIME | ATTACH_VIRTUAL_DISK_FLAG_READ_ONLY);
                        aerr = api.attach(hDisk, nullptr, flags, 0, nullptr, nullptr);
                    }

                    // Wait (up to ~6s) for Windows to assign the drive letter.
                    for (int i = 0; i < 40 && result.empty(); ++i)
                    {
                        physical = QueryVirtualDiskPhysicalPath(api, hDisk);
                        if (!physical.empty())
                            result = FindDriveRootForPhysicalPath(physical);
                        if (result.empty())
                            result = FindNewDriveRoot(before);
                        if (result.empty()) Sleep(150);
                    }
                }
                CloseHandle(hDisk);
            }
        }

        if (result.empty())
            result = MountViaShellVerb(imagePath);
        return result;
    }

}
