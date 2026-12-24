#include "pch.h"
#include "FileItem.h"
#include "FileItem.g.cpp"

namespace
{
    struct DWriteHelper
    {
        winrt::com_ptr<IDWriteFactory> factory;
        winrt::com_ptr<IDWriteTextFormat> format;

        DWriteHelper()
        {
            if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(factory.put()))) && factory)
            {
                factory->CreateTextFormat(
                    L"Segoe UI Variable Text",
                    nullptr,
                    DWRITE_FONT_WEIGHT_NORMAL,
                    DWRITE_FONT_STYLE_NORMAL,
                    DWRITE_FONT_STRETCH_NORMAL,
                    12.0f,
                    L"zh-CN",
                    format.put());
                if (!format)
                {
                    factory->CreateTextFormat(
                        L"Segoe UI",
                        nullptr,
                        DWRITE_FONT_WEIGHT_NORMAL,
                        DWRITE_FONT_STYLE_NORMAL,
                        DWRITE_FONT_STRETCH_NORMAL,
                        12.0f,
                        L"zh-CN",
                        format.put());
                }
                if (format)
                {
                    format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                }
            }
        }

        float MeasureSingleLineWidth(std::wstring const& s) const
        {
            if (!factory || !format || s.empty()) return 0.0f;
            winrt::com_ptr<IDWriteTextLayout> layout;
            if (FAILED(factory->CreateTextLayout(s.c_str(), static_cast<UINT32>(s.size()), format.get(), 10000.0f, 100.0f, layout.put())) || !layout)
                return static_cast<float>(s.size()) * 7.5f;
            DWRITE_TEXT_METRICS tm{};
            if (FAILED(layout->GetMetrics(&tm)))
                return static_cast<float>(s.size()) * 7.5f;
            return tm.widthIncludingTrailingWhitespace;
        }

        // macOS Finder-style 2-line middle truncation:
        // Uses 80.0f DIP (matching NameHitBox 94 DIP - 10 DIP horizontal padding - 4 DIP CJK/Variable font margin)
        // so ANY filename exceeding 2 lines in XAML ALWAYS gets a clean middle "..." instead of clipping silently!
        std::wstring FormatMiddleEllipsisTwoLines(std::wstring const& name, float maxWidth = 80.0f) const
        {
            if (name.empty() || !factory || !format) return name;

            winrt::com_ptr<IDWriteTextLayout> layout;
            if (FAILED(factory->CreateTextLayout(name.c_str(), static_cast<UINT32>(name.size()), format.get(), maxWidth, 200.0f, layout.put())) || !layout)
                return name;

            DWRITE_TEXT_METRICS tm{};
            if (FAILED(layout->GetMetrics(&tm)) || tm.lineCount <= 2)
                return name;

            std::vector<DWRITE_LINE_METRICS> lines(tm.lineCount);
            UINT32 actualLines = 0;
            if (FAILED(layout->GetLineMetrics(lines.data(), tm.lineCount, &actualLines)) || actualLines <= 2)
                return name;

            size_t line1Len = lines[0].length;
            while (line1Len > 0 && (name[line1Len - 1] == L'\r' || name[line1Len - 1] == L'\n'))
                --line1Len;

            std::wstring line1 = name.substr(0, line1Len);
            std::wstring rest = name.substr(lines[0].length);
            if (rest.empty()) return line1;

            std::wstring const ellipsis = L"...";
            float avail = maxWidth - 2.0f;
            if (MeasureSingleLineWidth(rest) <= avail)
                return line1 + L"\n" + rest;

            size_t headLen = 0;
            size_t tailLen = 0;
            size_t n = rest.size();

            auto isHighSurrogate = [](wchar_t ch) { return ch >= 0xD800 && ch <= 0xDBFF; };
            auto isLowSurrogate = [](wchar_t ch) { return ch >= 0xDC00 && ch <= 0xDFFF; };

            bool takeTailNext = true;
            while (headLen + tailLen < n)
            {
                size_t nextHead = headLen;
                size_t nextTail = tailLen;
                if (takeTailNext)
                {
                    size_t step = 1;
                    if (tailLen + 1 < n && isLowSurrogate(rest[n - 1 - tailLen])) step = 2;
                    if (headLen + tailLen + step > n) break;
                    nextTail += step;
                }
                else
                {
                    size_t step = 1;
                    if (headLen + 1 < n && isHighSurrogate(rest[headLen])) step = 2;
                    if (headLen + tailLen + step > n) break;
                    nextHead += step;
                }

                std::wstring candidate = rest.substr(0, nextHead) + ellipsis + rest.substr(n - nextTail);
                if (MeasureSingleLineWidth(candidate) <= avail)
                {
                    headLen = nextHead;
                    tailLen = nextTail;
                    takeTailNext = !takeTailNext;
                }
                else
                {
                    bool triedOther = false;
                    if (takeTailNext)
                    {
                        size_t step = (headLen + 1 < n && isHighSurrogate(rest[headLen])) ? 2 : 1;
                        if (headLen + tailLen + step <= n)
                        {
                            std::wstring alt = rest.substr(0, headLen + step) + ellipsis + rest.substr(n - tailLen);
                            if (MeasureSingleLineWidth(alt) <= avail) { headLen += step; triedOther = true; }
                        }
                    }
                    else
                    {
                        size_t step = (tailLen + 1 < n && isLowSurrogate(rest[n - 1 - tailLen])) ? 2 : 1;
                        if (headLen + tailLen + step <= n)
                        {
                            std::wstring alt = rest.substr(0, headLen) + ellipsis + rest.substr(n - (tailLen + step));
                            if (MeasureSingleLineWidth(alt) <= avail) { tailLen += step; triedOther = true; }
                        }
                    }
                    if (!triedOther) break;
                }
            }

            std::wstring line2 = rest.substr(0, headLen) + ellipsis + rest.substr(n - tailLen);
            return line1 + L"\n" + line2;
        }
    };

    DWriteHelper const& GetDWrite()
    {
        static DWriteHelper inst;
        return inst;
    }
}

namespace winrt::Founder::implementation
{
    void FileItem::Name(hstring const& value)
    {
        m_name = value;
        m_displayName = hstring(GetDWrite().FormatMiddleEllipsisTwoLines(m_name.c_str(), 80.0f));
        Raise(L"Name");
        Raise(L"DisplayName");
    }
}
