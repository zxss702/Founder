#include "pch.h"
#include "WindowManager.h"
#include "SettingsStore.h"
#include "FileSystemService.h"
#include "MainWindow.xaml.h"
#include "SettingsWindow.xaml.h"
#include "GetInfoWindow.xaml.h"
#include "QuickLookWindow.xaml.h"
#include <winrt/Microsoft.UI.Interop.h>

namespace FounderCore
{
    namespace
    {
        constexpr const wchar_t* kPipeName = L"\\\\.\\pipe\\FounderSingleInstancePipe_v1";
        constexpr UINT kAppIconResourceId = 101;
    }

    WindowManager& WindowManager::Instance()
    {
        static WindowManager inst;
        return inst;
    }

    void WindowManager::ApplyAppIcon(HWND hwnd, winrt::Microsoft::UI::Windowing::AppWindow const& appWin)
    {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        HICON hBig = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(kAppIconResourceId), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR | LR_SHARED));
        HICON hSmall = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(kAppIconResourceId), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR | LR_SHARED));
        if (hwnd)
        {
            if (hBig) SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hBig));
            if (hSmall) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hSmall));
        }
        if (appWin && hBig)
        {
            try
            {
                auto iconId = winrt::Microsoft::UI::GetIconIdFromIcon(hBig);
                appWin.SetIcon(iconId);
            }
            catch (...) {}
        }
    }

    std::wstring WindowManager::NormalizePathForMatch(std::wstring path)
    {
        std::transform(path.begin(), path.end(), path.begin(), ::towlower);
        while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/'))
            path.pop_back();
        return path;
    }

    bool WindowManager::TryForwardToExistingInstance(std::wstring const& folderPath, std::wstring const& selectFile)
    {
        HANDLE hPipe = CreateFileW(kPipeName, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hPipe == INVALID_HANDLE_VALUE) return false;

        std::wstring payload = folderPath + L"|" + selectFile;
        DWORD written = 0;
        WriteFile(hPipe, payload.data(), static_cast<DWORD>(payload.size() * sizeof(wchar_t)), &written, nullptr);
        CloseHandle(hPipe);
        return true;
    }

    void WindowManager::StartSingleInstanceServer()
    {
        if (m_pipeRunning.exchange(true)) return;
        m_uiQueue = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();

        m_pipeThread = std::thread([this]()
        {
            while (m_pipeRunning.load())
            {
                HANDLE hPipe = CreateNamedPipeW(
                    kPipeName,
                    PIPE_ACCESS_INBOUND,
                    PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                    4, 4096, 4096, 0, nullptr);
                if (hPipe == INVALID_HANDLE_VALUE)
                {
                    Sleep(500);
                    continue;
                }
                if (ConnectNamedPipe(hPipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED)
                {
                    wchar_t buf[2048]{};
                    DWORD readBytes = 0;
                    if (ReadFile(hPipe, buf, sizeof(buf) - sizeof(wchar_t), &readBytes, nullptr) && readBytes > 0)
                    {
                        std::wstring msg(buf, readBytes / sizeof(wchar_t));
                        auto bar = msg.find(L'|');
                        std::wstring folder = (bar == std::wstring::npos) ? msg : msg.substr(0, bar);
                        std::wstring sel = (bar == std::wstring::npos) ? L"" : msg.substr(bar + 1);
                        if (m_uiQueue)
                        {
                            m_uiQueue.TryEnqueue([this, folder, sel]()
                            {
                                OpenFolderOrSelect(folder, sel, false);
                            });
                        }
                    }
                }
                DisconnectNamedPipe(hPipe);
                CloseHandle(hPipe);
            }
        });
        m_pipeThread.detach();
    }

    void WindowManager::StopSingleInstanceServer()
    {
        m_pipeRunning.store(false);
    }

    void WindowManager::CheckAllWindowsClosed()
    {
        if (m_mainWindows.empty() && !m_settings && m_infoWindows.empty() && !IsQuickLookOpen())
        {
            StopSingleInstanceServer();
        }
    }

    winrt::Founder::MainWindow WindowManager::CreateNewWindow(std::wstring const& initialPath, std::wstring const& selectFile)
    {
        auto win = winrt::make<winrt::Founder::implementation::MainWindow>();
        auto impl = winrt::get_self<winrt::Founder::implementation::MainWindow>(win);
        RegisterMainWindow(win);
        std::wstring start = initialPath;
        if (!selectFile.empty())
        {
            std::filesystem::path p(selectFile);
            if (p.has_parent_path()) start = p.parent_path().wstring();
        }
        if (start.empty()) start = FileSystemService::GetDefaultStartFolder();
        impl->OpenInitialLocation(start, selectFile);
        win.Activate();
        return win;
    }

    void WindowManager::OpenFolderOrSelect(std::wstring const& folderPath, std::wstring const& selectFile, bool forceNewWindow)
    {
        std::wstring targetFolder = folderPath;
        if (!selectFile.empty())
        {
            std::filesystem::path p(selectFile);
            if (p.has_parent_path()) targetFolder = p.parent_path().wstring();
        }
        if (targetFolder.empty()) targetFolder = FileSystemService::GetDefaultStartFolder();

        // macOS Finder window deduplication: if an existing MainWindow is already showing this exact folder,
        // restore and bring it to the foreground instead of opening a duplicate window!
        std::wstring normTarget = NormalizePathForMatch(targetFolder);
        if (!normTarget.empty())
        {
            for (auto const& existing : m_mainWindows)
            {
                auto impl = winrt::get_self<winrt::Founder::implementation::MainWindow>(existing);
                if (NormalizePathForMatch(impl->CurrentFolderPath()) == normTarget)
                {
                    if (HWND hwnd = impl->GetHwnd())
                    {
                        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
                        SetForegroundWindow(hwnd);
                    }
                    if (!selectFile.empty())
                        impl->NavigateTo(targetFolder, false, selectFile);
                    existing.Activate();
                    return;
                }
            }
        }

        CreateNewWindow(targetFolder, selectFile);
    }

    void WindowManager::RegisterMainWindow(winrt::Founder::MainWindow const& win)
    {
        m_mainWindows.push_back(win);
        m_activeMain = win;
    }

    void WindowManager::UnregisterMainWindow(winrt::Founder::MainWindow const& win)
    {
        m_mainWindows.erase(std::remove(m_mainWindows.begin(), m_mainWindows.end(), win), m_mainWindows.end());
        if (m_activeMain == win)
        {
            m_activeMain = m_mainWindows.empty() ? nullptr : m_mainWindows.back();
        }
        // Independent multi-window lifecycle: closing a MainWindow does NOT close Settings or GetInfo!
        if (m_mainWindows.empty() && m_quickLook)
        {
            auto impl = winrt::get_self<winrt::Founder::implementation::QuickLookWindow>(m_quickLook);
            impl->ForceClose();
            m_quickLook = nullptr;
        }
        CheckAllWindowsClosed();
    }

    void WindowManager::SetActiveMainWindow(winrt::Founder::MainWindow const& win)
    {
        m_activeMain = win;
    }

    void WindowManager::RefreshAllMainWindows()
    {
        for (auto const& w : m_mainWindows)
        {
            if (w)
            {
                auto impl = winrt::get_self<winrt::Founder::implementation::MainWindow>(w);
                impl->RefreshCurrentDirectory();
            }
        }
    }

    void WindowManager::ApplyLocalizationAllWindows()
    {
        for (auto const& w : m_mainWindows)
        {
            if (w)
            {
                auto impl = winrt::get_self<winrt::Founder::implementation::MainWindow>(w);
                impl->ApplyLocalization();
            }
        }
        if (m_quickLook)
        {
            auto impl = winrt::get_self<winrt::Founder::implementation::QuickLookWindow>(m_quickLook);
            impl->ApplyLocalization();
        }
    }

    bool WindowManager::IsQuickLookOpen() const
    {
        if (!m_quickLook) return false;
        auto impl = winrt::get_self<winrt::Founder::implementation::QuickLookWindow>(m_quickLook);
        return impl->IsOpen();
    }

    void WindowManager::ToggleQuickLook(std::wstring const& filePath, std::function<void(int)> onStepCallback, std::optional<RECT> originRect)
    {
        if (IsQuickLookOpen())
        {
            auto impl = winrt::get_self<winrt::Founder::implementation::QuickLookWindow>(m_quickLook);
            impl->HideQuickLook();
            return;
        }
        if (filePath.empty()) return;

        if (!m_quickLook)
        {
            m_quickLook = winrt::make<winrt::Founder::implementation::QuickLookWindow>();
        }

        HWND ownerHwnd = nullptr;
        if (m_activeMain)
        {
            auto mainImpl = winrt::get_self<winrt::Founder::implementation::MainWindow>(m_activeMain);
            ownerHwnd = mainImpl->GetHwnd();
        }

        auto impl = winrt::get_self<winrt::Founder::implementation::QuickLookWindow>(m_quickLook);
        impl->ShowForPath(
            filePath,
            ownerHwnd,
            std::move(onStepCallback),
            [this]()
            {
                if (m_activeMain)
                {
                    auto mainImpl = winrt::get_self<winrt::Founder::implementation::MainWindow>(m_activeMain);
                    mainImpl->RestoreViewFocus();
                }
            },
            originRect);
    }

    void WindowManager::UpdateQuickLookIfOpen(std::wstring const& filePath)
    {
        if (IsQuickLookOpen() && !filePath.empty())
        {
            auto impl = winrt::get_self<winrt::Founder::implementation::QuickLookWindow>(m_quickLook);
            impl->UpdatePath(filePath);
        }
    }

    void WindowManager::CloseQuickLook()
    {
        if (IsQuickLookOpen())
        {
            auto impl = winrt::get_self<winrt::Founder::implementation::QuickLookWindow>(m_quickLook);
            impl->HideQuickLook();
        }
    }

    void WindowManager::ShowSettingsWindow()
    {
        if (m_settings)
        {
            m_settings.Activate();
            return;
        }
        m_settings = winrt::make<winrt::Founder::implementation::SettingsWindow>();
        m_settings.Closed([this](auto&&, auto&&)
        {
            m_settings = nullptr;
            CheckAllWindowsClosed();
        });
        m_settings.Activate();
    }

    void WindowManager::OnSettingsWindowClosed()
    {
        m_settings = nullptr;
        CheckAllWindowsClosed();
    }

    void WindowManager::ShowGetInfoWindow(std::wstring const& filePath)
    {
        ShowGetInfoWindows({ filePath });
    }

    void WindowManager::ShowGetInfoWindows(std::vector<std::wstring> const& filePaths)
    {
        if (filePaths.empty()) return;

        // Determine monitor work area from active main window
        HWND refHwnd = nullptr;
        if (m_activeMain)
        {
            if (auto native = m_activeMain.try_as<::IWindowNative>())
                native->get_WindowHandle(&refHwnd);
        }
        HMONITOR hMon = refHwnd ? MonitorFromWindow(refHwnd, MONITOR_DEFAULTTONEAREST) : MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{ sizeof(MONITORINFO) };
        GetMonitorInfoW(hMon, &mi);
        RECT work = mi.rcWork;
        UINT dpi = refHwnd ? GetDpiForWindow(refHwnd) : 96;
        int winW = MulDiv(320, dpi, 96);
        int gapX = MulDiv(14, dpi, 96);
        int rowStepY = MulDiv(48, dpi, 96);

        // Deduplicate paths in input list
        std::vector<std::wstring> uniquePaths;
        std::unordered_set<std::wstring> seen;
        for (auto const& fp : filePaths)
        {
            if (fp.empty()) continue;
            std::wstring key = NormalizePathForMatch(fp);
            if (seen.insert(key).second) uniquePaths.push_back(fp);
        }

        // Count how many new windows we will open so we can center/tile them horizontally
        std::vector<std::wstring> toCreate;
        for (auto const& fp : uniquePaths)
        {
            std::wstring key = NormalizePathForMatch(fp);
            bool found = false;
            for (auto const& existing : m_infoWindows)
            {
                auto existingImpl = winrt::get_self<winrt::Founder::implementation::GetInfoWindow>(existing);
                if (existingImpl && NormalizePathForMatch(existingImpl->FilePath()) == key)
                {
                    HWND hwnd = nullptr;
                    if (auto native = existing.try_as<::IWindowNative>()) native->get_WindowHandle(&hwnd);
                    if (hwnd && IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);

                    if (hwnd) SetForegroundWindow(hwnd);
                    existing.Activate();
                    found = true;
                    break;
                }
            }
            if (!found) toCreate.push_back(fp);
        }

        if (toCreate.empty()) return;

        int totalNew = static_cast<int>(toCreate.size());
        for (int i = 0; i < totalNew; ++i)
        {
            auto info = winrt::make<winrt::Founder::implementation::GetInfoWindow>();
            auto impl = winrt::get_self<winrt::Founder::implementation::GetInfoWindow>(info);
            m_infoWindows.push_back(info);

            info.Closed([this, info](auto&&, auto&&)
            {
                OnGetInfoWindowClosed(info);
            });

            impl->LoadFile(toCreate[static_cast<size_t>(i)]);
            info.Activate();

            if (totalNew > 1)
            {
                auto appWin = info.AppWindow();
                auto pos = appWin.Position();
                int offset = (i - totalNew / 2) * 32;
                appWin.Move({ pos.X + offset, pos.Y + i * 24 });
            }
        }
    }

    void WindowManager::OnGetInfoWindowClosed(winrt::Founder::GetInfoWindow const& win)
    {
        m_infoWindows.erase(
            std::remove(m_infoWindows.begin(), m_infoWindows.end(), win),
            m_infoWindows.end());
        CheckAllWindowsClosed();
    }
}
