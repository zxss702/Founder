#pragma once
#include <string>
#include <string_view>
#include <winrt/base.h>

namespace FounderCore::I18n
{
    void SetLanguage(std::wstring const& code);
    std::wstring GetLanguageCode();
    bool IsChinese();

    std::wstring Tr(std::wstring_view zh, std::wstring_view en);
    winrt::hstring HTr(std::wstring_view zh, std::wstring_view en);

    std::wstring FormatItemsCount(int count);
    std::wstring FormatSelectedCount(int selected, int total);
}
