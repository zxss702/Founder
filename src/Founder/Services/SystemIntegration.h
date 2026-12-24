#pragma once
#include <string>

namespace FounderCore
{
    class SystemIntegration
    {
    public:
        static std::wstring GetExecutablePath();
        static std::wstring GetScriptsDir();
        static bool IsFounderDefaultForFolders();
        static bool RunEnableScript();
        static bool RunRestoreScript();

        // "Set as Windows default file manager" switch, together with desktop Space Quick Look,
        // trayless background residency and silent login autostart (--background).
        static bool IsDefaultFileManager() { return IsFounderDefaultForFolders(); }
        static bool SetDefaultFileManager(bool enable);
        static bool RegisterBackgroundAutostart(bool enable);
        // Starts or stops DesktopQuickLookService to match the current default-file-manager state.
        static void SyncDesktopQuickLook();
    };
}
