#include "pch.h"
#include "UndoManager.h"
#include "I18n.h"
#include "FileSystemService.h"
#include <sddl.h>

namespace FounderCore
{
    namespace
    {
        std::wstring GetCurrentUserSidString()
        {
            HANDLE token = nullptr;
            if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
                return {};

            DWORD size = 0;
            GetTokenInformation(token, TokenUser, nullptr, 0, &size);
            std::vector<uint8_t> buf(size);
            std::wstring sidStr;
            if (size > 0 && GetTokenInformation(token, TokenUser, buf.data(), size, &size))
            {
                auto* tu = reinterpret_cast<TOKEN_USER*>(buf.data());
                LPWSTR rawSid = nullptr;
                if (ConvertSidToStringSidW(tu->User.Sid, &rawSid) && rawSid)
                {
                    sidStr = rawSid;
                    LocalFree(rawSid);
                }
            }
            CloseHandle(token);
            return sidStr;
        }

        std::wstring NormalizePathLower(std::wstring p)
        {
            while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/'))
                p.pop_back();
            std::transform(p.begin(), p.end(), p.begin(), ::towlower);
            return p;
        }

        // Parse Windows 10/11 Recycle Bin $I metadata file to extract original path & delete timestamp
        bool ParseRecycleBinInfoFile(std::filesystem::path const& iFile, std::wstring& outOriginalPath, int64_t& outDeleteTime)
        {
            std::ifstream f(iFile, std::ios::binary);
            if (!f.is_open()) return false;

            int64_t version = 0;
            int64_t fileSize = 0;
            int64_t deleteTime = 0;
            f.read(reinterpret_cast<char*>(&version), 8);
            f.read(reinterpret_cast<char*>(&fileSize), 8);
            f.read(reinterpret_cast<char*>(&deleteTime), 8);
            if (!f) return false;

            outDeleteTime = deleteTime;
            if (version == 2)
            {
                uint32_t pathChars = 0;
                f.read(reinterpret_cast<char*>(&pathChars), 4);
                if (!f || pathChars == 0 || pathChars > 32768) return false;
                std::wstring path(pathChars, L'\0');
                f.read(reinterpret_cast<char*>(path.data()), static_cast<std::streamsize>(pathChars * sizeof(wchar_t)));
                while (!path.empty() && path.back() == L'\0') path.pop_back();
                outOriginalPath = std::move(path);
                return !outOriginalPath.empty();
            }
            else if (version == 1)
            {
                std::wstring path(260, L'\0');
                f.read(reinterpret_cast<char*>(path.data()), 260 * sizeof(wchar_t));
                size_t nul = path.find(L'\0');
                if (nul != std::wstring::npos) path.resize(nul);
                outOriginalPath = std::move(path);
                return !outOriginalPath.empty();
            }
            return false;
        }

