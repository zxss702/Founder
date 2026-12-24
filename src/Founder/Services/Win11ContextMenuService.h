#pragma once
#include <string>
#include <vector>
#include <memory>
#include <windows.h>
#include <shobjidl.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>

namespace FounderCore
{
    struct ModernMenuCommand
    {
        std::wstring title;
        std::wstring iconSpec;
        bool isDisabled{ false };
        bool isSeparator{ false };
        winrt::com_ptr<IExplorerCommand> command;
        std::vector<ModernMenuCommand> subCommands;
    };

    struct RegisteredModernVerb
    {
        std::wstring itemType; // "*", "Directory", "Directory\Background", ".txt", etc.
        std::wstring clsidStr;
        std::wstring packageName;
    };

    class Win11ContextMenuService
    {
    public:
        static Win11ContextMenuService& Instance();
        void WarmUpAsync();

        // Populate WinUI MenuFlyout with ONLY Win11 modern top-level IExplorerCommand entries (separated by a separator)
        void AppendModernCommandsToFlyout(
            winrt::Microsoft::UI::Xaml::Controls::MenuFlyout const& flyout,
            std::vector<std::wstring> const& selectedPaths,
            bool isBackgroundClick,
            std::wstring const& currentFolderPath);

        // Diagnostic helper: return discovered Win11 modern verb count and sample names
        std::vector<RegisteredModernVerb> const& GetRegisteredVerbs();

    private:
        Win11ContextMenuService() = default;
        void EnsureCatalogLoaded();
        void ScanAppxManifests();
        void ScanRegistryExplorerCommandHandlers();

        std::vector<ModernMenuCommand> QueryCommandsForSelection(
            std::vector<std::wstring> const& selectedPaths,
            bool isBackgroundClick,
            std::wstring const& currentFolderPath,
            winrt::com_ptr<IShellItemArray>& outShellItemArray);

        static winrt::com_ptr<IShellItemArray> CreateShellItemArrayFromPaths(std::vector<std::wstring> const& paths);
        static bool VerbMatchesSelection(std::wstring const& verbItemType, std::vector<std::wstring> const& paths, bool isBackground, bool allDirs);
        static winrt::Microsoft::UI::Xaml::Controls::IconElement TryLoadIconElement(std::wstring const& iconSpec);

        bool m_catalogLoaded{ false };
        std::mutex m_mutex;
        std::vector<RegisteredModernVerb> m_verbs;
    };
}
