#include "pch.h"
#include "App.xaml.h"
#include "SettingsStore.h"
#include "WindowManager.h"
#include "Win11ContextMenuService.h"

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

    void App::OnLaunched(LaunchActivatedEventArgs const&)
    {
        ::FounderCore::SettingsStore::Instance().Load();
        ::FounderCore::Win11ContextMenuService::Instance().WarmUpAsync();

        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        std::wstring targetPath;
        std::wstring selectFile;

        if (argv)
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
                    LocalFree(argv);
                    Exit();
                    return;
                }
                else if (arg == L"--select" && i + 1 < argc)
                {
                    selectFile = argv[++i];
                }
                else if (arg.rfind(L"/select,", 0) == 0)
                {
                    selectFile = arg.substr(8);
                    if (selectFile.size() >= 2 && selectFile.front() == L'"' && selectFile.back() == L'"')
                        selectFile = selectFile.substr(1, selectFile.size() - 2);
                }
                else if (!arg.empty() && arg[0] != L'-' && arg[0] != L'/')
                {
                    targetPath = arg;
                }
            }
            LocalFree(argv);
        }

        // If another Founder instance is already running, forward the request and exit cleanly
        if (::FounderCore::WindowManager::TryForwardToExistingInstance(targetPath, selectFile))
        {
            Exit();
            return;
        }

        ::FounderCore::WindowManager::Instance().StartSingleInstanceServer();
        ::FounderCore::WindowManager::Instance().OpenFolderOrSelect(targetPath, selectFile, false);
    }
}
