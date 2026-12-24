#include "pch.h"
#include "SystemIntegration.h"
#include "I18n.h"
#include "DesktopQuickLookService.h"
#include "WindowManager.h"
#include <appmodel.h>

namespace FounderCore
{
    namespace
    {
        bool IsRunningPackaged()
        {
            UINT32 len = 0;
            LONG rc = GetCurrentPackageFullName(&len, nullptr);
            return rc != APPMODEL_ERROR_NO_PACKAGE;
        }

        std::wstring GetLaunchExeForRegistry()
        {
            if (IsRunningPackaged())
            {
                PWSTR localAppData = nullptr;
                if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localAppData)) && localAppData)
                {
                    std::filesystem::path alias = std::filesystem::path(localAppData) / L"Microsoft" / L"WindowsApps" / L"founder.exe";
                    CoTaskMemFree(localAppData);
                    return alias.wstring();
                }
            }
            return SystemIntegration::GetExecutablePath();
        }

        bool SetRegStringValue(HKEY root, wchar_t const* subKey, wchar_t const* valueName, std::wstring const& data)
        {
            HKEY hKey = nullptr;
            if (RegCreateKeyExW(root, subKey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &hKey, nullptr) != ERROR_SUCCESS)
                return false;
            DWORD cb = static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t));
            LONG rc = RegSetValueExW(hKey, valueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(data.c_str()), cb);
            RegCloseKey(hKey);
            return rc == ERROR_SUCCESS;
        }

        void DeleteRegValueSafe(HKEY root, wchar_t const* subKey, wchar_t const* valueName)
        {
            HKEY hKey = nullptr;
            if (RegOpenKeyExW(root, subKey, 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS)
            {
                RegDeleteValueW(hKey, valueName);
                RegCloseKey(hKey);
            }
        }
    }

    std::wstring SystemIntegration::GetExecutablePath()
    {
        wchar_t buf[MAX_PATH]{};
        GetModuleFileNameW(nullptr, buf, MAX_PATH);
        return buf;
    }

    std::wstring SystemIntegration::GetScriptsDir()
    {
        std::filesystem::path exe(GetExecutablePath());
        auto dir = exe.parent_path();
        for (int i = 0; i < 8; ++i)
        {
            auto cand = dir / L"scripts";
            if (std::filesystem::exists(cand / L"Enable-FounderAsDefault.ps1") ||
                std::filesystem::exists(cand / L"Restore-WindowsExplorer.ps1"))
                return cand.wstring();
            auto parent = dir.parent_path();
            if (parent.empty() || parent == dir) break;
            dir = parent;
        }
        return (exe.parent_path() / L"scripts").wstring();
    }

    bool SystemIntegration::IsFounderDefaultForFolders()
    {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\Directory\\shell\\open\\command", 0, KEY_READ, &hKey) != ERROR_SUCCESS)
            return false;
        wchar_t val[1024]{};
        DWORD size = sizeof(val);
        DWORD type = 0;
        bool isFounder = false;
        if (RegQueryValueExW(hKey, nullptr, nullptr, &type, reinterpret_cast<LPBYTE>(val), &size) == ERROR_SUCCESS)
        {
            std::wstring s(val);
            std::transform(s.begin(), s.end(), s.begin(), ::towlower);
            isFounder = (s.find(L"founder.exe") != std::wstring::npos);
        }
        RegCloseKey(hKey);
        return isFounder;
    }

    bool SystemIntegration::RunEnableScript()
    {
        std::wstring launchExe = GetLaunchExeForRegistry();
        std::wstring iconExe = GetExecutablePath();
        if (launchExe.empty()) return false;

        std::wstring cmd = L"\"" + launchExe + L"\" \"%1\"";
        std::wstring parentDir = std::filesystem::path(launchExe).parent_path().wstring();

        bool ok = true;
        ok &= SetRegStringValue(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\founder.exe", nullptr, launchExe);
        SetRegStringValue(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\founder.exe", L"Path", parentDir);

        static const wchar_t* kClasses[] = { L"Directory", L"Drive", L"Folder" };
        std::wstring ctxLabel = I18n::Tr(L"在 Founder 中打开", L"Open in Founder");
        for (auto cls : kClasses)
        {
            std::wstring shellKey = std::wstring(L"Software\\Classes\\") + cls + L"\\shell";
            std::wstring openCmdKey = shellKey + L"\\open\\command";
            std::wstring ctxKey = shellKey + L"\\OpenInFounder";
            std::wstring ctxCmdKey = ctxKey + L"\\command";

            ok &= SetRegStringValue(HKEY_CURRENT_USER, shellKey.c_str(), nullptr, L"open");
            ok &= SetRegStringValue(HKEY_CURRENT_USER, openCmdKey.c_str(), nullptr, cmd);
            DeleteRegValueSafe(HKEY_CURRENT_USER, openCmdKey.c_str(), L"DelegateExecute");

            SetRegStringValue(HKEY_CURRENT_USER, ctxKey.c_str(), nullptr, ctxLabel);
            SetRegStringValue(HKEY_CURRENT_USER, ctxKey.c_str(), L"Icon", iconExe);
            SetRegStringValue(HKEY_CURRENT_USER, ctxCmdKey.c_str(), nullptr, cmd);
        }

        // Also take over Desktop Recycle Bin double-click so it opens Founder's native Recycle Bin view.
        constexpr const wchar_t* kRecycleBinShellKey = L"Software\\Classes\\CLSID\\{645FF040-5081-101B-9F08-00AA002F954E}\\shell";
        constexpr const wchar_t* kRecycleBinOpenCmdKey = L"Software\\Classes\\CLSID\\{645FF040-5081-101B-9F08-00AA002F954E}\\shell\\open\\command";
        std::wstring recycleCmd = L"\"" + launchExe + L"\" \"founder://recyclebin\"";
        ok &= SetRegStringValue(HKEY_CURRENT_USER, kRecycleBinShellKey, nullptr, L"open");
        ok &= SetRegStringValue(HKEY_CURRENT_USER, kRecycleBinOpenCmdKey, nullptr, recycleCmd);
        DeleteRegValueSafe(HKEY_CURRENT_USER, kRecycleBinOpenCmdKey, L"DelegateExecute");

        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        return ok;
    }

    bool SystemIntegration::RunRestoreScript()
    {
        static const wchar_t* kClasses[] = { L"Directory", L"Drive", L"Folder" };
        for (auto cls : kClasses)
        {
            std::wstring shellKey = std::wstring(L"Software\\Classes\\") + cls + L"\\shell";
            RegDeleteTreeW(HKEY_CURRENT_USER, (shellKey + L"\\open").c_str());
            RegDeleteTreeW(HKEY_CURRENT_USER, (shellKey + L"\\OpenInFounder").c_str());
            DeleteRegValueSafe(HKEY_CURRENT_USER, shellKey.c_str(), nullptr);
        }
        // Clean up Desktop Recycle Bin open override (leaves any unrelated subkeys untouched).
        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\{645FF040-5081-101B-9F08-00AA002F954E}\\shell\\open");
        DeleteRegValueSafe(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\{645FF040-5081-101B-9F08-00AA002F954E}\\shell", nullptr);
        RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\{645FF040-5081-101B-9F08-00AA002F954E}\\shell");
        RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\{645FF040-5081-101B-9F08-00AA002F954E}");

        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\founder.exe");
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        return true;
    }

    bool SystemIntegration::RegisterBackgroundAutostart(bool enable)
    {
        constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
        if (!enable)
        {
            DeleteRegValueSafe(HKEY_CURRENT_USER, kRunKey, L"Founder");
            return true;
        }
        std::wstring launchExe = GetLaunchExeForRegistry();
        if (launchExe.empty()) return false;
        std::wstring cmd = L"\"" + launchExe + L"\" --background";
        return SetRegStringValue(HKEY_CURRENT_USER, kRunKey, L"Founder", cmd);
    }

    void SystemIntegration::SyncDesktopQuickLook()
    {
        auto& svc = DesktopQuickLookService::Instance();
        if (IsFounderDefaultForFolders())
        {
            if (!svc.IsRunning())
                svc.Start(winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread());
            WindowManager::Instance().EnsureBackgroundKeepAlive();
        }
        else if (svc.IsRunning())
        {
            svc.Stop();
        }
    }

    bool SystemIntegration::SetDefaultFileManager(bool enable)
    {
        bool ok = enable ? RunEnableScript() : RunRestoreScript();
        bool actual = IsFounderDefaultForFolders();
        RegisterBackgroundAutostart(actual);
        SyncDesktopQuickLook();
        if (!actual)
            WindowManager::Instance().ExitIfIdleAndNotResident();
        return ok;
    }
}
