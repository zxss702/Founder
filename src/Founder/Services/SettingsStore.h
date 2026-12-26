#pragma once
#include <string>
#include <vector>
#include <unordered_map>
#include <functional>

namespace FounderCore
{
    struct TagDefinition
    {
        std::wstring name;
        std::wstring colorHex;
        bool showInSidebar{ true };
        bool isFavorite{ true };
    };

    struct AppSettings
    {
        std::wstring language{ L"auto" }; // "auto", "en-US", "zh-CN"
        std::wstring newWindowFolder; // Empty = User Home; "THIS_PC", "DESKTOP", "DOWNLOADS", "DOCUMENTS", "RECENTS"
        bool showFileExtensions{ true };
        bool showHiddenFiles{ false };
        bool showDotFiles{ false };
        double sidebarWidth{ 216.0 };
        double windowWidth{ 1120.0 };
        double windowHeight{ 700.0 };
        bool showColModified{ true };
        bool showColCreated{ false };
        bool showColSize{ true };
        bool showColKind{ true };
        bool showColTags{ false };
        bool showPathBar{ false };   // macOS Finder default: clean full-height content area
        int lastViewMode{ 0 };       // 0=Icon, 1=List, 2=Column, 3=Gallery (auto-persisted on manual switch)
        int lastSortColumn{ 0 };     // 0=Name, 1=Modified, 2=Size, 3=Kind, 4=App, 5=Accessed, 6=Added, 7=Created, 8=Tags
        bool lastSortAsc{ true };

        // Advanced (macOS Finder Advanced Settings)
        bool warnOnExtensionChange{ true };
        bool warnBeforeEmptyTrash{ true };
        bool keepFoldersOnTop{ true };
        int searchScope{ 1 }; // 0=This PC, 1=Current Folder, 2=Previous Scope

        // Tags
        bool tintFoldersByTag{ false };

        // Sidebar visibility (matching macOS Finder Sidebar Settings)
        bool showFavoritesSection{ true };
        bool showLocationsSection{ true };
        bool showTagsSection{ true };
        bool showRecents{ true };
        bool showApplications{ false };
        bool showDesktop{ true };
        bool showDownloads{ true };
        bool showDocuments{ true };
        bool showPictures{ true };
        bool showMusic{ true };
        bool showVideos{ true };
        bool showHome{ true };
        bool showThisPC{ true };
        bool showLocalDisks{ true };
        bool showExternalDisks{ true };
        bool showNetwork{ true };
        bool showRecycleBin{ true };

        bool enableWinEHotkey{ false };

        std::vector<std::wstring> pinnedFolders;
        std::vector<std::wstring> sidebarFavoritesOrder; // Custom drag-reordered sidebar item keys
    };

    // macOS Finder-style per-folder view & sort memory.
    // A field is only set when the user explicitly changed it in that folder;
    // unset fields fall back to the global defaults (lastViewMode / lastSortColumn / lastSortAsc).
    struct FolderViewPrefs
    {
        std::optional<int> viewMode;      // 0=Icon, 1=List, 2=Column, 3=Gallery
        std::optional<int> sortColumn;    // same numbering as AppSettings::lastSortColumn
        std::optional<bool> sortAscending;
        uint64_t lastUsed{ 0 };           // FILETIME ticks, used for LRU trimming

        bool Empty() const { return !viewMode && !sortColumn && !sortAscending; }
    };

    struct EffectiveFolderView
    {
        int viewMode{ 0 };
        int sortColumn{ 0 };
        bool sortAscending{ true };
    };

    class SettingsStore
    {
    public:
        static SettingsStore& Instance();

        void Load();
        void Save() const;

        AppSettings& Get() { return m_settings; }
        AppSettings const& Get() const { return m_settings; }

