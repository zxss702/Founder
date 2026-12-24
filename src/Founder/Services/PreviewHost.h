#pragma once
#include <string>
#include <windows.h>
#include <shobjidl.h>

namespace FounderCore
{
    enum class PreviewKind
    {
        Image,
        VideoAudio,
        Pdf,
        Markdown,
        CodeOrText,
        CsvTable,
        OfficeNativeOrFallback,
        GenericFallback
    };

    class PreviewHost
    {
    public:
        PreviewHost() = default;
        ~PreviewHost();

        static PreviewKind ClassifyFile(std::wstring const& path, bool isDirectory);

        // Native Windows COM IPreviewHandler host (Word/Excel/PowerPoint/PDF/Outlook/etc.)
        bool TryAttachShellPreviewHandler(HWND parentHwnd, RECT const& bounds, std::wstring const& filePath);
        void Resize(RECT const& bounds);
        void Detach();
        bool IsAttached() const { return m_handler != nullptr; }

        // Built-in rich HTML builders for WebView2 (Markdown, Code, CSV, OOXML fallback)
        static std::wstring BuildMarkdownHtml(std::wstring const& filePath);
        static std::wstring BuildCodeOrTextHtml(std::wstring const& filePath);
        static std::wstring BuildCsvHtml(std::wstring const& filePath);
        static std::wstring BuildOfficeFallbackHtml(std::wstring const& filePath);

    private:
        HWND m_hostHwnd{ nullptr };
        winrt::com_ptr<IPreviewHandler> m_handler;
        winrt::com_ptr<IStream> m_stream;
    };
}
