#include "pch.h"
#include "App.xaml.h"
#include "SettingsStore.h"
#include "WindowManager.h"
#include "Win11ContextMenuService.h"
#include "SystemIntegration.h"
#include "DesktopQuickLookService.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace winrt::Founder::implementation
{
    App::App()
    {
        InitializeComponent();
#if defined _DEBUG && !defined DISABLE_XAML_GENERATED_BREAK_ON_UNHANDLED_EXCEPTION
        UnhandledException([](IInspectable const&, UnhandledExceptionEventArgs const& e)
        {
            e.Handled(true);
        });
#endif
    }

    void App::OnLaunched(LaunchActivatedEventArgs const& args)
    {
        ::FounderCore::SettingsStore::Instance().Load();
        ::FounderCore::Win11ContextMenuService::Instance().WarmUpAsync();

        std::wstring cmdLine = GetCommandLineW();
        // Path-safe splitting: keeps drive roots passed as "E:\" intact (see WindowManager).
        auto argv = ::FounderCore::WindowManager::SplitCommandLinePathSafe(cmdLine);
        int argc = static_cast<int>(argv.size());
        std::wstring targetPath;
        std::wstring selectFile;
        bool backgroundLaunch = false;

        if (argc <= 1 && args)
        {
            auto launchArgs = std::wstring(args.Arguments());
            if (!launchArgs.empty())
            {
                auto extra = ::FounderCore::WindowManager::SplitCommandLinePathSafe(launchArgs);
                argv.insert(argv.end(), extra.begin(), extra.end());
                argc = static_cast<int>(argv.size());
            }
        }

        {
            for (int i = 1; i < argc; ++i)
            {
                std::wstring arg = argv[i];
                if (arg == L"--diag-menus")
                {
                    auto const& verbs = ::FounderCore::Win11ContextMenuService::Instance().GetRegisteredVerbs();
                    std::wstring logPath = L"C:\\Users\\zxs20\\founder\\diag_win11_menus.txt";
                    std::ofstream out{ std::filesystem::path(logPath), std::ios::trunc };
                    out << "Win11 modern IExplorerCommand verbs discovered: " << verbs.size() << "\n";
                    for (size_t k = 0; k < verbs.size() && k < 60; ++k)
                    {
                        auto toU8 = [](std::wstring const& w) {
                            if (w.empty()) return std::string();
                            int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
                            std::string s(n, '\0');
                            WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
                            return s;
                        };
                        out << "  [" << toU8(verbs[k].itemType) << "] " << toU8(verbs[k].packageName) << " -> " << toU8(verbs[k].clsidStr) << "\n";
                    }
                    Exit();
                    return;
                }
                else if (_wcsicmp(arg.c_str(), L"--background") == 0 || _wcsicmp(arg.c_str(), L"/background") == 0)
                {
                    backgroundLaunch = true;
                }
                else if (arg == L"--select" && i + 1 < argc)
                {
                    selectFile = ::FounderCore::WindowManager::NormalizeLaunchPathArg(argv[++i]);
                }
                else if (arg.rfind(L"/select,", 0) == 0)
                {
                    selectFile = ::FounderCore::WindowManager::NormalizeLaunchPathArg(arg.substr(8));
                }
                else if (!arg.empty() && arg[0] != L'-' &&
                         !(arg[0] == L'/' && !::FounderCore::WindowManager::IsKnownLaunchToken(arg)))
                {
                    // Invalid garbage (e.g. a lone '"') normalizes to empty and is ignored,
                    // so Founder never opens a blank window titled '"'.
                    std::wstring normalized = ::FounderCore::WindowManager::NormalizeLaunchPathArg(arg);
                    if (!normalized.empty())
                        targetPath = normalized;
                }
            }
        }

        if (backgroundLaunch)
        {
            // Silent login autostart: never pop a window, and never wake an existing instance.
            if (::FounderCore::WindowManager::IsPrimaryInstanceRunning())
            {
                Exit();
                return;
            }
            if (!::FounderCore::SystemIntegration::IsDefaultFileManager())
            {
                Exit();
                return;
            }
            // Trayless background residency: no MainWindow, no tray icon; only desktop Space Quick Look.
            ::FounderCore::WindowManager::Instance().StartSingleInstanceServer();
            ::FounderCore::SystemIntegration::SyncDesktopQuickLook();
            return;
        }

        // If another Founder instance is already running, forward the request and exit cleanly
        if (::FounderCore::WindowManager::TryForwardToExistingInstance(targetPath, selectFile))
        {
            Exit();
            return;
        }

        ::FounderCore::WindowManager::Instance().StartSingleInstanceServer();
        ::FounderCore::WindowManager::Instance().OpenFolderOrSelect(targetPath, selectFile, false);

        // If Founder is the default file manager, desktop Space Quick Look is active right away.
        ::FounderCore::SystemIntegration::SyncDesktopQuickLook();
    }
}
