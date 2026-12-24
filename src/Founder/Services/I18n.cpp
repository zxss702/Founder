#include "pch.h"
#include "I18n.h"
#include <atomic>

namespace FounderCore::I18n
{
    namespace
    {
        // 0 = auto, 1 = zh-CN, 2 = en-US
        std::atomic<int> g_langMode{ 0 };
        std::atomic<int> g_systemIsZh{ -1 };

        bool DetectSystemChinese()
        {
            int cached = g_systemIsZh.load(std::memory_order_relaxed);
            if (cached != -1) return cached == 1;

            bool isZh = false;
            wchar_t localeName[LOCALE_NAME_MAX_LENGTH]{};
            if (GetUserDefaultLocaleName(localeName, LOCALE_NAME_MAX_LENGTH) > 0)
            {
                std::wstring loc(localeName);
                if (loc.size() >= 2 &&
                    (loc[0] == L'z' || loc[0] == L'Z') &&
                    (loc[1] == L'h' || loc[1] == L'H'))
                {
                    isZh = true;
                }
            }
            else
            {
                LANGID langId = GetUserDefaultUILanguage();
                isZh = (PRIMARYLANGID(langId) == LANG_CHINESE);
            }
            g_systemIsZh.store(isZh ? 1 : 0, std::memory_order_relaxed);
            return isZh;
        }
    }

    void SetLanguage(std::wstring const& code)
    {
        if (code == L"zh-CN" || code == L"zh")
            g_langMode.store(1, std::memory_order_relaxed);
        else if (code == L"en-US" || code == L"en")
            g_langMode.store(2, std::memory_order_relaxed);
        else
            g_langMode.store(0, std::memory_order_relaxed);
    }

    std::wstring GetLanguageCode()
    {
        int mode = g_langMode.load(std::memory_order_relaxed);
        if (mode == 1) return L"zh-CN";
        if (mode == 2) return L"en-US";
        return L"auto";
    }

    bool IsChinese()
    {
        int mode = g_langMode.load(std::memory_order_relaxed);
        if (mode == 1) return true;
        if (mode == 2) return false;
        return DetectSystemChinese();
    }

    std::wstring Tr(std::wstring_view zh, std::wstring_view en)
    {
        return std::wstring(IsChinese() ? zh : en);
    }

    winrt::hstring HTr(std::wstring_view zh, std::wstring_view en)
    {
        return winrt::hstring(IsChinese() ? zh : en);
    }

    std::wstring FormatItemsCount(int count)
    {
        if (IsChinese())
            return std::to_wstring(count) + L" 个项目";
        return std::to_wstring(count) + (count == 1 ? L" item" : L" items");
    }

    std::wstring FormatSelectedCount(int selected, int total)
    {
        if (IsChinese())
            return L"已选 " + std::to_wstring(selected) + L" 项，共 " + std::to_wstring(total) + L" 个项目";
        return std::to_wstring(selected) + L" of " + std::to_wstring(total) + L" selected";
    }
}