        // Custom Tag Management
        std::vector<TagDefinition> const& TagDefinitions() const { return m_tagDefs; }
        std::vector<TagDefinition> GetFavoriteTags() const;
        void AddTag(std::wstring const& name, std::wstring const& colorHex, bool showInSidebar = true, bool isFavorite = true);
        void UpdateTag(size_t index, std::wstring const& newName, std::wstring const& newColorHex, bool showInSidebar, bool isFavorite);
        void RemoveTag(size_t index);
        void SetTagShowInSidebar(size_t index, bool show);
        void SetTagFavorite(size_t index, bool fav);
        void AddFavoriteTag(std::wstring const& tagName);
        void RemoveFavoriteTag(std::wstring const& tagName);
        bool IsFavoriteTag(std::wstring const& tagName) const;

        // Authentic macOS Finder multi-tag API (each file/folder can hold multiple tags)
        std::vector<std::wstring> GetTagsForPath(std::wstring const& path) const;
        bool PathHasTag(std::wstring const& path, std::wstring const& tagName) const;
        void AddTagToPath(std::wstring const& path, std::wstring const& tagName);
        void RemoveTagFromPath(std::wstring const& path, std::wstring const& tagName);
        void ToggleTagForPath(std::wstring const& path, std::wstring const& tagName);
        void ClearTagsForPath(std::wstring const& path);
        bool RenameTag(std::wstring const& oldName, std::wstring const& newName);
        bool UpdateTagColor(std::wstring const& tagName, std::wstring const& newColorHex);
        bool RemoveTagByName(std::wstring const& tagName);
        bool SetTagShowInSidebarByName(std::wstring const& tagName, bool show);

        // Legacy single-tag compatibility helpers
        std::wstring GetTagForPath(std::wstring const& path) const;
        std::wstring GetTagColorHex(std::wstring const& tagName) const;
        void SetTagForPath(std::wstring const& path, std::wstring const& tagName); // empty clears
        std::vector<std::wstring> GetPathsWithTag(std::wstring const& tagName) const;

        // Pinned folders & sidebar order
        void PinFolder(std::wstring const& path);
        void UnpinFolder(std::wstring const& path);
        bool IsPinned(std::wstring const& path) const;
        void SetSidebarFavoritesOrder(std::vector<std::wstring> order);
        void ReorderTagDefinitions(std::vector<std::wstring> const& orderedNames);

        // Per-folder view & sort memory (persisted in folder_views.txt next to settings.ini)
        static std::wstring NormalizeFolderPrefsKey(std::wstring path);
        EffectiveFolderView ResolveFolderView(std::wstring const& path) const;
        bool HasFolderViewPrefs(std::wstring const& path) const;
        void RememberFolderViewMode(std::wstring const& path, int viewMode);
        void RememberFolderSort(std::wstring const& path, int sortColumn, bool sortAscending);
        void ClearFolderViewPrefs(std::wstring const& path);
        void SetGlobalViewSortDefaults(int viewMode, int sortColumn, bool sortAscending);
        size_t FolderViewPrefsCount() const { return m_folderViewPrefs.size(); }

        // Change notification
        void NotifyChanged();
        size_t Subscribe(std::function<void()> cb);
        void Unsubscribe(size_t id);

    private:
        SettingsStore();
        std::wstring GetConfigDir() const;
        static std::wstring NormalizeKey(std::wstring path);

        AppSettings m_settings;
        std::vector<TagDefinition> m_tagDefs;
        std::vector<std::wstring> m_favoriteTagNames;
        std::unordered_map<std::wstring, std::vector<std::wstring>> m_pathToTags;
        std::unordered_map<std::wstring, std::wstring> m_keyToOrigPath;
        std::unordered_map<std::wstring, FolderViewPrefs> m_folderViewPrefs;
        std::unordered_map<std::wstring, std::wstring> m_folderKeyToOrigPath;
        void LoadFolderViewPrefs();
        void SaveFolderViewPrefs() const;
        void TrimFolderViewPrefs();
        std::unordered_map<size_t, std::function<void()>> m_listeners;
        size_t m_nextListenerId{ 1 };
    };
}
