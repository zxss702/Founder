#pragma once
#include <string>
#include <vector>
#include <utility>
#include <mutex>
#include <windows.h>

namespace FounderCore
{
    enum class UndoOpType
    {
        Move,
        Copy,
        Rename,
        Delete,
        NewFolder
    };

    struct UndoAction
    {
        UndoOpType type{ UndoOpType::Move };
        // For Move/Copy/Rename: pair<sourcePath, destPath>
        // For Delete: pair<originalPath, L"">
        // For NewFolder: pair<createdFolderPath, L"">
        std::vector<std::pair<std::wstring, std::wstring>> items;
    };

    class UndoManager
    {
    public:
        static UndoManager& Instance();

        void RecordMove(std::vector<std::pair<std::wstring, std::wstring>> pairs);
        void RecordCopy(std::vector<std::pair<std::wstring, std::wstring>> pairs);
        void RecordRename(std::wstring const& oldPath, std::wstring const& newPath);
        void RecordDeleteToRecycleBin(std::vector<std::wstring> const& originalPaths);
        void RecordNewFolder(std::wstring const& createdPath);

        bool CanUndo() const;
        bool CanRedo() const;
        std::wstring UndoMenuLabel() const;
        std::wstring RedoMenuLabel() const;

        bool Undo(HWND hwnd);
        bool Redo(HWND hwnd);

        void Clear();

    private:
        UndoManager() = default;
        void PushUndo(UndoAction action);
        static std::wstring OpDisplayName(UndoOpType type);
        static bool RestoreFromRecycleBinByOriginalPath(std::wstring const& originalPath);

        mutable std::mutex m_mutex;
        std::vector<UndoAction> m_undoStack;
        std::vector<UndoAction> m_redoStack;
        static constexpr size_t kMaxHistory = 50;
    };
}
