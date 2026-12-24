#pragma once
#include <string>
#include <vector>
#include <functional>
#include <thread>
#include <atomic>
#include <winrt/Founder.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Windowing.h>
#include <memory>

namespace FounderCore
{
    class WindowManager
    {
    public:
        static WindowManager& Instance();

        // Apply embedded Founder.ico (resource ID 101) to any top-level window
        static void ApplyAppIcon(HWND hwnd, winrt::Microsoft::UI::Windowing::AppWindow const& appWin);

        // Single-instance forwarding via Named Pipe
        static bool TryForwardToExistingInstance(std::wstring const& folderPath, std::wstring const& selectFile);
        // True if a primary Founder instance is listening (does not send any activation request).
        static bool IsPrimaryInstanceRunning();

        // Command-line / activation path arguments (drive roots like E:\ included)
        static std::vector<std::wstring> SplitCommandLinePathSafe(std::wstring const& cmdLine);
        static std::wstring NormalizeLaunchPathArg(std::wstring arg);
        static bool IsKnownLaunchToken(std::wstring const& arg);
        void StartSingleInstanceServer();
        void StopSingleInstanceServer();

        // Multi-window Finder mental model (independent windows + folder deduplication)
        winrt::Founder::MainWindow CreateNewWindow(std::wstring const& initialPath = L"", std::wstring const& selectFile = L"");
        void OpenFolderOrSelect(std::wstring const& folderPath, std::wstring const& selectFile, bool forceNewWindow);
        void RegisterMainWindow(winrt::Founder::MainWindow const& win);
        void UnregisterMainWindow(winrt::Founder::MainWindow const& win);
        void SetActiveMainWindow(winrt::Founder::MainWindow const& win);
        winrt::Founder::MainWindow ActiveMainWindow() const { return m_activeMain; }
        void RefreshAllMainWindows();
        void ApplyLocalizationAllWindows();

        // Singleton Quick Look floating panel (tracks active MainWindow's selection)
        void ToggleQuickLook(std::wstring const& filePath, std::function<void(int)> onStepCallback, std::optional<RECT> originRect = std::nullopt, bool fromDesktop = false);
        void UpdateQuickLookIfOpen(std::wstring const& filePath);
        void CloseQuickLook();
        bool IsQuickLookOpen() const;
        bool IsQuickLookOpenAtomic() const { return m_quickLookOpen.load(); }
        HWND GetQuickLookHwnd() const { return m_quickLookHwnd.load(); }
        void BringQuickLookToForeground();

        // Trayless silent background residency (tied to "Set as Windows default file manager").
        bool IsBackgroundResident() const;
        // Creates the Quick Look window hidden so the WinUI message loop stays alive with zero visible windows.
        void EnsureBackgroundKeepAlive();
        // Exits the app if nothing visible is open and background residency is off.
        void ExitIfIdleAndNotResident();

        // Independent Settings window (Founder 设置)
        void ShowSettingsWindow();
        void OnSettingsWindowClosed();

        // Independent Get Info floating inspector(s)
        void ShowGetInfoWindow(std::wstring const& filePath);
        void ShowGetInfoWindows(std::vector<std::wstring> const& filePaths);

    private:
        WindowManager() = default;
        void CheckAllWindowsClosed();
        bool HasVisibleWindows() const;
        void OnGetInfoWindowClosed(winrt::Founder::GetInfoWindow const& win);
        static std::wstring NormalizePathForMatch(std::wstring path);

        std::vector<winrt::Founder::MainWindow> m_mainWindows;
        std::vector<winrt::Founder::GetInfoWindow> m_infoWindows;
        winrt::Founder::MainWindow m_activeMain{ nullptr };
        winrt::Founder::QuickLookWindow m_quickLook{ nullptr };
        std::atomic<HWND> m_quickLookHwnd{ nullptr };
        std::atomic<bool> m_quickLookOpen{ false };
        winrt::Founder::SettingsWindow m_settings{ nullptr };
        winrt::Microsoft::UI::Dispatching::DispatcherQueue m_uiQueue{ nullptr };
        std::atomic<bool> m_pipeRunning{ false };
        std::thread m_pipeThread;
    };
}
