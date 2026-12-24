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
    };
}