        bool MovePathDirect(std::wstring const& src, std::wstring const& dst)
        {
            std::error_code ec;
            auto parent = std::filesystem::path(dst).parent_path();
            if (!parent.empty() && !std::filesystem::exists(parent, ec))
                std::filesystem::create_directories(parent, ec);

            if (MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_COPY_ALLOWED))
            {
                SHChangeNotify(SHCNE_RENAMEITEM, SHCNF_PATHW, src.c_str(), dst.c_str());
                return true;
            }
            return false;
        }
    }

    UndoManager& UndoManager::Instance()
    {
        static UndoManager inst;
        return inst;
    }

    void UndoManager::PushUndo(UndoAction action)
    {
        if (action.items.empty()) return;
        std::lock_guard<std::mutex> lock(m_mutex);
        m_undoStack.push_back(std::move(action));
        if (m_undoStack.size() > kMaxHistory)
            m_undoStack.erase(m_undoStack.begin());
        m_redoStack.clear();
    }

    void UndoManager::RecordMove(std::vector<std::pair<std::wstring, std::wstring>> pairs)
    {
        PushUndo(UndoAction{ UndoOpType::Move, std::move(pairs) });
    }

    void UndoManager::RecordCopy(std::vector<std::pair<std::wstring, std::wstring>> pairs)
    {
        PushUndo(UndoAction{ UndoOpType::Copy, std::move(pairs) });
    }

    void UndoManager::RecordRename(std::wstring const& oldPath, std::wstring const& newPath)
    {
        PushUndo(UndoAction{ UndoOpType::Rename, { { oldPath, newPath } } });
    }

    void UndoManager::RecordDeleteToRecycleBin(std::vector<std::wstring> const& originalPaths)
    {
        UndoAction act;
        act.type = UndoOpType::Delete;
        for (auto const& p : originalPaths)
            act.items.emplace_back(p, L"");
        PushUndo(std::move(act));
    }

    void UndoManager::RecordNewFolder(std::wstring const& createdPath)
    {
        PushUndo(UndoAction{ UndoOpType::NewFolder, { { createdPath, L"" } } });
    }

    bool UndoManager::CanUndo() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return !m_undoStack.empty();
    }

    bool UndoManager::CanRedo() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return !m_redoStack.empty();
    }

    std::wstring UndoManager::OpDisplayName(UndoOpType type)
    {
        switch (type)
        {
        case UndoOpType::Move: return I18n::Tr(L"移动", L"Move");
        case UndoOpType::Copy: return I18n::Tr(L"拷贝", L"Copy");
        case UndoOpType::Rename: return I18n::Tr(L"重命名", L"Rename");
        case UndoOpType::Delete: return I18n::Tr(L"删除", L"Delete");
        case UndoOpType::NewFolder: return I18n::Tr(L"新建文件夹", L"New Folder");
        }
        return I18n::Tr(L"操作", L"Action");
    }

    std::wstring UndoManager::UndoMenuLabel() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_undoStack.empty()) return I18n::Tr(L"撤销", L"Undo");
        return I18n::IsChinese() ? (L"撤销" + OpDisplayName(m_undoStack.back().type)) : (L"Undo " + OpDisplayName(m_undoStack.back().type));
    }

    std::wstring UndoManager::RedoMenuLabel() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_redoStack.empty()) return I18n::Tr(L"重做", L"Redo");
        return I18n::IsChinese() ? (L"重做" + OpDisplayName(m_redoStack.back().type)) : (L"Redo " + OpDisplayName(m_redoStack.back().type));
    }

    void UndoManager::Clear()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_undoStack.clear();
        m_redoStack.clear();
    }

    bool UndoManager::RestoreFromRecycleBinByOriginalPath(std::wstring const& originalPath)
    {
        if (originalPath.size() < 3 || originalPath[1] != L':') return false;
        std::wstring sid = GetCurrentUserSidString();
        if (sid.empty()) return false;

        std::wstring rootDrive = originalPath.substr(0, 3);
        std::filesystem::path binDir = std::filesystem::path(rootDrive) / L"$Recycle.Bin" / sid;
        std::error_code ec;
        if (!std::filesystem::exists(binDir, ec)) return false;

        std::wstring targetLower = NormalizePathLower(originalPath);
        std::filesystem::path bestI;
        std::filesystem::path bestR;
        int64_t bestTime = -1;

        for (auto const& entry : std::filesystem::directory_iterator(binDir, ec))
        {
            if (ec) break;
            std::wstring fname = entry.path().filename().wstring();
            if (fname.size() <= 2 || fname[0] != L'$' || (fname[1] != L'I' && fname[1] != L'i'))
                continue;

            std::wstring parsedOrig;
            int64_t delTime = 0;
            if (!ParseRecycleBinInfoFile(entry.path(), parsedOrig, delTime))
                continue;

            if (NormalizePathLower(parsedOrig) == targetLower)
            {
                std::wstring rName = L"$R" + fname.substr(2);
                std::filesystem::path rPath = binDir / rName;
                if (std::filesystem::exists(rPath, ec) && delTime >= bestTime)
                {
                    bestTime = delTime;
                    bestI = entry.path();
                    bestR = rPath;
                }
            }
        }

        if (bestR.empty()) return false;
        if (std::filesystem::exists(originalPath, ec)) return false;

        if (MovePathDirect(bestR.wstring(), originalPath))
        {
            DeleteFileW(bestI.c_str());
            SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW, std::filesystem::path(originalPath).parent_path().c_str(), nullptr);
            return true;
        }
        return false;
    }

    bool UndoManager::Undo(HWND hwnd)
    {
        UndoAction act;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_undoStack.empty()) return false;
            act = std::move(m_undoStack.back());
            m_undoStack.pop_back();
        }

        bool anyOk = false;
        std::error_code ec;

        switch (act.type)
        {
        case UndoOpType::Move:
        case UndoOpType::Rename:
            for (auto it = act.items.rbegin(); it != act.items.rend(); ++it)
            {
                if (std::filesystem::exists(it->second, ec) && !std::filesystem::exists(it->first, ec))
                {
                    if (MovePathDirect(it->second, it->first)) anyOk = true;
                }
            }
            break;

        case UndoOpType::Copy:
        {
            std::vector<std::wstring> toDelete;
            for (auto const& kv : act.items)
            {
                if (std::filesystem::exists(kv.second, ec))
                    toDelete.push_back(kv.second);
            }
            if (!toDelete.empty())
                anyOk = FileSystemService::DeleteItems(hwnd, toDelete, false, false);
            break;
        }

        case UndoOpType::Delete:
            for (auto it = act.items.rbegin(); it != act.items.rend(); ++it)
            {
                if (RestoreFromRecycleBinByOriginalPath(it->first))
                    anyOk = true;
            }
            break;

        case UndoOpType::NewFolder:
            for (auto const& kv : act.items)
            {
                if (std::filesystem::is_directory(kv.first, ec) && std::filesystem::is_empty(kv.first, ec))
                {
                    if (std::filesystem::remove(kv.first, ec)) anyOk = true;
                }
            }
            break;
        }

        if (anyOk)
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_redoStack.push_back(std::move(act));
        }
        return anyOk;
    }

    bool UndoManager::Redo(HWND hwnd)
    {
        UndoAction act;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_redoStack.empty()) return false;
            act = std::move(m_redoStack.back());
            m_redoStack.pop_back();
        }

        bool anyOk = false;
        std::error_code ec;

        switch (act.type)
        {
        case UndoOpType::Move:
        case UndoOpType::Rename:
            for (auto const& kv : act.items)
            {
                if (std::filesystem::exists(kv.first, ec) && !std::filesystem::exists(kv.second, ec))
                {
                    if (MovePathDirect(kv.first, kv.second)) anyOk = true;
                }
            }
            break;

        case UndoOpType::Copy:
            for (auto const& kv : act.items)
            {
                if (std::filesystem::exists(kv.first, ec) && !std::filesystem::exists(kv.second, ec))
                {
                    auto destDir = std::filesystem::path(kv.second).parent_path().wstring();
                    if (FileSystemService::CopyOrMoveItems(hwnd, { kv.first }, destDir, false, false))
                        anyOk = true;
                }
            }
            break;

        case UndoOpType::Delete:
        {
            std::vector<std::wstring> toDelete;
            for (auto const& kv : act.items)
            {
                if (std::filesystem::exists(kv.first, ec))
                    toDelete.push_back(kv.first);
            }
            if (!toDelete.empty())
                anyOk = FileSystemService::DeleteItems(hwnd, toDelete, false, false);
            break;
        }

        case UndoOpType::NewFolder:
            for (auto const& kv : act.items)
            {
                if (!std::filesystem::exists(kv.first, ec))
                {
                    if (std::filesystem::create_directory(kv.first, ec)) anyOk = true;
                }
            }
            break;
        }

        if (anyOk)
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_undoStack.push_back(std::move(act));
        }
        return anyOk;
    }
}
