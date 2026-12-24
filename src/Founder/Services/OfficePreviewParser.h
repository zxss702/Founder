#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace FounderCore
{
    struct DocxBlock
    {
        enum class Kind { Heading1, Heading2, Heading3, Paragraph, Table };
        Kind kind{ Kind::Paragraph };
        std::wstring text;
        std::vector<std::vector<std::wstring>> tableRows;
    };

    struct DocxDocument
    {
        bool ok{ false };
        std::vector<DocxBlock> blocks;
    };

    struct SpreadsheetData
    {
        bool ok{ false };
        std::wstring sheetName;
        std::vector<std::vector<std::wstring>> rows;
        size_t maxCols{ 0 };
        bool truncated{ false };
    };

    struct PptxSlide
    {
        int index{ 1 };
        std::wstring title;
        std::vector<std::wstring> bullets;
    };

    struct PptxPresentation
    {
        bool ok{ false };
        std::vector<PptxSlide> slides;
        std::vector<uint8_t> thumbnailBytes;
    };

    class OfficePreviewParser
    {
    public:
        static DocxDocument ParseDocx(std::wstring const& path);
        static SpreadsheetData ParseXlsx(std::wstring const& path, size_t maxRows = 200, size_t maxCols = 30);
        static SpreadsheetData ParseCsv(std::wstring const& path, wchar_t delimiter = L',', size_t maxRows = 200, size_t maxCols = 30);
        static PptxPresentation ParsePptx(std::wstring const& path, size_t maxSlides = 40);
    };
}
